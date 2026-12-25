#!/usr/bin/env python3
"""Test de regresión de fg.hlsl vía Mesa Lavapipe (Vulkan por CPU).

Solo usa la biblioteca estándar de Python (sin dependencias externas).
Uso:
  python3 linux/test_lavapipe.py [ruta/a/build-linux/video]
  python3 linux/test_lavapipe.py --self-test
"""

from __future__ import annotations

import argparse
import math
import os
import struct
import subprocess
import sys
from pathlib import Path

WIDTH = 128
HEIGHT = 128
FLOW_SCALE = 0.5
MULTIPLIER = 2
PERFORMANCE = 0
UI_THRESHOLD = 0.5
NUM_INPUT_FRAMES = 4
DX_PER_FRAME = 4.0
MIN_PSNR_DB = 22.0
SCRGB_REF_WHITE = 203.0 / 80.0  # 203 nits en scRGB lineal (1.0 = 80 nits)

# Constantes SMPTE ST 2084 (PQ)
PQ_M1 = 2610.0 / 16384.0
PQ_M2 = (2523.0 / 4096.0) * 128.0
PQ_C1 = 3424.0 / 4096.0
PQ_C2 = (2413.0 / 4096.0) * 32.0
PQ_C3 = (2392.0 / 4096.0) * 32.0


def clamp(x: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return lo if x < lo else (hi if x > hi else x)


def srgb_to_linear(v: float) -> float:
    v = clamp(v)
    return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4


def linear_to_pq(nits: float) -> float:
    y = clamp(nits / 10000.0, 0.0, 1.0)
    ym = y ** PQ_M1
    return ((PQ_C1 + PQ_C2 * ym) / (1.0 + PQ_C3 * ym)) ** PQ_M2


PQ_REF_WHITE = linear_to_pq(203.0)  # valor PQ del blanco de referencia (203 nits)


def render_pixel_srgb(x: int, y: int, frame_pos: float) -> tuple[float, float, float]:
    """Genera un píxel RGB en [0, 1] con fondo texturizado, objeto móvil y HUD fijo."""
    # HUD fijo en esquina superior izquierda (alto contraste)
    if 6 <= x < 54 and 6 <= y < 20:
        if x in (6, 53) or y in (6, 19):
            return (0.95, 0.96, 0.98)
        fill = 46
        if x - 8 < fill * 0.72:
            return (0.18, 0.78, 0.96)
        return (0.08, 0.11, 0.16)

    # Objeto móvil de tamaño 68x72 con alto contraste y textura suave (dx = 4 px/cuadro)
    ox = 14.0 + frame_pos * DX_PER_FRAME
    oy = 32.0
    ow = 68.0
    oh = 72.0
    lx = x - ox
    ly = y - oy
    if 0.0 <= lx < ow and 0.0 <= ly < oh:
        u = lx / (ow - 1.0)
        v = ly / (oh - 1.0)
        # Gradiente y patrón suave (periodo > 8 px) para evitar aliasing en flujo óptico piramidal
        blob = 0.25 * math.sin(lx * 0.26) * math.cos(ly * 0.22)
        band = 0.20 * math.sin(lx * 0.42 + ly * 0.14)
        r = clamp(0.88 - 0.18 * u + blob + band)
        g = clamp(0.72 - 0.35 * v + blob - band * 0.5)
        b = clamp(0.55 + 0.30 * u - 0.25 * v + band)
        return (r, g, b)

    # Fondo texturizado estático (oscuro y suave para buen contraste incluso en curva PQ)
    fx = x / float(WIDTH)
    fy = y / float(HEIGHT)
    wave = 0.04 * math.sin(x * 0.14 + y * 0.09) + 0.03 * math.cos(y * 0.17 - x * 0.06)
    grid = 0.03 if (x % 16 == 0 or y % 16 == 0) else 0.0
    r = clamp(0.03 + 0.06 * fx + wave + grid)
    g = clamp(0.04 + 0.07 * fy + wave * 0.8 + grid)
    b = clamp(0.06 + 0.09 * (0.5 * fx + 0.5 * fy) - wave * 0.4 + grid)
    return (r, g, b)


def pack_frame(frame_pos: float, hdr: int) -> bytes:
    """Empaqueta un cuadro sintético en SDR (RGBA8), HDR10 (R10G10B10A2 PQ) o scRGB (RGBA16F)."""
    if hdr == 0:
        out = bytearray(WIDTH * HEIGHT * 4)
        idx = 0
        for y in range(HEIGHT):
            for x in range(WIDTH):
                r, g, b = render_pixel_srgb(x, y, frame_pos)
                out[idx] = int(round(clamp(r) * 255.0))
                out[idx + 1] = int(round(clamp(g) * 255.0))
                out[idx + 2] = int(round(clamp(b) * 255.0))
                out[idx + 3] = 255
                idx += 4
        return bytes(out)

    if hdr == 1:
        pack_u32 = struct.Struct("<I").pack_into
        out = bytearray(WIDTH * HEIGHT * 4)
        idx = 0
        for y in range(HEIGHT):
            for x in range(WIDTH):
                r, g, b = render_pixel_srgb(x, y, frame_pos)
                rp = int(round(linear_to_pq(srgb_to_linear(r) * 203.0) * 1023.0))
                gp = int(round(linear_to_pq(srgb_to_linear(g) * 203.0) * 1023.0))
                bp = int(round(linear_to_pq(srgb_to_linear(b) * 203.0) * 1023.0))
                px = rp | (gp << 10) | (bp << 20) | (3 << 30)
                pack_u32(out, idx, px)
                idx += 4
        return bytes(out)

    if hdr == 2:
        pack_f16 = struct.Struct("<4e").pack_into
        out = bytearray(WIDTH * HEIGHT * 8)
        idx = 0
        for y in range(HEIGHT):
            for x in range(WIDTH):
                r, g, b = render_pixel_srgb(x, y, frame_pos)
                rl = srgb_to_linear(r) * SCRGB_REF_WHITE
                gl = srgb_to_linear(g) * SCRGB_REF_WHITE
                bl = srgb_to_linear(b) * SCRGB_REF_WHITE
                pack_f16(out, idx, rl, gl, bl, 1.0)
                idx += 8
        return bytes(out)

    raise ValueError(f"Modo HDR no soportado: {hdr}")


def unpack_rgb(data: bytes, hdr: int) -> list[tuple[float, float, float]]:
    """Desempaqueta un cuadro a RGB normalizado y valida finitud en scRGB."""
    pixels: list[tuple[float, float, float]] = []
    if hdr == 0:
        mv = memoryview(data)
        inv = 1.0 / 255.0
        for i in range(0, len(mv), 4):
            pixels.append((mv[i] * inv, mv[i + 1] * inv, mv[i + 2] * inv))
        return pixels

    if hdr == 1:
        inv = 1.0 / 1023.0
        for (px,) in struct.iter_unpack("<I", data):
            pixels.append(((px & 0x3FF) * inv, ((px >> 10) & 0x3FF) * inv, ((px >> 20) & 0x3FF) * inv))
        return pixels

    if hdr == 2:
        for r, g, b, a in struct.iter_unpack("<4e", data):
            if not (math.isfinite(r) and math.isfinite(g) and math.isfinite(b) and math.isfinite(a)):
                raise AssertionError(f"Se detectó NaN o Inf en salida scRGB: {(r, g, b, a)}")
            pixels.append((r, g, b))
        return pixels

    raise ValueError(f"Modo HDR no soportado: {hdr}")


def compute_psnr(
    ref: list[tuple[float, float, float]],
    got: list[tuple[float, float, float]],
    peak: float,
    region: tuple[int, int, int, int] | None = None,
) -> float:
    if len(ref) != len(got):
        raise AssertionError(f"Número de píxeles distinto: esperado {len(ref)}, recibido {len(got)}")
    se = 0.0
    count = 0
    if region is None:
        for (r0, g0, b0), (r1, g1, b1) in zip(ref, got):
            dr = r0 - r1
            dg = g0 - g1
            db = b0 - b1
            se += dr * dr + dg * dg + db * db
        count = len(ref) * 3
    else:
        x0, y0, x1, y1 = region
        for y in range(y0, y1):
            base = y * WIDTH
            for x in range(x0, x1):
                r0, g0, b0 = ref[base + x]
                r1, g1, b1 = got[base + x]
                dr = r0 - r1
                dg = g0 - g1
                db = b0 - b1
                se += dr * dr + dg * dg + db * db
                count += 3
    if se == 0.0:
        return math.inf
    mse = se / count
    return 10.0 * math.log10((peak * peak) / mse)


def frame_size_bytes(hdr: int) -> int:
    return WIDTH * HEIGHT * (8 if hdr == 2 else 4)


def expected_output_frames(num_inputs: int, mult: int) -> int:
    # video.cpp emite 1 cuadro para k=0 y mult cuadros para cada k >= 1
    return 1 + (num_inputs - 1) * mult


def reference_peak(hdr: int) -> float:
    if hdr == 1:
        return PQ_REF_WHITE
    if hdr == 2:
        return SCRGB_REF_WHITE
    return 1.0


def run_self_test() -> int:
    """Valida generación, empaquetado, desempaquetado, finitud y cálculo PSNR en CPU pura."""
    hud_box = (6, 6, 54, 20)
    for hdr in (0, 1, 2):
        peak = reference_peak(hdr)
        f0 = pack_frame(0.0, hdr)
        f05 = pack_frame(0.5, hdr)
        f1 = pack_frame(1.0, hdr)
        size = frame_size_bytes(hdr)
        if len(f0) != size or len(f05) != size or len(f1) != size:
            raise AssertionError(f"Tamaño inválido en hdr={hdr}: {len(f0)} != {size}")

        u0 = unpack_rgb(f0, hdr)
        u05 = unpack_rgb(f05, hdr)
        u1 = unpack_rgb(f1, hdr)

        psnr_same = compute_psnr(u05, u05, peak)
        psnr_moved = compute_psnr(u05, u0, peak)
        psnr_hud = compute_psnr(u05, u1, peak, hud_box)

        if not math.isinf(psnr_same):
            raise AssertionError(f"PSNR idéntico debería ser inf en hdr={hdr}, fue {psnr_same}")
        if not (0.0 < psnr_moved < MIN_PSNR_DB):
            raise AssertionError(
                f"El cuadro sin interpolar en hdr={hdr} debería quedar bajo {MIN_PSNR_DB:.1f} dB, dio {psnr_moved:.2f} dB"
            )
        if not math.isinf(psnr_hud):
            raise AssertionError(f"El HUD fijo debería ser idéntico entre cuadros en hdr={hdr}, fue {psnr_hud:.2f} dB")

        print(f"[self-test] hdr={hdr} OK (size={size} B, psnr_static_vs_mid={psnr_moved:.2f} dB, hud=inf)")

    # Comprobar detección de NaN/Inf en scRGB
    bad = bytearray(frame_size_bytes(2))
    struct.pack_into("<4e", bad, 0, math.nan, 0.0, 0.0, 1.0)
    try:
        unpack_rgb(bytes(bad), 2)
    except AssertionError:
        print("[self-test] detección de NaN en scRGB OK")
    else:
        raise AssertionError("No se detectó NaN en scRGB")

    bad_inf = bytearray(frame_size_bytes(2))
    struct.pack_into("<4e", bad_inf, 0, math.inf, 0.0, 0.0, 1.0)
    try:
        unpack_rgb(bytes(bad_inf), 2)
    except AssertionError:
        print("[self-test] detección de Inf en scRGB OK")
    else:
        raise AssertionError("No se detectó Inf en scRGB")

    expected_n = expected_output_frames(NUM_INPUT_FRAMES, MULTIPLIER)
    if expected_n != 7:
        raise AssertionError(f"Cantidad esperada de cuadros inválida: {expected_n}")
    print(f"[self-test] OK ({NUM_INPUT_FRAMES} entrada -> {expected_n} salida)")
    return 0


def run_mode(video_bin: str, hdr: int, extra_env: dict[str, str] | None = None, label: str = "FP32") -> tuple[bytes, float]:
    size = frame_size_bytes(hdr)
    in_frames = [pack_frame(float(k), hdr) for k in range(NUM_INPUT_FRAMES)]
    stdin_data = b"".join(in_frames)
    expected_frames = expected_output_frames(NUM_INPUT_FRAMES, MULTIPLIER)
    expected_bytes = expected_frames * size

    cmd = [
        video_bin,
        str(WIDTH),
        str(HEIGHT),
        str(FLOW_SCALE),
        str(MULTIPLIER),
        str(PERFORMANCE),
        str(UI_THRESHOLD),
        str(hdr),
    ]
    env = dict(os.environ, **(extra_env or {}))
    proc = subprocess.run(cmd, input=stdin_data, capture_output=True, env=env)
    if proc.returncode != 0:
        err = proc.stderr.decode(errors="replace").strip()
        raise AssertionError(f"[{label}] hdr={hdr}: código de salida {proc.returncode}: {err}")

    if len(proc.stdout) != expected_bytes:
        raise AssertionError(
            f"[{label}] hdr={hdr}: tamaño de salida inesperado: {len(proc.stdout)} bytes "
            f"(esperado {expected_bytes} bytes = {expected_frames} cuadros)"
        )

    peak = reference_peak(hdr)
    hud_box = (6, 6, 54, 20)
    mode_name = {0: "SDR", 1: "HDR10", 2: "scRGB"}[hdr]
    interp_psnrs: list[float] = []
    hud_psnrs: list[float] = []

    # Validar finitud en TODOS los cuadros de salida (especialmente scRGB)
    unpacked = [unpack_rgb(proc.stdout[i * size : (i + 1) * size], hdr) for i in range(expected_frames)]

    # Para M=2 y 4 entradas: salida = [r0, g0.5, r1, g1.5, r2, g2.5, r3]
    for k in range(1, NUM_INPUT_FRAMES):
        out_idx = 1 + (k - 1) * MULTIPLIER
        ref_mid = unpack_rgb(pack_frame(k - 0.5, hdr), hdr)
        got_mid = unpacked[out_idx]
        psnr_all = compute_psnr(ref_mid, got_mid, peak)
        psnr_hud = compute_psnr(ref_mid, got_mid, peak, hud_box)
        interp_psnrs.append(psnr_all)
        hud_psnrs.append(psnr_hud)
        if psnr_all <= MIN_PSNR_DB:
            raise AssertionError(
                f"[{label}] {mode_name} (hdr={hdr}) cuadro interpolado {k - 0.5:.1f}: "
                f"PSNR {psnr_all:.2f} dB <= {MIN_PSNR_DB:.1f} dB (HUD {psnr_hud:.2f} dB)"
            )

    avg_psnr = sum(interp_psnrs) / len(interp_psnrs)
    stderr_txt = proc.stderr.decode(errors="replace").strip()
    extra = f" | {stderr_txt}" if stderr_txt else ""
    print(
        f"[lavapipe/{label}] {mode_name} (hdr={hdr}) OK: "
        f"{len(proc.stdout)} B, "
        f"PSNR min/avg={min(interp_psnrs):.2f}/{avg_psnr:.2f} dB, "
        f"HUD min={min(hud_psnrs):.2f} dB{extra}"
    )
    return proc.stdout, avg_psnr


def run_split_test(video_bin: str, hdr: int) -> None:
    """Valida que recordFlow + recordGen en command buffers separados (M=3) coincide bit a bit con record()."""
    mult = 3
    size = frame_size_bytes(hdr)
    stdin_data = b"".join(pack_frame(float(k), hdr) for k in range(NUM_INPUT_FRAMES))
    expected_frames = expected_output_frames(NUM_INPUT_FRAMES, mult)
    expected_bytes = expected_frames * size
    cmd = [
        video_bin,
        str(WIDTH),
        str(HEIGHT),
        str(FLOW_SCALE),
        str(mult),
        str(PERFORMANCE),
        str(UI_THRESHOLD),
        str(hdr),
    ]
    p_ref = subprocess.run(cmd, input=stdin_data, capture_output=True)
    p_split = subprocess.run(cmd, input=stdin_data, capture_output=True, env=dict(os.environ, FG_VIDEO_SPLIT="1"))
    if p_ref.returncode != 0 or p_split.returncode != 0:
        raise AssertionError(
            f"[split] hdr={hdr}: fallo rc ref={p_ref.returncode} split={p_split.returncode}: "
            f"{p_split.stderr.decode(errors='replace').strip()}"
        )
    if len(p_split.stdout) != expected_bytes:
        raise AssertionError(f"[split] hdr={hdr}: tamaño inesperado {len(p_split.stdout)} != {expected_bytes}")
    # Validar finitud en scRGB
    for i in range(expected_frames):
        unpack_rgb(p_split.stdout[i * size : (i + 1) * size], hdr)
    if p_ref.stdout != p_split.stdout:
        raise AssertionError(f"[split] hdr={hdr}: salida de recordFlow+recordGen difiere de record()")
    mode_name = {0: "SDR", 1: "HDR10", 2: "scRGB"}[hdr]
    print(f"[lavapipe/split] {mode_name} (hdr={hdr}, M={mult}) OK: bit-exacto ({expected_bytes} B)")


def run_extrap_test(video_bin: str, hdr: int) -> None:
    """Valida extrapolación t=1.5 (M=2): 0 NaNs, movimiento coherente hacia adelante y HUD estable."""
    mult = 2
    size = frame_size_bytes(hdr)
    peak = reference_peak(hdr)
    hud_box = (6, 6, 54, 20)
    stdin_data = b"".join(pack_frame(float(k), hdr) for k in range(NUM_INPUT_FRAMES))
    expected_frames = expected_output_frames(NUM_INPUT_FRAMES, mult)
    expected_bytes = expected_frames * size
    cmd = [
        video_bin,
        str(WIDTH),
        str(HEIGHT),
        str(FLOW_SCALE),
        str(mult),
        str(PERFORMANCE),
        str(UI_THRESHOLD),
        str(hdr),
    ]
    proc = subprocess.run(cmd, input=stdin_data, capture_output=True, env=dict(os.environ, FG_VIDEO_EXTRAP="1"))
    if proc.returncode != 0:
        raise AssertionError(f"[extrap] hdr={hdr}: rc={proc.returncode}: {proc.stderr.decode(errors='replace').strip()}")
    if len(proc.stdout) != expected_bytes:
        raise AssertionError(f"[extrap] hdr={hdr}: tamaño inesperado {len(proc.stdout)} != {expected_bytes}")

    unpacked = [unpack_rgb(proc.stdout[i * size : (i + 1) * size], hdr) for i in range(expected_frames)]
    mode_name = {0: "SDR", 1: "HDR10", 2: "scRGB"}[hdr]
    psnrs: list[float] = []
    base_psnrs: list[float] = []
    hud_psnrs: list[float] = []

    # Con FG_VIDEO_EXTRAP=1 y M=2: [r0, r1, e1.5, r2, e2.5, r3, e3.5]
    for k in range(1, NUM_INPUT_FRAMES):
        real_idx = 1 + (k - 1) * mult
        extrap_idx = real_idx + 1
        ref_fut = unpack_rgb(pack_frame(k + 0.5, hdr), hdr)
        got_fut = unpacked[extrap_idx]
        real_cur = unpacked[real_idx]
        psnr_extrap = compute_psnr(ref_fut, got_fut, peak)
        psnr_static = compute_psnr(ref_fut, real_cur, peak)
        psnr_hud = compute_psnr(ref_fut, got_fut, peak, hud_box)
        psnrs.append(psnr_extrap)
        base_psnrs.append(psnr_static)
        hud_psnrs.append(psnr_hud)
        if psnr_extrap <= psnr_static + 4.0 or psnr_extrap <= 24.0:
            raise AssertionError(
                f"[extrap] {mode_name} (hdr={hdr}) cuadro {k + 0.5:.1f}: "
                f"PSNR {psnr_extrap:.2f} dB (estático {psnr_static:.2f} dB, HUD {psnr_hud:.2f} dB)"
            )
        if psnr_hud < 45.0:
            raise AssertionError(
                f"[extrap] {mode_name} (hdr={hdr}) HUD inestable en cuadro {k + 0.5:.1f}: {psnr_hud:.2f} dB"
            )

    print(
        f"[lavapipe/extrap] {mode_name} (hdr={hdr}, t=1.5) OK: "
        f"PSNR min/avg={min(psnrs):.2f}/{sum(psnrs)/len(psnrs):.2f} dB "
        f"(estático {sum(base_psnrs)/len(base_psnrs):.2f} dB), HUD min={min(hud_psnrs):.2f} dB"
    )


def main() -> int:
    parser = argparse.ArgumentParser(description="Test de regresión de fg.hlsl vía Mesa Lavapipe.")
    parser.add_argument("video_bin", nargs="?", help="Ruta al binario build-linux/video")
    parser.add_argument("--self-test", action="store_true", help="Ejecuta autoprueba CPU sin Vulkan")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    if not args.video_bin:
        parser.error("Indique la ruta al binario 'video' o use --self-test")

    video_path = Path(args.video_bin)
    if not (video_path.is_file() and os.access(video_path, os.X_OK)):
        print(f"Error: binario no ejecutable: {video_path}", file=sys.stderr)
        return 2

    for hdr in (0, 1, 2):
        _, avg32 = run_mode(str(video_path), hdr, label="FP32")
        _, avg16 = run_mode(str(video_path), hdr, extra_env={"FG_VIDEO_FP16": "1"}, label="FP16")
        if avg32 - avg16 > 0.05:
            raise AssertionError(f"hdr={hdr}: regresión FP16 > 0.05 dB ({avg32:.2f} -> {avg16:.2f} dB)")
        run_split_test(str(video_path), hdr)
        run_extrap_test(str(video_path), hdr)

    print("[lavapipe] Todos los modos (FP32, FP16, split M=3 y extrapolación t=1.5 en SDR/HDR10/scRGB) pasaron correctamente.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
