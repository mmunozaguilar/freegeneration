#!/usr/bin/env python3
# Ventana de ajustes: un perfil por juego en ~/.config/freegeneration/perfiles, que lee el lanzador «freegeneration».
import os, re, struct, subprocess, sys
from pathlib import Path
from PyQt6.QtCore import QEvent, QObject, Qt, QTimer
from PyQt6.QtGui import QGuiApplication, QIcon
from PyQt6.QtWidgets import (QApplication, QCheckBox, QComboBox, QFormLayout, QGroupBox, QHBoxLayout, QLabel, QLineEdit,
                             QListWidget, QListWidgetItem, QMainWindow, QPushButton, QSlider, QSpinBox, QVBoxLayout, QWidget)

HOME = Path.home()
PROFILES = Path(os.environ.get("XDG_CONFIG_HOME") or HOME / ".config") / "freegeneration/perfiles"
CACHE = HOME / ".cache/freegeneration"
COMMAND = HOME / ".local/bin/freegeneration"
LINE = "~/.local/bin/freegeneration %command%"
ONLY_AT_START = ("FG_INSIDE", "FG_MANGOHUD")


# ---------------------------------------------------------------- Steam (solo se lee)

def vdf(text):
    root = {}; stack = [root]; key = None
    for word, brace in re.findall(r'"((?:\\.|[^"\\])*)"|([{}])', text):
        if brace == "{": stack.append(stack[-1].setdefault(key, {})); key = None
        elif brace: stack.pop()
        elif key is None: key = word.lower()
        else: stack[-1][key] = re.sub(r"\\(.)", r"\1", word); key = None
    return root


def read_vdf(path):
    try: return vdf(path.read_text(errors="replace"))
    except (OSError, IndexError, AttributeError, TypeError): return {}  # Steam lo está escribiendo, o ha cambiado el formato


def steam_games(steam):
    """{clave: (nombre, línea de lanzamiento)}. La clave es el SteamGameId que recibe el lanzador."""
    games = {}
    folders = read_vdf(steam / "steamapps/libraryfolders.vdf").get("libraryfolders", {})
    paths = {str(steam)} | {f["path"] for f in folders.values() if isinstance(f, dict) and "path" in f}
    for path in paths:
        for f in (Path(path) / "steamapps").glob("appmanifest_*.acf"):
            app = read_vdf(f).get("appstate", {}); name = app.get("name", "")
            if name and not re.match(r"Proton|Steam Linux Runtime|Steamworks|Lossless Scaling$", name): games[app.get("appid")] = (name, "")
    for user in (steam / "userdata").glob("*/config"):
        apps = read_vdf(user / "localconfig.vdf")
        for k in ("userlocalconfigstore", "software", "valve", "steam", "apps"): apps = apps.get(k, {})
        for key, app in apps.items():
            if key in games and app.get("launchoptions"): games[key] = (games[key][0], app["launchoptions"])
        try: data = (user / "shortcuts.vdf").read_bytes()
        except OSError: continue
        for m in re.finditer(rb"(?is)\x02appid\0(.{4}).*?\x01appname\0(.*?)\0.*?\x01launchoptions\0(.*?)\0", data):
            games[str(struct.unpack("<I", m[1])[0] << 32 | 0x02000000)] = (m[2].decode(errors="replace"), m[3].decode(errors="replace"))
    return games


# ---------------------------------------------------------------- perfiles

def load(key):
    try: lines = (PROFILES / key).read_text().splitlines()
    except OSError: return {}
    return {k.strip().upper(): v.strip() for k, _, v in (l.partition("=") for l in lines) if v}


def save(key, values):
    PROFILES.mkdir(parents=True, exist_ok=True)
    new = PROFILES / f".{key}.nuevo"
    new.write_text("".join(f"{k}={v}\n" for k, v in values.items()))
    new.replace(PROFILES / key)


def running():
    """Clave del juego abierto con freegeneration, o None."""
    try:
        pid, key = (CACHE / "juego").read_text().rstrip("\n").split(" ", 1)
        return key if f"FREEGENERATION_JUEGO={pid}".encode() in Path(f"/proc/{int(pid)}/environ").read_bytes().split(b"\0") else None
    except (OSError, ValueError): return None


# ---------------------------------------------------------------- ventana

class IgnoreWheel(QObject):  # la rueda pasaría por encima de un control y lo cambiaría sin querer
    def eventFilter(self, _, event): return event.type() == QEvent.Type.Wheel


class Window(QMainWindow):
    def __init__(self, steam=HOME / ".local/share/Steam"):
        super().__init__()
        self.setWindowTitle("freegeneration")
        self.resize(860, 620)
        self.steam, self.key, self.loading, self.lines = steam, None, False, {}

        self.list = QListWidget(); self.list.setAccessibleName("Juegos"); self.list.setMaximumWidth(280)
        self.mode = QComboBox(); self.mode.addItems(["Por fuera: captura la ventana", "Dentro del juego: menos retraso"])
        self.warning = QLabel("⚠ Dentro del juego: no lo use en juegos con anticheat, podría costarle la cuenta."); self.warning.setWordWrap(True)
        self.mult = QComboBox(); self.mult.addItems(["Sin generar", "2x", "3x", "4x"])
        self.limit = QSpinBox(); self.limit.setRange(0, 1000); self.limit.setSpecialValueText("Automático"); self.limit.setSuffix(" fps")
        self.limit.setKeyboardTracking(False)
        self.result = QLabel(); self.result.setWordWrap(True)
        self.adaptive = QCheckBox("Elegir solo el multiplicador para llegar a")
        self.target = QSpinBox(); self.target.setRange(0, 1000); self.target.setSpecialValueText("los Hz de la pantalla"); self.target.setSuffix(" fps")
        self.target.setAccessibleName("Objetivo de fps"); self.target.setKeyboardTracking(False)
        self.perf = QCheckBox("Rendimiento: gasta menos GPU, con algo menos de calidad")
        self.flow, flow = self.slider(25, 100)
        self.ui, ui = self.slider(0, 100)
        self.hud = QCheckBox("Abrir el juego con MangoHud")
        self.freesync = QCheckBox("Apagar FreeSync mientras interpola (solo por fuera)")

        row = QHBoxLayout(); row.addWidget(self.adaptive); row.addWidget(self.target, 1)
        frames = QGroupBox("Cuadros"); f = QFormLayout(frames)
        f.addRow("Modo", self.mode); f.addRow(self.warning); f.addRow("Multiplicador", self.mult)
        f.addRow("Límite del juego", self.limit); f.addRow(self.result); f.addRow(row)
        quality = QGroupBox("Calidad y GPU"); f = QFormLayout(quality)
        f.addRow(self.perf); f.addRow("Detalle del movimiento", flow); f.addRow("Protección del HUD", ui)
        screen = QGroupBox("Pantalla"); f = QFormLayout(screen)
        f.addRow(self.hud); f.addRow(self.freesync)

        self.hint = QLabel(); self.hint.setWordWrap(True)
        line = QLineEdit(LINE); line.setReadOnly(True); line.setAccessibleName("Línea para Steam")
        copy = QPushButton("Copiar"); copy.clicked.connect(lambda: (QGuiApplication.clipboard().setText(LINE), self.say("Copiada. Péguela en Steam: Propiedades → Opciones de lanzamiento.")))
        self.reset = QPushButton("Volver a lo de serie"); self.reset.clicked.connect(self.forget)
        steam_box = QGroupBox("Steam"); v = QVBoxLayout(steam_box); v.addWidget(self.hint)
        row = QHBoxLayout(); row.addWidget(line, 1); row.addWidget(copy); v.addLayout(row)

        self.panel = QWidget(); v = QVBoxLayout(self.panel); v.setContentsMargins(0, 0, 0, 0)
        for w in (frames, quality, screen, steam_box): v.addWidget(w)
        v.addStretch(); v.addWidget(self.reset, alignment=Qt.AlignmentFlag.AlignRight)
        center = QWidget(); h = QHBoxLayout(center); h.addWidget(self.list); h.addWidget(self.panel, 1)
        self.setCentralWidget(center)

        self.timer = QTimer(self, singleShot=True, interval=300); self.timer.timeout.connect(self.store)
        self.wheel = IgnoreWheel(self)
        for w in (self.mode, self.mult): w.currentIndexChanged.connect(self.changed)
        for w in (self.limit, self.target, self.flow, self.ui): w.valueChanged.connect(self.changed)
        for w in (self.adaptive, self.perf, self.hud, self.freesync): w.toggled.connect(self.changed)
        for w in (self.mode, self.mult, self.limit, self.target, self.flow, self.ui): w.installEventFilter(self.wheel)
        self.list.currentItemChanged.connect(self.pick)
        self.fill()

    def slider(self, low, high):
        s = QSlider(Qt.Orientation.Horizontal); s.setRange(low, high); s.setPageStep(5)
        text = QLabel(); text.setMinimumWidth(45); s.valueChanged.connect(lambda v: text.setText(f"{v} %"))
        box = QWidget(); h = QHBoxLayout(box); h.setContentsMargins(0, 0, 0, 0); h.addWidget(s, 1); h.addWidget(text)
        return s, box

    def say(self, text): self.statusBar().showMessage(text, 8000)

    def fill(self):
        games = steam_games(self.steam)
        self.lines = {k: line for k, (_, line) in games.items()}
        names = {k: name for k, (name, _) in games.items()}
        if PROFILES.is_dir():
            for f in PROFILES.iterdir():
                if not f.name.startswith("."): names.setdefault(f.name, f.name)
        now = running()
        for key, name in sorted(names.items(), key=lambda g: (g[0] != now, g[1].lower())):
            item = QListWidgetItem(name + ("  (abierto)" if key == now else "")); item.setData(Qt.ItemDataRole.UserRole, key)
            self.list.addItem(item)
        self.panel.setEnabled(bool(names))
        if names: self.list.setCurrentRow(0)
        else: self.say("No hay juegos. Abra uno con «freegeneration» delante y saldrá aquí.")

    def pick(self, item):
        if self.timer.isActive(): self.timer.stop(); self.store()  # lo último del juego anterior
        if not item: return
        self.key = item.data(Qt.ItemDataRole.UserRole)
        self.show_profile()

    def show_profile(self):
        p = load(self.key)
        def number(name, default):
            try: return float(p.get(name, default))
            except ValueError: return default  # escrito a mano: «auto» o una errata
        self.loading = True
        self.mode.setCurrentIndex(number("FG_INSIDE", 0) == 1)
        self.mult.setCurrentIndex(int(number("FG_MULTIPLIER", 2)) - 1)
        self.limit.setValue(int(number("FG_FPS_LIMIT", 0)))
        self.adaptive.setChecked(number("FG_ADAPTIVE", 0) == 1)
        self.target.setValue(int(number("FG_TARGET_FPS", 0)))
        self.perf.setChecked(number("FG_PERFORMANCE", 0) == 1)
        self.flow.setValue(round(number("FG_FLOW_SCALE", 0.5) * 100))
        self.ui.setValue(round(number("FG_UI_THRESHOLD", 0.5) * 100))
        self.hud.setChecked(number("FG_MANGOHUD", 0) == 1)
        self.freesync.setChecked(number("FG_FREESYNC", 0 if (CACHE / "freesync").exists() else 1) == 0)
        self.loading = False
        self.refresh()

    def values(self):
        return {"FG_INSIDE": self.mode.currentIndex(), "FG_MULTIPLIER": self.mult.currentIndex() + 1, "FG_FPS_LIMIT": self.limit.value(),
                "FG_ADAPTIVE": int(self.adaptive.isChecked()), "FG_TARGET_FPS": self.target.value() or "auto", "FG_PERFORMANCE": int(self.perf.isChecked()),
                "FG_FLOW_SCALE": self.flow.value() / 100, "FG_UI_THRESHOLD": self.ui.value() / 100, "FG_MANGOHUD": int(self.hud.isChecked()),
                "FG_FREESYNC": int(not self.freesync.isChecked())}

    def changed(self):
        if self.loading: return
        self.refresh(); self.timer.start()

    def refresh(self):
        inside, m, limit = self.mode.currentIndex() == 1, self.mult.currentIndex() + 1, self.limit.value()
        self.warning.setVisible(inside); self.freesync.setEnabled(not inside); self.target.setEnabled(self.adaptive.isChecked())
        hz = round(QGuiApplication.primaryScreen().refreshRate())
        if self.adaptive.isChecked(): text = "El multiplicador cambia solo según los fps del juego."
        elif limit: text = f"{limit} fps del juego → {limit * m} en pantalla."
        elif m == 1: text = "Sin límite."
        elif inside: text = f"Automático: {int(hz * 0.98 / m)} fps del juego → {int(hz * 0.98 / m) * m} en pantalla."
        elif self.hud.isChecked(): text = f"Automático: {hz // m} fps del juego → {hz // m * m} en pantalla."
        else: text = f"Por fuera y sin MangoHud no hay límite automático: ponga {hz // m} para ir suave."
        if limit and not self.adaptive.isChecked() and limit * m > hz: text += f" ⚠ Pasa de los {hz} Hz de la pantalla."
        self.result.setText(text)

        line = self.lines.get(self.key); own = re.findall(r"(?i)\b(FG_\w+|MANGOHUD(?:_CONFIG)?)=", line or "")
        if line is None: self.hint.setText("No es un juego de Steam: ábralo con «freegeneration» delante.")
        elif not re.search(r"(freegeneration|interpolador)\b", line): self.hint.setText("Falta poner esta línea en las opciones de lanzamiento del juego:")
        elif own: self.hint.setText(f"Su línea de Steam fija {', '.join(own)}, y eso manda sobre esta ventana. Cámbiela por esta:")
        else: self.hint.setText("✓ La línea de Steam ya está puesta.")
        self.reset.setEnabled((PROFILES / self.key).is_file())

    def store(self):
        values = {k: str(v) for k, v in self.values().items()}
        try: save(self.key, load(self.key) | values)  # conserva lo que la ventana no enseña, como FG_LOG
        except OSError as e: self.say(f"No se pudo guardar: {e}"); return
        self.reset.setEnabled(True)
        self.apply(values, "Guardado")

    def apply(self, values, done):
        if running() != self.key: self.say(f"{done}. Vale al abrir el juego."); return
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith("FG_")}
        r = subprocess.run([COMMAND], env=env | {k: v for k, v in values.items() if k not in ONLY_AT_START}, capture_output=True, text=True)
        self.say(f"{done} y aplicado al juego. El modo, MangoHud y el límite por fuera cambian al volver a abrirlo." if r.returncode == 0
                 else f"{done}, pero no se aplicó al juego abierto: {r.stderr.strip()}")

    def forget(self):
        self.timer.stop()
        try: (PROFILES / self.key).unlink(missing_ok=True)
        except OSError as e: self.say(f"No se pudo borrar: {e}"); return
        self.show_profile()
        self.apply({k: str(v) for k, v in self.values().items()}, "Perfil quitado")

    def closeEvent(self, event):
        if self.timer.isActive(): self.timer.stop(); self.store()
        event.accept()


if __name__ == "__main__":
    app = QApplication(sys.argv)
    app.setApplicationName("freegeneration"); app.setDesktopFileName("freegeneration-ajustes"); app.setWindowIcon(QIcon.fromTheme("video-display"))
    window = Window(); window.show()
    sys.exit(app.exec())
