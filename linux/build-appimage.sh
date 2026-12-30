#!/usr/bin/env bash
# Compila freegeneration para Linux y genera dist/freegeneration-x86_64.AppImage con appimagetool.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SRC="$ROOT/linux"
BUILD="$ROOT/build-appimage"
APPDIR="$BUILD/AppDir"
DIST="$ROOT/dist"

command -v appimagetool >/dev/null || { echo "Falta appimagetool en PATH." >&2; exit 1; }

cmake -S "$SRC" -B "$BUILD/cmake" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD/cmake" -j --target fuera freegeneration_capa >/dev/null

rm -rf "$APPDIR"
mkdir -p \
  "$APPDIR/usr/bin" \
  "$APPDIR/usr/lib/freegeneration" \
  "$APPDIR/usr/share/freegeneration" \
  "$APPDIR/usr/share/icons/hicolor/256x256/apps"

if [ -x "$BUILD/cmake/fps-key" ]; then install -m755 "$BUILD/cmake/fps-key" "$APPDIR/usr/lib/freegeneration/"; fi
install -m755 "$BUILD/cmake/fuera" "$BUILD/cmake/libfreegeneration_capa.so" "$APPDIR/usr/lib/freegeneration/"
install -m644 "$SRC/auto_perfil.py" "$SRC/ventana.py" "$SRC/ventana.qml" "$SRC/hud.qml" "$SRC"/escala/LICENCIA-*.txt "$APPDIR/usr/lib/freegeneration/"
# La versión publicada, para que la ventana avise de las nuevas. No confundir con la huella de más abajo.
printf '%s\n' "${FG_VERSION:-$(git -C "$ROOT" describe --tags --match 'v*' 2>/dev/null || true)}" > "$APPDIR/usr/lib/freegeneration/version"
install -m755 "$SRC/freegeneration" "$APPDIR/usr/bin/freegeneration"
install -m644 "$SRC/freegeneration.desktop.in" "$SRC/freegeneration-ajustes.desktop.in" "$SRC/freegeneration-hud.desktop.in" "$SRC/freegeneration.json.in" "$APPDIR/usr/share/freegeneration/"
install -m644 "$SRC/freegeneration.svg" "$APPDIR/freegeneration.svg"
install -m644 "$SRC/freegeneration.svg" "$APPDIR/usr/share/icons/hicolor/256x256/apps/freegeneration.svg"
# Icono PNG 256x256 para .DirIcon (lo exige appimagetool)
python3 - "$APPDIR/freegeneration.png" <<'PY'
import sys
from PIL import Image, ImageDraw
im = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle((0, 0, 255, 255), radius=44, fill=(16, 21, 32, 255))
for x, col in ((46, (238, 244, 255, 255)), (110, (70, 194, 255, 255)), (174, (238, 244, 255, 255))):
    d.polygon([(x + 14, 48), (x + 50, 48), (x + 22, 208), (x - 14, 208)], fill=col)
im.save(sys.argv[1])
PY
cp "$APPDIR/freegeneration.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/freegeneration.png"
ln -sf freegeneration.png "$APPDIR/.DirIcon"

# Huella de versión para actualizar ~/.local solo cuando cambia la AppImage.
fps_files=("$APPDIR/usr/lib/freegeneration/fuera")
if [ -x "$APPDIR/usr/lib/freegeneration/fps-key" ]; then fps_files+=("$APPDIR/usr/lib/freegeneration/fps-key"); fi
sha256sum \
  "${fps_files[@]}" \
  "$APPDIR/usr/lib/freegeneration/libfreegeneration_capa.so" \
  "$APPDIR/usr/lib/freegeneration/auto_perfil.py" "$APPDIR/usr/lib/freegeneration/ventana.py" \
  "$APPDIR/usr/lib/freegeneration/ventana.qml" \
  "$APPDIR/usr/lib/freegeneration/hud.qml" \
  "$APPDIR/usr/lib/freegeneration/version" \
  "$APPDIR/usr/bin/freegeneration" | awk '{print $1}' | sha256sum | awk '{print $1}' > "$APPDIR/usr/share/freegeneration/version"

cat > "$APPDIR/freegeneration.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=freegeneration
GenericName=Generación de cuadros
Comment=Ajustes de generación de cuadros, un perfil por juego
Exec=AppRun
Icon=freegeneration
Categories=Game;
Keywords=fps;interpolación;LSFG;
EOF

cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
set -eu
HERE="$(dirname "$(readlink -f "$0")")"
LIB="$HOME/.local/lib/freegeneration"
BIN="$HOME/.local/bin/freegeneration"
APP="$HOME/.local/share/applications/freegeneration.desktop"
MENU="$HOME/.local/share/applications/freegeneration-ajustes.desktop"
HUDMENU="$HOME/.local/share/applications/freegeneration-hud.desktop"
KEY="$HOME/.local/share/kglobalaccel/freegeneration.desktop"
HUDKEY="$HOME/.local/share/kglobalaccel/freegeneration-hud.desktop"
CAPA="$HOME/.local/share/vulkan/implicit_layer.d/freegeneration.json"
ICON="$HOME/.local/share/icons/hicolor/scalable/apps/freegeneration.svg"
VER="$(cat "$HERE/usr/share/freegeneration/version")"

soltar() {
  busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel unregister ss "$1.desktop" _launch >/dev/null 2>&1 || true
  kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
}

instalar() {
  if pgrep -u "${USER:-$(id -un)}" -f "^$HOME/.local/lib/(interpolador|freegeneration)/fuera" >/dev/null 2>&1; then
    echo "freegeneration: está en marcha; cierre el juego (o Ctrl+Alt+S) para actualizar los binarios." >&2
    return 1
  fi
  mkdir -p "$LIB" "$(dirname "$BIN")" "$(dirname "$APP")" "$(dirname "$KEY")" "$(dirname "$CAPA")" "$(dirname "$ICON")"
  if [ -x "$HERE/usr/lib/freegeneration/fps-key" ]; then install -m755 "$HERE/usr/lib/freegeneration/fps-key" "$LIB/"; fi
  install -m755 "$HERE/usr/lib/freegeneration/fuera" "$HERE/usr/lib/freegeneration/libfreegeneration_capa.so" "$LIB/"
  install -m644 "$HERE/usr/lib/freegeneration/auto_perfil.py" "$HERE/usr/lib/freegeneration/ventana.py" "$HERE/usr/lib/freegeneration/ventana.qml" "$HERE/usr/lib/freegeneration/hud.qml" "$HERE/usr/lib/freegeneration/version" "$HERE/usr/lib/freegeneration"/LICENCIA-*.txt "$LIB/"
  install -m755 "$HERE/usr/bin/freegeneration" "$BIN"
  install -m644 "$HERE/freegeneration.svg" "$ICON"
  sed "s|@BIN@|$BIN|g" "$HERE/usr/share/freegeneration/freegeneration-ajustes.desktop.in" > "$MENU"
  sed "s|@BIN@|$BIN|g" "$HERE/usr/share/freegeneration/freegeneration-hud.desktop.in" > "$HUDMENU"
  sed "s|@LIB@|$LIB|g" "$HERE/usr/share/freegeneration/freegeneration.desktop.in" > "$APP"
  cp "$APP" "$KEY"
  cp "$HUDMENU" "$HUDKEY"
  sed "s|@LIB@|$LIB/libfreegeneration_capa.so|g" "$HERE/usr/share/freegeneration/freegeneration.json.in" > "$CAPA"
  printf '%s\n' "$VER" > "$LIB/.appimage-version"
  printf '%s\n' "${FG_APPIMAGE-${APPIMAGE:-}}" > "$LIB/.appimage-path" # la que sustituye «Actualizar»; al actualizar, la dice la ventana
  kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
}

quitar() {
  if pgrep -u "${USER:-$(id -un)}" -f "^$HOME/.local/lib/(interpolador|freegeneration)/fuera" >/dev/null 2>&1; then
    echo "freegeneration: está en marcha; cierre el juego (o Ctrl+Alt+S) antes de quitar." >&2
    exit 1
  fi
  rm -rf "$LIB" "$BIN" "$APP" "$KEY" "$MENU" "$HUDMENU" "$HUDKEY" "$CAPA" "$ICON"
  soltar freegeneration
  soltar freegeneration-hud
  echo "Quitado. Los perfiles siguen en ~/.config/freegeneration."
}

sincronizar() {
  cur="$(cat "$LIB/.appimage-version" 2>/dev/null || true)"
  if [ "$cur" != "$VER" ] || [ ! -x "$BIN" ] || [ ! -f "$CAPA" ] || [ ! -f "$APP" ]; then
    instalar || true
  fi
}

case "${1:-}" in
  -h|--help)
    cat <<'HELP'
freegeneration AppImage (Linux Wayland: KDE Plasma 6, GNOME, Hyprland, Sway)

  Sin argumentos     Sincroniza el motor en ~/.local (KWin + capa Vulkan) y abre la ventana de ajustes.
  --instalar         Instala o actualiza el motor, el atajo Ctrl+Alt+S y la capa Vulkan en ~/.local.
  --quitar           Desinstala el motor de ~/.local (conserva los perfiles de juegos).
  --solo-ventana     Abre la ventana de ajustes sin tocar ~/.local.
  <otros argumentos> Se reenvían a freegeneration (p. ej. %command% o FG_Multiplier=3).
HELP
    exit 0 ;;
  --instalar)
    instalar
    echo "Instalado en ~/.local. En Steam use: ~/.local/bin/freegeneration %command%"
    exit 0 ;;
  --quitar)
    quitar
    exit 0 ;;
  --solo-ventana)
    exec python3 "$HERE/usr/lib/freegeneration/ventana.py" ;;
  "")
    sincronizar
    exec python3 "$HERE/usr/lib/freegeneration/ventana.py" ;;
  *)
    sincronizar
    exec "$BIN" "$@" ;;
esac
EOF
chmod +x "$APPDIR/AppRun"

mkdir -p "$DIST"
OUT="$DIST/freegeneration-x86_64.AppImage"
rm -f "$OUT"
ARCH=x86_64 appimagetool --no-appstream "$APPDIR" "$OUT"
chmod +x "$OUT"
rm -rf "$BUILD"
ls -lh "$OUT"
