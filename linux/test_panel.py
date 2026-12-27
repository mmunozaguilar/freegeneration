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


if __name__ == "__main__":
    application = v.QGuiApplication([])
    with tempfile.TemporaryDirectory() as folder: run(Path(folder))
