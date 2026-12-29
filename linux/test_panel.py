"""Pruebas de ambas ventanas sin Steam, conexión al juego ni perfil del usuario."""
import json
import os
import tempfile
import time
from pathlib import Path

os.environ.update(QT_QPA_PLATFORM="offscreen", QT_QUICK_BACKEND="software")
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
    assert "FG_GPU" in v.TIPS and "FG_GPU:inside" in v.TIPS and "FG_SCALE:4" in v.TIPS

    # Persistencia y lectura de FG_GPU (auto, igpu, secundaria, 1) y FG_SCALE=4
    v.save("42", {"FG_MULTIPLIER": "2"})
    main = v.Backend(home, extra=False, hud=False, gpus=detected)
    overlay = v.Backend(home, extra=False, hud=True, gpus=detected)
    for b in (main, overlay): b.watch.stop()
    assert main.p["FG_GPU"] == "auto" and main.values()["FG_GPU"] == "auto"

    for val in ("igpu", "secundaria", "1", "auto"):
        main.set("FG_GPU", val)
        main.flush()
        assert v.load("42")["FG_GPU"] == val
        assert main.values()["FG_GPU"] == val
        overlay.look()
        assert overlay.p["FG_GPU"] == val

    # Lectura de alias escritos a mano en el perfil
    v.save("42", {"FG_GPU": "integrada", "FG_SCALE": "entero"})
    main.read()
    assert main.p["FG_GPU"] == "igpu" and main.p["FG_SCALE"] == 4
    v.save("42", {"FG_GPU": "offload", "FG_SCALE": "integer"})
    main.read()
    assert main.p["FG_GPU"] == "secundaria" and main.p["FG_SCALE"] == 4

    # Valor personalizado de FG_GPU también aparece visible en backend.gpus
    main.set("FG_GPU", "Radeon Custom")
    assert any(g["value"] == "Radeon Custom" for g in main.gpus)

    # Escritura de FG_SCALE=4 y comprobación de persistencia
    main.set("FG_SCALE", 4)
    main.set("FG_GPU", "1")
    main.flush()
    assert v.load("42")["FG_SCALE"] == "4" and main.values()["FG_SCALE"] == "4"
    assert v.load("42")["FG_GPU"] == "1" and main.values()["FG_GPU"] == "1"
    overlay.look()
    assert overlay.p["FG_SCALE"] == 4 and overlay.p["FG_GPU"] == "1"

    # Verificación QML offscreen (software): ventana principal (Drawer) y HUD
    e = v.show(main)
    app = e.rootObjects()[0]
    QTest.qWait(100)
    more = app.findChild(QObject, "more")
    more.open()
    QTest.qWait(220)
    scale_flow = app.findChild(QObject, "scaleFlow")
    scale_btns = [i for i in scale_flow.childItems() if i.property("text")]
    assert [b.property("text") for b in scale_btns] == ["No", "Rápido", "Calidad", "Híbrido", "Entero"]
    no_overlap_or_overflow(scale_flow, scale_btns)
    scale_btns[0].clicked.emit()
    assert main.p["FG_SCALE"] == 0
    scale_btns[4].clicked.emit()
    assert main.p["FG_SCALE"] == 4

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
    main.set("FG_INSIDE", 0)
    QTest.qWait(60)
    assert gpu_flow.isEnabled() and gpu_section.opacity() == 1.0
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
    assert [b.property("text") for b in hud_btns] == ["No", "Rápido", "FGNet", "Híbrido", "Entero"]
    no_overlap_or_overflow(scale_grid, hud_btns)
    hud_btns[0].clicked.emit()
    assert overlay.p["FG_SCALE"] == 0
    hud_btns[4].clicked.emit()
    assert overlay.p["FG_SCALE"] == 4
    overlay.flush()
    assert v.load("42")["FG_SCALE"] == "4"
    del hud, h, app, e
    print("OK · selector FG_GPU (detección, fallback, FG_INSIDE) y FG_SCALE=4 Entero en ventana y HUD")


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


if __name__ == "__main__":
    application = v.QGuiApplication([])
    with tempfile.TemporaryDirectory() as folder: run(Path(folder))
