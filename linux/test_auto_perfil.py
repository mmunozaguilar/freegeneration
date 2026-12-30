#!/usr/bin/env python3
"""Pruebas unitarias (solo CPU) para auto_perfil.py y el filtro WINE_HELPERS en find_game."""

from __future__ import annotations

import ast
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

LINUX_DIR = Path(__file__).resolve().parent
if str(LINUX_DIR) not in sys.path:
    sys.path.insert(0, str(LINUX_DIR))

import auto_perfil


def _extract_vigia_find_game(proc_root: Path):
    """Extrae WRAPPERS y find_game reales desde linux/freegeneration y redirige /proc."""
    script_text = (LINUX_DIR / "freegeneration").read_text(encoding="utf-8")
    marker = "exec python3 -c '\n"
    start = script_text.index(marker) + len(marker)
    end = script_text.index("\n' \"$0\"", start)
    py_src = script_text[start:end]

    tree = ast.parse(py_src)
    selected = []
    for node in tree.body:
        if isinstance(node, ast.Assign):
            for target in node.targets:
                if isinstance(target, ast.Name) and target.id == "WRAPPERS":
                    selected.append(node)
        elif isinstance(node, ast.FunctionDef) and node.name == "find_game":
            selected.append(node)

    assert len(selected) == 2, f"Se esperaba WRAPPERS y find_game, encontrado: {len(selected)}"
    mod = ast.Module(body=selected, type_ignores=[])
    ast.fix_missing_locations(mod)

    class _FakeOS:
        def scandir(self, path):
            if path == "/proc":
                return os.scandir(proc_root)
            return os.scandir(path)

        def stat(self, path, *args, **kwargs):
            return os.stat(path, *args, **kwargs)

    ns = {
        "os": _FakeOS(),
        "Path": Path,
        "my_pid": 999999,
        "my_uid": os.getuid(),
        "self_bin": "/usr/local/bin/freegeneration",
    }
    exec(compile(mod, str(LINUX_DIR / "freegeneration"), "exec"), ns)
    return ns["find_game"]


def _add_fake_proc(
    proc_root: Path,
    pid: int,
    cmdline: list[str],
    comm: str,
    environ: dict[str, str] | None = None,
) -> None:
    pdir = proc_root / str(pid)
    pdir.mkdir(parents=True, exist_ok=True)
    cmd_bytes = b"\0".join(arg.encode("utf-8") for arg in cmdline) + b"\0"
    (pdir / "cmdline").write_bytes(cmd_bytes)
    (pdir / "comm").write_text(comm + "\n", encoding="utf-8")
    env_dict = environ or {}
    env_bytes = b"\0".join(f"{k}={v}".encode("utf-8") for k, v in env_dict.items())
    if env_bytes:
        env_bytes += b"\0"
    (pdir / "environ").write_bytes(env_bytes)


class TestRecommendProfile(unittest.TestCase):
    def test_video_24fps_nativo(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=24, is_video=True,
        )
        s = res["settings"]
        self.assertEqual(s["FG_VIDEO"], 1)
        self.assertEqual(s["FG_SMOOTH"], 1)
        self.assertEqual(s["FG_LOW_LATENCY"], 0)
        self.assertEqual(s["FG_ADAPTIVE"], 2)
        self.assertNotIn("FG_SCALE", s)
        self.assertNotIn("FG_CURSOR_SCALE", s)
        self.assertTrue(res["reason"])

    def test_video_24fps_escalado(self):
        res = auto_perfil.recommend_profile(
            win_w=1280, win_h=720, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=24, is_video=True,
        )
        s = res["settings"]
        self.assertEqual(s["FG_VIDEO"], 1)
        self.assertEqual(s["FG_SMOOTH"], 1)
        self.assertEqual(s["FG_LOW_LATENCY"], 0)
        self.assertEqual(s["FG_ADAPTIVE"], 2)
        self.assertEqual(s["FG_SCALE"], 5)
        self.assertEqual(s["FG_CURSOR_SCALE"], 0)

    def test_conservar_auto_suave(self):
        profile = dict(FG_ADAPTIVE=1, FG_SMOOTH=1, FG_LOW_LATENCY=0)
        for fps in (30, 90.1, 110, 170):
            result = auto_perfil.recommend_profile(1280, 720, 2560, 1440, 180, fps, current=profile)
            self.assertIn("FG_SCALE", result["settings"])
            self.assertTrue(profile.keys().isdisjoint(result["settings"]))
            self.assertNotIn("FG_MULTIPLIER", result["settings"])

    def test_margen_multiplicador_y_suave(self):
        profile = dict(FG_ADAPTIVE=0, FG_SMOOTH=1, FG_LOW_LATENCY=0)
        for fps, mult in ((89.9, 2), (90, 2), (90.1, 2), (60.1, 3), (92, None)):
            s = auto_perfil.recommend_profile(0, 0, 0, 0, 180, fps, current=profile)["settings"]
            self.assertEqual(s.get("FG_MULTIPLIER"), mult)
            self.assertEqual(s["FG_ADAPTIVE"], 2 if mult is None else 0)
            self.assertNotIn("FG_SMOOTH", s)
            self.assertNotIn("FG_LOW_LATENCY", s)

    def test_pixel_art_720p_a_1440p(self):
        res = auto_perfil.recommend_profile(
            win_w=1280, win_h=720, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=60, gpu_name="AMD Radeon RX 9070 XT",
            is_pixel_art=True,
        )
        s = res["settings"]
        self.assertEqual(s["FG_SCALE"], 4)
        self.assertEqual(s["FG_CURSOR_SCALE"], 1)
        self.assertEqual(s["FG_ASPECT"], 0)
        self.assertEqual(s["FG_MULTIPLIER"], 3)

    def test_pixel_art_sin_factor_entero_usa_fgnet_o_fsr(self):
        res = auto_perfil.recommend_profile(
            win_w=1920, win_h=1080, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=60, gpu_name="AMD Radeon RX 9070 XT",
            is_pixel_art=True,
        )
        self.assertEqual(res["settings"]["FG_SCALE"], 2)

    def test_juego_1080p_a_1440p_rx_9070_xt(self):
        res = auto_perfil.recommend_profile(
            win_w=1920, win_h=1080, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=110, gpu_name="AMD Radeon RX 9070 XT",
        )
        s = res["settings"]
        self.assertEqual(s["FG_SCALE"], 2)
        self.assertEqual(s["FG_CURSOR_SCALE"], 1)
        self.assertEqual(s["FG_ASPECT"], 0)
        self.assertEqual(s["FG_ADAPTIVE"], 2)
        self.assertEqual(s["FG_LOW_LATENCY"], 1)
        self.assertEqual(s["FG_SMOOTH"], 0)

    def test_juego_1080p_a_1440p_igpu(self):
        res = auto_perfil.recommend_profile(
            win_w=1920, win_h=1080, mon_w=2560, mon_h=1440,
            hz=120, fps_avg=50, gpu_name="AMD Radeon Graphics (RADV RAPHAEL_MENDOCINO)",
        )
        s = res["settings"]
        self.assertEqual(s["FG_SCALE"], 1)
        self.assertEqual(s["FG_CURSOR_SCALE"], 1)
        self.assertEqual(s["FG_ASPECT"], 0)
        self.assertEqual(s["FG_ADAPTIVE"], 0)
        self.assertEqual(s["FG_MULTIPLIER"], 2)

    def test_110_fps_a_180_hz_rellenar_baja_latencia(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=110, gpu_name="NVIDIA GeForce RTX 4080",
        )
        s = res["settings"]
        self.assertNotIn("FG_SCALE", s)
        self.assertEqual(s["FG_ADAPTIVE"], 2)
        self.assertEqual(s["FG_LOW_LATENCY"], 1)
        self.assertEqual(s["FG_SMOOTH"], 0)
        self.assertNotIn("FG_MULTIPLIER", s)

    def test_60_fps_a_180_hz_multiplicador_3x(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=60, gpu_name="AMD Radeon RX 7800 XT",
        )
        s = res["settings"]
        self.assertEqual(s["FG_ADAPTIVE"], 0)
        self.assertEqual(s["FG_MULTIPLIER"], 3)
        self.assertEqual(s["FG_LOW_LATENCY"], 1)
        self.assertEqual(s["FG_SMOOTH"], 0)

    def test_45_fps_a_240_hz_multiplicador_acotado_a_4(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=240, fps_avg=45, gpu_name="NVIDIA GeForce RTX 5090",
        )
        self.assertEqual(res["settings"]["FG_MULTIPLIER"], 4)
        self.assertEqual(res["settings"]["FG_ADAPTIVE"], 0)

    def test_30_fps_en_igpu_activa_performance(self):
        res = auto_perfil.recommend_profile(
            win_w=1920, win_h=1080, mon_w=1920, mon_h=1080,
            hz=60, fps_avg=30, gpu_name="Intel(R) Iris(R) Xe Graphics",
        )
        s = res["settings"]
        self.assertEqual(s["FG_ADAPTIVE"], 0)
        self.assertEqual(s["FG_MULTIPLIER"], 2)
        self.assertEqual(s["FG_LOW_LATENCY"], 1)
        self.assertEqual(s["FG_SMOOTH"], 0)
        self.assertEqual(s["FG_PERFORMANCE"], 1)

    def test_30_fps_en_gpu_discreta_no_activa_performance(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=30, gpu_name="AMD Radeon RX 9070 XT",
        )
        s = res["settings"]
        self.assertEqual(s["FG_MULTIPLIER"], 2)
        self.assertNotIn("FG_PERFORMANCE", s)

    def test_170_fps_a_180_hz_sin_interpolacion(self):
        res = auto_perfil.recommend_profile(
            win_w=2560, win_h=1440, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=170, gpu_name="AMD Radeon RX 9070 XT",
        )
        s = res["settings"]
        self.assertEqual(s["FG_MULTIPLIER"], 1)
        self.assertEqual(s["FG_ADAPTIVE"], 0)
        self.assertNotIn("FG_SCALE", s)

    def test_sin_fps_conocido(self):
        res = auto_perfil.recommend_profile(
            win_w=1920, win_h=1080, mon_w=2560, mon_h=1440,
            hz=180, fps_avg=0, gpu_name="AMD Radeon RX 9070 XT",
        )
        s = res["settings"]
        self.assertEqual(s["FG_SCALE"], 2)
        self.assertNotIn("FG_MULTIPLIER", s)
        self.assertNotIn("FG_ADAPTIVE", s)

    def test_format_env_y_cli_json(self):
        settings = {"FG_SCALE": 2, "FG_ADAPTIVE": 2, "FG_LOW_LATENCY": 1}
        self.assertEqual(
            auto_perfil.format_env(settings),
            "FG_SCALE=2\nFG_ADAPTIVE=2\nFG_LOW_LATENCY=1",
        )

        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = auto_perfil.main([
                "--win", "1920x1080",
                "--mon", "2560x1440",
                "--hz", "180",
                "--fps", "110",
                "--gpu", "AMD Radeon RX 9070 XT",
                "--json",
            ])
        self.assertEqual(rc, 0)
        parsed = json.loads(buf.getvalue())
        self.assertEqual(parsed["settings"]["FG_SCALE"], 2)
        self.assertEqual(parsed["settings"]["FG_ADAPTIVE"], 2)
        self.assertEqual(parsed["settings"]["FG_LOW_LATENCY"], 1)
        self.assertEqual(parsed["settings"]["FG_SMOOTH"], 0)
        self.assertIsInstance(parsed["reason"], str)
        self.assertTrue(parsed["reason"])

    def test_cli_subproceso_env_output(self):
        proc = subprocess.run(
            [
                sys.executable,
                str(LINUX_DIR / "auto_perfil.py"),
                "--win", "1280x720",
                "--mon", "2560x1440",
                "--hz", "180",
                "--fps", "24",
                "--video",
            ],
            check=True,
            capture_output=True,
            text=True,
        )
        lines = [ln for ln in proc.stdout.splitlines() if ln and not ln.startswith("#")]
        self.assertIn("FG_VIDEO=1", lines)
        self.assertIn("FG_SCALE=5", lines)
        self.assertIn("FG_CURSOR_SCALE=0", lines)


class TestVigiaFindGameWineHelpers(unittest.TestCase):
    def test_real_game_gana_sobre_explorer_con_pid_mayor(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc_root = Path(tmp)
            _add_fake_proc(
                proc_root,
                4000,
                ["Z:\\home\\mario\\Games\\RealGame.exe"],
                "RealGame.exe",
                {"SteamGameId": "12345"},
            )
            _add_fake_proc(
                proc_root,
                5000,
                ["C:\\windows\\system32\\explorer.exe", "/desktop"],
                "explorer.exe",
                {"SteamGameId": "12345"},
            )
            find_game = _extract_vigia_find_game(proc_root)
            self.assertEqual(find_game({"12345": "12345"}, {}), (4000, "12345"))

    def test_solo_services_exe_no_se_engancha(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc_root = Path(tmp)
            _add_fake_proc(
                proc_root,
                5000,
                ["C:\\windows\\system32\\services.exe"],
                "services.exe",
                {"SteamGameId": "12345"},
            )
            find_game = _extract_vigia_find_game(proc_root)
            self.assertIsNone(find_game({"12345": "12345"}, {}))

    def test_wineserver_y_crashhandler_no_ganan_sobre_juego_real(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc_root = Path(tmp)
            _add_fake_proc(
                proc_root,
                4000,
                ["C:\\Game\\MyGame.exe", "--crash-handler=crashhandler64.exe"],
                "MyGame.exe",
                {"SteamGameId": "12345"},
            )
            _add_fake_proc(
                proc_root,
                5500,
                ["C:\\Game\\crashhandler64.exe"],
                "crashhandler64.",
                {"SteamGameId": "12345"},
            )
            _add_fake_proc(
                proc_root,
                6000,
                ["/opt/proton/bin/wineserver", "-f"],
                "wineserver",
                {"SteamGameId": "12345"},
            )
            find_game = _extract_vigia_find_game(proc_root)
            self.assertEqual(find_game({"12345": "12345"}, {}), (4000, "12345"))

    def test_helper_explicito_en_name_map_si_coincide(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc_root = Path(tmp)
            _add_fake_proc(
                proc_root,
                5000,
                ["C:\\windows\\system32\\explorer.exe"],
                "explorer.exe",
                {"SteamGameId": "12345"},
            )
            find_game = _extract_vigia_find_game(proc_root)
            self.assertEqual(
                find_game({"12345": "12345"}, {"explorer.exe": "explorer.exe"}),
                (5000, "explorer.exe"),
            )

    def test_services_exe_no_gana_a_candidato_nativo_con_pid_menor(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc_root = Path(tmp)
            _add_fake_proc(
                proc_root,
                3000,
                ["/home/mario/game/game_bin"],
                "game_bin",
                {"SteamGameId": "12345"},
            )
            _add_fake_proc(
                proc_root,
                5000,
                ["C:\\windows\\system32\\services.exe"],
                "services.exe",
                {"SteamGameId": "12345"},
            )
            find_game = _extract_vigia_find_game(proc_root)
            self.assertEqual(find_game({"12345": "12345"}, {}), (3000, "12345"))


if __name__ == "__main__":
    unittest.main()
