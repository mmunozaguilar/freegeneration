#!/usr/bin/env bash
# Compila freegeneration para Windows x64 (DLL + GUI + host.exe) y genera:
#   dist/freegeneration-setup-x64.exe  (instalador/desinstalador nativo Win32 autocontenido)
#   dist/freegeneration-windows-x64.zip (paquete portable)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build-win"
DIST="$ROOT/dist"
CXX="${MINGW_CXX:-x86_64-w64-mingw32-g++}"
RC="${MINGW_RC:-x86_64-w64-mingw32-windres}"

command -v "$CXX" >/dev/null || { echo "Falta $CXX (instale mingw-w64-gcc)." >&2; exit 1; }
command -v "$RC"  >/dev/null || { echo "Falta $RC (instale mingw-w64-binutils)." >&2; exit 1; }

rm -rf "$BUILD"
mkdir -p "$BUILD" "$DIST"

VERSION="${FG_VERSION:-$(git -C "$ROOT" describe --tags --always 2>/dev/null || echo 0)}"

FLAGS=(-std=c++17 -O2 -s -Wall -Wextra -DUNICODE -D_UNICODE -DNOMINMAX -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00)

# 1. Recurso de fg.hlsl + DLL + host.exe + freegeneration-gui.exe
"$RC" -I "$ROOT" "$ROOT/fg.rc" -O coff -o "$BUILD/fg.res"
"$CXX" "${FLAGS[@]}" -shared -static \
  "$ROOT/dllmain.cpp" "$BUILD/fg.res" \
  -Wl,--out-implib,"$BUILD/libfreegeneration.a" \
  -ld3d11 -ldxgi -ld3dcompiler -lruntimeobject -ldwmapi -lole32 -luuid \
  -o "$BUILD/freegeneration.dll"

"$CXX" "${FLAGS[@]}" -static \
  "$ROOT/host.cpp" "$BUILD/libfreegeneration.a" \
  -o "$BUILD/host.exe"

"$CXX" "${FLAGS[@]}" -mwindows -municode -static -DFG_VERSION="L\"${VERSION#v}\"" \
  "$ROOT/windows/gui.cpp" \
  -lcomctl32 -lshell32 -lole32 -luuid -lwininet -lbcrypt \
  -o "$BUILD/freegeneration-gui.exe"

# 2. Instalador nativo Win32 con los binarios incrustados como recursos RT_RCDATA
cat > "$BUILD/setup.rc" <<EOF
101 RCDATA "$BUILD/freegeneration.dll"
102 RCDATA "$BUILD/host.exe"
103 RCDATA "$ROOT/README.md"
104 RCDATA "$BUILD/freegeneration-gui.exe"
105 RCDATA "$ROOT/linux/escala/LICENCIA-CuNNy.txt"
106 RCDATA "$ROOT/linux/escala/LICENCIA-GPL3.txt"
EOF
"$RC" "$BUILD/setup.rc" -O coff -o "$BUILD/setup.res"

"$CXX" -std=c++17 -O2 -s -Wall -Wextra -mwindows -municode -static -DFG_VERSION="L\"${VERSION#v}\"" \
  "$ROOT/windows/setup.cpp" "$BUILD/setup.res" \
  -lole32 -lshell32 -luuid -ladvapi32 \
  -o "$DIST/freegeneration-setup-x64.exe"

# 3. Paquete ZIP portable (opcional)
python3 - "$BUILD" "$ROOT/README.md" "$DIST/freegeneration-windows-x64.zip" <<'PY'
import sys, zipfile
b, readme, out = sys.argv[1:]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    z.write(f"{b}/freegeneration.dll", "freegeneration/freegeneration.dll")
    z.write(f"{b}/host.exe", "freegeneration/host.exe")
    z.write(f"{b}/freegeneration-gui.exe", "freegeneration/freegeneration-gui.exe")
    z.write(readme, "freegeneration/README.md")
    z.write(f"{readme[:-9]}linux/escala/LICENCIA-CuNNy.txt", "freegeneration/LICENCIA-CuNNy.txt")
    z.write(f"{readme[:-9]}linux/escala/LICENCIA-GPL3.txt", "freegeneration/LICENCIA-GPL3.txt")
PY

rm -rf "$BUILD"
ls -lh "$DIST/freegeneration-setup-x64.exe" "$DIST/freegeneration-windows-x64.zip"
