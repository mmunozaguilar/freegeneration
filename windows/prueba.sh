#!/usr/bin/env bash
# Prueba de la ventana y del instalador de Windows con Wine, en un prefijo y una pantalla virtual de usar y tirar.
# Antes: bash windows/build-installer.sh. No prueba la captura: Wine no la tiene.
set -u
cd "$(dirname "$0")/.." || exit 1
setup="$PWD/dist/freegeneration-setup-x64.exe"; zip="$PWD/dist/freegeneration-windows-x64.zip"
[ -f "$setup" ] && [ -f "$zip" ] || { echo "Falta dist/: ejecute windows/build-installer.sh" >&2; exit 1; }
t=$(mktemp -d); export WINEPREFIX="$t/wine" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=;winemenubuilder.exe=d" LC_ALL=C.UTF-8
unset WAYLAND_DISPLAY
trap 'wineserver -k 2>/dev/null; WINEPREFIX="$t/wine2" wineserver -k 2>/dev/null; kill $xv 2>/dev/null; rm -rf "$t"' EXIT
Xvfb -displayfd 3 -screen 0 1024x768x24 3>"$t/pantalla" 2>/dev/null & xv=$!
for _ in $(seq 50); do [ -s "$t/pantalla" ] && break; sleep 0.1; done
export DISPLAY=":$(cat "$t/pantalla")"
wineboot -i >/dev/null 2>&1; wineserver -w; cp -a "$t/wine" "$t/wine2"
CXX="${MINGW_CXX:-x86_64-w64-mingw32-g++}"; F=(-std=c++17 -O1 -s -Wall -static -DUNICODE -D_UNICODE); a="$t/app"; mkdir "$a"
"$CXX" "${F[@]}" -DMOTOR -shared windows/prueba.cpp -o "$a/freegeneration.dll" &&
"$CXX" "${F[@]}" -DJUEGO -mwindows -municode windows/prueba.cpp -o "$a/juegoя.exe" &&
"$CXX" "${F[@]}" windows/prueba.cpp -o "$a/prueba.exe" || exit 1
python3 -I -c 'import sys,zipfile; open(sys.argv[2],"wb").write(zipfile.ZipFile(sys.argv[1]).read("freegeneration/freegeneration-gui.exe"))' "$zip" "$a/freegeneration-gui.exe"
mal=0

# Instalador, en otro prefijo y a la vez: instalar, actualizar y desinstalar con el programa abierto.
instalador() (
  export WINEPREFIX="$t/wine2"; m=0
  es() { if [ "$2" = "$3" ]; then echo "bien $1"; else m=1; echo "MAL  $1: «$2», se esperaba «$3»"; fi; }
  abre() { (cd "$d" && wine freegeneration-gui.exe) & g=$!; sleep 4; }
  abierta() { kill -0 $g 2>/dev/null && echo si || echo no; }
  wine "$setup" /S; r=$?; d=$(dirname "$(find "$WINEPREFIX/drive_c" -name freegeneration-gui.exe)")
  es "instala" "$r $(ls "$d" | grep -c '^freegeneration')" "0 2"
  es "versión en Agregar o quitar programas" "$(wine reg query 'HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall\freegeneration' /v DisplayVersion | tr -d '\r' | awk '/DisplayVersion/{print $3}')" "$(git describe --tags --always | sed 's/^v//')"
  abre; es "se abre" "$(abierta)" si
  echo viejo > "$d/README.md"; wine "$setup" /S; r=$?; sleep 1
  es "actualiza con el programa abierto y lo cierra" "$r $(abierta) $(grep -qx viejo "$d/README.md" || echo nuevo)" "0 no nuevo"
  abre; wine "$d/desinstalar.exe" /S; r=$?; sleep 1
  es "desinstala con el programa abierto" "$r $(abierta) $(ls "$d" 2>/dev/null | grep -c '^freegeneration')" "0 no 0"
  exit $m
)
instalador > "$t/instalador.txt" 2>/dev/null & ins=$!
(cd "$a" && wine explorer /desktop=prueba,1024x768 cmd /c "prueba.exe > salida.txt 2>&1 & echo %errorlevel% > rc.txt & ping -n 60 127.0.0.1 > nul") &
for _ in $(seq 120); do [ -s "$a/rc.txt" ] && break; sleep 1; done
cat "$a/salida.txt"; tail -n1 "$a/salida.txt" | grep -q 'todo bien' || mal=1
wait $ins || mal=1; cat "$t/instalador.txt"
[ -n "${FOTO:-}" ] && import -window root "$FOTO"
exit $mal
