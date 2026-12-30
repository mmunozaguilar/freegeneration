#!/usr/bin/env fish
# Compila e instala en la carpeta personal, sin sudo. Para quitarlo: fish instalar.fish quitar
set -l lib ~/.local/lib/freegeneration
set -l bin ~/.local/bin/freegeneration
set -l app ~/.local/share/applications/freegeneration.desktop # KWin solo deja capturar a programas declarados aquí
set -l menu ~/.local/share/applications/freegeneration-ajustes.desktop # la ventana de ajustes, en el menú
set -l hudmenu ~/.local/share/applications/freegeneration-hud.desktop # el menú HUD flotante
set -l key ~/.local/share/kglobalaccel/freegeneration.desktop # atajo de teclado
set -l hudkey ~/.local/share/kglobalaccel/freegeneration-hud.desktop # atajo de teclado del HUD
function soltar -a app # KDE no suelta en caliente el atajo de un .desktop borrado: hay que quitárselo
    busctl --user call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel unregister ss $app.desktop _launch >/dev/null 2>&1
    kbuildsycoca6 --noincremental >/dev/null 2>&1
end
if pgrep -u $USER -f "^$HOME/.local/lib/(interpolador|freegeneration)/fuera" >/dev/null
    echo "Está en marcha: cierre el juego (o apáguelo con Ctrl+Alt+S) y repita." >&2
    exit 1
end
set -l capas ~/.local/share/vulkan/implicit_layer.d
if test "$argv[1]" = quitar
    rm -f $capas/{interpolador,freegeneration}.json
    rm -rf $lib $bin $app $key $menu $hudmenu $hudkey
    test -L ~/.local/bin/interpolador; and rm ~/.local/bin/interpolador
    soltar freegeneration
    soltar freegeneration-hud
    echo "Quitado. Los perfiles de los juegos siguen en ~/.config/freegeneration."
    exit
end
set -l src (path dirname (path resolve (status filename)))
set -l build ~/.cache/freegeneration/build
# El directorio de compilación puede venir de otra copia del repositorio (p. ej. un worktree):
# CMake se niega a reutilizarlo. Se limpia antes de compilar y no se toca ~/.local hasta que salga bien.
if test -f "$build/CMakeCache.txt"
    set -l old_src (sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$build/CMakeCache.txt" | head -n1)
    if test "$old_src" != "$src"
        rm -rf "$build"
    end
end
cmake -S $src -B $build >/dev/null || begin
    rm -rf "$build"
    cmake -S $src -B $build >/dev/null; or exit 1
end
cmake --build $build -j --target fuera freegeneration_capa >/dev/null; or exit 1
rm -rf $lib
mkdir -p $lib (path dirname $bin $app $key); or exit 1
if test -x $build/fps-key
    install -m755 $build/fps-key $lib/; or exit 1
end
install -m755 $build/fuera $build/libfreegeneration_capa.so $lib/; or exit 1
install -m644 $src/ventana.py $src/auto_perfil.py $src/ventana.qml $src/hud.qml $src/escala/LICENCIA-*.txt $lib/; or exit 1
git -C $src describe --tags --match 'v*' >$lib/version 2>/dev/null; or rm -f $lib/version # con él, la ventana avisa de versiones nuevas
install -m755 $src/freegeneration $bin; or exit 1
string replace @BIN@ $bin <$src/freegeneration-ajustes.desktop.in >$menu; or exit 1
string replace @BIN@ $bin <$src/freegeneration-hud.desktop.in >$hudmenu; or exit 1
python3 -c "import PyQt6.QtQuick" 2>/dev/null; or echo "La ventana de ajustes necesita PyQt6 con QtQuick (en Arch, python-pyqt6 y qt6-declarative). Lo demás funciona sin él." >&2
string replace @LIB@ $lib <$src/freegeneration.desktop.in >$app; or exit 1
cp $app $key; or exit 1
cp $hudmenu $hudkey; or exit 1
mkdir -p $capas; and string replace @LIB@ $lib/libfreegeneration_capa.so <$src/freegeneration.json.in >$capas/freegeneration.json; or exit 1 # dormida salvo que el lanzador elija ir por dentro
rm -f $capas/interpolador.json
# Antes se llamaba «interpolador»: pasa sus ajustes, quita su atajo y deja el nombre viejo como enlace para la línea de Steam
if test -d ~/.local/lib/interpolador
    for f in freesync freesync.antes
        test -e ~/.cache/interpolador/$f; and mv -n ~/.cache/interpolador/$f ~/.cache/freegeneration/
    end
    rm -rf ~/.local/lib/interpolador ~/.cache/interpolador ~/.local/share/{applications,kglobalaccel}/interpolador.desktop
    ln -sf freegeneration ~/.local/bin/interpolador
end
rm -f ~/.cache/freegeneration/mult # lo sustituye «ajustes»
soltar interpolador
if string match -qi '*kde*' "$XDG_CURRENT_DESKTOP"
    sleep 1
    busctl --user call org.kde.kglobalaccel /component/freegeneration_desktop org.kde.kglobalaccel.Component allShortcutInfos >/dev/null 2>&1
    or echo "KDE aún no reconoce Ctrl+Alt+S: cierre la sesión y vuelva a entrar." >&2
end
echo "Listo. Con «freegeneration %command%» en Steam se enciende solo; Ctrl+Alt+S apaga y enciende, Ctrl+Alt+O abre el HUD (en KDE). Ajustes: freegeneration --help"
