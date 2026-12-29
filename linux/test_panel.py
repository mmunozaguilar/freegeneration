"""Pruebas de ambas ventanas sin Steam, conexión al juego ni perfil del usuario."""
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

os.environ.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
_LINUX_DIR = str(Path(__file__).resolve().parent)
if _LINUX_DIR not in sys.path:
    sys.path.insert(0, _LINUX_DIR)

from PyQt6.QtCore import QObject, QPointF, Qt
from PyQt6.QtQuick import QQuickWindow
from PyQt6.QtTest import QTest
import ventana as v


def children(item):
    yield item
    for child in item.childItems():
        yield from children(child)


def no_overlap_or_overflow(container, buttons):
    cw = container.width()
    boxes = []
    for b in buttons:
        x, y, w, h = b.x(), b.y(), b.width(), b.height()
        assert w > 0 and h > 0, f"botón sin tamaño: {b.property('text')}"
        assert x >= -1 and x + w <= cw + 1, f"desborde horizontal en {b.property('text')}: x={x}, w={w}, cw={cw}"
        for bx, by, bw, bh, name in boxes:
            overlap = x < bx + bw - 0.5 and x + w > bx + 0.5 and y < by + bh - 0.5 and y + h > by + 0.5
            assert not overlap, f"solapamiento entre {b.property('text')} y {name}"
        boxes.append((x, y, w, h, b.property("text")))


def test_gpu_and_scale(home):
    # Detección de GPUs con binario simulado (sin usar Vulkan/GPU real), error y timeout
    fake_ok = home / "fuera-ok"
    fake_ok.write_text("#!/bin/sh\necho '0: [dGPU] AMD Radeon RX 9070 XT'\necho '1: [iGPU] AMD Radeon Graphics'\n")
    fake_ok.chmod(0o755)
    detected = v.detect_gpus(fake_ok)
    assert [g["value"] for g in detected] == ["auto", "secundaria", "igpu", "0", "1"]
    assert "AMD Radeon RX 9070 XT" in detected[3]["label"] and "AMD Radeon Graphics" in detected[4]["label"]

    fake_fail = home / "fuera-fail"
    fake_fail.write_text("#!/bin/sh\nexit 1\n")
    fake_fail.chmod(0o755)
    assert [g["value"] for g in v.detect_gpus(fake_fail)] == ["auto", "secundaria", "igpu"]
    assert [g["value"] for g in v.detect_gpus(home / "no-existe")] == ["auto", "secundaria", "igpu"]

    fake_slow = home / "fuera-slow"
    fake_slow.write_text("#!/bin/sh\nsleep 2\n")
    fake_slow.chmod(0o755)
    assert [g["value"] for g in v.detect_gpus(fake_slow, timeout=0.1)] == ["auto", "secundaria", "igpu"]

    assert "FG_GPU" in v.ONLY_AT_START
    assert "FG_GPU" in v.TIPS and "FG_GPU:inside" in v.TIPS
    for tip_key in ("FG_SCALE:4", "FG_SCALE:5", "FG_ASPECT:0", "FG_ASPECT:1", "FG_ASPECT:2", "FG_VIDEO", "FG_CURSOR_SCALE", "vigia"):
        assert tip_key in v.TIPS, f"falta tooltip {tip_key}"

    # Persistencia y lectura de FG_GPU (auto, igpu, secundaria, 1) y FG_SCALE=4..5
    v.save("42", {"FG_MULTIPLIER": "2"})
    main = v.Backend(home, extra=False, hud=False, gpus=detected)
    overlay = v.Backend(home, extra=False, hud=True, gpus=detected)
    for b in (main, overlay): b.watch.stop()
    assert main.p["FG_GPU"] == "auto" and main.values()["FG_GPU"] == "auto"
    assert main.p["FG_ASPECT"] == 0 and main.p["FG_VIDEO"] == 0 and main.p["FG_CURSOR_SCALE"] == 1

    for val in ("igpu", "secundaria", "1", "auto"):
        main.set("FG_GPU", val)
        main.flush()
        assert v.load("42")["FG_GPU"] == val
        assert main.values()["FG_GPU"] == val
        overlay.look()
        assert overlay.p["FG_GPU"] == val

    # Lectura de alias escritos a mano en el perfil (FG_SCALE, FG_ASPECT, FG_VIDEO, FG_CURSOR_SCALE)
    v.save("42", {"FG_GPU": "integrada", "FG_SCALE": "entero", "FG_ASPECT": "mantener", "FG_VIDEO": "true", "FG_CURSOR_SCALE": "false"})
    main.read()
    assert main.p["FG_GPU"] == "igpu" and main.p["FG_SCALE"] == 4
    assert main.p["FG_ASPECT"] == 0 and main.p["FG_VIDEO"] == 1 and main.p["FG_CURSOR_SCALE"] == 0

    v.save("42", {"FG_GPU": "offload", "FG_SCALE": "integer", "FG_ASPECT": "keep", "FG_VIDEO": "false", "FG_CURSOR_SCALE": "true"})
    main.read()
    assert main.p["FG_GPU"] == "secundaria" and main.p["FG_SCALE"] == 4
    assert main.p["FG_ASPECT"] == 0 and main.p["FG_VIDEO"] == 0 and main.p["FG_CURSOR_SCALE"] == 1

    for scale_raw, aspect_raw, aspect_want in (
        ("anime", "llenar", 1),
        ("2d", "fill", 1),
        ("5", "estirar", 2),
        ("anime", "stretch", 2),
    ):
        v.save("42", {"FG_SCALE": scale_raw, "FG_ASPECT": aspect_raw})
        main.read()
        assert main.p["FG_SCALE"] == 5, f"FG_SCALE={scale_raw} -> {main.p['FG_SCALE']}"
        assert main.p["FG_ASPECT"] == aspect_want, f"FG_ASPECT={aspect_raw} -> {main.p['FG_ASPECT']}"

    # Valor personalizado de FG_GPU también aparece visible en backend.gpus
    main.set("FG_GPU", "Radeon Custom")
    assert any(g["value"] == "Radeon Custom" for g in main.gpus)

    # Clamping y persistencia de FG_SCALE=5, FG_ASPECT, FG_VIDEO, FG_CURSOR_SCALE
    main.set("FG_SCALE", 99)
    assert main.p["FG_SCALE"] == 5
    main.set("FG_ASPECT", 9)
    assert main.p["FG_ASPECT"] == 2
    main.set("FG_VIDEO", 1)
    main.set("FG_CURSOR_SCALE", 0)
    main.set("FG_GPU", "1")
    main.flush()
    saved = v.load("42")
    assert saved["FG_SCALE"] == "5" and main.values()["FG_SCALE"] == "5"
    assert saved["FG_ASPECT"] == "2" and main.values()["FG_ASPECT"] == "2"
    assert saved["FG_VIDEO"] == "1" and main.values()["FG_VIDEO"] == "1"
    assert saved["FG_CURSOR_SCALE"] == "0" and main.values()["FG_CURSOR_SCALE"] == "0"
    assert saved["FG_GPU"] == "1" and main.values()["FG_GPU"] == "1"
    overlay.look()
    assert overlay.p["FG_SCALE"] == 5 and overlay.p["FG_ASPECT"] == 2
    assert overlay.p["FG_VIDEO"] == 1 and overlay.p["FG_CURSOR_SCALE"] == 0 and overlay.p["FG_GPU"] == "1"

    # Verificación QML offscreen (software): ventana principal (Drawer) y HUD
    e = v.show(main)
    app = e.rootObjects()[0]
    QTest.qWait(100)
    more = app.findChild(QObject, "more")
    more.open()
    QTest.qWait(220)
    scale_flow = app.findChild(QObject, "scaleFlow")
    scale_btns = [i for i in scale_flow.childItems() if i.property("text")]
    assert [b.property("text") for b in scale_btns] == ["No", "Rápido", "Calidad", "Híbrido", "Entero", "Anime"]
    no_overlap_or_overflow(scale_flow, scale_btns)

    aspect_section = app.findChild(QObject, "aspectSection")
    aspect_flow = app.findChild(QObject, "aspectFlow")
    aspect_btns = [i for i in aspect_flow.childItems() if i.property("text")]
    assert [b.property("text") for b in aspect_btns] == ["Mantener", "Llenar", "Estirar"]
    no_overlap_or_overflow(aspect_flow, aspect_btns)
    cursor_toggle = app.findChild(QObject, "cursorScaleToggle")
    video_toggle = app.findChild(QObject, "videoToggle")
    vigia_toggle = app.findChild(QObject, "vigiaToggle")
    assert cursor_toggle is not None and video_toggle is not None and vigia_toggle is not None

    scale_btns[0].clicked.emit()
    QTest.qWait(40)
    assert main.p["FG_SCALE"] == 0
    assert not aspect_section.isEnabled() and not cursor_toggle.isEnabled()

    scale_btns[5].clicked.emit()
    QTest.qWait(40)
    assert main.p["FG_SCALE"] == 5
    assert aspect_section.isEnabled() and cursor_toggle.isEnabled()

    aspect_btns[1].clicked.emit()
    assert main.p["FG_ASPECT"] == 1
    aspect_btns[2].clicked.emit()
    assert main.p["FG_ASPECT"] == 2

    gpu_section = app.findChild(QObject, "gpuSection")
    gpu_flow = app.findChild(QObject, "gpuFlow")
    gpu_btns = [i for i in gpu_flow.childItems() if i.property("text")]
    assert len(gpu_btns) == 5
    no_overlap_or_overflow(gpu_flow, gpu_btns)
    assert gpu_flow.isEnabled() and gpu_section.opacity() == 1.0
    gpu_btns[1].clicked.emit()  # Secundaria
    assert main.p["FG_GPU"] == "secundaria"
    main.set("FG_INSIDE", 1)
    QTest.qWait(60)
    assert not gpu_flow.isEnabled() and gpu_section.opacity() < 0.6
    assert not aspect_section.isEnabled() and not cursor_toggle.isEnabled()
    main.set("FG_INSIDE", 0)
    QTest.qWait(60)
    assert gpu_flow.isEnabled() and gpu_section.opacity() == 1.0
    assert aspect_section.isEnabled() and cursor_toggle.isEnabled()
    more.close()
    QTest.qWait(120)

    h = v.show(overlay, hud=True)
    hud = h.rootObjects()[0]
    hud.requestActivate()
    QTest.qWait(100)
    hud.setProperty("page", 1)
    QTest.qWait(100)
    scale_grid = hud.findChild(QObject, "scaleGrid")
    hud_btns = [i for i in scale_grid.childItems() if i.property("text")]
    assert [b.property("text") for b in hud_btns] == ["No", "Rápido", "FGNet", "Híbrido", "Entero", "Anime"]
    no_overlap_or_overflow(scale_grid, hud_btns)
    hud_aspect_sec = hud.findChild(QObject, "aspectSection")
    hud_aspect_row = hud.findChild(QObject, "aspectRow")
    hud_aspect_btns = [i for i in hud_aspect_row.childItems() if i.property("text")]
    assert [b.property("text") for b in hud_aspect_btns] == ["Mantener", "Llenar", "Estirar"]
    no_overlap_or_overflow(hud_aspect_row, hud_aspect_btns)
    hud_cursor_sw = hud.findChild(QObject, "cursorScaleSwitch")
    hud_video_sw = hud.findChild(QObject, "videoSwitch")
    hud_vigia = hud.findChild(QObject, "vigiaIndicator")
    assert hud_cursor_sw is not None and hud_video_sw is not None and hud_vigia is not None

    hud_btns[0].clicked.emit()
    QTest.qWait(40)
    assert overlay.p["FG_SCALE"] == 0
    assert not hud_aspect_sec.isEnabled() and not hud_cursor_sw.isEnabled()

    hud_btns[5].clicked.emit()
    QTest.qWait(40)
    assert overlay.p["FG_SCALE"] == 5
    assert hud_aspect_sec.isEnabled() and hud_cursor_sw.isEnabled()
    hud_aspect_btns[1].clicked.emit()
    assert overlay.p["FG_ASPECT"] == 1
    hud_balance_row = hud.findChild(QObject, "balanceRow")
    hud_balance_btns = [i for i in hud_balance_row.childItems() if i.property("text")]
    assert [b.property("text") for b in hud_balance_btns] == ["Manual", "Auto", "Ahorro"]
    no_overlap_or_overflow(hud_balance_row, hud_balance_btns)
    hud_balance_btns[2].clicked.emit()
    assert overlay.p["FG_BALANCE"] == 2
    hud_balance_btns[1].clicked.emit()
    assert overlay.p["FG_BALANCE"] == 1
    overlay.flush()
    assert v.load("42")["FG_SCALE"] == "5" and v.load("42")["FG_ASPECT"] == "1" and v.load("42")["FG_BALANCE"] == "1"
    del hud, h, app, e
    print("OK · FG_GPU, FG_SCALE=5 Anime, FG_ASPECT, FG_VIDEO y FG_CURSOR_SCALE en ventana y HUD")


def test_vigia(home):
    pid_file = v.CACHE / "vigia.pid"
    pid_file.unlink(missing_ok=True)
    assert not v.vigia_running()

    # Archivo corrupto o PID inválido
    pid_file.write_text("no-es-un-pid\n")
    assert not v.vigia_running()
    pid_file.write_text("1\n")
    assert not v.vigia_running()

    # Proceso muerto, PID reutilizado y vigilante de otra caché.
    pid_file.write_text("424242\n")
    cmd = b"\0".join([b"python3", b"-c", b"pid_file = cache_dir", b"freegeneration",
                      os.fsencode(v.CACHE), b"profiles", b"fuera", b"2", b"0", b"run", b""])
    with mock.patch.object(Path, "read_bytes", side_effect=FileNotFoundError):
        assert not v.vigia_running()
    for other in (b"sleep\x0060\0", cmd.replace(os.fsencode(v.CACHE), b"/other")):
        with mock.patch.object(Path, "read_bytes", return_value=other):
            assert not v.vigia_running()
    with mock.patch.object(Path, "read_bytes", return_value=cmd):
        assert v.vigia_running()

    pid_file.unlink(missing_ok=True)
    backend = v.Backend(home, extra=False, hud=False)
    backend.watch.stop()
    signals = []
    backend.vigiaChanged.connect(lambda: signals.append(backend.vigiaRunning))
    assert backend.vigiaRunning is False

    # Iniciar vigía (mock Popen) y comprobar estado + señal + mensaje
    def fake_popen(cmd, **kwargs):
        assert cmd == [v.COMMAND, "vigia"]
        assert kwargs.get("start_new_session") is True
        assert kwargs.get("stdout") is subprocess.DEVNULL
        assert kwargs.get("stderr") is subprocess.DEVNULL
        pid_file.write_text(f"{os.getpid()}\n")
        return mock.MagicMock()

    with mock.patch.object(Path, "read_bytes", return_value=cmd), mock.patch.object(v.subprocess, "Popen", side_effect=fake_popen) as popen_mock:
        backend.toggleVigia()
        popen_mock.assert_called_once()
    assert backend.vigiaRunning is True
    assert signals == [True]
    assert "Auto-vigía" in backend.message

    # Detener vigía (mock subprocess.run) y comprobar estado + señal + mensaje
    def fake_run(cmd, **kwargs):
        assert cmd == [v.COMMAND, "vigia", "--stop"]
        pid_file.unlink(missing_ok=True)
        return subprocess.CompletedProcess(cmd, 0, stdout="detenido\n", stderr="")

    with mock.patch.object(Path, "read_bytes", return_value=cmd), mock.patch.object(v.subprocess, "run", side_effect=fake_run) as run_mock:
        backend.toggleVigia()
        run_mock.assert_called_once()
    assert backend.vigiaRunning is False
    assert signals == [True, False]
    assert "Auto-vigía" in backend.message

    # Refresco periódico vía look() al aparecer/desaparecer vigia.pid externamente
    pid_file.write_text(f"{os.getpid()}\n")
    with mock.patch.object(Path, "read_bytes", return_value=cmd):
        backend.look()
    assert backend.vigiaRunning is True
    pid_file.unlink(missing_ok=True)
    backend.look()
    assert backend.vigiaRunning is False
    print("OK · vigiaRunning, toggleVigia y refresco en look() (mock aislado)")


def run(home):
    v.PROFILES, v.CACHE = home / "perfiles", home / "cache"
    v.CACHE.mkdir()
    v.COMMAND = Path("/usr/bin/true")
    v.VERSION = home / "version"
    v.running = lambda **kw: "42"
    v.steam_games = lambda _: {"42": ("Clair Obscur", "", ""), "99": ("Otro juego", "", "")}
    (v.CACHE / "juego").write_text("88 42\n")
    v.save("42", {"FG_MULTIPLIER": "2", "FG_FLOW_SCALE": "0.45", "EXTRA": "si"})
    main, overlay = (v.Backend(home, extra=False, hud=h) for h in (False, True))
    for backend in [main, overlay]: backend.watch.stop()
    main.set("FG_PERFORMANCE", 1)
    overlay.set("FG_MULTIPLIER", 3)
    overlay.flush()
    main.flush()
    assert v.load("42")["FG_MULTIPLIER"] == "3" and v.load("42")["EXTRA"] == "si"
    overlay.look()
    assert overlay.p["FG_PERFORMANCE"] == 1
    main.choose("Calidad")
    main.choose(v.CUSTOM)
    assert main.p["FG_FLOW_SCALE"] == 0.45 and main.p["FG_PERFORMANCE"] == 1
    print("OK · dos editores, fusión, actualización y recuperación manual")
    d = dict(pid=88, hz=180, vendor=0, device=0, input=9000, output=18000, latency=11350,
             mean=5556, gaps=0, lost=0, omitted=0, timeouts=0, us=[5556, 5554, 11111, 5556],
             mode=[2560,1440,0,2,0,0,1,1,0,0], profile=list(v.PRESETS["Calidad"]))
    path = v.CACHE / "ritmo"
    def feed():
        d["stamp"] = time.monotonic_ns()
        path.write_text(json.dumps(d))
        main.look()
        main.look()
    for _ in range(11): feed()
    assert main.live["count"] == 10 and main.live["stability"] == "100 %"
    assert main.measurements.best() is None
    d.update(output=17600, gaps=4, profile=list(v.PRESETS["Rendimiento"]))
    for _ in range(11): feed()
    assert main.live["stability"] == "0 %" and len(main.live["rows"]) == 2
    main.calibrate()
    assert main.preset == "Calidad"
    e = v.show(main)
    app = e.rootObjects()[0]
    QTest.qWait(100)
    lab = app.findChild(QObject, "lab")
    lab.open()
    QTest.qWait(220)
    assert lab.property("opened")
    d["stamp"] -= 4_000_000_000
    path.write_text(json.dumps(d))
    main.look()
    assert not main.live.get("measured") and main.snapshot("42")["count"] == 10
    d["pid"] = 89
    feed()
    assert not main.live.get("measured")
    d.update(pid=88, hz=120)
    feed()
    assert not main.live["rows"] and main.measurements.best() is None
    lab.close()
    QTest.qWait(220)
    query = app.findChild(QObject, "search")
    query.setProperty("text", "OTRO")
    QTest.qWait(100)
    assert main.key == "99" and not main.snapshot("99")
    print("OK · mediciones, deduplicación, caducidad, calibración, gráfica y búsqueda")
    overlay.look()
    h = v.show(overlay, hud=True)
    hud = h.rootObjects()[0]
    hud.requestActivate()
    QTest.qWait(100)
    assert hud.isActive()
    v.controller_action(hud, 10)
    assert hud.property("page") == 1
    QTest.qWait(100)
    flow = next(i for i in children(hud.contentItem()) if i.property("key") == "FG_FLOW_SCALE")
    slider = next(i for i in children(flow) if i.metaObject().indexOfProperty("live") >= 0)
    def pos(fraction):
        return slider.mapToScene(QPointF(slider.width() * fraction, slider.height()/2)).toPoint()
    before = overlay.p["FG_FLOW_SCALE"]
    QTest.mousePress(hud, Qt.MouseButton.LeftButton, pos=pos((before-.25)/.75))
    for x in (.4, .25, .1):
        QTest.mouseMove(hud, pos(x))
        QTest.qWait(350)
        assert not overlay.timer.isActive() and overlay.p["FG_FLOW_SCALE"] == before
    QTest.mouseRelease(hud, Qt.MouseButton.LeftButton, pos=pos(.1))
    assert overlay.timer.isActive() and overlay.p["FG_FLOW_SCALE"] < before
    overlay.flush()
    for page in (2, 0):
        v.controller_action(hud, 10)
        assert hud.property("page") == page
    v.controller_action(hud, 12)
    assert hud.activeFocusItem() is not None
    print("OK · pestañas, mando simulado y un solo guardado durante el arrastre")
    del hud, h, app, e
    test_gpu_and_scale(home)
    test_vigia(home)


def test_reopen_and_leave(home):
    """Lo que pide reabrir el juego se dice y nada lo pisa; al volver al juego la ventana se cierra, salvo midiendo."""
    v.PROFILES, v.CACHE = home / "perfiles", home / "cache"
    v.CACHE.mkdir()
    v.COMMAND = Path("/usr/bin/true")
    v.VERSION = home / "version"
    v.steam_games = lambda _: {"42": ("Clair Obscur", "", ""), "99": ("Otro juego", "", "")}
    v.running = lambda **kw: "42"
    b = v.Backend(home, extra=False); b.watch.stop()
    def said(name, value):
        b.set(name, value); b.flush()
        return b.message
    assert b.why.startswith("Al reabrir el juego")
    assert said("FG_INSIDE", 1) == "Guardado. Cierre y vuelva a abrir el juego para pasar a dentro."
    assert said("FG_MULTIPLIER", 3) == "Guardado y aplicado."
    assert said("FG_FPS_LIMIT", 60) == "Guardado y aplicado."  # por dentro el límite sí cambia en vivo
    assert said("FG_INSIDE", 0) == "Guardado. Cierre y vuelva a abrir el juego para pasar a por fuera."
    assert said("FG_FPS_LIMIT", 70) == "Guardado. Al volver a abrir el juego cambia: el límite por fuera."
    b.set("FG_MANGOHUD", 1)
    assert said("FG_GPU", "igpu") == "Guardado. Al volver a abrir el juego cambia: MangoHud, la GPU para interpolar."

    app, focus = v.QGuiApplication, v.QGuiApplication.focusWindow
    try:
        for hud in (False, True):
            e = v.show(b, hud=hud); win = e.rootObjects()[0]
            other = QQuickWindow(); other.show()
            def leave(game, to_other_app=True):
                v.running = lambda **kw: game
                app.focusWindow = staticmethod(lambda: None if to_other_app else other)
                win.requestActivate(); QTest.qWait(60)
                assert win.isActive()
                other.requestActivate(); QTest.qWait(400)
                return not win.isVisible()
            assert not leave(None), "sin juego abierto no se cierra"
            assert not leave("42", to_other_app=False), "una ventana propia no cuenta"
            if not hud:
                win.findChild(QObject, "lab").open(); QTest.qWait(200)
                assert not leave("42"), "midiendo no se cierra"
                win.findChild(QObject, "lab").close(); QTest.qWait(300)
            assert leave("42"), "al volver al juego se cierra"
            other.close()
            del win, other, e
    finally:
        app.focusWindow = focus
    print("OK · aviso de reabrir y cierre al volver al juego")


class TestPanel(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._app = v.QGuiApplication.instance() or v.QGuiApplication([])

    def test_panel_end_to_end(self):
        with tempfile.TemporaryDirectory() as folder:
            run(Path(folder))

    def test_reopen_and_leave(self):
        running = v.running
        try:
            with tempfile.TemporaryDirectory() as folder: test_reopen_and_leave(Path(folder))
        finally: v.running = running


if __name__ == "__main__":
    unittest.main()
