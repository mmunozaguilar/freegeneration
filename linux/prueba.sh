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

W='printenv WAYLANDDRV_FOCUS_LOSS'
l ./freegeneration $W > "$t/o"; es "Wayland: el menú no minimiza el juego" "$(cat "$t/o")" 0
l WAYLANDDRV_FOCUS_LOSS=1 ./freegeneration $W > "$t/o"; es "Wayland: respeta el valor propio" "$(cat "$t/o")" 1; rm -rf "$t/.cache" "$t/.config"
l FG_Multiplier=3 FG_Performance=1 ./freegeneration echo hola > "$t/o"; es abre "$(cat "$t/o")" hola; es guarda "$(ahora)" "FG_MULTIPLIER=3 FG_PERFORMANCE=1"
l FG_UI_Threshold=0,8 ./freegeneration; es mezcla "$(ahora)" "FG_MULTIPLIER=3 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l FG_multiplier=4 ./freegeneration; es mayúsculas "$(ahora)" "FG_MULTIPLIER=4 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l ./freegeneration 2; es corto "$(ahora)" "FG_MULTIPLIER=2 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
l ./freegeneration > "$t/o"; es enseña "$(tail -n1 "$t/o")" "Ahora: FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8 FG_MULTIPLIER=2"
for v in FG_Multiplier=7 FG_Multiplier=1.5 FG_Multiplier= FG_Performance=2 FG_Smooth=2 FG_Video=2 FG_Cursor_Scale=2 FG_Flow_Scale=0.1 FG_Flow_Scale=1.1 FG_UI_Threshold=x FG_Target_FPS=1001 FG_Target_FPS=-5 FG_Multiplicador=2 FG_Scale=6 FG_Scale=9 FG_Scale= FG_Aspect=3 FG_Aspect=x FG_Aspect= FG_Auto=2 FG_Crop_Top=257 FG_Crop_Top=-1 FG_Crop_Top=abc FG_Crop_Top= FG_GPU=; do
  l "$v" ./freegeneration; es "rechaza $v" "$r $(ahora)" "2 FG_MULTIPLIER=2 FG_PERFORMANCE=1 FG_UI_THRESHOLD=0.8"
done
l ./freegeneration true; es "juego nuevo, de serie" "$(ahora)" ""
rm -f "$t/.cache/freegeneration/juego"
l ./freegeneration FG_Log=1 > "$t/o"; es "ajuste como argumento" "$(ahora) $(test -e "$t/.cache/freegeneration/juego" && echo si || echo no)" "FG_LOG=1 no"
es "ajuste como argumento no crea perfil" "$(ls "$t/.config/freegeneration/perfiles" 2>/dev/null | grep -c 'FG_LOG')" 0
l env -u FOO ./freegeneration sh -c 'echo "${FREEGENERATION_CLAVE:-vacio}"' > "$t/o"; es "exporta FREEGENERATION_CLAVE" "$(cat "$t/o")" "sh"
rm -f "$F"
for v in no=0 rapido=1 Rápido=1 calidad=2 fgnet=2 maximo=3 máximo=3 hibrido=3 híbrido=3 entero=4 integer=4 anime=5 2d=5 2=2 3=3 4=4 5=5; do l "FG_Scale=${v%=*}" ./freegeneration; es "FG_Scale ${v%=*}" "$(ahora)" "FG_SCALE=${v#*=}"; done; l ./freegeneration true
for v in 0=0 1=1 true=1 false=0; do l "FG_Video=${v%=*}" ./freegeneration; es "FG_Video ${v%=*}" "$(ahora)" "FG_VIDEO=${v#*=}"; done; l ./freegeneration true
for v in 0=0 1=1 true=1 false=0; do l "FG_Cursor_Scale=${v%=*}" ./freegeneration; es "FG_Cursor_Scale ${v%=*}" "$(ahora)" "FG_CURSOR_SCALE=${v#*=}"; done; l ./freegeneration true
l ./freegeneration --help > "$t/o"; es "ayuda incluye video/anime/cursor" "$r $(grep -c 'FG_Video=' "$t/o") $(grep -c 'FG_Cursor_Scale=' "$t/o") $(grep -c '|anime' "$t/o") $(grep -c 'video |' "$t/o")" "0 1 1 1 1"
l ./freegeneration video --help > "$t/o"; es "video --help" "$r $(grep -c 'FG_VIDEO=1' "$t/o") $(grep -c 'mpv' "$t/o")" "0 1 3"
l ./freegeneration video true; es "subcomando video" "$r $(ahora)" "0 FG_ADAPTIVE=2 FG_LOW_LATENCY=0 FG_SMOOTH=1 FG_VIDEO=1"
l ./freegeneration --video true; es "alias --video" "$r $(ahora)" "0 FG_ADAPTIVE=2 FG_LOW_LATENCY=0 FG_SMOOTH=1 FG_VIDEO=1"
l FG_Multiplier=3 ./freegeneration video true; es "video respeta FG_Multiplier" "$r $(ahora)" "0 FG_LOW_LATENCY=0 FG_MULTIPLIER=3 FG_SMOOTH=1 FG_VIDEO=1"
l ./freegeneration video FG_Scale=anime true; es "video + FG_Scale=anime" "$r $(ahora)" "0 FG_ADAPTIVE=2 FG_LOW_LATENCY=0 FG_SCALE=5 FG_SMOOTH=1 FG_VIDEO=1"
l ./freegeneration true
for v in 0=0 mantener=0 keep=0 1=1 llenar=1 fill=1 2=2 estirar=2 stretch=2; do l "FG_Aspect=${v%=*}" ./freegeneration; es "FG_Aspect ${v%=*}" "$(ahora)" "FG_ASPECT=${v#*=}"; done; l ./freegeneration true
for v in auto=auto no=0 0=0 48=48 256=256; do l "FG_Crop_Top=${v%=*}" ./freegeneration; es "FG_Crop_Top ${v%=*}" "$(ahora)" "FG_CROP_TOP=${v#*=}"; done; l ./freegeneration true
l ./freegeneration > "$t/o"; es "enseña de serie" "$(tail -n1 "$t/o")" "Ahora: todo de serie"
rm -f "$t/avisos"; l FG_Multiplier=9 FG_Perf=true FG_Flow_Scale=.5 ./freegeneration echo 'dos  espacios' > "$t/o"
sleep 0.2; es "con errata, el juego abre" "$r $(cat "$t/o") $(ahora)" "0 dos  espacios FG_FLOW_SCALE=.5 FG_PERFORMANCE=1"; es avisa "$(grep -c FG_Multiplier=9 "$t/avisos")" 1
l ./freegeneration 9 true; es "9 no es un programa" "$r" 0
l ./freegeneration 3 sh -c 'exit 7'; es "código de salida" "$r $(ahora)" "7 FG_MULTIPLIER=3"
l MANGOHUD=1 FG_Multiplier=3 ./freegeneration $P > "$t/o"; es "tope 180/3" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=60
l MANGOHUD=1 ./freegeneration $P > "$t/o"; es "tope 180/2" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=90
l MANGOHUD=1 FG_Adaptive=1 FG_Target_FPS=120 ./freegeneration $P > "$t/o"; es "tope 120/2" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=60
for m in 1 4; do l MANGOHUD=1 FG_Adaptive=1 FG_Multiplier=$m ./freegeneration $P > "$t/o"; es "Auto olvida el x$m" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=90; done
l MANGOHUD=1 FG_Adaptive=2 ./freegeneration $P > "$t/o"; es "relleno sin tope" "$(grep -c fps_limit "$t/o")" 0; es "relleno guardado" "$(ahora)" "FG_ADAPTIVE=2 FG_SHOW_FPS=1"
l MANGOHUD=1 FG_Adaptive=3 ./freegeneration $P > "$t/o"; es "FG_Adaptive=3 no vale" "$(ahora | grep -c ADAPTIVE)" 0
l MANGOHUD=1 MANGOHUD_CONFIG=fps_limit=77 ./freegeneration $P > "$t/o"; es "tope ajeno" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=77
l MANGOHUD=1 FG_Multiplier=1 ./freegeneration $P > "$t/o"; es "x1 sin tope" "$(grep -c fps_limit "$t/o")" 0
l ./freegeneration $P > "$t/o"; es "sin MangoHud" "$(cat "$t/o")" ""

mkdir -p "$t/.local/lib/freegeneration"; printf '#!/bin/sh\necho "$1 $2 [$LD_PRELOAD$STEAM_X]" > "%s/auto"\n' "$t" > "$t/.local/lib/freegeneration/fuera"; chmod +x "$t/.local/lib/freegeneration/fuera"
l FG_Multiplier=3 ./freegeneration; sleep 0.3; es "sin juego no enciende" "$(cat "$t/auto" 2>/dev/null)" ""
l STEAM_X=1 ./freegeneration sh -c 'echo $FREEGENERATION_JUEGO $$' > "$t/o"; sleep 0.3; read -r a b < "$t/o"
es "marca del juego" "$a" "$b"; es "enciende solo, entorno limpio" "$(cat "$t/auto")" "--juego $b []"
sed -i 's/\[\$LD_PRELOAD/[$FREEGENERATION_VENTANA$LD_PRELOAD/' "$t/.local/lib/freegeneration/fuera"; l FREEGENERATION_VENTANA=juego ./freegeneration true; sleep 0.3; es "ventana elegida" "$(cut -d' ' -f3 "$t/auto")" "[juego]"

l FG_Inside=1 ./freegeneration; es "FG_Inside solo al abrir" "$r $(ahora)" "2 "
Q='echo "[$FREEGENERATION] [$FREEGENERATION_HZ] $MANGOHUD_CONFIG"'; rm -f "$t/auto" "$t/avisos"
l FG_Inside=1 ./freegeneration sh -c "$Q" > "$t/o"; sleep 0.3; es "sin capa va por fuera y avisa" "$(cat "$t/o") $(grep -c instalar "$t/avisos") $(grep -c juego "$t/auto")" "[] []  1 1"
c=$t/.local/share/vulkan/implicit_layer.d; mkdir -p "$c"; : > "$c/freegeneration.json"; rm -f "$t/auto"; for f in parado motivo fallo; do : > "$t/.cache/freegeneration/$f"; done
l FG_Inside=1 MANGOHUD=1 ./freegeneration sh -c "$Q" > "$t/o"; sleep 0.3
es "dentro" "$(cut -c1-9 "$t/o") $(grep -o 'fps_limit=[0-9]*' "$t/o") $(grep -c juego "$t/auto")$(cd "$t/.cache/freegeneration" && ls parado motivo fallo 2>/dev/null)" "[1] [180] fps_limit=0 1"
l FG_Inside=1 MANGOHUD=1 MANGOHUD_CONFIG=read_cfg,fps_limit=72 ./freegeneration sh -c 'echo $FREEGENERATION_CAP ${MANGOHUD_CONFIG##*fps_limit=}' > "$t/o"; es "tope propio dentro" "$(cut -d, -f1 "$t/o")" "72 0"
mkdir -p "$t/.config/MangoHud"; printf 'vsync=3\n' > "$t/.config/MangoHud/MangoHud.conf"
l FG_Inside=1 MANGOHUD=1 ./freegeneration $P > "$t/o"; es "vsync=3 dentro pasa a adaptive" "$(grep -o 'vsync=[0-9]*' "$t/o")" vsync=0
l FG_Inside=1 MANGOHUD=1 MANGOHUD_CONFIG=read_cfg,vsync=2 ./freegeneration $P > "$t/o"; es "vsync explícito se respeta" "$(grep -o 'vsync=[0-9]*' "$t/o")" vsync=2
rm -f "$t/.config/MangoHud/MangoHud.conf"
l FG_Inside=1 MANGOHUD=1 ./freegeneration $P > "$t/o"; es "sin vsync=3 no añade vsync" "$(grep -c 'vsync=' "$t/o")" 0
mh=$t/.config/MangoHud/MangoHud.conf; printf 'legacy_layout=false\nfps\nfps_limit=70\n' > "$mh"
l MANGOHUD=1 ./freegeneration sh -c 'echo "[$MANGOHUD_CONFIGFILE] $MANGOHUD_CONFIG"' > "$t/o"; es "MangoHud sin exec ni copia de su archivo" "$(cat "$t/o") $(ahora)" "[] read_cfg FG_SHOW_FPS=1"; rm "$mh"
l MANGOHUD=1 FG_Show_FPS=0 ./freegeneration true; es "FG_Show_FPS=0 manda" "$(ahora)" FG_SHOW_FPS=0
l MANGOHUD=0 FG_MangoHud=1 ./freegeneration true; es "MANGOHUD=0, sin número" "$(ahora)" FG_MANGOHUD=1
l FREEGENERATION=1 ./freegeneration sh -c "$Q" > "$t/o"; es "por fuera la capa duerme" "$(cat "$t/o")" "[] [] "
l FG_Inside=0 MANGOHUD=1 ./freegeneration sh -c "$Q" > "$t/o"; es "FG_Inside=0" "$(cut -c1-5 "$t/o") $(grep -o 'fps_limit=[0-9]*' "$t/o") $(ahora)" "[] [] fps_limit=90 FG_SHOW_FPS=1"

# Fuera de KDE: fallbacks de Hz (GAMESCOPE_REFRESH, wlr-randr, xrandr, default 60) y ausencia de errores de kscreen-doctor
mkdir "$t/bin-nokde"; ln -s "$t/bin/notify-send" "$t/bin-nokde/"
printf '#!/bin/sh\nexit 1\n' > "$t/bin-nokde/kscreen-doctor"
chmod +x "$t/bin-nokde/kscreen-doctor"
lnk() { env -i HOME="$t" PATH="$t/bin-nokde:$PATH" "$@" 2>"$t/err"; r=$?; }
lnk GAMESCOPE_REFRESH=144 FG_Inside=1 FG_FreeSync=0 ./freegeneration sh -c 'echo "$FREEGENERATION $FREEGENERATION_HZ"' > "$t/o"
es "gamescope dentro" "$r $(cat "$t/o") $(cat "$t/err")" "0 1 144 "
lnk GAMESCOPE_REFRESH=143.6 MANGOHUD=1 ./freegeneration $P > "$t/o"
es "gamescope tope" "$(grep -o 'fps_limit=[0-9]*' "$t/o") $(cat "$t/err")" "fps_limit=72 "
printf '#!/bin/sh\necho "DP-1 \"Demo\"\n  2560x1440 px, 120.000000 Hz (preferred, current)"\n' > "$t/bin-nokde/wlr-randr"; chmod +x "$t/bin-nokde/wlr-randr"
lnk FG_Inside=1 ./freegeneration sh -c 'echo "$FREEGENERATION_HZ"' > "$t/o"
es "wlr-randr Hz" "$r $(cat "$t/o") $(cat "$t/err")" "0 120 "
printf '#!/bin/sh\nexit 1\n' > "$t/bin-nokde/wlr-randr"
printf '#!/bin/sh\nprintf "HDMI-1 connected 1920x1080+0+0\n   1920x1080 60.00*+\nDP-1 connected primary 2560x1440+0+0\n   2560x1440 165.00*+ 120.00\n"\n' > "$t/bin-nokde/xrandr"; chmod +x "$t/bin-nokde/xrandr"
lnk FG_Inside=1 ./freegeneration sh -c 'echo "$FREEGENERATION_HZ"' > "$t/o"
es "xrandr primary Hz" "$r $(cat "$t/o") $(cat "$t/err")" "0 165 "
printf '#!/bin/sh\nexit 1\n' > "$t/bin-nokde/xrandr"
lnk FG_Inside=1 ./freegeneration sh -c 'echo "$FREEGENERATION_HZ"' > "$t/o"
es "fallback 60 Hz sin errores" "$r $(cat "$t/o") $(cat "$t/err")" "0 60 "
lnk MANGOHUD=1 ./freegeneration $P > "$t/o"
es "fallback 60/2" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" "fps_limit=30"
mkdir "$t/bin-pure"
for cmd in mkdir cat grep sed tr awk paste rm cut head tail sleep env sh printenv; do
  p=$(command -v "$cmd" 2>/dev/null) && ln -sf "$p" "$t/bin-pure/$cmd"
done
env -i HOME="$t" PATH="$t/bin-pure" ./freegeneration freesync > "$t/o" 2>"$t/err"; r=$?
es "freesync sin kscreen-doctor" "$r $(grep -c 'KDE Plasma' "$t/o") $(cat "$t/err")" "0 1 "

# Sin decir nada, por fuera; dentro solo si se pide
j="$t/Un juego"; mkdir -p "$j/bin"; : > "$j/bin/juego.exe"; : > "$j/bin/oceaca.dat"; I='echo "[$FREEGENERATION]"'
a() { rm -f "$t/avisos" "$t/auto"; l STEAM_COMPAT_INSTALL_PATH="$j" SteamGameId=99 "$@" ./freegeneration sh -c "$I" > "$t/o"; sleep 0.2; echo "$(cat "$t/o") $(ahora) $(grep -c anticheat "$t/avisos" 2>/dev/null) $(grep -c juego "$t/auto" 2>/dev/null)"; }
es "sin decir nada, por fuera" "$(a X=1)" "[]   1"; es "auto ya no vale, por fuera" "$(a FG_Inside=auto)" "[]  0 1"; es "dentro si se pide, con fuera de reserva" "$(a FG_Inside=1)" "[1] FG_INSIDE=1  1"; es "0 manda" "$(a FG_Inside=0)" "[]   1"; es "solo por dentro" "$(a FG_Inside=solo | sed "s/ [^ ]*$//")" "[1] FG_INSIDE=1 "; [ -s "$t/auto" ] && es "solo no arranca fuera" si no
es "sin carpeta" "$(a STEAM_COMPAT_INSTALL_PATH= FG_Inside=1)" "[1] FG_INSIDE=1  1"; es "CS2 por su número" "$(a SteamGameId=730 FG_Inside=1)" "[1] FG_INSIDE=1 1 1"
mkdir "$j/cerrada"; chmod 0 "$j/cerrada"; es "carpeta que no se deja leer" "$(./freegeneration anticheat "$j" 99)" desconocido; chmod 700 "$j/cerrada"
mv "$c/freegeneration.json" "$t/capa"; es "sin capa, por fuera y sin queja" "$(a X=1)" "[]   1"; mv "$t/capa" "$c/freegeneration.json"
for f in EasyAntiCheat/EasyAntiCheat_EOS_Setup.exe BattlEye/BEService_x64.exe start_protected_game.exe EAAntiCheat.GameServiceLauncher.exe anti-cheat/x GameGuard.des bin/equ8_conf.json; do
  mkdir -p "$(dirname "$j/$f")"; : > "$j/$f"; es "anticheat $f" "$(a X=1)" "[]   1"; es "1 manda y avisa" "$(a FG_Inside=1)" "[1] FG_INSIDE=1 1 1"
  rm "$j/$f"; rmdir "$(dirname "$j/$f")" 2>/dev/null; done
es "limpio otra vez" "$(./freegeneration anticheat "$j" 99)" limpio

# Perfiles por juego
R=$t/.config/freegeneration/perfiles; mkdir -p "$R"; rm -f "$R"/*; H='echo "[$MANGOHUD] $MANGOHUD_CONFIG"'
printf 'FG_INSIDE=0\nFG_MULTIPLIER=3\nFG_FPS_LIMIT=50\nFG_PERFORMANCE=1' > "$R/42" # sin salto final, como si se editara a mano
l SteamGameId=42 ./freegeneration sh -c "$H" > "$t/o"; es "perfil" "$(ahora)" "FG_FPS_LIMIT=50 FG_MULTIPLIER=3 FG_PERFORMANCE=1"; es "límite por fuera, sin dibujar" "$(cat "$t/o")" "[1] no_display,fps_limit=50"
l SteamGameId=42 FG_Multiplier=2 ./freegeneration true; es "la línea manda sobre el perfil" "$(ahora)" "FG_FPS_LIMIT=50 FG_MULTIPLIER=2 FG_PERFORMANCE=1"
l SteamGameId=42 MANGOHUD=1 MANGOHUD_CONFIG=read_cfg,fps_limit=77 ./freegeneration sh -c "$H" > "$t/o"; es "FG_FPS_Limit manda sobre fps_limit" "$(grep -o 'fps_limit=[0-9]*' "$t/o" | tail -n1)" fps_limit=50
l MANGOHUD=1 MANGOHUD_CONFIG=no_display ./freegeneration sh -c "$H" > "$t/o"; es "no_display propio conserva el tope" "$(grep -o 'fps_limit=[0-9]*' "$t/o")" fps_limit=90
l SteamGameId=43 ./freegeneration true; es "otro juego no lo hereda" "$(ahora)" ""; es "sin perfil no se crea otro" "$(ls "$R" | grep -c 43)" 0
printf 'FG_INSIDE=1\nFG_FPS_LIMIT=80\nFG_MANGOHUD=1\nFG_NADA=1\n' > "$R/44"; rm -f "$t/avisos"
l SteamGameId=44 ./freegeneration sh -c 'echo "$FREEGENERATION $MANGOHUD ${MANGOHUD_CONFIG##*fps_limit=}"; cat "$HOME/.cache/freegeneration/juego"; echo $$' > "$t/o"
es "perfil por dentro" "$(head -n1 "$t/o" | cut -d, -f1) $(ahora)" "1 1 0 FG_FPS_LIMIT=80 FG_INSIDE=1 FG_MANGOHUD=1 FG_SHOW_FPS=1"; es "juego abierto" "$(sed -n 2p "$t/o")" "$(sed -n 3p "$t/o") 44"; sleep 0.2; es "perfil con errata avisa" "$(grep -c FG_NADA "$t/avisos")" 1
l SteamGameId=0 ./freegeneration echo 'C:\Mis juegos\Uno.EXE' > "$t/o"; es "sin Steam, por el .exe" "$(ls "$R" | grep Uno)" Uno.EXE
l SteamGameId=0 ./freegeneration game-performance gamemoderun true; es "salta envoltorios nativos" "$(ls "$R" | grep -x true)" true
l SteamGameId=0 ./freegeneration gamescope -W 2560 -H 1440 -- env FOO=1 /usr/bin/true; es "salta gamescope y env" "$(cut -d' ' -f2 "$t/.cache/freegeneration/juego")" true
l FG_MangoHud=1 ./freegeneration; es "FG_MangoHud solo al abrir" "$r" 2

# Subcomando hud (--in-game, FG_HUD_INGAME=1 y sin entorno gráfico)
rm -f "$t/.cache/freegeneration/hud-toggle"
l ./freegeneration hud --in-game; es "hud --in-game crea hud-toggle" "$r $(test -e "$t/.cache/freegeneration/hud-toggle" && echo si || echo no)" "0 si"
rm -f "$t/.cache/freegeneration/hud-toggle"
l FG_HUD_INGAME=1 DISPLAY=:0 ./freegeneration hud; es "FG_HUD_INGAME=1 hud crea hud-toggle" "$r $(test -e "$t/.cache/freegeneration/hud-toggle" && echo si || echo no)" "0 si"
rm -f "$t/.cache/freegeneration/hud-toggle"
l ./freegeneration hud; es "hud sin DISPLAY/WAYLAND crea hud-toggle" "$r $(test -e "$t/.cache/freegeneration/hud-toggle" && echo si || echo no)" "0 si"
# Subcomando bench (toggle y --last)
rm -f "$t/.cache/freegeneration/bench-toggle" "$t/.cache/freegeneration/bench-last"
l ./freegeneration bench; es "bench crea bench-toggle" "$r $(test -e "$t/.cache/freegeneration/bench-toggle" && echo si || echo no)" "0 si"
l ./freegeneration bench --last > "$t/o"; es "bench --last sin datos" "$r" 1
l ./freegeneration bench raro > "$t/o"; es "bench argumento inválido" "$r" 2
printf 'resumen de prueba\n' > "$t/b.txt"; printf '%s\n%s\n' "$t/b.txt" "$t/b.csv" > "$t/.cache/freegeneration/bench-last"
l ./freegeneration bench --last > "$t/o"; es "bench --last imprime resumen" "$r $(cat "$t/o")" "0 resumen de prueba"
rm -f "$t/.cache/freegeneration/bench-toggle" "$t/.cache/freegeneration/bench-last"
# Subcomando vigia (--help, validación, detección por perfil, exclusiones FG_INSIDE=1/FG_AUTO=0, --status y --stop)
l ./freegeneration vigia --help > "$t/o"; es "vigia --help" "$r $(grep -c -- '--stop' "$t/o")" "0 2"
l ./freegeneration vigia --raro > "$t/o"; es "vigia opción inválida" "$r" 2
l ./freegeneration vigia --interval 0 > "$t/o"; es "vigia intervalo 0 rechazado" "$r" 2
l ./freegeneration vigia --status > "$t/o"; es "vigia --status inactivo" "$r" 1
l ./freegeneration vigia --stop > "$t/o"; es "vigia --stop sin proceso" "$r" 0
printf 'FG_INSIDE=1\nFG_MULTIPLIER=3\n' > "$R/556"
printf 'FG_AUTO=0\nFG_MULTIPLIER=3\n' > "$R/557"
printf 'FG_MULTIPLIER=3\nFG_ASPECT=llenar\n' > "$R/555"
rm -f "$t/auto"
env -i SteamGameId=556 sleep 20 & p556=$!
env -i SteamGameId=557 sleep 20 & p557=$!
l ./freegeneration vigia --once; sleep 0.2
es "vigia ignora FG_INSIDE=1 y FG_AUTO=0" "$r $(cat "$t/auto" 2>/dev/null)" "0 "
kill "$p556" "$p557" 2>/dev/null; wait "$p556" "$p557" 2>/dev/null
env -i SteamGameId=555 sleep 20 & p555=$!
l ./freegeneration vigia --once; sleep 0.3
es "vigia detecta SteamGameId y lanza fuera" "$r $(cut -d' ' -f1-2 "$t/auto" 2>/dev/null)" "0 --juego $p555"
es "vigia aplica ajustes del perfil" "$(ahora)" "FG_ASPECT=1 FG_MULTIPLIER=3"
es "vigia registra juego activo" "$(cat "$t/.cache/freegeneration/juego" 2>/dev/null)" "$p555 555"
kill "$p555" 2>/dev/null; wait "$p555" 2>/dev/null
rm -f "$t/auto"
env -i SteamGameId=555 sh -c 'sleep 20; :' game-performance freegeneration juego & p1=$! # Steam ya abrió la orden y el lanzador aún no ha marcado el juego
env -i SteamGameId=555 sleep 20 & p2=$!
l ./freegeneration vigia --once; sleep 0.3
es "vigia no se adelanta al lanzador" "$r $(cat "$t/auto" 2>/dev/null)" "0 "
kill "$p1" 2>/dev/null; wait "$p1" 2>/dev/null
env -i SteamGameId=555 FREEGENERATION_JUEGO=1 sleep 20 & p1=$!
l ./freegeneration vigia --once; sleep 0.3
es "vigia deja el juego que ya lleva el lanzador" "$r $(cat "$t/auto" 2>/dev/null)" "0 "
kill "$p1" "$p2" 2>/dev/null; wait "$p1" "$p2" 2>/dev/null
rm -f "$R/555" "$R/556" "$R/557" "$t/auto"
env -i HOME="$t" PATH="$t/bin:$PATH" ./freegeneration vigia --interval 0.2 >/dev/null 2>&1 &
vbg=$!; sleep 0.4
l ./freegeneration vigia --status > "$t/o"; es "vigia --status activo" "$r" 0
l ./freegeneration vigia --stop > "$t/o"; es "vigia --stop detiene" "$r" 0
wait "$vbg" 2>/dev/null
es "vigia limpia vigia.pid" "$(test -e "$t/.cache/freegeneration/vigia.pid" && echo si || echo no)" no
sleep 60 & ajeno=$!; echo "$ajeno" > "$t/.cache/freegeneration/vigia.pid" # número viejo que ahora es de otro programa
l ./freegeneration vigia --status > "$t/o"; es "vigia --status con PID ajeno" "$r" 1
env -i HOME="$t" PATH="$t/bin:$PATH" ./freegeneration vigia --interval 0.2 >/dev/null 2>&1 &
vbg=$!; sleep 0.4
es "vigia arranca con PID ajeno" "$(cat "$t/.cache/freegeneration/vigia.pid")" "$vbg"
l ./freegeneration vigia > "$t/o"; es "vigia no arranca dos veces" "$(cat "$t/o")" "freegeneration vigia: ya está activo (PID $vbg)"
l ./freegeneration vigia --stop > "$t/o"; wait "$vbg" 2>/dev/null
echo "$ajeno" > "$t/.cache/freegeneration/vigia.pid"
l ./freegeneration vigia --stop > "$t/o"; sleep 0.1; es "vigia --stop respeta el PID ajeno" "$r $(cat "$t/o") $(kill -0 "$ajeno" 2>/dev/null && echo vivo)" "0 freegeneration vigia: no estaba activo. vivo"
kill "$ajeno" 2>/dev/null; wait "$ajeno" 2>/dev/null
python3 -m py_compile ventana.py || { mal=1; echo "MAL py_compile ventana.py"; }

if python3 -c 'import PyQt6.QtQuick' 2>/dev/null; then # la ventana, sin mostrarla, contra un Steam de mentira
  st=$t/.local/share/Steam; mkdir -p "$st/steamapps" "$st/userdata/1/config" "$t/.local/bin"; cp freegeneration "$t/.local/bin/"
  printf '"libraryfolders"\n{\n"0"\n{\n"path" "%s"\n}\n}' "$st" > "$st/steamapps/libraryfolders.vdf"
  printf '"AppState"\n{\n"appid" "42"\n"name" "El \\"cuarenta\\" y dos"\n"installdir" "Cuarenta y dos"\n}' > "$st/steamapps/appmanifest_42.acf"; mkdir -p "$st/steamapps/common/Cuarenta y dos"
  printf '"AppState"\n{\n"appid" "7"\n"name" "Proton 11.0"\n}' > "$st/steamapps/appmanifest_7.acf"
  printf '"UserLocalConfigStore"{"Software"{"Valve"{"Steam"{"apps"{"42"{"x"{"y" ""}"LaunchOptions" "FG_Performance=1 ~/.local/bin/freegeneration %%command%%"}}}}}}' > "$st/userdata/1/config/localconfig.vdf"
  printf '\0shortcuts\0\0000\0\2appid\0\1\2\3\4\1AppName\0Mío\0\1Exe\0x\0\1LaunchOptions\0\0\b\0001\0\1AppName\0Otro\0\2appid\0\5\6\7\10\b\b\b' > "$st/userdata/1/config/shortcuts.vdf"
  l SteamGameId=42 ./freegeneration sleep 60 & sleep 0.5
  cat > "$t/v.py" <<'PY'
import sys; sys.path.insert(0, "."); sys.dont_write_bytecode = True
import ventana as v; from PyQt6.QtGui import QWindow; v.QWindow = QWindow
from PyQt6.QtCore import QObject, QPointF, Qt
from PyQt6.QtQuick import QQuickItem
from PyQt6.QtTest import QTest
app = v.QGuiApplication([]); b = v.Backend(); engine = v.show(b); assert engine.rootObjects(), "no carga ventana.qml"
names = [g["name"] for g in b.games]
assert names[0] == 'El "cuarenta" y dos' and b.live["key"] == "42" and "Mío" in names and "Otro" in names and not any("Proton" in n for n in names), names
assert str(0x04030201 << 32 | 0x02000000) in b.lines and str(0x08070605 << 32 | 0x02000000) in b.lines
assert b.p["FG_MULTIPLIER"] == 3 and b.p["FG_FPS_LIMIT"] == 50 and b.p["FG_PERFORMANCE"] == 1 and "FG_Performance" in b.steam["text"]
before = v.load("42"); b.pick(0); QTest.qWait(400); assert not b.timer.isActive() and v.load("42") == before  # mirar no cambia nada
v.save("42", before | {"FG_LOG": "1"})
win = engine.rootObjects()[0]
def feet(): b.look(); return next(c.property("text") for c in win.findChildren(QQuickItem) if c.metaObject().indexOfProperty("why") >= 0)
def put(**files):
    for f in ("fps", "dentro", "motivo", "fallo"): (v.CACHE / f).unlink(missing_ok=True)
    for f, x in files.items(): (v.CACHE / f).write_text(x)
normal = feet(); put(motivo="usa HDR\n"); assert feet() == "No está generando cuadros: usa HDR."
put(motivo="usa HDR\n", fallo="se atascó\n"); assert feet() == "No está generando cuadros: se atascó."
put(motivo="usa HDR\n", fps="120 FPS\n"); assert "por fuera" in feet() and "usa HDR" in feet()
put(motivo="usa HDR\n", fps="120 FPS\n", dentro=""); assert feet() == normal
put(motivo="usa HDR\n", fps="apagado\n"); assert feet() == normal
put(); assert feet() == normal
def items(i):  # lo que crea un Repeater no sale en findChildren
    yield i
    for c in i.childItems(): yield from items(c)
def click(name, root=None):
    item = next(c for c in items(root or win.contentItem()) if c.isVisible() and c.property("text") == name and c.metaObject().indexOfSignal("clicked()") >= 0)
    QTest.mouseClick(win, Qt.MouseButton.LeftButton, pos=item.mapToScene(QPointF(item.width() / 2, item.height() / 2)).toPoint())
assert b.seen == "limpio" and "en línea" in b.why  # que no se encuentre anticheat no promete nada
click("Dentro del juego"); assert b.p["FG_INSIDE"] == 1; b.store(); assert v.load("42")["FG_INSIDE"] == "1"
click("Dentro del juego"); click("Gastar menos GPU"); assert b.p["FG_INSIDE"] == 0 and b.p["FG_PERFORMANCE"] == 0; b.store(); assert v.load("42")["FG_INSIDE"] == "0"
click("Suavizar (más retraso)"); assert b.p["FG_SMOOTH"] == 1
click("+"); assert b.p["FG_FPS_LIMIT"] == 51
more = win.findChild(QObject, "more"); more.open(); QTest.qWait(400); click("Calidad", more.property("contentItem")); assert b.p["FG_SCALE"] == 2; click("Híbrido", more.property("contentItem")); assert b.p["FG_SCALE"] == 3; click("No"); assert b.p["FG_SCALE"] == 0; click("Rápido"); b.store(); assert v.load("42")["FG_SCALE"] == "1"; more.close(); QTest.qWait(400)
click("Maximizar"); assert win.visibility() == v.QWindow.Visibility.Maximized; click("Restaurar"); assert win.visibility() == v.QWindow.Visibility.Windowed  # sin barra de título, los botones son suyos
b.set("FG_FLOW_SCALE", 0.3); b.set("FG_MULTIPLIER", 4); b.pick(1)  # cambiar de juego guarda lo pendiente
p = v.load("42"); assert p["FG_FLOW_SCALE"] == "0.3" and p["FG_MULTIPLIER"] == "4" and p["FG_LOG"] == "1" and p["FG_FPS_LIMIT"] == "51" and p["FG_SMOOTH"] == "1", p
live = (v.CACHE / "ajustes").read_text().split(); assert "FG_MULTIPLIER=4" in live and "FG_FLOW_SCALE=0.3" in live, live  # y lo aplica al juego abierto
assert "FG_FREESYNC" not in p  # sin tocarlo, sigue al ajuste general
b.pick(0); b.set("FG_FREESYNC", 0); b.store(); assert v.load("42")["FG_FREESYNC"] == "0"
b.set("FG_FREESYNC", 1); b.store(); assert v.load("42")["FG_FREESYNC"] == "1"  # tocado, se queda
b.set("FG_MULTIPLIER", 1); b.set("FG_ADAPTIVE", 1); assert not b.rate["free"]  # Auto sí pone límite
b.set("FG_ADAPTIVE", 2); assert not b.rate["free"] and "Usted ve hasta" in b.rate["text"]; b.store(); assert v.load("42")["FG_ADAPTIVE"] == "2"  # y con 2 por dentro lo pone la capa
b.forget(); assert not (v.PROFILES / "42").exists() and b.p["FG_MULTIPLIER"] == 2 and b.p["FG_INSIDE"] == 0
assert b.rate["free"]
b.set("FG_INSIDE", 1); hz = round(app.primaryScreen().refreshRate()); assert b.rate["real"] == int(hz * 0.995 / 2) and b.rate["shown"] == 2 * b.rate["real"], b.rate
b.setScreenHz(144); assert b.rate["real"] == int(144 * 0.995 / 2) and b.rate["shown"] == 2 * b.rate["real"], b.rate; b.setScreenHz(hz)
b.set("FG_MULTIPLIER", 4); b.set("FG_FPS_LIMIT", hz // 2); r = b.rate; assert (r["real"], r["shown"]) == (hz // 4, hz // 4 * 4) and "frena" in r["note"], r  # nunca promete más que la pantalla
b.set("FG_SMOOTH", 1); r = b.rate; assert (r["real"], r["shown"]) == (hz // 2, hz) and r["note"] and "frena" not in r["note"], r
b.forget(); (v.PROFILES / "42").write_text("FG_MULTIPLIER=dos\nFG_FPS_LIMIT=auto\n\nbasura\n"); b.pick(0); assert b.p["FG_MULTIPLIER"] == 2 and b.p["FG_FPS_LIMIT"] == 0
(v.PROFILES / "42").write_text("FG_INSIDE=solo\nFG_SCALE=hibrido\nFG_PERFORMANCE=true\nFG_FLOW_SCALE=0,75\n"); b.pick(0)
assert b.p["FG_INSIDE"] == 1 and b.p["FG_SCALE"] == 3 and b.p["FG_PERFORMANCE"] == 1 and b.p["FG_FLOW_SCALE"] == 0.75, b.p
b.set("FG_SMOOTH", 1); b.store(); assert v.load("42")["FG_INSIDE"] == "solo" and v.load("42")["FG_SCALE"] == "3"  # preserva «solo»
b.set("FG_INSIDE", 0); b.store(); assert v.load("42")["FG_INSIDE"] == "0"
# FG_SHARPEN: 0-1 con dos decimales; apagado y sin tocar no ensucia el perfil
assert b.p["FG_SHARPEN"] == 0 and "FG_SHARPEN" not in v.load("42") and b.values()["FG_SHARPEN"] == "0.0"
b.set("FG_SHARPEN", 0.333); assert b.p["FG_SHARPEN"] == 0.33; b.store(); assert v.load("42")["FG_SHARPEN"] == "0.33"; b.read(); assert b.p["FG_SHARPEN"] == 0.33
for raw, want in (("7", 1.0), ("-1", 0.0), ("0,4", 0.4), ("0.456", 0.46), ("mucho", 0.0)):
    v.save("42", v.load("42") | {"FG_SHARPEN": raw}); b.read(); assert b.p["FG_SHARPEN"] == want, (raw, b.p["FG_SHARPEN"])
b.set("FG_SHARPEN", 0); b.store(); assert v.load("42")["FG_SHARPEN"] == "0.0"  # ya estaba en el perfil: se escribe el 0
v.save("42", {k: x for k, x in v.load("42").items() if k != "FG_SHARPEN"}); b.read(); b.set("FG_LOG", 1); b.store(); assert "FG_SHARPEN" not in v.load("42"); b.set("FG_LOG", 0); b.store()
# HUD: Backend.paused, togglePause() con «dentro» y FG_LOG
(v.CACHE / "dentro").write_text(""); (v.CACHE / "parado").unlink(missing_ok=True)
b.look(); assert not b.paused
b.togglePause(); assert b.paused and (v.CACHE / "parado").exists()
b.look(); assert b.paused
b.togglePause(); assert not b.paused and not (v.CACHE / "parado").exists()
(v.CACHE / "dentro").unlink(missing_ok=True)
b.set("FG_LOG", 1); b.store(); assert v.load("42")["FG_LOG"] == "1"
b.set("FG_LOG", 0); b.store(); assert v.load("42")["FG_LOG"] == "0"
b.set("FG_MANGOHUD", 1); b.store(); assert b.p["FG_SHOW_FPS"] == 1 and "FG_SHOW_FPS" not in v.load("42")  # sin tocarlo, va con MangoHud
b.set("FG_SHOW_FPS", 0); b.store(); assert v.load("42")["FG_SHOW_FPS"] == "0"
b.set("FG_MANGOHUD", 0); b.set("FG_MANGOHUD", 1); b.store(); assert b.p["FG_SHOW_FPS"] == 0  # tocado, se queda
v.save("42", {k: x for k, x in v.load("42").items() if k not in ("FG_SHOW_FPS", "FG_MANGOHUD")}); ajustes = v.CACHE / "ajustes"; ajustes.write_text("FG_SHOW_FPS=1\n")
b.read(); assert v.running() == "42" and b.p["FG_SHOW_FPS"] == 1 and b.p["FG_MANGOHUD"] == 0  # MANGOHUD=1 en Steam: otro cambio no lo apaga
b.set("FG_PERFORMANCE", 1 - b.p["FG_PERFORMANCE"]); b.store(); assert "FG_SHOW_FPS=1" in ajustes.read_text() and "FG_SHOW_FPS" not in v.load("42")
b.set("FG_SHOW_FPS", 0); b.store(); assert "FG_SHOW_FPS=0" in ajustes.read_text() and v.load("42")["FG_SHOW_FPS"] == "0"
hud_engine = v.show(b, hud=True); assert hud_engine.rootObjects(), "no carga hud.qml"
def dim(i): return min(i.opacity(), dim(i.parentItem()) if i.parentItem() else 1)
def lying(root): return [i.property("key") for i in items(root.contentItem()) if i.property("key") and i.metaObject().indexOfProperty("checked") >= 0 and (dim(i) < 1) == i.isEnabled()]
for on in (0, 1):  # gris y bloqueado van siempre juntos
    for k, val in (("FG_EXTRAPOLATE", on), ("FG_SMOOTH", 1), ("FG_LOW_LATENCY", 1), ("FG_ADAPTIVE", 2 * on)): b.set(k, val)
    QTest.qWait(200); hud = hud_engine.rootObjects()[0]; found = {i.property("key"): i for i in items(hud.contentItem()) if i.metaObject().indexOfProperty("checked") >= 0 and i.property("key")}
    assert len(found) > 5 and not lying(hud), lying(hud); assert found["FG_SMOOTH"].isEnabled() == (not on) and found["FG_LOW_LATENCY"].isEnabled()
    assert not [i for i in items(win.contentItem()) if i.property("key") == "FG_SMOOTH" and i.isEnabled() == bool(on)], "ventana"
def own(i): return next((c for c in i.children() if c.metaObject().indexOfProperty("of") >= 0 and c.metaObject().indexOfProperty("box") >= 0), None)
def explained(root, top=None):  # todo lo que se toca tiene explicación, y sale al pasar el ratón, también en gris
    b.say(""); QTest.qWait(50); lost, seen = [], set()  # un aviso que caduca a media pasada mueve los botones bajo el ratón
    for i in [i for i in items(top or root.contentItem()) if i.isVisible() and i.width() > 0]:
        up = i
        while up and not (own(up) and own(up).property("box").property("text")): up = up.parentItem()
        if not up and (i.metaObject().indexOfProperty("checkable") >= 0 or i.metaObject().indexOfProperty("live") >= 0) and i.property("text") not in ("Minimizar", "Maximizar", "Cerrar", "Cerrar (Esc / Insert)", ""): lost.append((i.property("text"), "sin explicación"))
        tip = own(i)
        if not tip or not i.metaObject().indexOfProperty("of") < 0 and not i.property("of"): continue
        box = i.parentItem()
        while box and box.metaObject().indexOfProperty("contentY") < 0: box = box.parentItem()
        if box: box.setProperty("contentY", max(0, min(box.property("contentHeight") - box.height(), i.mapToItem(box.property("contentItem"), QPointF(0, 0)).y() - 90)))
        of, tip = tip.property("of"), tip.property("box"); tip.setProperty("delay", 0); QTest.mouseMove(root, v_point(2, 2)); QTest.qWait(30)
        at = i.mapToScene(QPointF(i.width() / 2, i.height() / 2)); QTest.mouseMove(root, at.toPoint()); QTest.qWait(150)
        body = tip.property("contentItem").parentItem(); r = body.mapRectToScene(QRectF(0, 0, body.width(), body.height()))
        if not (tip.property("visible") and tip.property("text")) or r.contains(at) or r.left() < 0 or r.top() < 0 or r.right() > root.width() or r.bottom() > root.height(): lost.append((of, tip.property("visible"), i.isEnabled(), r, at))
        seen.add(of)
    QTest.mouseMove(root, v_point(2, 2)); return lost, seen
from PyQt6.QtCore import QPoint as v_point, QRectF
# Suavizar y Extrapolar no pueden estar a la vez: al activar una, la otra queda apagada
b.set("FG_EXTRAPOLATE", 0); b.set("FG_SMOOTH", 1); assert b.p["FG_SMOOTH"] == 1
b.set("FG_EXTRAPOLATE", 1); assert b.p["FG_SMOOTH"] == 0
b.set("FG_SMOOTH", 1); assert b.p["FG_SMOOTH"] == 0
b.set("FG_EXTRAPOLATE", 1); b.set("FG_INSIDE", 1); b.set("FG_ADAPTIVE", 0); QTest.qWait(200)
lost, seen = explained(hud); assert not lost, lost
b.set("FG_ADAPTIVE", 2); QTest.qWait(200); lost, more_seen = explained(hud); assert not lost, lost; seen |= more_seen
def sharp(root, top=None): return [i for i in items(top or root.contentItem()) if i.property("key") == "FG_SHARPEN"]
for page in (2, 1):
    hud.setProperty("page", page); QTest.qWait(200)
    lost, more_seen = explained(hud); assert not lost, lost; seen |= more_seen
for inside in (0, 1):  # RCAS disponible en ambos modos
    b.set("FG_INSIDE", inside); QTest.qWait(200)
    s = sharp(hud); assert len(s) == 1 and s[0].isEnabled() and dim(s[0]) == 1, ("hud", inside, s)
    lost, more_seen = explained(hud, s[0]); assert not lost and "FG_SHARPEN" in more_seen, (lost, more_seen); seen |= more_seen
    more.open(); QTest.qWait(400); s = sharp(win, more.property("contentItem")); assert len(s) == 1 and s[0].isEnabled() and dim(s[0]) == 1, ("ventana", inside, s)
    lost, more_seen = explained(win, s[0]); more.close(); QTest.qWait(400); assert not lost and "FG_SHARPEN" in more_seen, (lost, more_seen); seen |= more_seen
lost, more_seen = explained(win); assert not lost, lost; seen |= more_seen
more.open(); QTest.qWait(400); lost, more_seen = explained(win, more.property("contentItem")); more.close(); QTest.qWait(400)
seen |= more_seen; assert not lost, lost
b.set("FG_INSIDE", 0); more.open(); QTest.qWait(400); lost, more_seen = explained(win, more.property("contentItem")); more.close(); QTest.qWait(400)
seen |= more_seen; assert not lost, lost
# «Recomendar perfil»: explica, enseña los cambios y solo los guarda al pulsar Aplicar
b.forget(); b.set("FG_INSIDE", 0); b.set("FG_MULTIPLIER", 4); b.set("FG_SMOOTH", 1); b.store(); was = dict(b.p)
b.measurements.snapshots[b.key] = dict(count=20, baseFps=90.1, hz=180, source=[2560, 1440])
lab, advice = (win.findChild(QObject, n) for n in ("lab", "advice")); lab.open(); QTest.qWait(400)
lost, more_seen = explained(win, lab.property("contentItem")); assert not lost, lost; seen |= more_seen
click("Recomendar perfil", lab.property("contentItem")); QTest.qWait(400); assert advice.property("visible") and b.p == was
lost, more_seen = explained(win, advice.property("contentItem")); assert not lost, lost; seen |= more_seen
click("Aplicar", advice.property("contentItem")); QTest.qWait(400); assert not advice.property("visible") and b.p == was | {"FG_MULTIPLIER": 2}, b.p
assert v.load("42")["FG_MULTIPLIER"] == "2" and v.load("42")["FG_SMOOTH"] == "1"; lab.close(); QTest.qWait(400)
assert set(v.TIPS) - seen <= {"limitar", "pantalla", "actualizar"}, set(v.TIPS) - seen  # solo salen a veces: con un límite que no cuadra, con varias pantallas y con versión nueva
del hud_engine, hud, found
b.forget()
(v.HOME / ".local/share/Steam/steamapps/common/Cuarenta y dos/EasyAntiCheat").mkdir(); b2 = v.Backend(); assert b2.p["FG_INSIDE"] == 0 and "apagado" in b2.why; b2.set("FG_INSIDE", 1); assert "Cuidado" in b2.why; b2.timer.stop()
mine = next(i for i, g in enumerate(b2.games) if g["name"] == "Mío"); b2.pick(mine); assert b2.p["FG_INSIDE"] == 0 and "en línea" in b2.why
for h in range(0, 360, 5):  # cualquier arte da colores que se leen
    img = v.QImage(48, 32, v.QImage.Format.Format_RGB32); img.fill(v.QColor.fromHsv(h, 255, 255)); c = v.palette(img, "")
    assert min(v.contrast(c[k], c["raised"]) for k in ("text", "soft")) >= 4.5 and v.contrast(c["accent"], c["base"]) >= 4.5, h
v.PROFILES = v.Path("/proc/no"); b.set("FG_PERFORMANCE", 1); b.store(); assert "No se pudo guardar" in b.message
b.timer.stop(); del win, engine
PY
  env -i HOME="$t" PATH="$t/bin:$PATH" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1 python3 "$t/v.py" || { mal=1; echo "MAL ventana"; }
  kill "$(cut -d' ' -f1 "$t/.cache/freegeneration/juego")"
  sleep 0.2
  # Sin juego abierto: --hud no elige el primero; y con proceso no-Steam, running() recupera FREEGENERATION_CLAVE
  env -i HOME="$t" PATH="$t/bin:$PATH" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software python3 - <<'PY' || { mal=1; echo "MAL running/hud"; }
import subprocess, sys, time
from pathlib import Path
from PyQt6.QtGui import QGuiApplication
sys.path.insert(0, str(Path(".").resolve()))
import ventana as v
app = QGuiApplication(sys.argv)
(v.CACHE / "juego").unlink(missing_ok=True)
assert v.running(force=True) is None
bh = v.Backend(hud=True); assert bh.game["key"] == "", bh.game
# Sin force=True no re-escanea /proc durante 5 s
p = subprocess.Popen(["sleep", "5"], env={"FREEGENERATION_JUEGO": "999999", "FREEGENERATION_CLAVE": "juego-demo.exe"})
try:
    assert v.running() is None  # cacheado (último escaneo < 5 s)
    assert v.running(force=True) == "juego-demo.exe"
finally:
    p.terminate(); p.wait()
PY
else echo "Ventana sin probar: falta PyQt6 con QtQuick"; fi

# Punto 4: fuentes no-Steam (Heroic, Lutris, emuladores), selector de pantalla y recálculo de Hz
if python3 -c 'import PyQt6.QtQuick' 2>/dev/null; then
  cat > "$t/n.py" <<'PY'
import sys; sys.path.insert(0, "."); sys.dont_write_bytecode = True
import sqlite3
import ventana as v
app = v.QGuiApplication([])

h = v.HOME / "heroic"; (h / "gog_store").mkdir(parents=True)
(h / "gog_store/installed.json").write_text('{"installed": [{"appName": "witcher3", "install_path": "/games/witcher", "title": "Witcher 3"}]}')
(h / "legendaryConfig/legendary").mkdir(parents=True)
(h / "legendaryConfig/legendary/installed.json").write_text('{"fortnite": {"title": "Fortnite", "install_path": "/games/fortnite", "executable": "/games/fortnite/Fortnite.exe"}}')
(h / "sideload_apps").mkdir(parents=True)
(h / "sideload_apps/library.json").write_text('{"games": [{"app_name": "mi-juego", "title": "Mi Juego", "install": {"executable": "/games/mi/mi.bin", "platform": "linux"}}]}')
(h / "nile_config/nile").mkdir(parents=True)
(h / "nile_config/nile/installed.json").write_text("{roto")  # roto: no debe tumba la lectura
(h / "images-cache").mkdir()
(h / "images-cache/witcher3.png").write_bytes(b"")
games = v.heroic_games(config_dirs=[h])
assert games["witcher3"] == ("Witcher 3", "", "/games/witcher", str(h / "images-cache/witcher3.png")), games
assert games["Fortnite"][0] == "Fortnite" and games["Fortnite"][2] == "/games/fortnite", games
assert games["mi"][0] == "Mi Juego", games

ld = v.HOME / "lutris"; (ld / "coverart").mkdir(parents=True)
(ld / "coverart/witcher.jpg").write_bytes(b"")
con = sqlite3.connect(ld / "pga.db")
con.execute("CREATE TABLE games (slug TEXT, name TEXT, directory TEXT, runner TEXT, installed INT)")
con.execute("INSERT INTO games VALUES ('witcher', 'Witcher 3', '/games/w', 'wine', 1)")
con.execute("INSERT INTO games VALUES ('dying', 'Dying Light', '/games/d', 'wine', 0)")
con.commit(); con.close()
games = v.lutris_games(lutris_dir=ld)
assert set(games) == {"witcher"} and games["witcher"] == ("Witcher 3", "", "/games/w", str(ld / "coverart/witcher.jpg")), games

eb = v.HOME / "emb"; eb.mkdir()
(eb / "cemu").write_text("#!/bin/sh\n"); (eb / "cemu").chmod(0o755)
assert v.emulator_games(path_env=str(eb)) == {"cemu": ("Cemu", "", "", "")}
assert v.emulator_games(path_env=str(v.HOME / "ausente")) == {}

v.PROFILES = v.HOME / "nperfiles"  # sin perfiles_previos, para que la lista sea solo el Steam de mentira
ns = v.HOME / "nsteam"; (ns / "steamapps").mkdir(parents=True)
(ns / "steamapps/appmanifest_9.acf").write_text('"AppState"\n{\n"appid" "9"\n"name" "Nueve"\n"installdir" "Nueve"\n}')
b = v.Backend(steam=ns, screens=[{"name": "", "hz": 0, "label": "Automática (ventana)"}, {"name": "A", "hz": 180, "label": "A · 180 Hz"}, {"name": "B", "hz": 144, "label": "B · 144 Hz"}])
assert b.games[0]["name"] == "Nueve" and b.games[0]["source"] == "steam", b.games
b.pick(0); b.set("FG_INSIDE", 1)
b.selectScreen(1); assert b.selectedScreen == 1 and b._hz == 180 and b.rate["real"] == int(180 * 0.995 / 2), b.rate
b.selectScreen(2); assert b._hz == 144 and b.rate["real"] == int(144 * 0.995 / 2), b.rate
b.selectScreen(0); assert b.selectedScreen == 0 and b._hz == b._window_hz
b.setScreenHz(120); assert b._hz == 120 and b._window_hz == 120, b.rate
b.timer.stop(); del b
PY
  env -i HOME="$t" PATH="$t/bin:$PATH" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software python3 "$t/n.py" || { mal=1; echo "MAL punto 4"; }
  # actualizar desde la ventana, contra un GitHub de mentira cuya primera suma está mal; la AppImage es un guion que deja lo que le piden
  cat > "$t/u.py" <<'PY'
import sys; sys.path.insert(0, "."); sys.dont_write_bytecode = True
import hashlib, http.server, os, threading
import ventana as v; from PyQt6.QtTest import QTest
h = v.HOME; app = v.QGuiApplication([]); sums = ["0" * 64]
exe = b'#!/bin/sh\n[ "$FALLA" ] && { echo "esta en marcha" >&2; exit 1; }\necho "$1 [$FG_APPIMAGE]" > "$HOME/instalado"\n'
class H(http.server.BaseHTTPRequestHandler):
    tag = "v9.10.0"
    def do_GET(self):
        r = {"/latest": b'{"tag_name": "%s"}' % self.tag.encode(), "/v9.10.0/SHA256SUMS.txt": f"{'1' * 64}  otro.zip\n{sums.pop() if sums and 'SUMS' in self.path else hashlib.sha256(exe).hexdigest()}  {v.APPIMAGE}\n".encode(), f"/v9.10.0/{v.APPIMAGE}": exe}.get(self.path)
        self.send_response(200 if r else 404); self.end_headers(); self.wfile.write(r or b"")
    def log_message(self, *_): pass
web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); threading.Thread(target=web.serve_forever, daemon=True).start()
u = f"http://127.0.0.1:{web.server_port}/"; v.LATEST, v.FILES = u + "latest", u
assert not v.VERSION.exists() and v.newer() == ""  # el repositorio no lleva versión: no busca
v.VERSION = h / "ap/version"; v.VERSION.parent.mkdir()
for mine, want in (("v9.9.9-3-gabc", "v9.10.0"), ("v9.10.0", ""), ("v9.10.0-1-gabc", ""), ("10.0.0", ""), ("abc1234", ""), ("", "")): v.VERSION.write_text(mine + "\n"); assert v.newer() == want, mine
v.VERSION.write_text("v9.9.9\n")
for H.tag in ("v9.10.0/../x", "9.99.0", "v٩.٩٩.٩", "v9.10"): assert v.newer() == "", H.tag
H.tag = "v9.10.0"
def wait(ok):
    for _ in range(200):
        if ok(): return
        QTest.qWait(50)
    raise AssertionError(b.message)
opened = []; popen = v.subprocess.Popen; v.subprocess.Popen = lambda a, **k: opened.append(a) if a == [v.COMMAND, "ventana"] else popen(a, **k)
b = v.Backend(steam=h / "nsteam", screens=[]); engine = v.show(b); wait(lambda: b.newVersion == "v9.10.0")
v.running = lambda force=False: "42"; b.update(); assert not b.updating and "Cierre el juego" in b.message
v.running = lambda force=False: None
def go(): b.say(""); b.update(); assert b.updating; wait(lambda: not b.updating)
go(); assert "dañada" in b.message and b.newVersion and not (h / "instalado").exists() and not opened, b.message
os.environ["FALLA"] = "1"; go(); assert "esta en marcha" in b.message and not opened, b.message; del os.environ["FALLA"]
mine = h / "mis programas/fg.AppImage"; mine.parent.mkdir(); mine.write_text("vieja"); os.environ.update(APPIMAGE=str(h / "otro"), APPDIR=str(h / "otrodir")); (h / "otro").write_text("ajeno")
(v.VERSION.parent / ".appimage-path").write_text(f"{mine}\n")
go(); assert b.message == "" and b.newVersion == "" and opened == [[v.COMMAND, "ventana"]], b.message
assert mine.read_bytes() == exe and os.access(mine, os.X_OK) and (h / "instalado").read_text() == f"--instalar [{mine}]\n" and (h / "otro").read_text() == "ajeno"
mine.unlink(); b.offer("v9.10.0"); go(); assert (h / "instalado").read_text() == "--instalar []\n" and not mine.exists() and not list(h.rglob("*.part")) and not (v.CACHE / v.APPIMAGE).exists()  # sin AppImage guardada no deja ninguna
web.shutdown(); web.server_close(); v.LATEST = u + "latest"; assert v.newer() == ""  # sin conexión, callada
b.offer("v9.10.0"); go(); assert "No se pudo actualizar" in b.message, b.message
b.timer.stop(); del engine, b
PY
  env -i HOME="$t" PATH="$t/bin:$PATH" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software python3 "$t/u.py" || { mal=1; echo "MAL actualizar"; }
else echo "Punto 4 sin probar: falta PyQt6 con QtQuick"; fi

cat > "$t/p.cpp" <<'C'
#include "ajustes.h"
#include "bench.h"
#include <cassert>
#include <fstream>
int adaptive(double hz, double fps, int from) { // KWin entrega las capturas en refrescos enteros: 90 fps en 180 Hz son 2, 2, 1 y 3
    FrameMean mean; int m = from, changes = 0; long at = 0;
    for (int i = 1; i < 4000; i++) {
        long n = long(i * hz / fps + (i * 7919 % 100) / 100.0); double gap = n - at; at = n;
        int k = adaptiveMultiplier(mean.add(gap), m); if (i > 200) changes += k != m; m = k;
    }
    assert(!changes); return m;
}
// Cuadros cada `base` ms ± jit, con uno `spike` ms más largo cada 40. Devuelve el hueco más largo entre dos imágenes y comprueba el paso y el movimiento.
double smooth(double base, double jit, double spike, int M, double refresh, double lat = 1.5, int* reals = nullptr) {
    Smoother s; Smoother::Out o[Smoother::MAX]; double at = 0, prev = 0, worst = 0, was = 0, off = 0; int shown = 0;
    for (int i = 0; i < 2000; i++) {
        const double before = at; at += base + jit * ((i * 7919 % 201) / 100.0 - 1) + (i % 40 == 39 ? spike : 0);
        if (refresh) at = std::round(at / refresh) * refresh;
        const int n = s.plan(at, lat, M, refresh, o); double t = 0; int made = 0;
        for (int k = 0; k < n; k++) {
            assert(o[k].t >= t && o[k].t <= 1 && o[k].at > prev); t = o[k].t; made += t < 1; if (reals && i > 100) *reals += t == 1;
            if (i > 100) {
                assert(o[k].at >= at + lat - base / M); worst = std::max(worst, o[k].at - prev); shown++;
                const double lag = o[k].at - (before + (at - before) * o[k].t); if (shown > 1) off = std::max(off, std::fabs(lag - was)); was = lag; // cuánto cambia el retraso de lo que se ve
            }
            prev = o[k].at;
        }
        assert(made < Smoother::MAX);
    }
    if (!spike && !refresh) assert(std::fabs(shown / 1899.0 - M) < 0.02 && off < 2 * jit + base / M / 4);
    return worst;
}
// FG_Adaptive=2: cada cuadro real sale una sola vez, a paso fijo, y solo se generan los que faltan hasta `goal` fps.
void fill(double fps, double goal, double jit, double refresh) {
    Smoother s; Smoother::Out o[Smoother::MAX]; const double pace = refresh ? refresh : 1000 / goal; double at = 0, prev = 0, first = 0; int shown = 0;
    for (int i = 0; i < 4000; i++) {
        at += 1000 / fps * (1 + jit * ((i * 7919 % 201) / 100.0 - 1));
        const double seen = refresh ? std::round(at / refresh) * refresh : at; double t = 0;
        const int n = s.plan(seen, 1.5, 2, refresh, o, pace);
        assert(n > 0 && o[n - 1].t == 1); // la real, la última
        for (int k = 0; k < n; k++) {
            assert(o[k].t >= t && (k == n - 1 || o[k].t < 1)); t = o[k].t;
            if (i > 100) { assert(std::fabs(o[k].at - prev - pace) < 0.01 && o[k].at >= seen + 1.5 - pace / 2); shown++; } else first = o[k].at;
            prev = o[k].at;
        }
    }
    assert(std::fabs(shown * 1000 / (prev - first) - 1000 / pace) < 0.5);
}
int main() {
    for (double fps : { 50, 60, 88, 100, 134, 150, 165 }) { fill(fps, 176.4, 0, 0); fill(fps, 176.4, 0.1, 0); fill(fps, 176.4, 0, 1000 / 180.0); }
    fill(134, 141, 0.05, 0);
    const double hz180 = 1000 / 180.0;
    assert(lowLatencyGap(hz180, hz180) == hz180 && lowLatencyGap(1000 / 90.0, hz180) > hz180 && lowLatencyGap(1000 / 90.0, hz180) < 1000 / 90.0 && lowLatencyGap(4, hz180) == 4 && lowLatencyGap(10, 0) == 6.7); // baja latencia en Windows
    assert(!fillGaps(1, true) && fillGaps(1.1, false) && fillGaps(1.03, true) && !fillGaps(1.03, false));
    for (int M = 2; M <= 4; M++) for (double base : { 8.0, 12.5, 16.7, 25.0 }) {
        assert(smooth(base, 0, 0, M, 0) < base / M * 1.01);                    // parejo sigue parejo
        assert(smooth(base, base * 0.1, 0, M, 0) < base / M * 1.05);           // el temblor desaparece
        assert(smooth(base, 0, base * 0.4, M, 0) < base / M * (M < 4 ? 1.1 : 2.1)); // y un tirón menor que la reserva
        assert(smooth(base, 0, 60, M, 0) < 60 + base / M);                     // uno mayor se nota menos
    }
    const double r = 1000 / 180.0;
    for (double fps : { 60, 80, 90 }) { const double st = r * std::max(1.0, std::floor(1000 / fps / 2 / r + 0.05)); assert(smooth(1000 / fps, 0, 0, 2, r) < st * 1.01); }
    for (int M = 2; M <= 6; M++) for (double lat = 0.5; lat < 6; lat += 0.5) { int n = 0; assert(smooth(M * r, 0, 0, M, r, lat, &n) < r * 1.01 && n > 1850); } // cada cuadro real se ve, caiga donde caiga
    { Smoother z; Smoother::Out o[Smoother::MAX]; z.plan(100, 1, 2, 0, o); z.plan(100, 1, 2, 0, o); assert(z.plan(116.6, 1, 2, 0, o) > 0 && z.next == z.next); } // gap 0 no envenena con NaN
    Settings a = settings();
    assert(a.mult == 3 && a.flow == 0.25f && a.perf && a.ui == 0 && a.adaptive && a.target == 141 && a.freesync == 0 && a.limit == 72 && a.log && a.smooth && !a.inside && !a.off);
    assert(a.set("FG_MULTIPLIER", "6") && a.mult == 6 && a.set("FG_MULTIPLIER", "3") && a.mult == 3);
    assert(!a.set("FG_MULTIPLIER", "7") && !a.set("FG_MULTIPLIER", "2x") && !a.set("FG_MULTIPLIER", "nan") && !a.set("FG_NADA", "1") && !a.set("FG_FLOW_SCALE", "") && a.mult == 3);
    assert(a.set("FG_TARGET_FPS", "auto") && a.target == 0);
    assert(a.set("FG_SCALE", "4") && a.scale == 4 && a.set("FG_SCALE", "5") && a.scale == 5);
    assert(a.set("FG_SCALE", "0") && a.scale == 0 && a.set("FG_SCALE", "anime") && a.scale == 5);
    assert(a.set("FG_SCALE", "0") && a.set("FG_SCALE", "2d") && a.scale == 5 && !a.set("FG_SCALE", "6") && a.scale == 5);
    assert(!a.video && a.set("FG_VIDEO", "1") && a.video && a.set("FG_VIDEO", "0") && !a.video);
    assert(a.set("FG_VIDEO", "true") && a.video && a.set("FG_VIDEO", "false") && !a.video);
    assert(!a.set("FG_VIDEO", "2") && !a.set("FG_VIDEO", "x") && !a.video);
    assert(a.cursorScale && a.set("FG_CURSOR_SCALE", "0") && !a.cursorScale && a.set("FG_CURSOR_SCALE", "1") && a.cursorScale);
    assert(a.set("FG_CURSOR_SCALE", "false") && !a.cursorScale && a.set("FG_CURSOR_SCALE", "true") && a.cursorScale);
    assert(!a.set("FG_CURSOR_SCALE", "2") && !a.set("FG_CURSOR_SCALE", "x") && a.cursorScale);
    assert(a.aspect == 0 && a.set("FG_ASPECT", "1") && a.aspect == 1 && a.set("FG_ASPECT", "2") && a.aspect == 2 && a.set("FG_ASPECT", "0") && a.aspect == 0);
    assert(a.set("FG_ASPECT", "llenar") && a.aspect == 1 && a.set("FG_ASPECT", "fill") && a.aspect == 1);
    assert(a.set("FG_ASPECT", "estirar") && a.aspect == 2 && a.set("FG_ASPECT", "stretch") && a.aspect == 2);
    assert(a.set("FG_ASPECT", "mantener") && a.aspect == 0 && a.set("FG_ASPECT", "keep") && a.aspect == 0);
    assert(!a.set("FG_ASPECT", "3") && !a.set("FG_ASPECT", "-1") && !a.set("FG_ASPECT", "x") && !a.set("FG_ASPECT", "") && a.aspect == 0);
    assert(a.cropTop == -1 && a.set("FG_CROP_TOP", "48") && a.cropTop == 48 && a.set("FG_CROP_TOP", "0") && a.cropTop == 0);
    assert(a.set("FG_CROP_TOP", "auto") && a.cropTop == -1 && !a.set("FG_CROP_TOP", "257") && !a.set("FG_CROP_TOP", "-1") && !a.set("FG_CROP_TOP", "x") && a.cropTop == -1);
    // Recorte de área cliente (SPA_META_VideoCrop, client_geometry de KWin, FG_CROP_TOP)
    {
        // V Rising: 1280x720 en ventana con barra KWin +48 px -> 1280x768 capturados
        const auto c1 = computeClientCrop(1280, 768, false, 0, 0, 0, 0, true, 100, 100, 1280, 768, 100, 148, 1280, 720, -1, 1.0);
        assert(c1.x == 0 && c1.y == 48 && c1.w == 1280 && c1.h == 720);
        // Con bordes laterales + barra superior
        const auto c2 = computeClientCrop(1284, 770, false, 0, 0, 0, 0, true, 10, 20, 1284, 770, 12, 68, 1280, 720, -1, 1.0);
        assert(c2.x == 2 && c2.y == 48 && c2.w == 1280 && c2.h == 720);
        // HiDPI 1.5x: lógico 853x512, cliente lógico (0, 32, 853, 480), captura física 1280x768
        const auto c3 = computeClientCrop(1280, 768, false, 0, 0, 0, 0, true, 0, 0, 853, 512, 0, 32, 853, 480, -1, 1.5);
        assert(c3.x == 0 && c3.y == 48 && c3.w == 1280 && c3.h == 720);
        // Sin decoración (borderless/fullscreen): no recorta nada
        const auto c4 = computeClientCrop(1280, 720, false, 0, 0, 0, 0, true, 0, 0, 1280, 720, 0, 0, 1280, 720, -1, 1.0);
        assert(c4.x == 0 && c4.y == 0 && c4.w == 1280 && c4.h == 720);
        // Anti doble recorte: si PipeWire ya entregó solo el cliente (1280x720) aunque win=1280x768
        const auto c5 = computeClientCrop(1280, 720, false, 0, 0, 0, 0, true, 100, 100, 1280, 768, 100, 148, 1280, 720, -1, 1.0);
        assert(c5.x == 0 && c5.y == 0 && c5.w == 1280 && c5.h == 720);
        // SPA_META_VideoCrop (buffer con padding) + client_geometry
        const auto c6 = computeClientCrop(1280, 784, true, 0, 0, 1280, 768, true, 100, 100, 1280, 768, 100, 148, 1280, 720, -1, 1.0);
        assert(c6.x == 0 && c6.y == 48 && c6.w == 1280 && c6.h == 720);
        // SPA_META_VideoCrop ya recortado al cliente: no vuelve a recortar
        const auto c7 = computeClientCrop(1280, 768, true, 0, 48, 1280, 720, true, 100, 100, 1280, 768, 100, 148, 1280, 720, -1, 1.0);
        assert(c7.x == 0 && c7.y == 48 && c7.w == 1280 && c7.h == 720);
        // FG_CROP_TOP=0 desactiva recorte de barra pero respeta SPA_META_VideoCrop
        const auto c8 = computeClientCrop(1280, 784, true, 0, 0, 1280, 768, true, 100, 100, 1280, 768, 100, 148, 1280, 720, 0, 1.0);
        assert(c8.x == 0 && c8.y == 0 && c8.w == 1280 && c8.h == 768);
        // FG_CROP_TOP explícito sin client_geometry (p.ej. modo portal) y clamp en ventana pequeña
        const auto c9 = computeClientCrop(1280, 768, false, 0, 0, 0, 0, false, 0, 0, 0, 0, 0, 0, 0, 0, 48, 1.0);
        assert(c9.x == 0 && c9.y == 48 && c9.w == 1280 && c9.h == 720);
        const auto c10 = computeClientCrop(320, 240, false, 0, 0, 0, 0, false, 0, 0, 0, 0, 0, 0, 0, 0, 256, 1.0);
        assert(c10.x == 0 && c10.y == 176 && c10.w == 320 && c10.h == 64);
    }
    // Integer Scaling (FG_Scale=4 / entero)
    {
        const auto s1 = computeIntegerScale(1280, 720, 2560, 1440);
        assert(s1.k == 2 && s1.upW == 2560 && s1.upH == 1440 && s1.offX == 0 && s1.offY == 0);
        const auto s2 = computeIntegerScale(640, 360, 2560, 1440);
        assert(s2.k == 4 && s2.upW == 2560 && s2.upH == 1440 && s2.offX == 0 && s2.offY == 0);
        const auto s3 = computeIntegerScale(320, 240, 2560, 1440);
        assert(s3.k == 6 && s3.upW == 1920 && s3.upH == 1440 && s3.offX == 320 && s3.offY == 0);
        const auto s4 = computeIntegerScale(800, 600, 2560, 1440);
        assert(s4.k == 2 && s4.upW == 1600 && s4.upH == 1200 && s4.offX == 480 && s4.offY == 120);
        const auto s5 = computeIntegerScale(1600, 900, 2560, 1440);
        assert(s5.k == 1 && s5.upW == 1600 && s5.upH == 900 && s5.offX == 480 && s5.offY == 270);
        const auto s6 = computeIntegerScale(1920, 1080, 2560, 1440);
        assert(s6.k == 1 && s6.upW == 1920 && s6.upH == 1080 && s6.offX == 320 && s6.offY == 180);
    }
    // Relación de aspecto al escalar (FG_ASPECT: 0 mantener, 1 llenar, 2 estirar)
    {
        // 4:3 (1280x960) en pantalla 16:9 (2560x1440) con escalador normal
        const auto m0 = computeAspectScale(1280, 960, 2560, 1440, 0, false);
        assert(m0.upW == 1920 && m0.upH == 1440 && m0.srcX == 0 && m0.srcY == 0 && m0.dstX == 320 && m0.dstY == 0 && m0.copyW == 1920 && m0.copyH == 1440 && m0.needsClear);
        const auto m1 = computeAspectScale(1280, 960, 2560, 1440, 1, false);
        assert(m1.upW == 2560 && m1.upH == 1920 && m1.srcX == 0 && m1.srcY == 240 && m1.dstX == 0 && m1.dstY == 0 && m1.copyW == 2560 && m1.copyH == 1440 && !m1.needsClear);
        const auto m2 = computeAspectScale(1280, 960, 2560, 1440, 2, false);
        assert(m2.upW == 2560 && m2.upH == 1440 && m2.srcX == 0 && m2.srcY == 0 && m2.dstX == 0 && m2.dstY == 0 && m2.copyW == 2560 && m2.copyH == 1440 && !m2.needsClear);
        // 21:9 (1920x800) en pantalla 16:9 (2560x1440) con llenar: recorta lateralmente sin barras
        const auto w1 = computeAspectScale(1920, 800, 2560, 1440, 1, false);
        assert(w1.upW == 3456 && w1.upH == 1440 && w1.srcX == 448 && w1.srcY == 0 && w1.copyW == 2560 && w1.copyH == 1440 && !w1.needsClear);
        // Integer scaling (scaleUsed == 4) respetando FG_ASPECT
        const auto i0 = computeAspectScale(320, 240, 2560, 1440, 0, true);
        assert(i0.k == 6 && i0.upW == 1920 && i0.upH == 1440 && i0.srcX == 0 && i0.srcY == 0 && i0.srcW == 320 && i0.srcH == 240 && i0.dstX == 320 && i0.dstY == 0 && i0.copyW == 1920 && i0.copyH == 1440 && i0.needsClear);
        const auto i1 = computeAspectScale(320, 240, 2560, 1440, 1, true);
        assert(i1.upW == 2560 && i1.upH == 1920 && i1.srcX == 0 && i1.srcY == 30 && i1.srcW == 320 && i1.srcH == 180 && i1.dstX == 0 && i1.dstY == 0 && i1.copyW == 2560 && i1.copyH == 1440 && !i1.needsClear);
        const auto i2 = computeAspectScale(320, 240, 2560, 1440, 2, true);
        assert(i2.upW == 2560 && i2.upH == 1440 && i2.srcX == 0 && i2.srcY == 0 && i2.srcW == 320 && i2.srcH == 240 && i2.dstX == 0 && i2.dstY == 0 && i2.copyW == 2560 && i2.copyH == 1440 && !i2.needsClear);
    }
    {
        Settings cfg;
        assert(cfg.set("FG_BALANCE", "2") && !cfg.set("FG_BALANCE", "3"));
        assert(Settings::effectiveFlow(cfg.balance, 0.5f) == 0.375f);
        assert(Settings::effectiveFlow(2, 0.25f) == 0.25f);
        assert(Settings::effectiveFlow(0, 0.5f) == 0.5f);
        FrameMean pace;
        for (int j = 0; j < 20; ++j) pace.add(16);
        assert(pace.performance(1, 3840 * 2160, 16, 3));
        assert(pace.performance(1, 2560 * 1440, 25, 3));
        assert(!pace.performance(1, 1280 * 720, 16, 2));
        assert(pace.performance(2, 1280 * 720, 16, 2));
    }
    assert(adaptiveMultiplier(1.9, 2) == 2 && adaptiveMultiplier(1.9, 1) == 1 && adaptiveMultiplier(1.8, 2) == 1); // el margen que evita el baile
    FrameMean f; f.add(33); int m = 1, n = 1; while (m < 2) { m = adaptiveMultiplier(f.add(50) / 25, m); n++; } assert(n < 20); // un primer cuadro raro se olvida pronto
    for (int from = 1; from <= 6; from++) {
        assert(adaptive(180, 90, from) == 2); assert(adaptive(180, 88, from) == 2); assert(adaptive(180, 60, from) == 3); assert(adaptive(180, 45, from) == 4);
        assert(adaptive(180, 36, from) == 5); assert(adaptive(180, 30, from) == 6); assert(adaptive(180, 20, from) == 6);
        assert(adaptive(180, 180, from) == 1); assert(adaptive(144, 72, from) == 2); assert(adaptive(180, 72, from) == 2);
    }
    // Grabador CSV (bench.h): métricas, percentiles, formato '.' y no colisión
    {
        fg_bench::Recorder rec;
        fg_bench::Meta meta{}; meta.mode = "layer"; meta.game = "demo 1"; meta.width = 2560; meta.height = 1440; meta.hz = 180.0; meta.mult = 2; meta.fp16 = true;
        assert(!rec.active());
        rec.start(meta, 1000.0);
        assert(rec.active());
        double ts = 1000.0;
        for (int i = 0; i < 200; i++) {
            const double dt = (i == 199) ? 25.0 : 8.333; // 1 tirón al final
            ts += dt;
            const bool real = (i % 2) == 1;
            rec.record(ts, i == 0 ? 0.0 : dt, real ? 16.667 : 0.0, 1.8, real, real ? 1.0f : 0.5f, 2, false, 12.5);
        }
        rec.record(ts + 1.0, 0.0, 0.0, 1.8, false, 0.5f, 2, true, 0.0); // 1 descartado
        const auto r1 = rec.stop();
        assert(!rec.active() && r1.ok);
        assert(r1.summary.presented == 200 && r1.summary.reals == 100 && r1.summary.generated == 100 && r1.summary.dropped == 1);
        assert(std::fabs(r1.summary.effectiveMult - 2.0) < 0.01);
        assert(std::fabs(r1.summary.p50Ms - 8.333) < 0.01 && r1.summary.maxMs > 24.9 && r1.summary.low1Fps < 80.0 && r1.summary.low1Fps > 35.0);
        assert(r1.summary.stutterPct > 0.4 && r1.summary.stutterPct < 1.0);
        assert(std::fabs(r1.summary.gpuMeanMs - 1.8) < 0.01 && std::fabs(r1.summary.e2eMeanMs - 12.5) < 0.01);
        std::ifstream cf(r1.csvPath); std::string hdr, row1;
        assert(std::getline(cf, hdr) && hdr == "ts_ms,present_ms,real_dt_ms,gpu_ms,is_real,t,mult,dropped,e2e_ms");
        assert(std::getline(cf, row1) && row1.find("8.333,0.000,") == 0);
        size_t commas = 0; for (char c : row1) commas += (c == ',');
        assert(commas == 8 && fg_bench::fileExists(r1.txtPath));
        // Segunda grabación en el mismo segundo no sobreescribe la primera
        rec.start(meta, 2000.0);
        rec.record(2008.0, 8.0, 16.0, 1.5, true, 1.0f, 2, false, 0.0);
        const auto r2 = rec.stop();
        assert(r2.ok && r2.csvPath != r1.csvPath && fg_bench::fileExists(r1.csvPath) && fg_bench::fileExists(r2.csvPath));
    }
    // PaceDt (guardia de 2 tirones seguidos) y FractionalPacer (fraccional baja latencia + EMA asimétrica)
    {
        for (int m : {3, 4}) {
            const double real = 1000.0 * m / 180;
            for (double sign : {-1.0, 1.0}) {
                PaceDt burst;
                burst.add(real);
                burst.add(real * (1 + sign * 0.8));
                assert(burst.add(real * (1 - sign * 0.8)) == real);
            }
        }
        PaceDt pd;
        for (int i = 0; i < 10; i++) pd.add(16.667);
        assert(std::fabs(pd.value - 16.667) < 0.01);
        assert(std::fabs(pd.add(40.0) - 16.667) < 0.01 && pd.odd);        // 1 tirón aislado se ignora
        assert(std::fabs(pd.add(16.667) - 16.667) < 0.01 && !pd.odd);     // vuelve normal sin perturbar dt
        pd.add(33.333); assert(pd.odd && std::fabs(pd.value - 16.667) < 0.01);
        assert(std::fabs(pd.add(33.333) - 33.333) < 0.01 && !pd.odd);     // 2 seguidos sí reajustan al instante

        for (double fps : { 55.0, 72.0, 120.0, 160.0 }) {
            FractionalPacer fp; Smoother::Out o[Smoother::MAX];
            const double dtMs = 1000.0 / fps, paceMs = 1000.0 / 176.4;
            int totalOut = 0;
            for (int i = 0; i < 500; i++) {
                const int n = fp.plan(dtMs, paceMs, 0.0, o);
                assert(n >= 1 && n <= Smoother::MAX && o[0].at == 0.0 && o[n - 1].t == 1.0f);
                for (int k = 1; k < n; k++) assert(o[k].t > o[k - 1].t && o[k].at > o[k - 1].at);
                totalOut += n;
            }
            const double want = dtMs / paceMs;
            assert(std::fabs(totalOut / 500.0 - want) < 0.02);
        }
        // Con refreshMs > 0 (180 Hz) los t siguen siendo estrictamente crecientes
        {
            FractionalPacer fp; Smoother::Out o[Smoother::MAX];
            for (int i = 0; i < 100; i++) {
                const int n = fp.plan(1000.0 / 68.0, 1000.0 / 180.0, 1000.0 / 180.0, o);
                assert(n >= 1 && o[n - 1].t == 1.0f);
                for (int k = 1; k < n; k++) assert(o[k].t > o[k - 1].t && o[k].at > o[k - 1].at);
            }
        }
        // EMA asimétrica: baja más rápido (0.30) de lo que sube (0.22)
        {
            FractionalPacer up, dn; Smoother::Out o[Smoother::MAX];
            up.plan(15.0, 10.0, 0.0, o); // ratio = 1.5
            dn.plan(30.0, 10.0, 0.0, o); // ratio = 3.0
            up.plan(30.0, 10.0, 0.0, o); // sube hacia 3.0 -> +0.22 * 1.5 = +0.33
            dn.plan(15.0, 10.0, 0.0, o); // baja hacia 1.5 -> -0.30 * 1.5 = -0.45
            assert(std::fabs(dn.ratio - 3.0) > std::fabs(up.ratio - 1.5));
        }
    }
    // VideoCadenceDedup (FG_VIDEO=1): anime 12->24 fps (2:2), pulldown 3:2, 24 fps puro, escena estática (>maxDupRun) y reset
    {
        const double gap24 = 1000.0 / 24.0;
        const double gap60 = 1000.0 / 60.0;
        // 1) Anime 12->24 fps (A, A, B, B, C, C): omite duplicados y entrega 2 * gap en B y C
        {
            VideoCadenceDedup d;
            const bool dups[] = { false, true, false, true, false, true };
            auto s0 = d.feed(dups[0], gap24); assert(!s0.skip && std::fabs(s0.effectiveDt - gap24) < 1e-6);
            auto s1 = d.feed(dups[1], gap24); assert(s1.skip && s1.effectiveDt == 0.0);
            auto s2 = d.feed(dups[2], gap24); assert(!s2.skip && std::fabs(s2.effectiveDt - 2.0 * gap24) < 1e-6);
            auto s3 = d.feed(dups[3], gap24); assert(s3.skip && s3.effectiveDt == 0.0);
            auto s4 = d.feed(dups[4], gap24); assert(!s4.skip && std::fabs(s4.effectiveDt - 2.0 * gap24) < 1e-6);
            auto s5 = d.feed(dups[5], gap24); assert(s5.skip && s5.effectiveDt == 0.0);
            assert(d.totalUnique == 3 && d.totalDups == 3);
        }
        // 2) Pulldown 3:2 (A, A, A, B, B, C): omite duplicados y entrega 3 * gap en B y 2 * gap en C
        {
            VideoCadenceDedup d;
            auto a0 = d.feed(false, gap60); assert(!a0.skip && std::fabs(a0.effectiveDt - gap60) < 1e-6);
            auto a1 = d.feed(true, gap60);  assert(a1.skip && a1.effectiveDt == 0.0);
            auto a2 = d.feed(true, gap60);  assert(a2.skip && a2.effectiveDt == 0.0);
            auto b0 = d.feed(false, gap60); assert(!b0.skip && std::fabs(b0.effectiveDt - 3.0 * gap60) < 1e-6);
            auto b1 = d.feed(true, gap60);  assert(b1.skip && b1.effectiveDt == 0.0);
            auto c0 = d.feed(false, gap60); assert(!c0.skip && std::fabs(c0.effectiveDt - 2.0 * gap60) < 1e-6);
            assert(d.totalUnique == 3 && d.totalDups == 3);
        }
        // 3) 24 fps puro (A, B, C): no omite ninguno
        {
            VideoCadenceDedup d;
            for (int i = 0; i < 3; i++) {
                auto st = d.feed(false, gap24);
                assert(!st.skip && std::fabs(st.effectiveDt - gap24) < 1e-6);
            }
            assert(d.totalUnique == 3 && d.totalDups == 0);
        }
        // 4) Escena estática (>4 duplicados seguidos): deja pasar tras maxDupRun = 4 y no se queda congelado
        {
            VideoCadenceDedup d;
            auto u0 = d.feed(false, gap24); assert(!u0.skip && std::fabs(u0.effectiveDt - gap24) < 1e-6);
            for (int i = 0; i < 4; i++) {
                auto dp = d.feed(true, gap24);
                assert(dp.skip && dp.effectiveDt == 0.0);
            }
            assert(d.dupRun == 4 && d.totalDups == 4);
            auto pass1 = d.feed(true, gap24);
            assert(!pass1.skip && std::fabs(pass1.effectiveDt - 5.0 * gap24) < 1e-6 && d.pendingDt == 0.0);
            auto pass2 = d.feed(true, gap24);
            assert(!pass2.skip && std::fabs(pass2.effectiveDt - gap24) < 1e-6);
        }
        // 5) reset() limpia racha y tiempo pendiente (cortes de escena / salir de FG_VIDEO=1)
        {
            VideoCadenceDedup d;
            d.feed(false, gap24);
            assert(d.feed(true, gap24).skip && d.dupRun == 1 && d.pendingDt > 0.0);
            d.reset();
            assert(d.dupRun == 0 && d.pendingDt == 0.0);
            auto after = d.feed(false, gap24);
            assert(!after.skip && std::fabs(after.effectiveDt - gap24) < 1e-6);
        }
    }
}
C
rm -f "$F" # sin restos de pruebas anteriores, se salte o no la ventana
l FG_Multiplier=3 FG_Flow_Scale=0.25 FG_Performance=1 FG_UI_Threshold=0 FG_Adaptive_FG=true FG_Target_FPS=141 FG_FreeSync=0 FG_FPS_Limit=72 FG_Smooth=1 FG_Log=1 ./freegeneration
c++ -std=c++17 -Wall -Wextra -I.. "$t/p.cpp" -o "$t/p" && HOME="$t" "$t/p" || mal=1
c++ -std=c++17 -Wall -Wextra test_pacing.cpp -o "$t/ritmo" && "$t/ritmo" || mal=1
c++ -std=c++17 -Wall -Wextra test_fps.cpp $(pkg-config --cflags --libs cairo) -o "$t/fps" && "$t/fps" || mal=1
[ $mal = 0 ] && echo Bien || exit 1
