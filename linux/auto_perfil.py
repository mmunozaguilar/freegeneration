#!/usr/bin/env python3
"""Recomendador automático de perfiles FreeGen sin dependencias externas."""

from __future__ import annotations

import argparse
import json
import re
import sys
from typing import Any

FAST_DISCRETE_GPU_PATTERNS = (
    re.compile(r"\brx\s*[79]\d{3}\b"),
    re.compile(r"\brx\s*[79]\b"),
    re.compile(r"\brtx\s*[345]\d{3}\b"),
    re.compile(r"\brtx\s*[345]\b"),
    re.compile(r"\b(?:6800|6900|6950|7700|7800|7900|9060|9070|3070|3080|3090|4070|4080|4090|5070|5080|5090)\b"),
)

MODEST_GPU_TOKENS = (
    "raphael",
    "mendocino",
    "intel",
    "vega",
    "igpu",
    "radeon graphics",
    "uhd",
    "iris",
)


def _is_modest_gpu(gpu_name: str) -> bool:
    gl = (gpu_name or "").strip().lower()
    if not gl:
        return False
    return any(tok in gl for tok in MODEST_GPU_TOKENS)


def _is_fast_discrete_gpu(gpu_name: str) -> bool:
    gl = (gpu_name or "").strip().lower()
    if not gl or _is_modest_gpu(gl):
        return False
    return any(pat.search(gl) for pat in FAST_DISCRETE_GPU_PATTERNS)


def recommend_profile(
    win_w: int,
    win_h: int,
    mon_w: int,
    mon_h: int,
    hz: float,
    fps_avg: float,
    gpu_name: str = "",
    is_video: bool = False,
    is_pixel_art: bool = False,
) -> dict[str, Any]:
    """Devuelve ajustes FG_* recomendados y una explicación breve."""
    settings: dict[str, int] = {}
    reasons: list[str] = []

    win_w = int(win_w or 0)
    win_h = int(win_h or 0)
    mon_w = int(mon_w or 0)
    mon_h = int(mon_h or 0)
    hz = float(hz or 0)
    fps_avg = float(fps_avg or 0)

    needs_scale = (
        win_w > 0
        and win_h > 0
        and mon_w > 0
        and mon_h > 0
        and (win_w < mon_w * 0.92 or win_h < mon_h * 0.92)
    )

    if is_video:
        settings["FG_VIDEO"] = 1
        settings["FG_SMOOTH"] = 1
        settings["FG_LOW_LATENCY"] = 0
        settings["FG_ADAPTIVE"] = 2
        reasons.append("Modo vídeo/anime con suavizado y relleno adaptativo")
        if needs_scale:
            settings["FG_SCALE"] = 5
            settings["FG_CURSOR_SCALE"] = 0
            reasons.append(f"escalado anime ({win_w}x{win_h} -> {mon_w}x{mon_h})")
        return {"settings": settings, "reason": "; ".join(reasons)}

    if needs_scale:
        int_factor = min(mon_w // win_w, mon_h // win_h)
        scale_ratio = max(mon_w / win_w, mon_h / win_h)
        if is_pixel_art and int_factor >= 2:
            settings["FG_SCALE"] = 4
            reasons.append(
                f"pixel art con factor entero {int_factor}x ({win_w}x{win_h} -> {mon_w}x{mon_h})"
            )
        elif _is_fast_discrete_gpu(gpu_name) and scale_ratio > 1.2:
            settings["FG_SCALE"] = 2
            reasons.append(
                f"GPU discreta rápida con factor {scale_ratio:.2f}x -> FGNet"
            )
        else:
            settings["FG_SCALE"] = 1
            reasons.append(
                f"escalado rápido FSR 1 ({win_w}x{win_h} -> {mon_w}x{mon_h})"
            )
        settings["FG_CURSOR_SCALE"] = 1
        settings["FG_ASPECT"] = 0

    if fps_avg > 0 and hz > 0:
        if fps_avg >= hz * 0.88:
            settings["FG_MULTIPLIER"] = 1
            settings["FG_ADAPTIVE"] = 0
            reasons.append(
                f"{fps_avg:.0f} fps ya cerca de {hz:.0f} Hz -> sin interpolación (1x)"
            )
        elif hz >= 120 and fps_avg >= hz * 0.52:
            settings["FG_ADAPTIVE"] = 2
            settings["FG_LOW_LATENCY"] = 1
            settings["FG_SMOOTH"] = 0
            reasons.append(
                f"{fps_avg:.0f} fps @ {hz:.0f} Hz -> Rellenar + Baja latencia"
            )
        elif fps_avg >= 45:
            mult = max(2, min(4, int(hz // fps_avg)))
            settings["FG_ADAPTIVE"] = 0
            settings["FG_MULTIPLIER"] = mult
            settings["FG_LOW_LATENCY"] = 1
            settings["FG_SMOOTH"] = 0
            reasons.append(
                f"{fps_avg:.0f} fps @ {hz:.0f} Hz -> multiplicador fijo {mult}x con baja latencia"
            )
        else:
            settings["FG_ADAPTIVE"] = 0
            settings["FG_MULTIPLIER"] = 2
            settings["FG_LOW_LATENCY"] = 1
            settings["FG_SMOOTH"] = 0
            if _is_modest_gpu(gpu_name):
                settings["FG_PERFORMANCE"] = 1
                reasons.append(
                    f"{fps_avg:.0f} fps en GPU modesta/iGPU -> 2x con modo rendimiento"
                )
            else:
                reasons.append(
                    f"{fps_avg:.0f} fps (< 45) -> multiplicador conservador 2x con baja latencia"
                )
    elif not reasons:
        reasons.append("Sin FPS/Hz conocidos y resolución nativa; mantener ajustes base")

    return {"settings": settings, "reason": "; ".join(reasons)}


def format_env(settings: dict[str, Any]) -> str:
    """Formatea un dict FG_* en líneas KEY=VALUE aptas para perfiles o entorno."""
    return "\n".join(f"{key}={val}" for key, val in settings.items())


def _parse_resolution(value: str) -> tuple[int, int]:
    m = re.fullmatch(r"\s*(\d+)\s*[xX]\s*(\d+)\s*", value)
    if not m:
        raise argparse.ArgumentTypeError(
            f"resolución no válida '{value}': usa formato ANCHOxALTO (ej. 1920x1080)"
        )
    return int(m.group(1)), int(m.group(2))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Recomienda ajustes FG_* de FreeGen según ventana, monitor, Hz, FPS y GPU."
    )
    parser.add_argument(
        "--win",
        type=_parse_resolution,
        default=(0, 0),
        help="Resolución de la ventana del juego/vídeo (ej. 1920x1080)",
    )
    parser.add_argument(
        "--mon",
        type=_parse_resolution,
        default=(0, 0),
        help="Resolución del monitor (ej. 2560x1440)",
    )
    parser.add_argument(
        "--hz",
        type=float,
        default=0.0,
        help="Tasa de refresco del monitor en Hz (ej. 180)",
    )
    parser.add_argument(
        "--fps",
        type=float,
        default=0.0,
        help="FPS medios del juego/vídeo (ej. 110)",
    )
    parser.add_argument(
        "--gpu",
        default="",
        help="Nombre de la GPU (ej. 'AMD Radeon RX 9070 XT')",
    )
    parser.add_argument(
        "--video",
        action="store_true",
        help="Activa el perfil para vídeo/anime",
    )
    parser.add_argument(
        "--pixel-art",
        action="store_true",
        help="Prioriza escalado entero cuando el factor entero >= 2",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Muestra el resultado en formato JSON",
    )

    args = parser.parse_args(argv)
    result = recommend_profile(
        win_w=args.win[0],
        win_h=args.win[1],
        mon_w=args.mon[0],
        mon_h=args.mon[1],
        hz=args.hz,
        fps_avg=args.fps,
        gpu_name=args.gpu,
        is_video=args.video,
        is_pixel_art=args.pixel_art,
    )
    if args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        env_text = format_env(result["settings"])
        if result["reason"]:
            print(f"# {result['reason']}")
        if env_text:
            print(env_text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
