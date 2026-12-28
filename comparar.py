"""Python + NumPy, CMake, compilador C++17 y SDK Vulkan 1.2+. Ejecutar sin argumentos."""
import csv
import json
import math
import os
import platform
import subprocess
import tempfile
from pathlib import Path

import numpy as np

root = Path(__file__).resolve().parent
frames = 28
warmup = 4


def scene(w, h, t):
    y, x = np.ogrid[:h, :w]
    u = x + (0 if t < 12 else 3 * (t - 11))
    rgb = np.empty((h, w, 4), dtype=np.uint8)
    rgb[..., 0] = 30 + 180 * ((u // 7 + y // 9) % 2)
    rgb[..., 1] = 120 + 90 * np.sin(u * .43 + y * .17)
    rgb[..., 2] = (u + y) % 256
    rgb[..., 3] = 255
    rgb[h//3:2*h//3, w//3:w//2] = [35, 60, 90, 255]
    rgb[:h//8, :w//3] = [18, 18, 18, 255]
    for i in range(16):
        left = 16 + i * 12
        rgb[12:24+i*3, left:left+3] = 255
    return rgb


def down(a, w, h):
    for axis, size in [(1, w), (0, h)]:
        pos = (np.arange(size) + .5) * a.shape[axis] / size - .5
        idx = pos.astype(int)
        weight = (pos - idx).astype(np.float32).reshape((-1, 1, 1) if axis == 0 else (1, -1, 1))
        a = a.take(idx, axis) * (1 - weight) + a.take(idx + 1, axis) * weight
    return a.round().astype(np.uint8)


def psnr(mse):
    return 10 * math.log10(255**2 / mse) if mse else math.inf


def score(path, w, h):
    if path.stat().st_size != frames*w*h*4:
        raise ValueError("Salida RGBA incompleta")
    data = np.memmap(path, np.uint8, 'r', shape=(frames, h, w, 4))
    errors, hud, flicker = [], [], []
    previous = None
    for t in range(warmup, frames):
        delta = data[t, :, :, :3].astype(np.float32) - scene(w, h, t)[:, :, :3]
        errors.append(np.mean(delta**2, dtype=np.float64))
        hud.append(np.mean(delta[:h//8, :w//3]**2, dtype=np.float64))
        if t >= 12:
            flicker.append(np.mean((delta - previous)**2, dtype=np.float64))
        previous = delta
    return dict(static_db=psnr(np.mean(errors[:8])), motion_db=psnr(np.mean(errors[8:])),
                hud_db=psnr(np.mean(hud)), temporal_rmse=float(np.sqrt(np.mean(flicker))))


def run(smoke=False):
    build = root / 'build-scale'
    subprocess.run(['cmake', '-S', root/'linux', '-B', build, '-DFG_BENCH_ONLY=ON'], check=True)
    subprocess.run(['cmake', '--build', build, '--config', 'Release', '--target', 'bench_scale', '-j', '4'], check=True)
    binary = next(build.rglob('bench_scale.exe' if os.name == 'nt' else 'bench_scale'))
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = Path(tmp)/'in.rgba', Path(tmp)/'out.rgba'
        rows = []
        w, h = (512, 288) if smoke else (2560, 1440)
        sizes = [(256, 144)] if smoke else [(1920, 1080), (1280, 720)]
        for iw, ih in sizes:
            with src.open('wb') as f:
                for t in range(frames):
                    down(scene(w, h, t), iw, ih).tofile(f)
            for sharp in (0, .5):
                for mode, name in enumerate(('FSR1', 'FGNet', 'Hibrido'), 1):
                    args = [binary, str(iw), str(ih), str(w), str(h), str(frames), src, dst,
                            '--mode', str(mode), '--sharp', str(sharp)]
                    if smoke:
                        args.extend(["--device", "SwiftShader"])
                    timing = json.loads(subprocess.check_output(args, timeout=300))
                    row = dict(system=platform.system(), mode=name, input_height=ih, sharp=sharp,
                               **timing, **score(dst, w, h))
                    print(row, flush=True)
                    rows.append(row)
        report = 'smoke-cpu.csv' if smoke else 'escaladores.csv'
        with (root/report).open('w', newline='', encoding='utf8') as f:
            writer = csv.DictWriter(f, fieldnames=rows[0])
            writer.writeheader()
            writer.writerows(rows)


if __name__ == '__main__':
    try:
        run()
    except subprocess.CalledProcessError as exc:
        raise SystemExit(f"Falló {exc.cmd[0]} (código {exc.returncode}). Revisa el diagnóstico anterior.") from None
