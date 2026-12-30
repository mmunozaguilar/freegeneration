#!/usr/bin/env python3
# Ventana de ajustes (el aspecto está en ventana.qml): un perfil por juego en ~/.config/freegeneration/perfiles, que lee el lanzador «freegeneration».
import fcntl, hashlib, json, os, re, shutil, signal, socket, sqlite3, struct, subprocess, sys, tempfile, threading, time, urllib.request, zlib
from contextlib import contextmanager
from functools import lru_cache
from pathlib import Path
from PyQt6.QtCore import QObject, QSocketNotifier, QTimer, QUrl, pyqtProperty, pyqtSignal, pyqtSlot
from PyQt6.QtGui import QColor, QGuiApplication, QIcon, QImage, QRegion, QSurfaceFormat
from PyQt6.QtQml import QQmlApplicationEngine

HOME = Path.home()
PROFILES = Path(os.environ.get("XDG_CONFIG_HOME") or HOME / ".config") / "freegeneration/perfiles"
CACHE = HOME / ".cache/freegeneration"
COMMAND = HOME / ".local/bin/freegeneration"
FUERA = HOME / ".local/lib/freegeneration/fuera"
LINE = "~/.local/bin/freegeneration %command%"
VERSION = Path(__file__).resolve().with_name("version")  # lo escribe el instalador; sin él (paquete de la distribución, repositorio) no se buscan versiones
LATEST = "https://api.github.com/repos/mmunozaguilar/freegeneration/releases/latest"
FILES = "https://github.com/mmunozaguilar/freegeneration/releases/download/"
APPIMAGE = "freegeneration-x86_64.AppImage"
ONLY_AT_START = ("FG_INSIDE", "FG_MANGOHUD", "FG_GPU")
FIXED_GPUS = (
    {"value": "auto", "label": "Automática (GPU principal)"},
    {"value": "secundaria", "label": "Secundaria (Dual-GPU offload)"},
    {"value": "igpu", "label": "Integrada (iGPU)"},
)
# Lo que explica cada opción al pasar el ratón, en las dos ventanas. «clave:valor» si cada botón hace algo distinto.
TIPS = {
    "pestaña": "Cambie de sección con el ratón, el teclado o los botones superiores del mando.",
    "perfil": "Cambia el flujo, el ahorro de GPU, la protección del HUD y la nitidez. Personalizado recupera los últimos valores manuales de este juego.",
    "medir": "Compare perfiles de la sesión. El gráfico muestra intervalos de presentación medidos por KWin.",
    "recomendar": "Con las medidas de este juego propone ajustes y los enseña antes de cambiarlos. Respeta Auto, Suave y Baja latencia.",
    "aplicar": "Guarda en el perfil de este juego los cambios de la lista.",
    "FG_MULTIPLIER:1": "No genera nada: se ven solo los cuadros del juego.",
    "FG_MULTIPLIER:2": "Genera 1 cuadro por cada uno del juego: a 60 fps se ven 120. Es el que menos GPU gasta al generar.",
    "FG_MULTIPLIER:3": "Genera 2 cuadros por cada uno del juego: a 60 fps se ven 180. Gasta más GPU que 2x y se notan más los fallos.",
    "FG_MULTIPLIER:4": "Genera 3 cuadros por cada uno del juego: a 45 fps se ven 180. Más carga de GPU y artefactos que 2x/3x.",
    "FG_MULTIPLIER:5": "Genera 4 cuadros por cada uno del juego: útil para 240–300 Hz desde 48–60 fps.",
    "FG_MULTIPLIER:6": "Genera 5 cuadros por cada uno del juego: máximo para 240–360 Hz desde 40–60 fps.",
    "FG_MULTIPLIER:auto": "Decide solo cuántos cuadros generar para acercarse a los fps que se buscan.",
    "FG_ADAPTIVE:0": "Usa siempre el multiplicador elegido, vaya como vaya el juego.",
    "FG_ADAPTIVE:1": "Cambia solo entre 1x y 6x según los fps del juego, para acercarse al objetivo sin pasarlo. Con pocos fps genera más cuadros y se notan más los fallos.",
    "FG_ADAPTIVE:2": "El juego va a todo lo que pueda y solo se generan los cuadros que falten para llegar al objetivo. Más cuadros reales, pero el juego usa más la GPU.",
    "FG_TARGET_FPS": "Los fps que se quieren ver en pantalla con Adaptativo o Rellenar. En automático, los Hz de la pantalla.",
    "FG_FPS_LIMIT": "Tope de fps del juego, sin contar los generados. Dejarle aire a la GPU da un ritmo más parejo. Por dentro se aplica al momento; por fuera usa MangoHud (al volver a abrir) y a Hz fijos puede dar tirones periódicos: mejor el tope del propio juego, VRR o Dentro del juego.",
    "FG_PERFORMANCE": "Generar cuesta cerca de una quinta parte menos de GPU. No baja lo que gasta el juego. A cambio pierde un poco de calidad, sobre todo en rejas y barandas.",
    "FG_BALANCE:0": "Usa los ajustes de rendimiento y detalle del perfil.",
    "FG_BALANCE:1": "Activa Rendimiento según resolución, fps y multiplicador. Si ya lo forzaste, seguirá activo.",
    "FG_BALANCE:2": "Fuerza Rendimiento y limita el flujo óptico al 37,5 % de cada dimensión sin borrar el valor del perfil.",
    "FG_SMOOTH": "Guarda medio cuadro más para repartirlos a un paso parejo: los tirones se notan menos y el mando responde un poco más tarde. Extrapolación la anula.",
    "FG_LOW_LATENCY": "Enseña antes el cuadro real, así el mando responde antes. A cambio la imagen puede salir cortada en horizontal, salvo en pantallas con VRR o FreeSync. Por dentro hace menos con Suavizar o Extrapolación.",
    "FG_EXTRAPOLATE": "Adivina el cuadro siguiente en vez de esperarlo: es lo que menos retraso añade, pero deja más fallos en los bordes y al girar rápido. Anula Suavizar.",
    "FG_FLOW_SCALE": "Con cuánto detalle se mira el movimiento. Más alto sigue mejor lo fino y gasta más GPU; más bajo ahorra. Al cambiarlo se reinicia un instante.",
    "FG_SHARPEN": "Añade nitidez (RCAS de FidelityFX) sin cambiar el tamaño de la imagen: sirve contra el borroso del TAA o de FSR 2. Empiece por poco, un 20-30 %; más puede marcar bordes. Funciona dentro y por fuera. Con escalado rápido, cero conserva la nitidez automática.",
    "FG_UI_THRESHOLD": "Deja quietos los marcadores, el mapa y los textos del juego. Súbala si tiemblan o se deforman; en 0 % no los protege.",
    "FG_SCALE:0": "Deja la imagen al tamaño que la da el juego.",
    "FG_SCALE:1": "Agranda la imagen hasta llenar la pantalla con FSR 1, que gasta poco. El juego debe ir sin bordes y a menos resolución que la pantalla. Solo por fuera.",
    "FG_SCALE:2": "Agranda la imagen con FGNet, una red neuronal propia FP16 (MIT): más nítida en movimiento y texto/HUD. El juego debe ir sin bordes y a menos resolución que la pantalla. Solo por fuera.",
    "FG_SCALE:3": "Agranda la imagen con modo Híbrido (FGNet + acumulación temporal reutilizando el flujo óptico y la máscara de HUD): máxima nitidez y menor parpadeo/ghosting. El juego debe ir sin bordes y a menos resolución que la pantalla. Solo por fuera.",
    "FG_SCALE:4": "Escalado entero (Integer Scaling): agranda la imagen por múltiplos enteros exactos (2x, 3x…) sin difuminar píxeles. Ideal para pixel art y juegos retro, con 0 coste extra de shader. Solo por fuera.",
    "FG_SCALE:5": "Escalado Anime (2D / cel-shading): realza líneas y rellenos planos sin emborronar ni crear halos. Ideal para anime, juegos 2D y cel-shading. Solo por fuera.",
    "FG_ASPECT:0": "Mantiene la relación de aspecto original añadiendo bandas negras si hace falta. Solo por fuera con escalado activo.",
    "FG_ASPECT:1": "Llena toda la pantalla manteniendo la proporción y recortando el sobrante. Solo por fuera con escalado activo.",
    "FG_ASPECT:2": "Estira la imagen hasta ocupar toda la pantalla sin bandas negras ni recorte. Solo por fuera con escalado activo.",
    "FG_VIDEO": "Modo vídeo / anime 24 fps: prioriza un ritmo constante y suave para películas, series o anime a 23,976/24/25/30 fps (estilo SVP).",
    "FG_CURSOR_SCALE": "Captura y escala el cursor del ratón junto con la imagen al usar FG_Scale, evitando que el puntero quede desfasado. Solo por fuera.",
    "vigia": "Auto-vigía (freegeneration vigia): detecta en segundo plano juegos con perfil guardado y activa el modo externo automáticamente sin modificar Steam.",
    "FG_GPU": "Elige qué GPU calcula los cuadros por fuera (Dual-GPU offload). Automática usa la GPU principal; Secundaria o Integrada descargan la GPU del juego. Vale al volver a abrir el juego. Solo por fuera.",
    "FG_GPU:inside": "Deshabilitado con «Dentro del juego»: en modo interno siempre interpola la misma GPU del juego. Desactive «Dentro del juego» para elegir otra GPU.",
    "FG_FREESYNC": "Apaga FreeSync en la pantalla mientras se generan cuadros y lo devuelve al acabar. Pruébelo si la pantalla parpadea. Vale desde la próxima vez que se encienda. Solo por fuera.",
    "FG_SHOW_FPS": "Inicia el contador arriba a la derecha. Shift+F3 alterna FPS, entrada y salida, tiempos, gráfica, detalle técnico y oculto durante la sesión.",
    "FG_LOG": "Apunta medidas cada segundo en el registro del sistema, para buscar fallos. Déjelo apagado para jugar.",
    "FG_MANGOHUD": "Abre el juego con MangoHud, que solo cuenta los cuadros del juego y no los generados. Vale al volver a abrir el juego. Por fuera puede dar microstutter a Hz fijos.",
    "FG_INSIDE": "Genera dentro del propio juego: menos retraso. No lo use en juegos en línea o con antitrampas: podrían expulsarlo. Apagado, trabaja por fuera y no toca el juego. Vale al volver a abrir el juego.",
    "limitar": "Pone este límite de fps al juego para que cada cuadro dure lo mismo en pantalla. Vale al volver a abrir el juego.",
    "pausa": "Deja de generar o vuelve a hacerlo sin cerrar el juego. También con Ctrl+Alt+S.",
    "completa": "Abre la ventana con todos los juegos y sus ajustes. El juego sigue abierto.",
    "mas": "Calidad, retraso, escalado y lo demás de este juego.",
    "pantalla": "En qué pantalla juega: sus Hz se usan para calcular los fps que se ven y el límite aconsejado.",
    "steam": "Copia lo que hay que pegar en Steam: Propiedades del juego, Opciones de lanzamiento.",
    "actualizar": "Descarga la versión nueva de GitHub, comprueba que llegó entera, la instala y vuelve a abrir esta ventana. Los perfiles no se tocan.",
    "serie": "Borra los ajustes guardados de este juego y vuelve a los de serie.",
}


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


def binary_vdf(data):
    root = {}; stack = [root]; i = 0; n = len(data)
    while i < n:
        t = data[i]; i += 1
        if t == 8:
            if len(stack) > 1: stack.pop()
            continue
        end = data.find(b"\0", i)
        if end < 0: break
        k = data[i:end].decode(errors="replace").lower(); i = end + 1
        if t == 0: d = {}; stack[-1][k] = d; stack.append(d)
        elif t == 1:
            end = data.find(b"\0", i)
            if end < 0: break
            stack[-1][k] = data[i:end].decode(errors="replace"); i = end + 1
        elif t == 2:
            if i + 4 > n: break
            stack[-1][k] = struct.unpack_from("<I", data, i)[0]; i += 4
        else: break
    return root


def steam_games(steam):
    """{clave: (nombre, línea de lanzamiento, carpeta)}. La clave es el SteamGameId que recibe el lanzador."""
    games = {}
    folders = read_vdf(steam / "steamapps/libraryfolders.vdf").get("libraryfolders", {})
    paths = {str(steam)} | {f["path"] for f in folders.values() if isinstance(f, dict) and "path" in f}
    for path in paths:
        for f in (Path(path) / "steamapps").glob("appmanifest_*.acf"):
            app = read_vdf(f).get("appstate", {}); name = app.get("name", "")
            if name and not re.match(r"Proton|Steam Linux Runtime|Steamworks|Lossless Scaling$", name): games[app.get("appid")] = (name, "", str(f.parent / "common" / app["installdir"]) if app.get("installdir") else "")
    for user in (steam / "userdata").glob("*/config"):
        apps = read_vdf(user / "localconfig.vdf")
        for k in ("userlocalconfigstore", "software", "valve", "steam", "apps"): apps = apps.get(k, {})
        for key, app in apps.items():
            if key in games and app.get("launchoptions"): games[key] = (games[key][0], app["launchoptions"], games[key][2])
        try: data = (user / "shortcuts.vdf").read_bytes()
        except OSError: continue
        for sc in binary_vdf(data).get("shortcuts", {}).values():
            if isinstance(sc, dict) and isinstance(sc.get("appid"), int) and sc.get("appname"):
                games[str(sc["appid"] << 32 | 0x02000000)] = (sc["appname"], sc.get("launchoptions", ""), "")
    return games


def art(steam, key):
    """Imágenes del juego que Steam ya tiene en el disco. Manda la que haya elegido el usuario."""
    app = str(int(key) >> 32 or key) if key.isdigit() else ""
    found = {}
    if app:
        cache = steam / "appcache/librarycache" / app
        for kind, custom, names in (("cover", "p", ("library_600x900.jpg", "library_capsule.jpg")), ("hero", "_hero", ("library_hero.jpg",)), ("logo", "_logo", ("logo.png",))):
            files = [f for f in (steam / "userdata").glob(f"*/config/grid/{app}{custom}.*") if f.suffix in (".png", ".jpg", ".jpeg", ".webp")]
            files += [f for n in names for f in cache.rglob(n)]
            if files: found[kind] = str(files[0])
    return found


def sanitize(text):
    """Clave legible: sin barras ni espacios sobrantes."""
    return re.sub(r"\s+", " ", str(text).replace("/", " ")).strip()


def exe_key(executable, fallback):
    """El basename del ejecutable si no es genérico; si no, el nombre sanitizado."""
    stem = Path(executable).stem.strip() if executable else ""
    return stem if stem and stem.lower() not in ("unknown", "game", "launch", "start", "default") else sanitize(fallback)


def read_json(path):
    try: return json.loads(path.read_text(errors="replace"))
    except (OSError, ValueError): return None  # no está, o Heroic lo está escribiendo


def entries(data, key="installed"):
    """Las filas de un JSON de Heroic, sea dict o lista, o [] si viene roto."""
    if isinstance(data, dict): return data.get(key) or []
    return data if isinstance(data, list) else []


def cover_in(directory, *words):
    """Carátula local cuyo nombre contiene alguna de las palabras, o ""."""
    if not directory.is_dir(): return ""
    for f in directory.rglob("*"):
        if f.suffix.lower() in (".png", ".jpg", ".jpeg", ".webp") and any(w and w.lower() in f.stem.lower() for w in words): return str(f)
    return ""


def heroic_games(config_dirs=None):
    """Juegos de Heroic (GOG, Legendary/Epic y sideload). {clave: (nombre, "", carpeta, carátula)}."""
    dirs = config_dirs if config_dirs is not None else [HOME / ".config/heroic", HOME / ".var/app/com.heroicgameslauncher.hgl/config/heroic"]
    games = {}

    def add(base, key, name, where, exe=""):
        if key: games.setdefault(exe_key(exe, key), (name or key, "", where, cover_in(base / "images-cache", key, name)))

    for base in dirs:
        if not base.is_dir(): continue
        for entry in entries(read_json(base / "gog_store/installed.json")):
            if isinstance(entry, dict): add(base, entry.get("appName") or entry.get("title") or "", entry.get("title") or entry.get("appName") or "", str(entry.get("install_path") or ""))
        legendary = read_json(base / "legendaryConfig/legendary/installed.json")
        if isinstance(legendary, dict):
            for app_id, entry in legendary.items():
                if isinstance(entry, dict): add(base, entry.get("title") or app_id, entry.get("title") or app_id, str(entry.get("install_path") or ""), str(entry.get("executable") or ""))
        for entry in entries(read_json(base / "nile_config/nile/installed.json")):
            if isinstance(entry, dict): add(base, entry.get("appName") or entry.get("title") or "", entry.get("title") or entry.get("appName") or "", str(entry.get("install_path") or ""), str(entry.get("executable") or ""))
        for entry in entries(read_json(base / "sideload_apps/library.json"), "games"):
            if isinstance(entry, dict):
                install = entry.get("install") if isinstance(entry.get("install"), dict) else {}
                add(base, entry.get("app_name") or entry.get("title") or "", entry.get("title") or entry.get("app_name") or "", str(install.get("install_path") or entry.get("install_path") or ""), str(install.get("executable") or ""))
    return games


def coverart(base, slug):
    """Carátula local de Lutris en coverart/ o en la caché de banners."""
    for directory in (base / "coverart", HOME / ".cache/lutris/banners"):
        for ext in (".jpg", ".png", ".webp"):
            f = directory / f"{slug}{ext}"
            if f.is_file(): return str(f)
    return ""


def lutris_games(lutris_dir=None):
    """Juegos instalados de Lutris. {slug: (nombre, "", carpeta, carátula)}."""
    base = lutris_dir if lutris_dir is not None else HOME / ".local/share/lutris"
    db = base / "pga.db"
    games = {}
    if not db.is_file(): return games
    try:
        con = sqlite3.connect(f"file:{db}?mode=ro", uri=True)
    except sqlite3.Error:
        return games  # bloqueada o corrupta
    rows = []
    for sql in ("SELECT slug, name, directory, runner FROM games WHERE installed = 1",
                "SELECT slug, name, directory FROM games WHERE installed = 1"):
        try:
            rows = con.execute(sql).fetchall(); break
        except sqlite3.Error: continue  # alguna columna no está en esta versión
    con.close()
    for slug, name, directory, *resto in rows:
        games[str(slug)] = (name or str(slug), "", directory or "", coverart(base, str(slug)))
    return games


EMULADORES = (("cemu", "Cemu"), ("ryujinx", "Ryujinx"), ("eden", "Eden"), ("citron", "Citron"), ("yuzu", "Yuzu"),
              ("dolphin-emu", "Dolphin"), ("retroarch", "RetroArch"), ("rpcs3", "RPCS3"), ("pcsx2-qt", "PCSX2"))


def emulator_games(path_env=None):
    """Emuladores presentes en PATH. {binario: (nombre, "", "", "")}."""
    path = path_env if path_env is not None else os.environ.get("PATH", "")
    return {exe: (name, "", "", "") for exe, name in EMULADORES if shutil.which(exe, path=path)}


def contrast(a, b):
    def light(c): return sum(w * (v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4) for w, v in zip((0.2126, 0.7152, 0.0722), c.getRgbF()))
    x, y = sorted((light(a), light(b))); return (y + 0.05) / (x + 0.05)


def readable(logo, base):
    """Hay logos hechos para fondo claro: si casi todo lo que pintan se pierde sobre la ventana, mejor el nombre escrito."""
    small = QImage(logo).scaled(64, 32)
    inks = [c for x in range(small.width()) for y in range(small.height()) if (c := small.pixelColor(x, y)).alphaF() > 0.6]
    return bool(inks) and sum(contrast(c, base) < 2 for c in inks) < len(inks) * 0.65


def palette(image, name):
    """Colores de la ventana a partir del arte: el tono que más pinta, con la claridad ajustada para que se lea."""
    bins = [[0.0, 0.0] for _ in range(24)]
    small = QImage(image).scaled(48, 32) if image else QImage()
    for x in range(small.width()):
        for y in range(small.height()):
            h, s, v, _ = small.pixelColor(x, y).getHsvF()
            if s > 0.25 and v > 0.2: b = bins[int(h * 24) % 24]; b[0] += s * v; b[1] += h * s * v
    weight, total = max(bins)
    hue = min(total / weight, 1) if weight > 3 else zlib.crc32(name.encode()) % 360 / 360
    base = QColor.fromHslF(hue, 0.30, 0.075)
    accent = next(c for c in (QColor.fromHslF(hue, 0.85, l / 100) for l in range(50, 101)) if contrast(c, base) >= 6.5)
    return {"base": base, "raised": QColor.fromHslF(hue, 0.24, 0.15), "line": QColor.fromHslF(hue, 0.18, 0.40), "accent": accent,
            "text": QColor.fromHslF(hue, 0.25, 0.95), "soft": QColor.fromHslF(hue, 0.14, 0.72)}


# ---------------------------------------------------------------- perfiles

def load(key):
    try: lines = (PROFILES / key).read_text().splitlines()
    except OSError: return {}
    return {k.strip().upper(): v.strip() for k, _, v in (l.partition("=") for l in lines) if v}


@contextmanager
def profile_lock():
    PROFILES.mkdir(parents=True, exist_ok=True)
    fd = os.open(PROFILES, os.O_RDONLY | os.O_DIRECTORY)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX)
        yield
    finally:
        os.close(fd)


def save(key, values):
    PROFILES.mkdir(parents=True, exist_ok=True)
    new = PROFILES / f".{key}.nuevo"
    new.write_text("".join(f"{k}={v}\n" for k, v in values.items()))
    new.replace(PROFILES / key)


def freesync():
    """Lo que dice «freegeneration freesync» para todos los juegos."""
    return 0 if (CACHE / "freesync").exists() else 1


def vigia_running():
    """Misma identidad que vigia --status, sin lanzar procesos en el temporizador."""
    try:
        pid = int((CACHE / "vigia.pid").read_text().strip())
        if pid <= 1:
            return False
        args = Path(f"/proc/{pid}/cmdline").read_bytes().split(b"\0")
        return (len(args) == 11 and args[1] == b"-c" and b"pid_file = cache_dir" in args[2]
                and args[4] == os.fsencode(CACHE) and args[8:] == [b"0", b"run", b""])
    except (OSError, ValueError):
        return False


def normalize_gpu(value):
    """Normaliza FG_GPU sin saltos de línea; vacío vuelve a «auto»."""
    s = re.sub(r"[\r\n]+", "", str(value if value is not None else "")).strip()
    if not s: return "auto"
    low = s.lower()
    if low == "auto": return "auto"
    if low in ("igpu", "integrada"): return "igpu"
    if low in ("secundaria", "secondary", "offload"): return "secundaria"
    return s


def parse_gpus_output(text):
    """Convierte la salida de «fuera --gpus» («0: [dGPU] Nombre») en entradas del selector."""
    gpus = []
    for line in (text or "").splitlines():
        m = re.match(r"^\s*(\d+)\s*:\s*(?:\[([^\]]+)\]\s*)?(.+?)\s*$", line)
        if not m: continue
        idx, kind, name = m.group(1), (m.group(2) or "").strip(), m.group(3).strip()
        label = f"{idx} · {name} ({kind})" if kind else f"{idx} · {name}"
        gpus.append({"value": idx, "label": label})
    return gpus


def detect_gpus(fuera_bin=None, timeout=2.0):
    """Opciones fijas + GPUs concretas de «fuera --gpus» (una vez al abrir, timeout corto y fallback seguro)."""
    items = [dict(g) for g in FIXED_GPUS]
    binary = Path(fuera_bin) if fuera_bin is not None else FUERA
    if not (binary.is_file() and os.access(binary, os.X_OK)):
        return items
    try:
        r = subprocess.run([str(binary), "--gpus"], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=timeout)
    except (OSError, subprocess.SubprocessError):
        return items
    if r.returncode == 0:
        items.extend(parse_gpus_output(r.stdout))
    return items


_last_proc_scan = 0.0

def running(force=False):
    """Clave del juego abierto con freegeneration, o None."""
    global _last_proc_scan
    try:
        pid, key = (CACHE / "juego").read_text().rstrip("\n").split(" ", 1)
        if f"FREEGENERATION_JUEGO={pid}".encode() in Path(f"/proc/{int(pid)}/environ").read_bytes().split(b"\0"): return key
    except (OSError, ValueError): pass
    # Si el archivo falta o quedó viejo, busca el proceso marcado por el lanzador (máximo cada 5 s para no leer todo /proc en cada tick).
    now_t = time.monotonic()
    if not force and now_t - _last_proc_scan < 5.0: return None
    _last_proc_scan = now_t
    for proc in Path("/proc").iterdir():
        if not proc.name.isdigit(): continue
        try: env = (proc / "environ").read_bytes().split(b"\0")
        except OSError: continue
        if not any(e.startswith(b"FREEGENERATION_JUEGO=") for e in env): continue
        steam_id = None
        for e in env:
            if e.startswith(b"FREEGENERATION_CLAVE=") and (value := e.split(b"=", 1)[1]): return value.decode("utf-8", "replace")
            if e.startswith(b"SteamGameId=") and (value := e.split(b"=", 1)[1]).isdigit() and value != b"0": steam_id = value.decode()
        if steam_id: return steam_id
    return None


# ---------------------------------------------------------------- versión nueva

def numbers(version):
    """(0, 6, 1) de «v0.6.1» o «v0.6.1-3-gabc»; None si no es una versión."""
    m = re.match(r"v?(\d+)\.(\d+)\.(\d+)", version, re.ASCII)
    return tuple(map(int, m.groups())) if m else None


def fetch(url, out):
    with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "freegeneration"}), timeout=20) as r: shutil.copyfileobj(r, out)


def fetch_text(url):
    with tempfile.TemporaryFile() as f:
        fetch(url, f); f.seek(0); return f.read().decode()


def newer():
    """Etiqueta de la última versión publicada si es posterior a la instalada; si no, o sin conexión, «»."""
    try:
        mine = numbers(VERSION.read_text())
        tag = json.loads(fetch_text(LATEST))["tag_name"] if mine else ""
        return tag if re.fullmatch(r"v\d+\.\d+\.\d+", tag, re.ASCII) and numbers(tag) > mine else ""  # acaba en una dirección: nada más que números
    except (OSError, ValueError, KeyError, TypeError): return ""


def install(tag):
    """Baja la AppImage de esa versión, la comprueba y la instala en ~/.local."""
    inside = os.environ.get("APPDIR") and VERSION.is_relative_to(Path(os.environ["APPDIR"]).resolve())  # si no, APPIMAGE puede ser la de otro programa que la abrió
    try: kept = Path(os.environ["APPIMAGE"] if inside else VERSION.with_name(".appimage-path").read_text().rstrip("\n"))
    except (OSError, KeyError): kept = None
    if kept and not kept.is_file(): kept = None
    target = kept or CACHE / APPIMAGE  # la suya se sustituye: la vieja, al abrirla, volvería a instalar lo viejo
    part = target.with_name(target.name + ".part")
    target.parent.mkdir(parents=True, exist_ok=True)
    try:
        want = next((line.split()[0] for line in fetch_text(f"{FILES}{tag}/SHA256SUMS.txt").splitlines() if line.split()[1:] == [APPIMAGE]), None)
        with open(part, "w+b") as f:
            fetch(f"{FILES}{tag}/{APPIMAGE}", f); f.seek(0)
            if hashlib.sha256(f.read()).hexdigest() != want: raise ValueError("la descarga llegó dañada; pruebe otra vez")
        part.chmod(0o755)
        done = subprocess.run([part, "--instalar"], env=os.environ | {"APPIMAGE_EXTRACT_AND_RUN": "1", "FG_APPIMAGE": str(kept or "")}, capture_output=True, text=True, stdin=subprocess.DEVNULL)
        if done.returncode: raise ValueError(done.stderr.strip().splitlines()[-1] if done.stderr.strip() else "falló la instalación")
        if kept: part.replace(kept)
    finally: part.unlink(missing_ok=True)


# ---------------------------------------------------------------- lo que ve ventana.qml

def why_not(fps):
    """Lo que dejaron escrito la capa («motivo») y la versión externa («fallo») si algo no puede ser."""
    def read(name):
        try: return (CACHE / name).read_text().strip().rstrip(".")
        except OSError: return ""
    if (CACHE / "dentro").exists() or fps == "apagado": return ""
    if fps: return f"Va por fuera del juego, con algo más de retraso: {w}." if (w := read("motivo")) else ""
    return f"No está generando cuadros: {w}." if (w := read("fallo") or read("motivo")) else ""


# Porcentaje entero en el protocolo de medición, igual para Python y Vulkan.
TUNING = ("FG_PERFORMANCE", "FG_FLOW_SCALE", "FG_UI_THRESHOLD", "FG_SHARPEN")
PRESETS = {"Calidad": (0, 75, 65, 20), "Equilibrado": (0, 50, 55, 10),
           "Rendimiento": (1, 35, 50, 0)}
CUSTOM = "Personalizado"


def tuning(p):
    return (p["FG_PERFORMANCE"], *(round(p[k] * 100) for k in TUNING[1:]))


def preset_name(values):
    return next((k for k, v in PRESETS.items() if v == values), CUSTOM)


@lru_cache(maxsize=8)
def gpu_path(vendor, device):
    matches = []
    for card in Path("/sys/class/drm").glob("card[0-9]*/device"):
        try:
            if (int((card / "vendor").read_text(), 16), int((card / "device").read_text(), 16)) == (vendor, device):
                matches.append(card / "gpu_busy_percent")
        except (ValueError, OSError): pass
    return matches[0] if len(matches) == 1 else None


def sample(key):
    try:
        pid, current = (CACHE / "juego").read_text().rstrip().split(" ", 1)
        data = json.loads((CACHE / "ritmo").read_text())
        if current != key or int(pid) != data["pid"] or not 0 <= time.monotonic_ns() - data["stamp"] < 2_500_000_000:
            return None
        if len(data["mode"]) != 10 or len(data["profile"]) != 4 or not 0 < len(data["us"]) <= 512: return None
        fields = ("vendor", "device", "hz", "input", "output", "latency", "mean", "gaps", "lost", "omitted", "timeouts")
        if not all(type(n) is int for n in [*(data[k] for k in fields), *data["mode"], *data["profile"], *data["us"]]): return None
        if min(data["hz"], data["input"], data["output"], data["mean"]) <= 0: return None
        return data
    except (OSError, KeyError, TypeError, ValueError): return None


class Measurements:
    """Comparaciones de esta sesión, separadas por juego, modo, salida y GPU."""
    def __init__(self):
        self.groups = {}
        self.latest = {}
        self.last = self.group = self.current = None
        self.series = []
        self.snapshots = {}

    def add(self, key, d):
        group = (key, d["pid"], d["device"], d["hz"], *d["mode"])
        profile = tuple(d["profile"])
        self.latest[key] = group
        if (group, profile) != (self.group, self.current):
            self.series = []
            self.group, self.current = group, profile
            self.last = d["stamp"]  # no atribuir un segundo mixto al nuevo perfil
        fps = d["output"] / 100
        latency = d["latency"] / 1000
        bucket = self.groups.setdefault(group, {}).setdefault(profile, [])
        if d["stamp"] > self.last:
            self.last = d["stamp"]
            point = (fps, d["input"] / 100, latency, d["gaps"], abs(fps - d["hz"]) <= 0.5 and not (d["gaps"] or d["lost"] or d["timeouts"]))
            self.series = (self.series + [point])[-60:]
            bucket.append(point)
            del bucket[:-60]
        busy = "—"
        gpu = gpu_path(d["vendor"], d["device"])
        if gpu:
            try:
                v = int(gpu.read_text())
                if 0 <= v <= 100: busy = f"{v} %"
            except (OSError, ValueError): pass
        self.snapshots[key] = dict(hz=d["hz"], gpu=busy, measured=f'{d["input"]/100:.1f} → {fps:.1f}',
                    interval=f'{d["mean"]/1000:.2f}', latency=f"{latency:.2f}" if latency >= 0 else "—",
                    stability=f"{100*sum(p[4] for p in self.series)/len(self.series):.0f} %" if self.series else "—",
                    source=d["mode"][:2], baseFps=sum(p[1] for p in self.series) / max(1, len(self.series)),
                    count=len(self.series), frames=[v/1000 for v in d["us"]], gaps=d["gaps"],
                    lost=d["lost"], omitted=d["omitted"], timeouts=d["timeouts"], rows=self.rows())
        return self.snapshots[key]

    def rows(self, group=None):
        rows = []
        for profile, data in self.groups.get(group or self.group, {}).items():
            if not data: continue
            fps, base, lat, gaps, stable = zip(*data)
            n = len(data)
            valid = [v for v in lat if v >= 0]
            name = preset_name(profile)
            if name == CUSTOM: name = f"Manual · {profile[1]}% · {'eco' if profile[0] else 'normal'} · {profile[2]}/{profile[3]}"
            rows.append(dict(name=name, n=n, fps=sum(fps)/n, base=sum(base)/n, gaps=sum(gaps)/n,
                             latency=sum(valid)/len(valid) if valid else -1, stable=100*sum(stable)/n))
        return rows

    def best(self, group=None):
        ready = [r for r in self.rows(group) if r["n"] >= 10 and r["name"] in PRESETS and r["latency"] >= 0]
        if len(ready) < 2: return None
        return max(ready, key=lambda r: (r["stable"], -r["gaps"], round(r["fps"], 1), -r["latency"]))["name"]


class Backend(QObject):
    changed = pyqtSignal()  # perfil o juego elegido
    gpusChanged = pyqtSignal()
    vigiaChanged = pyqtSignal()
    listed = pyqtSignal()
    told = pyqtSignal()     # mensaje y estado del juego abierto
    found = pyqtSignal(str) # versión nueva; llega de otro hilo
    updated = pyqtSignal(str)  # por qué no se pudo actualizar, o «»; llega de otro hilo

    def __init__(self, steam=HOME / ".local/share/Steam", extra=True, screens=None, hud=False, gpus=None):
        super().__init__()
        self.key, self.p, self._message, self._live, self._hz, self._window_hz, self._selected_screen, self.index = "", {}, "", {}, 0, 0, 0, -1
        self._paused, self._log_touched, self._custom_gpu = False, False, ""
        self._vigia = vigia_running()
        self.measurements = Measurements()
        self._manual = {}
        self._new, self._updating = "", False
        self.found.connect(self.offer); self.updated.connect(self.finish)
        if not hud and VERSION.exists(): threading.Thread(target=lambda: self.found.emit(newer()), daemon=True).start()
        games = steam_games(steam)
        self.lines = {k: line for k, (_, line, _) in games.items()}
        self.dirs = {k: where for k, (_, _, where) in games.items()}
        self.sources = {k: "steam" for k in games}
        names = {k: name for k, (name, _, _) in games.items()}
        covers = {}
        in_temp = Path(steam).resolve().is_relative_to(tempfile.gettempdir())
        if extra and not in_temp:  # en una carpeta temporal de pruebas no se listan los emuladores del host
            for source, found in (("heroic", heroic_games()), ("lutris", lutris_games()), ("emulador", emulator_games())):
                for k, (name, _, where, cover) in found.items():
                    if k in names: continue  # ya está, como en un perfil
                    names[k] = name; self.sources[k] = source
                    if where: self.dirs[k] = where
                    if cover: covers[k] = cover
        if gpus is not None: self._gpus = [dict(g) for g in gpus]
        elif extra and not in_temp: self._gpus = detect_gpus()
        else: self._gpus = [dict(g) for g in FIXED_GPUS]
        if PROFILES.is_dir():
            for f in PROFILES.iterdir():
                if not f.name.startswith("."): names.setdefault(f.name, f.name); self.sources.setdefault(f.name, "perfil")
        now = running(force=True)
        self._games = []
        for key, name in sorted(names.items(), key=lambda g: (g[0] != now, g[1].lower())):
            files = art(steam, key)
            if key in covers and "cover" not in files: files["cover"] = covers[key]
            name = re.sub(r"(?i)\.exe$", "", name)
            urls = {k: QUrl.fromLocalFile(files[k]).toString() if k in files else "" for k in ("cover", "hero", "logo")}
            self._games.append({"key": key, "name": name, "file": files.get("hero") or files.get("cover"), "source": self.sources.get(key, "steam"), **urls})
        self._screens = [{"name": "", "hz": 0, "label": "Automática (ventana)"}] if screens is None else [dict(s) for s in screens]
        if screens is None:
            for scr in QGuiApplication.screens():
                self._screens.append({"name": scr.name(), "w": round(scr.size().width() * scr.devicePixelRatio()),
                                      "h": round(scr.size().height() * scr.devicePixelRatio()), "hz": round(scr.refreshRate()), "label": f"{scr.name()} · {round(scr.refreshRate())} Hz"})
        self.timer = QTimer(self, singleShot=True, interval=300); self.timer.timeout.connect(self.store)
        self.watch = QTimer(self, interval=1000); self.watch.timeout.connect(self.look); self.watch.start()
        self.quiet = QTimer(self, singleShot=True, interval=7000); self.quiet.timeout.connect(lambda: self.say(""))
        if self._games and not (hud and not now): self.pick(0)
        self.look()

    def say(self, text):
        self._message = text; self.told.emit()
        if text: self.quiet.start()

    def offer(self, tag): self._new = tag; self.told.emit()

    @pyqtSlot()
    def update(self):
        if self._updating: return
        if running(force=True): self.say("Cierre el juego antes de actualizar."); return
        self.flush(); self._updating = True; self.told.emit()
        def work():
            try: install(self._new); why = ""
            except Exception as e: why = str(e) or type(e).__name__
            self.updated.emit(why)
        threading.Thread(target=work, daemon=True).start()

    def finish(self, why):
        self._updating = False
        if why: self.say(f"No se pudo actualizar: {why}."); return
        self._new = ""; self.told.emit()
        subprocess.Popen([COMMAND, "ventana"], start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)  # la nueva cierra esta

    @pyqtProperty(str, notify=changed)
    def preset(self): return preset_name(tuning(self.p)) if self.p else CUSTOM

    def remember_manual(self):
        values = tuning(self.p)
        self._manual[self.key] = values
        path = CACHE / "manual" / hashlib.sha256(self.key.encode()).hexdigest()
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            tmp = path.with_suffix(f".{os.getpid()}")
            tmp.write_text(json.dumps(values))
            tmp.replace(path)
        except OSError: pass  # la copia en memoria sigue disponible

    def manual(self):
        path = CACHE / "manual" / hashlib.sha256(self.key.encode()).hexdigest()
        try:
            values = json.loads(path.read_text())
            if (isinstance(values, list) and len(values) == 4 and all(type(v) is int and 0 <= v <= 100 for v in values)
                    and values[0] <= 1 and values[1] >= 25): return tuple(values)
        except (OSError, ValueError): pass
        return self._manual.get(self.key)

    @pyqtSlot(str)
    def choose(self, name):
        if not self.key: return
        if not self.timer.isActive() and load(self.key) != self._disk: self.read()
        if self.preset == CUSTOM: self.remember_manual()
        values = PRESETS.get(name) if name != CUSTOM else self.manual()
        if not values:
            self.say("Ajuste los deslizadores para crear su perfil personalizado.")
            return
        for k, v in zip(TUNING, values): self.set(k, v if k == TUNING[0] else v / 100)
        self.flush()

    @pyqtSlot()
    def calibrate(self):
        self.look()
        group = self.measurements.latest.get(self.key)
        best = self.measurements.best(group) if group else None
        if not best:
            self.say("Mida al menos 10 muestras por perfil con dos perfiles distintos en el mismo modo.")
            return
        self.choose(best)
        if self.preset == best and not self.message.startswith("No se pudo"):
            self.say(f"Mejor ritmo medido en esta sesión · {best}")

    def _refresh_vigia(self):
        active = vigia_running()
        if active != self._vigia:
            self._vigia = active
            self.vigiaChanged.emit()
            if active and self._message == "Iniciando auto-vigía…":
                self.say("Auto-vigía activado.")

    def look(self):
        self._refresh_vigia()
        if self.key and not self.timer.isActive() and load(self.key) != self._disk: self.read()
        key = running(); fps = ""
        if key:
            try:
                path = CACHE / "fps"
                if time.time() - path.stat().st_mtime < 4: fps = path.read_text().strip()
            except OSError: pass
        live = {"key": key or "", "fps": fps, "why": why_not(fps) if key else ""}
        paused = (CACHE / "parado").exists() or (bool(key) and fps == "apagado")
        data = sample(key) if key and not paused and not (CACHE / "dentro").exists() else None
        if data: live.update(self.measurements.add(key, data))
        if live != self._live or paused != self._paused:
            self._live, self._paused = live, paused
            self.told.emit()

    @pyqtSlot(int)
    def pick(self, i):
        self.flush()  # lo último del juego anterior
        g = self._games[i]
        if "colors" not in g:
            g["colors"] = palette(g["file"], g["name"])
            if g["logo"] and not readable(QUrl(g["logo"]).toLocalFile(), g["colors"]["base"]): g["logo"] = ""
        if "seen" not in g:  # limpio, anticheat o desconocido: el mismo examen que al abrir el juego; solo para avisar
            g["seen"] = subprocess.run([COMMAND, "anticheat", self.dirs.get(g["key"], ""), g["key"]], capture_output=True, text=True).stdout.strip() if Path(COMMAND).exists() else ""
        self.key, self.index, self.seen = g["key"], i, g["seen"]
        self.read()

    def read(self, notify=True):
        self._disk = p = load(self.key)
        aliases = {"true": 1, "false": 0, "solo": 1, "no": 0, "rapido": 1, "rápido": 1, "calidad": 2, "fgnet": 2, "maximo": 3, "máximo": 3, "hibrido": 3, "híbrido": 3, "entero": 4, "integer": 4, "anime": 5, "2d": 5, "mantener": 0, "keep": 0, "llenar": 1, "fill": 1, "estirar": 2, "stretch": 2}
        def number(name, default, low, high, words=()):
            raw = p.get(name)
            if raw is None: return default
            s = raw.strip().lower().replace(",", ".")
            if s in words: return aliases[s]
            try: return min(max(float(s), low), high)
            except ValueError: return default  # escrito a mano: «auto» o una errata
        self.p = {"FG_INSIDE": int(number("FG_INSIDE", 0, 0, 1, ("true", "false", "solo"))), "FG_MULTIPLIER": int(number("FG_MULTIPLIER", 2, 1, 6)),
                  "FG_FPS_LIMIT": int(number("FG_FPS_LIMIT", 0, 0, 1000)), "FG_ADAPTIVE": int(number("FG_ADAPTIVE", 0, 0, 2, ("true", "false"))),
                  "FG_TARGET_FPS": int(number("FG_TARGET_FPS", 0, 0, 1000)), "FG_PERFORMANCE": int(number("FG_PERFORMANCE", 0, 0, 1, ("true", "false"))),
                  "FG_SMOOTH": int(number("FG_SMOOTH", 0, 0, 1, ("true", "false"))), "FG_LOW_LATENCY": int(number("FG_LOW_LATENCY", 0, 0, 1, ("true", "false"))),
                  "FG_EXTRAPOLATE": int(number("FG_EXTRAPOLATE", 0, 0, 1, ("true", "false"))),
                  "FG_BALANCE": int(number("FG_BALANCE", 0, 0, 2, ("true", "false"))),
                  "FG_VIDEO": int(number("FG_VIDEO", 0, 0, 1, ("true", "false"))),
                  "FG_FLOW_SCALE": number("FG_FLOW_SCALE", 0.5, 0.25, 1), "FG_UI_THRESHOLD": number("FG_UI_THRESHOLD", 0.5, 0, 1), "FG_SHARPEN": round(number("FG_SHARPEN", 0.0, 0, 1), 2),
                  "FG_SCALE": int(number("FG_SCALE", 0, 0, 5, ("no", "rapido", "rápido", "calidad", "fgnet", "maximo", "máximo", "hibrido", "híbrido", "entero", "integer", "anime", "2d"))),
                  "FG_ASPECT": int(number("FG_ASPECT", 0, 0, 2, ("mantener", "keep", "llenar", "fill", "estirar", "stretch"))),
                  "FG_CURSOR_SCALE": int(number("FG_CURSOR_SCALE", 1, 0, 1, ("true", "false"))),
                  "FG_GPU": normalize_gpu(p.get("FG_GPU")),
                  "FG_MANGOHUD": int(number("FG_MANGOHUD", 0, 0, 1, ("true", "false"))), "FG_FREESYNC": int(number("FG_FREESYNC", freesync(), 0, 1, ("true", "false"))),
                  "FG_LOG": int(number("FG_LOG", 0, 0, 1, ("true", "false")))}
        self._fps = self.p["FG_MANGOHUD"]  # sin tocarlo va con MangoHud, que también se enciende con MANGOHUD=1 en Steam: con el juego abierto manda lo que puso el lanzador
        if running() == self.key:
            try: self._fps = int("FG_SHOW_FPS=1" in (CACHE / "ajustes").read_text().split())
            except OSError: pass
        self.p["FG_SHOW_FPS"] = int(number("FG_SHOW_FPS", self._fps, 0, 1, ("true", "false")))
        if self.p["FG_EXTRAPOLATE"]: self.p["FG_SMOOTH"] = 0 # el motor ignora Suavizar con Extrapolación
        self._log_touched = False
        self._baseline = self.p.copy()
        self._sync_custom_gpu()
        if notify: self.changed.emit()

    def _sync_custom_gpu(self):
        cur = self.p.get("FG_GPU", "auto")
        custom = cur if cur and not any(g["value"] == cur for g in self._gpus) else ""
        if custom != self._custom_gpu:
            self._custom_gpu = custom
            self.gpusChanged.emit()

    @pyqtSlot(str)
    def setGpu(self, value):
        self.set("FG_GPU", value)

    @pyqtSlot(str, float)
    def set(self, name, value):
        if not self.key: return
        if name == "FG_GPU": value = normalize_gpu(value)
        elif name in ("FG_FLOW_SCALE", "FG_UI_THRESHOLD", "FG_SHARPEN"): value = round(float(value), 2)
        else:
            value = int(value)
            if name == "FG_SCALE": value = min(max(value, 0), 5)
            elif name in ("FG_ASPECT", "FG_BALANCE"): value = min(max(value, 0), 2)
            elif name in ("FG_VIDEO", "FG_CURSOR_SCALE"): value = min(max(value, 0), 1)
        if name == "FG_SMOOTH" and value and self.p.get("FG_EXTRAPOLATE"): return  # Extrapolación la anula
        if self.p.get(name, value) == value:
            if name == "FG_EXTRAPOLATE" and value and self.p.get("FG_SMOOTH"):
                self.p["FG_SMOOTH"] = 0; self.changed.emit(); self.timer.start()
            return  # sin juegos en la lista no hay nada que guardar
        self.p[name] = value
        if name == "FG_EXTRAPOLATE" and value: self.p["FG_SMOOTH"] = 0
        if name == "FG_MANGOHUD" and "FG_SHOW_FPS" not in load(self.key): self.p["FG_SHOW_FPS"] = self._fps = value
        if name == "FG_LOG": self._log_touched = True
        self.changed.emit(); self.timer.start()
        if name == "FG_GPU": self._sync_custom_gpu()

    @pyqtSlot(result="QVariantMap")
    def recommendation(self):
        self._proposal = None
        data = self.measurements.snapshots.get(self.key, {})
        if data.get("count", 0) < 10 or data["baseFps"] <= 0 or data["hz"] <= 0:
            return dict(reason="Se necesitan 10 muestras del juego con FPS y frecuencia válidos.", ready=False)
        if self.p["FG_EXTRAPOLATE"]:
            return dict(reason="La recomendación requiere desactivar la extrapolación.", ready=False)
        try:
            from auto_perfil import recommend_profile
        except ImportError:
            return dict(reason="Falta el módulo auto_perfil en la instalación.", ready=False)
        screens = self._screens[1:]
        if self._selected_screen:
            screens = self._screens[self._selected_screen:self._selected_screen + 1]
        screen = screens[0] if len(screens) == 1 and not self.p["FG_INSIDE"] else {}
        gpu = next((g["label"] for g in self._gpus if g["value"] == self.p["FG_GPU"]), "")
        if self.p["FG_GPU"] == "auto":
            devices = [g["label"] for g in self._gpus if g["value"].isdigit()]
            gpu = devices[0] if len(devices) == 1 else ""
        # Respetar el escalador elegido y evitar suponer la GPU en equipos híbridos.
        if self.p["FG_SCALE"] or not gpu: screen = {}
        target = min(self.p["FG_TARGET_FPS"] or data["hz"], data["hz"])
        result = recommend_profile(*data["source"], screen.get("w", 0), screen.get("h", 0),
                                   target, data["baseFps"], gpu, bool(self.p["FG_VIDEO"]), current=self.p)
        if result["settings"].get("FG_ADAPTIVE") and self.p["FG_TARGET_FPS"] > target:
            result["settings"]["FG_TARGET_FPS"] = target
        changes = {k: v for k, v in result["settings"].items() if k in self.p and self.p[k] != v}
        if not changes:
            return dict(reason=result["reason"] + ". El perfil ya coincide.", ready=False)
        self._proposal = (self.key, self.p.copy(), changes)
        detail = "\n".join(f"{k}   {self.p[k]} → {v}" for k, v in changes.items())
        return dict(reason=result["reason"] + "\n\n" + detail, ready=True)

    @pyqtSlot()
    def applyRecommendation(self):
        proposal, self._proposal = getattr(self, "_proposal", None), None
        if not proposal or proposal[:2] != (self.key, self.p):
            self.say("El perfil cambió. Vuelve a pedir la recomendación.")
            return
        for k, v in proposal[2].items():
            self.set(k, v)
        self.flush()

    def values(self): return {k: "auto" if k == "FG_TARGET_FPS" and not v else str(v) for k, v in self.p.items()}

    def flush(self):
        if self.timer.isActive(): self.timer.stop(); self.store()

    def store(self):
        self.timer.stop()
        if not self.key: return
        try:
            with profile_lock(): self._store()
        except OSError as e: self.say(f"No se pudo guardar: {e}")

    def _store(self):
        old = load(self.key)
        if old != self._disk:
            # La otra ventana pudo guardar durante los 300 ms de espera.
            dirty = {k: v for k, v in self.p.items() if v != self._baseline[k]}
            log = self._log_touched
            self.read(notify=False)
            self.p.update(dirty)
            self._log_touched = log
            if self.p["FG_EXTRAPOLATE"]: self.p["FG_SMOOTH"] = 0
        new = self.values()
        if "FG_BALANCE" not in old and not self.p["FG_BALANCE"]: del new["FG_BALANCE"]
        if old.get("FG_INSIDE", "").strip().lower() == "solo" and self.p["FG_INSIDE"] == 1: new["FG_INSIDE"] = "solo"  # conserva «solo» salvo si se apaga
        if "FG_FREESYNC" not in old and self.p["FG_FREESYNC"] == freesync(): del new["FG_FREESYNC"]  # sin tocarlo, sigue al ajuste general
        if "FG_SHOW_FPS" not in old and self.p["FG_SHOW_FPS"] == self._fps: del new["FG_SHOW_FPS"]
        if "FG_SHARPEN" not in old and not self.p["FG_SHARPEN"]: del new["FG_SHARPEN"]  # apagado y sin tocar: el perfil no se llena de claves nuevas
        if not self._log_touched:
            if "FG_LOG" in old: new["FG_LOG"] = old["FG_LOG"]
            else: new.pop("FG_LOG", None)
        save(self.key, old | new)
        self._disk = old | new
        before, self._baseline = self._baseline, self.p.copy()
        self._log_touched = False
        self.changed.emit()
        self.apply("Guardado", before)

    def reopen(self, before):
        """Lo que cambió desde «before» y el juego abierto no toma hasta volver a abrirlo."""
        new = {k for k, v in self.p.items() if v != before.get(k)}
        if "FG_INSIDE" in new: return f"Cierre y vuelva a abrir el juego para pasar a {'dentro' if self.p['FG_INSIDE'] else 'por fuera'}."
        what = [name for k, name in (("FG_MANGOHUD", "MangoHud"), ("FG_GPU", "la GPU para interpolar")) if k in new]
        if "FG_FPS_LIMIT" in new and not self.p["FG_INSIDE"]: what.append("el límite por fuera")
        return f"Al volver a abrir el juego cambia: {', '.join(what)}." if what else ""

    def apply(self, done, before):
        if running() != self.key: self.say(f"{done}. Vale al abrir el juego."); return
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith("FG_")}
        send = {k: v for k, v in self.values().items() if k not in ONLY_AT_START}
        if not self.p["FG_SHARPEN"]:
            try: live = (CACHE / "ajustes").read_text()
            except OSError: live = ""
            if "FG_SHARPEN=" not in live: send.pop("FG_SHARPEN", None)
        r = subprocess.run([COMMAND], env=env | send, capture_output=True, text=True)
        late = self.reopen(before)
        self.say((f"{done}. {late}" if late else f"{done} y aplicado.") if r.returncode == 0
                 else f"{done}, pero no se aplicó al juego abierto: {r.stderr.strip()}")

    @pyqtSlot()
    def forget(self):
        self.timer.stop()
        try:
            with profile_lock():
                (PROFILES / self.key).unlink(missing_ok=True)
                before = self.p; self.read(); self.apply("Ajustes de serie", before)
        except OSError as e: self.say(f"No se pudo borrar: {e}"); return

    @pyqtSlot()
    def copy(self):
        QGuiApplication.clipboard().setText(LINE)
        self.say("Línea copiada. Péguela en Steam: Propiedades del juego, Opciones de lanzamiento.")

    @pyqtSlot()
    def togglePause(self):
        flag = CACHE / "parado"
        if (CACHE / "dentro").exists():
            try:
                if flag.exists():
                    flag.unlink(missing_ok=True)
                    self._paused = False
                    self.say("Interpolación reanudada.")
                else:
                    CACHE.mkdir(parents=True, exist_ok=True)
                    flag.touch()
                    self._paused = True
                    self.say("Interpolación pausada.")
            except OSError as e:
                self.say(f"No se pudo alternar pausa: {e}")
                return
            self.told.emit()
            return
        if not running():
            self.say("No hay ningún juego abierto con freegeneration.")
            return
        want_pause = not self._paused
        try:
            if want_pause:
                CACHE.mkdir(parents=True, exist_ok=True)
                flag.touch()
            else:
                flag.unlink(missing_ok=True)
        except OSError as e:
            self.say(f"No se pudo alternar pausa: {e}")
            return
        env = {k: v for k, v in os.environ.items() if not k.upper().startswith("FG_")}
        overrides = {"FG_MULTIPLIER": "1", "FG_ADAPTIVE": "0"} if want_pause else {k: v for k, v in self.values().items() if k not in ONLY_AT_START}
        if Path(COMMAND).exists():
            r = subprocess.run([COMMAND], env=env | overrides, capture_output=True, text=True)
            if r.returncode != 0:
                self.say(f"No se pudo alternar pausa: {r.stderr.strip()}")
                return
        self._paused = want_pause
        self.say("Interpolación pausada." if want_pause else "Interpolación reanudada.")
        self.told.emit()

    @pyqtSlot()
    def toggleVigia(self):
        before = self._vigia
        self._refresh_vigia()
        if before != self._vigia:
            return  # cambió fuera de la ventana: no ejecutar la acción contraria al clic
        if self._vigia:
            try:
                r = subprocess.run([COMMAND, "vigia", "--stop"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
            except OSError as e:
                self.say(f"No se pudo detener el auto-vigía: {e}")
                self._refresh_vigia()
                return
            if r.returncode != 0:
                err = r.stderr.strip() or r.stdout.strip() or f"código {r.returncode}"
                self.say(f"No se pudo detener el auto-vigía: {err}")
                self._refresh_vigia()
                return
            self._refresh_vigia()
            self.say("Auto-vigía sigue activo." if self._vigia else "Auto-vigía detenido.")
        else:
            try:
                subprocess.Popen([COMMAND, "vigia"], start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            except OSError as e:
                self.say(f"No se pudo iniciar el auto-vigía: {e}")
                self._refresh_vigia()
                return
            self._refresh_vigia()
            self.say("Auto-vigía activado." if self._vigia else "Iniciando auto-vigía…")

    @pyqtSlot()
    def openFull(self):
        self.flush()
        script = str(Path(__file__).resolve())
        subprocess.Popen([sys.executable, script], start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        QGuiApplication.quit()

    @pyqtProperty("QVariantList", notify=listed)
    def games(self): return [{k: g[k] for k in ("key", "name", "cover", "source")} | {"position": i} for i, g in enumerate(self._games)]

    @pyqtProperty("QVariantMap", notify=changed)
    def game(self):
        if not self._games or self.index < 0: return {"key": "", "name": "", "cover": "", "hero": "", "logo": "", "source": "", "colors": palette(None, "freegeneration"), "saved": False}
        g = self._games[self.index]
        return {k: g[k] for k in ("key", "name", "cover", "hero", "logo", "colors", "source")} | {"saved": (PROFILES / self.key).is_file()}

    @pyqtProperty("QVariantMap", notify=changed)
    def profile(self): return self.p

    @pyqtProperty(str, notify=changed)
    def why(self):
        """Qué arriesga el interruptor de ir dentro."""
        if not self.p: return ""
        if self.seen == "anticheat": return "Al reabrir el juego. " + ("Cuidado: trae anticheat y puede costarle la cuenta." if self.p["FG_INSIDE"] else "Trae anticheat: déjelo apagado.")
        return "Al reabrir el juego. Menos retraso. No lo use en juegos en línea: puede costarle la cuenta."

    @pyqtProperty("QVariantMap", notify=told)
    def live(self): return self._live

    @pyqtSlot(str, result="QVariantMap")
    def snapshot(self, key): return self.measurements.snapshots.get(key, {})

    @pyqtProperty(bool, notify=told)
    def paused(self): return self._paused

    @pyqtProperty(str, notify=told)
    def message(self): return self._message

    @pyqtProperty(str, notify=told)
    def newVersion(self): return self._new

    @pyqtProperty(bool, notify=told)
    def updating(self): return self._updating

    @pyqtProperty(bool, notify=vigiaChanged)
    def vigiaRunning(self): return self._vigia

    @pyqtProperty("QVariantList", notify=gpusChanged)
    def gpus(self):
        items = list(self._gpus)
        if self._custom_gpu:
            items.append({"value": self._custom_gpu, "label": f"Personalizada ({self._custom_gpu})"})
        return items

    @pyqtProperty("QVariantList", notify=changed)
    def screens(self): return self._screens

    @pyqtProperty(int, notify=changed)
    def selectedScreen(self): return self._selected_screen

    @pyqtSlot(int)
    def selectScreen(self, index):
        self._selected_screen = index
        hz = self._screens[index]["hz"] if 0 < index < len(self._screens) else self._window_hz
        self._hz = hz; self.changed.emit()  # la pantalla elegida manda sobre el Hz de la ventana

    @pyqtSlot(float)
    def setScreenHz(self, hz):
        hz = round(hz) if hz > 0 else 0
        self._window_hz = hz
        if self._selected_screen == 0 and hz != self._hz: self._hz = hz; self.changed.emit()

    @pyqtProperty("QVariantMap", notify=changed)
    def rate(self):
        """Fps del juego y en pantalla. real = 0 si no se pueden saber de antemano."""
        if not self.p: return {"real": 0, "shown": 0, "text": "", "advice": 0, "free": False, "note": ""}
        inside, m, real = self.p["FG_INSIDE"], 2 if self.p["FG_ADAPTIVE"] else self.p["FG_MULTIPLIER"], self.p["FG_FPS_LIMIT"]
        free = not real and (m == 1 or not inside and (not self.p["FG_MANGOHUD"] or self.p["FG_ADAPTIVE"] == 2))  # nadie pone el límite automático
        scr = QGuiApplication.primaryScreen()
        hz = self._hz or (round(scr.refreshRate()) if scr else 0)
        text = note = ""; advice = 0
        if self.p["FG_ADAPTIVE"]: real, text = 0, f"Usted ve hasta {min(self.p['FG_TARGET_FPS'] or hz, hz)}"
        elif not real and m == 1: text = "Sin generar cuadros"
        elif not real and inside: real = int(hz * 0.995 / m)  # como layer.cpp
        elif not real and self.p["FG_MANGOHUD"]: real = hz // m
        elif not real: text, advice = "El juego va sin límite", hz // m
        if real * m > hz > 0:  # la pantalla no enseña más; por dentro y sin suavizar, además, el juego espera a que salgan todos
            slow = inside and not self.p["FG_SMOOTH"] and real > hz // m
            note = f"Su pantalla es de {hz} Hz" + (f": {m}x frena el juego" if slow and m > 1 else "")
            if slow: real = hz // m
        return {"real": real, "shown": min(real * m, hz) if hz > 0 else real * m, "text": text, "advice": advice, "free": free, "note": note}

    @pyqtProperty("QVariantMap", notify=changed)
    def steam(self):
        line = self.lines.get(self.key)
        if line is None:
            source = self.sources.get(self.key, "")
            if source == "heroic": return {"ok": True, "text": "Heroic: ajuste del juego → Avanzado → Wrapper, y ponga ~/.local/bin/freegeneration."}
            if source == "lutris": return {"ok": True, "text": "Lutris: prefijo de comando, y ponga ~/.local/bin/freegeneration."}
            if source == "emulador": return {"ok": True, "text": f"Emulador: ábralo con ~/.local/bin/freegeneration {self.key}."}
            return {"ok": True, "text": "No es de Steam: ábralo con «freegeneration» delante."}
        own = re.findall(r"(?i)\b(FG_\w+|MANGOHUD(?:_CONFIG)?)=", line)
        if not re.search(r"(freegeneration|interpolador)\b", line): return {"ok": False, "text": "Falta la línea de freegeneration en las opciones de lanzamiento de Steam."}
        if own: return {"ok": False, "text": f"Su línea de Steam ya fija {', '.join(own)}, y eso manda sobre esta ventana."}
        return {"ok": True, "text": "Steam ya abre este juego con freegeneration."}


def single(name, replace=False):
    """Una sola instancia. Si ya hay otra le envía SIGTERM y devuelve None; con replace, espera a que guarde y se cierre, y ocupa su sitio."""
    base = Path(os.environ.get("XDG_RUNTIME_DIR") or "/tmp")
    path = base / f"freegeneration-{name}.pid"
    fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        try:
            pid = int(os.read(fd, 32).decode(errors="ignore").strip())
            if pid > 1 and pid != os.getpid():
                os.kill(pid, signal.SIGTERM)
        except (OSError, ValueError):
            pass
        for _ in range(60 if replace else 0):
            time.sleep(0.05)
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                pass
        else:
            os.close(fd)
            return None
    os.ftruncate(fd, 0)
    os.lseek(fd, 0, os.SEEK_SET)
    os.write(fd, f"{os.getpid()}\n".encode())
    return fd


def controller_action(win, button):
    # SDL2 usa la disposición A/B, hombros y cruceta incluso con mandos distintos.
    from PyQt6.QtCore import QEvent, Qt
    from PyQt6.QtGui import QKeyEvent
    if not win.isActive(): return
    if button in (9, 10):
        win.setProperty("page", (win.property("page") + (1 if button == 10 else -1)) % 3)
        return
    if button == 1:
        win.close()
        return
    key = {0: Qt.Key.Key_Space, 11: Qt.Key.Key_Backtab, 12: Qt.Key.Key_Tab,
           13: Qt.Key.Key_Left, 14: Qt.Key.Key_Right}.get(button)
    if key is None: return
    for kind in (QEvent.Type.KeyPress, QEvent.Type.KeyRelease):
        QGuiApplication.sendEvent(win, QKeyEvent(kind, key, Qt.KeyboardModifier.NoModifier))


def controller(win):
    """Solo en el HUD activo. Sin capturar dispositivos ni enviar teclas al juego."""
    import ctypes as ct
    try:
        sdl = ct.CDLL("libSDL2-2.0.so.0")
        sdl.SDL_GameControllerOpen.restype = ct.c_void_p
        sdl.SDL_GameControllerGetButton.argtypes = [ct.c_void_p, ct.c_int]
        sdl.SDL_GameControllerGetAttached.argtypes = sdl.SDL_GameControllerClose.argtypes = [ct.c_void_p]
        if sdl.SDL_InitSubSystem(0x2000) != 0: return
    except (OSError, AttributeError): return
    sdl.SDL_GameControllerEventState(0)
    sdl.SDL_JoystickEventState(0)
    pad, last = None, None
    timer = QTimer(win)
    def release():
        nonlocal pad, last
        if pad: sdl.SDL_GameControllerClose(pad)
        pad, last = None, None
    def poll():
        nonlocal pad, last
        if not win.isActive():
            release()
            timer.setInterval(500)
            return
        sdl.SDL_GameControllerUpdate()
        if pad and not sdl.SDL_GameControllerGetAttached(pad): release()
        if not pad:
            for i in range(sdl.SDL_NumJoysticks()):
                if sdl.SDL_IsGameController(i):
                    pad = sdl.SDL_GameControllerOpen(i)
                    if pad: break
            timer.setInterval(32 if pad else 1000)
        if not pad: return
        down = {k for k in (0, 1, 9, 10, 11, 12, 13, 14) if sdl.SDL_GameControllerGetButton(pad, k)}
        if last is not None:
            for k in sorted(down - last): controller_action(win, k)
        last = down
    timer.timeout.connect(poll)
    timer.start(100)
    def close():
        release()
        sdl.SDL_QuitSubSystem(0x2000)
    win.destroyed.connect(close)


def show(backend, hud=False):
    engine = QQmlApplicationEngine()
    engine.rootContext().setContextProperty("backend", backend)
    engine.rootContext().setContextProperty("tips", TIPS)
    engine.rootContext().setContextProperty("kde", "KDE" in os.environ.get("XDG_CURRENT_DESKTOP", "").upper())
    qml = "hud.qml" if hud else "ventana.qml"
    engine.load(QUrl.fromLocalFile(str(Path(__file__).resolve().with_name(qml))))
    if engine.rootObjects():
        win = engine.rootObjects()[0]
        sync = lambda s=None: backend.setScreenHz((s or win.screen()).refreshRate() if (s or win.screen()) else 0)
        win.screenChanged.connect(sync); sync()
        # Al volver al juego, la ventana sobra: se cierra, y al salir guarda lo pendiente. «Medir y comparar» sí necesita seguir abierta mientras se juega.
        # shortcut: Wayland no dice a qué ventana va el foco, así que con un juego abierto cierra al ir a cualquier otra; si molesta, preguntarlo a KWin desde «fuera».
        left = QTimer(win, singleShot=True, interval=250)
        def leave():
            lab = win.findChild(QObject, "lab")
            if not (QGuiApplication.focusWindow() or backend.updating or lab and lab.property("visible")) and running(force=True): win.close()
        left.timeout.connect(leave)
        win.activeChanged.connect(lambda: left.stop() if win.isActive() else left.start())
        if hud and Path("/dev/input").is_dir(): controller(win)
        if hud and win.property("capa"):  # la capa llena la pantalla: solo el panel recibe el ratón
            panel = win.findChild(QObject, "panel")
            mask = lambda: win.setMask(QRegion(*(round(panel.property(k)) for k in ("x", "y", "width", "height"))))
            for k in ("x", "y", "width", "height"):
                getattr(panel, k + "Changed").connect(mask)
            mask()
    return engine


if __name__ == "__main__":
    hud = "--hud" in sys.argv[1:]
    lock_fd = single("hud") if hud else single("ajustes", replace=True)
    if lock_fd is None:
        sys.exit(0)
    if not hud:
        f = QSurfaceFormat.defaultFormat(); f.setSamples(4); f.setStencilBufferSize(8); QSurfaceFormat.setDefaultFormat(f)  # cortes inclinados sin dientes
    app = QGuiApplication(sys.argv)
    app.setApplicationName("freegeneration"); app.setDesktopFileName("freegeneration-hud" if hud else "freegeneration-ajustes"); app.setWindowIcon(QIcon.fromTheme("video-display"))
    sig_rs, sig_ws = socket.socketpair()
    sig_rs.setblocking(False); sig_ws.setblocking(False)
    old_wakeup = signal.set_wakeup_fd(sig_ws.fileno(), warn_on_full_buffer=False)
    signal.signal(signal.SIGTERM, lambda *_: None)
    sig_notifier = QSocketNotifier(sig_rs.fileno(), QSocketNotifier.Type.Read, app)
    sig_notifier.activated.connect(lambda: (sig_rs.recv(1024), app.quit()))
    backend = Backend(hud=hud); app.aboutToQuit.connect(backend.flush)
    engine = show(backend, hud=hud)
    code = app.exec() if engine.rootObjects() else 1
    del engine  # antes que el backend, o el QML se queja al cerrar
    sig_notifier.setEnabled(False)
    signal.set_wakeup_fd(old_wakeup)
    sig_rs.close(); sig_ws.close()
    os.close(lock_fd)
    sys.exit(code)
