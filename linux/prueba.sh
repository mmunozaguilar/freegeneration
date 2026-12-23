#!/bin/sh
# Prueba del lanzador, de la lectura de los ajustes y del multiplicador adaptativo, en una carpeta personal de mentira.
cd "$(dirname "$0")" || exit 1
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; mkdir "$t/bin"; mal=0
printf '#!/bin/sh\necho "$@" >> "%s/avisos"\n' "$t" > "$t/bin/notify-send"
printf '#!/bin/sh\necho %s\n' "'{\"outputs\":[{\"enabled\":true,\"priority\":1,\"currentModeId\":\"1\",\"modes\":[{\"id\":\"1\",\"refreshRate\":179.96}]}]}'" > "$t/bin/kscreen-doctor"
chmod +x "$t"/bin/*
F=$t/.cache/freegeneration/ajustes
l() { env -i HOME="$t" PATH="$t/bin:$PATH" "$@" 2>"$t/err"; r=$?; } # l VAR=valor… ./freegeneration …
es() { [ "$2" = "$3" ] || { mal=1; echo "MAL $1: «$2», se esperaba «$3»"; }; }
ahora() { sort "$F" | paste -sd ' '; }
P='printenv MANGOHUD_CONFIG'

l FG_Multiplier=3 FG_Performance=1 ./freegeneration echo hola > "$t/o"; es abre "$(cat "$t/o")" hola; es guarda "$(ahora)" "FG_MULTIPLIER=3 FG_PERFORMANCE=1"
l FG_UI_Threshold=0,8 ./freegeneration; es mezcla "$(ahora)" "FG_MULTIPLIER=3 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l FG_multiplier=4 ./freegeneration; es mayúsculas "$(ahora)" "FG_MULTIPLIER=4 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l ./freegeneration 2; es corto "$(ahora)" "FG_MULTIPLIER=2 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l ./freegeneration > "$t/o"; es enseña "$(tail -n1 "$t/o")" "Ahora: FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8 FG_MULTIPLIER=2"
for v in FG_Multiplier=5 FG_Multiplier=1.5 FG_Multiplier= FG_Performance=2 FG_Flow_Scale=0.1 FG_Flow_Scale=1.1 FG_UI_Threshold=x FG_Target_FPS=1001 FG_Target_FPS=-5 FG_Multiplicador=2; do
  l "$v" ./freegeneration; es "rechaza $v" "$r $(ahora)" "2 FG_MULTIPLIER=2 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
done
l ./freegeneration true; es "juego nuevo, de serie" "$(ahora)" ""
l ./freegeneration > "$t/o"; es "enseña de serie" "$(tail -n1 "$t/o")" "Ahora: todo de serie"
rm -f "$t/avisos"; l FG_Multiplier=9 FG_Perf=true FG_Flow_Scale=.5 ./freegeneration echo 'dos  espacios' > "$t/o"
es "con errata, el juego abre" "$r $(cat "$t/o") $(ahora)" "0 dos  espacios FG_FLOW_SCALE=.5 FG_PERFORMANCE=1"; es avisa "$(grep -c FG_Multiplier=9 "$t/avisos")" 1
l ./freegeneration 9 true; es "9 no es un programa" "$r" 0
l ./freegeneration 3 sh -c 'exit 7'; es "código de salida" "$r $(ahora)" "7 FG_MULTIPLIER=3"
l MANGOHUD=1 FG_Multiplier=3 ./freegeneration $P > "$t/o"; es "tope 180/3" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=60
l MANGOHUD=1 ./freegeneration $P > "$t/o"; es "tope 180/2" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=90
l MANGOHUD=1 FG_Adaptive=1 FG_Target_FPS=120 ./freegeneration $P > "$t/o"; es "tope 120/2" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=60
l MANGOHUD=1 MANGOHUD_CONFIG=fps_limit=77 ./freegeneration $P > "$t/o"; es "tope ajeno" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=77
l MANGOHUD=1 FG_Multiplier=1 ./freegeneration $P > "$t/o"; es "x1 sin tope" "$(grep -c fps_limit "$t/o")" 0
l ./freegeneration $P > "$t/o"; es "sin MangoHud" "$(cat "$t/o")" ""

mkdir -p "$t/.local/lib/freegeneration"; printf '#!/bin/sh\necho "$1 $2 [$LD_PRELOAD$STEAM_X]" > "%s/auto"\n' "$t" > "$t/.local/lib/freegeneration/fuera"; chmod +x "$t/.local/lib/freegeneration/fuera"
l FG_Multiplier=3 ./freegeneration; sleep 0.3; es "sin juego no enciende" "$(cat "$t/auto" 2>/dev/null)" ""
l STEAM_X=1 ./freegeneration sh -c 'echo $FREEGENERATION_JUEGO $$' > "$t/o"; sleep 0.3; read -r a b < "$t/o"
es "marca del juego" "$a" "$b"; es "enciende solo, entorno limpio" "$(cat "$t/auto")" "--juego $b []"

l FG_Inside=1 ./freegeneration; es "FG_Inside solo al abrir" "$r $(ahora)" "2 "
Q='echo "[$FREEGENERATION] [$FREEGENERATION_HZ] $MANGOHUD_CONFIG"'; rm -f "$t/auto" "$t/avisos"
l FG_Inside=1 ./freegeneration sh -c "$Q" > "$t/o"; sleep 0.3; es "sin capa va por fuera y avisa" "$(cat "$t/o") $(grep -c instalar "$t/avisos") $(grep -c juego "$t/auto")" "[] []  1 1"
c=$t/.local/share/vulkan/implicit_layer.d; mkdir -p "$c"; : > "$c/freegeneration.json"; rm -f "$t/auto"; : > "$t/.cache/freegeneration/parado"
l FG_Inside=1 MANGOHUD=1 ./freegeneration sh -c "$Q" > "$t/o"; sleep 0.3
es "dentro" "$(cut -c1-9 "$t/o") $(grep -o 'fps_limit=[0-9]*' "$t/o") $(ls "$t/auto" "$t/.cache/freegeneration/parado" 2>/dev/null)" "[1] [180] fps_limit=0 "
l FG_Inside=1 MANGOHUD=1 MANGOHUD_CONFIG=read_cfg,fps_limit=72 ./freegeneration sh -c 'echo $FREEGENERATION_CAP ${MANGOHUD_CONFIG##*fps_limit=}' > "$t/o"; es "tope propio dentro" "$(cut -d, -f1 "$t/o")" "72 0"
l FREEGENERATION=1 ./freegeneration sh -c "$Q" > "$t/o"; es "por fuera la capa duerme" "$(cat "$t/o")" "[] [] "

cat > "$t/p.cpp" <<'C'
#include "ajustes.h"
#include <cassert>
int adaptive(double hz, double fps, int from) { // KWin entrega las capturas en refrescos enteros: 90 fps en 180 Hz son 2, 2, 1 y 3
    FrameMean mean; int m = from, changes = 0; long at = 0;
    for (int i = 1; i < 4000; i++) {
        long n = long(i * hz / fps + (i * 7919 % 100) / 100.0); double gap = n - at; at = n;
        int k = adaptiveMultiplier(mean.add(gap), m); if (i > 200) changes += k != m; m = k;
    }
    assert(!changes); return m;
}
int main() {
    Settings a = settings();
    assert(a.mult == 3 && a.flow == 0.25f && a.perf && a.ui == 0 && a.adaptive && a.target == 141 && a.freesync == 0 && a.log && !a.inside && !a.off);
    assert(!a.set("FG_MULTIPLIER", "5") && !a.set("FG_MULTIPLIER", "2x") && !a.set("FG_MULTIPLIER", "nan") && !a.set("FG_NADA", "1") && !a.set("FG_FLOW_SCALE", "") && a.mult == 3);
    assert(a.set("FG_TARGET_FPS", "auto") && a.target == 0);
    assert(adaptiveMultiplier(1.9, 2) == 2 && adaptiveMultiplier(1.9, 1) == 1 && adaptiveMultiplier(1.8, 2) == 1); // el margen que evita el baile
    FrameMean f; f.add(33); int m = 1, n = 1; while (m < 2) { m = adaptiveMultiplier(f.add(50) / 25, m); n++; } assert(n < 20); // un primer cuadro raro se olvida pronto
    for (int from = 1; from <= 4; from++) {
        assert(adaptive(180, 90, from) == 2); assert(adaptive(180, 88, from) == 2); assert(adaptive(180, 60, from) == 3); assert(adaptive(180, 45, from) == 4);
        assert(adaptive(180, 20, from) == 4); assert(adaptive(180, 180, from) == 1); assert(adaptive(144, 72, from) == 2); assert(adaptive(180, 72, from) == 2);
    }
}
C
l FG_Multiplier=3 FG_Flow_Scale=0.25 FG_Performance=1 FG_UI_Threshold=0 FG_Adaptive_FG=true FG_Target_FPS=141 FG_FreeSync=0 FG_Log=1 ./freegeneration
c++ -std=c++17 -Wall -Wextra -I.. "$t/p.cpp" -o "$t/p" && HOME="$t" "$t/p" || mal=1
[ $mal = 0 ] && echo Bien || exit 1
