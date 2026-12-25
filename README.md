# freegeneration: generación de cuadros para Windows y Linux
[![CI](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml/badge.svg)](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml) [![Release](https://img.shields.io/github/v/release/mmunozaguilar/freegeneration)](https://github.com/mmunozaguilar/freegeneration/releases) [![Licencia MIT](https://img.shields.io/github/license/mmunozaguilar/freegeneration)](LICENSE)

Prototipo tipo Lossless Scaling: calcula flujo óptico en la GPU y presenta cuadros generados entre los reales.
No lee memoria ni vectores del juego, no toca sus archivos y no elude anticheats.

En Windows va siempre por fuera del juego: captura la ventana y dibuja encima, en una ventana transparente a los clics.
En Linux va también por fuera, salvo que usted pida [dentro](#dentro-o-por-fuera), que tiene menos retraso. Aun por fuera, algún anticheat puede rechazar ventanas superpuestas.

- **Windows:** DLL con Windows Graphics Capture y D3D11 + interfaz nativa (`freegeneration-gui.exe`) con bandeja del sistema y atajo `Ctrl+Alt+S`.
- **Linux:** programa aparte (`fuera`) para Wayland (**KDE Plasma 6** nativo, y respaldo automático vía **XDG Desktop Portal** con `ScreenCast` y `GlobalShortcuts` para GNOME, Hyprland y Sway) y capa Vulkan dentro del juego (`FG_Inside=1`, con `VK_PRESENT_MODE_FIFO_RELAXED_KHR`, prioridad alta de cola de cómputo y soporte para Gamescope/SteamOS).

Los dos comparten el algoritmo (`fg.hlsl`).

## Linux: instalar y usar
Necesita `cmake`, un compilador de C++, `glslang` y las cabeceras de Vulkan, Wayland, PipeWire y D-Bus (`dbus-1`). No usa sudo.

    fish linux/instalar.fish

1. Abra el juego en ventana **sin bordes**, con los FPS limitados a Hz ÷ multiplicador (con MangoHud se limitan solos, ver abajo).
2. Con `freegeneration %command%` en las opciones de lanzamiento de Steam **se enciende solo**: dentro, desde el primer cuadro; por fuera, cuando la ventana del juego lleva unos
   2 segundos delante. **Ctrl+Alt+S** lo apaga y lo vuelve a encender; sirve también para programas abiertos sin esa línea.
3. `FG_Multiplier=3 freegeneration` cambia el multiplicador en marcha. El resto, en [Ajustes](#ajustes).

**FreeSync:** con FreeSync activo a pantalla completa, KWin descarta los cuadros generados. Use el juego sin bordes, o
ejecute una vez `freegeneration freesync`: desde el siguiente encendido apaga FreeSync en el monitor del juego mientras
interpola y lo deja como estaba al apagar, al cerrar el juego o si el programa muere. Si se va la luz a medias, lo devuelve
en el siguiente encendido. Viene desactivado; repetir el comando lo desactiva.

**MangoHud:** va dentro del juego y solo cuenta los cuadros reales. Con esta línea en Steam añade otra, «En pantalla»,
con los FPS que de verdad salen al monitor («apagado» si no interpola):

    MANGOHUD=1 FG_Multiplier=2 ~/.local/bin/freegeneration %command%

Si no hay `fps_limit` en `MANGOHUD_CONFIG` ni en `MangoHud.conf`, pone Hz de la pantalla principal ÷ `FG_Multiplier`; con `FG_Adaptive=1`, `FG_Target_FPS` ÷ 2, sea cual sea `FG_Multiplier`; con `FG_Adaptive=2` no pone ninguno. En otra pantalla,
o si cambia el multiplicador en marcha, ponga usted el límite: `MANGOHUD_CONFIG=read_cfg,fps_limit=72`.

### Ventana de ajustes y perfiles
![Ventana de ajustes en Linux](docs/linux-ui.png)

«freegeneration» en el menú de aplicaciones, o `freegeneration ventana` (necesita PyQt6 con QtQuick: en Arch, `python-pyqt6` y
`qt6-declarative`). Las franjas de arriba enseñan los cuadros del juego y los generados; los colores salen del arte de cada juego, y F11 la
pone a pantalla completa. Un perfil por juego: se guarda
solo y, si el juego está abierto, se aplica al momento. En Steam basta con esta línea, igual para todos los juegos:

    ~/.local/bin/freegeneration %command%

Los perfiles son texto (`FG_X=valor`) en `~/.config/freegeneration/perfiles/`, con el número de Steam del juego o, sin Steam, el nombre del
programa. Lo que diga la línea de Steam manda sobre el perfil. La ventana lee los archivos de Steam, pero no los cambia.

### Dentro o por fuera
Lo decide usted, juego por juego:

- **Por fuera (de serie):** freegeneration no se carga en el juego. MangoHud sí, si lo enciende o pone `FG_FPS_Limit`. Algo más de retraso, y el juego debe ir en ventana sin bordes.
- **Dentro:** `FG_Inside=1` en la línea de Steam, o «Dentro del juego» en la ventana. Se carga en el juego, como `lsfg-vk`: menos retraso, y vale también a pantalla completa. Para juegos de un jugador.

- **No vaya dentro en juegos en línea.** Si pide dentro y ve un anticheat, avisa pero obedece. Reconoce los anticheats corrientes (EasyAntiCheat, BattlEye, GameGuard, EQU8, XIGNCODE…) por el nombre
  de sus archivos, y CS2, TF2, Dota 2 y Overwatch 2 por su número. Uno propio con otro nombre no lo ve, y cargar una capa en ese juego podría costarle la cuenta.
- Dentro vale para juegos de 64 bits en Vulkan o con Proton (D3D11 y D3D12), en SDR o en HDR (HDR10 y scRGB). Si no puede con el juego, a los 10 segundos entra por fuera;
  en ese caso no limita los FPS: apague «Dentro del juego» y los limitará la próxima vez.
- Por dentro limita sola los FPS del juego a la mitad de los Hz de la pantalla (a un tercio con 3x…) y quita el `fps_limit` de MangoHud, que contaría los generados.
- Ctrl+Alt+S y los cambios en vivo funcionan igual de las dos formas.

No lo use a la vez que `lsfg-vk`: poner `freegeneration` en la línea de Steam lo desactiva para ese juego, sin tocar nada más.
KWin solo deja capturar a programas declarados en un `.desktop`; el instalador crea el suyo en `~/.local/share`.
Para quitarlo todo: `fish linux/instalar.fish quitar`.

**AppImage (Linux):** para generar un paquete único (`dist/freegeneration-x86_64.AppImage`, necesita `appimagetool`):

    bash linux/build-appimage.sh

Al abrir la AppImage se sincroniza en `~/.local` (necesario para la captura de KWin y la capa Vulkan) y abre la ventana de ajustes; admite `--instalar`, `--quitar` y `--solo-ventana`.

#### Arch Linux / CachyOS (PKGBUILD)
Para instalarlo como paquete del sistema (`/usr/bin`, `/usr/lib/freegeneration` y `/usr/share/vulkan/implicit_layer.d/`) use [`packaging/aur/PKGBUILD`](packaging/aur/PKGBUILD):

    mkdir -p /tmp/freegeneration-aur && cp packaging/aur/PKGBUILD /tmp/freegeneration-aur/
    cd /tmp/freegeneration-aur && makepkg -si

Instala el ejecutable `freegeneration`, la capa Vulkan implícita, los accesos de escritorio, el icono y las licencias (`MIT` y `LGPL-3.0`). Las dependencias opcionales cubren la ventana de ajustes (`python-pyqt6`, `qt6-declarative`), MangoHud, Gamescope y el control de FreeSync en KDE (`kscreen`).

Para comparar calidad con un vídeo: `fish probar.fish video.mp4 2` (mitad izquierda original, derecha interpolada).

## Ajustes
Se escriben delante del comando, como los de LSFG. Da igual usar mayúsculas o minúsculas. En Steam:

    FG_Multiplier=2 FG_Performance=1 ~/.local/bin/freegeneration %command%

| Variable | Valores (de serie) | Qué hace |
|---|---|---|
| `FG_Multiplier` | 1 a 4 (2) | Cuadros en pantalla por cada cuadro del juego. 1 = sin generar |
| `FG_Performance` | 0 o 1 (0) | Un 23 % menos de GPU en 2x, con una pérdida pequeña (medida abajo) |
| `FG_Flow_Scale` | 0.25 a 1 (0.5) | Resolución a la que busca el movimiento |
| `FG_UI_Threshold` | 0 a 1 (0.5) | Protección del HUD: 0 = ninguna, 1 = máxima |
| `FG_Adaptive` | 0, 1 o 2 (0) | 1 = elige solo el multiplicador, siempre entero, para acercarse al objetivo sin pasarlo. 2 = el juego va a todo lo que pueda y [solo se generan los cuadros que faltan](#rellenar) (en Windows, igual que 1) |
| `FG_Target_FPS` | `auto` o fps (`auto`) | Objetivo de `FG_Adaptive`. `auto` = Hz de la pantalla |
| `FG_Smooth` | 0 o 1 (0) | Solo Linux, por fuera y por dentro. Ritmo parejo y tirones más cortos, a cambio de [algo más de retraso](#suavizar) |
| `FG_Scale` | `no`, `rapido` o `calidad` (`no`) | Solo Linux y solo por fuera. [Agranda el juego](#agrandar) hasta llenar la pantalla |
| `FG_Inside` | 0, 1 o `solo` (0) | Solo Linux y solo al abrir el juego. 1 = dentro, 0 = por fuera, `solo` = dentro y nunca por fuera (para juegos con lanzador propio, cuya ventana se interpolaría). [Lo elige usted](#dentro-o-por-fuera): no use 1 ni `solo` en juegos en línea |
| `FG_FPS_Limit` | `auto` o fps (`auto`) | Solo Linux. Tope del juego, sin contar los generados; manda sobre el `fps_limit` de MangoHud. Por fuera lo pone MangoHud (si no está activo, se carga sin dibujar nada) y solo vale al abrir el juego |
| `FG_MangoHud` | 0 o 1 (0) | Solo Linux y solo al abrir el juego. 1 = como `MANGOHUD=1` |
| `FG_FreeSync` | 0 o 1 | Solo Linux. 0 = apagarlo mientras interpola, 1 = no tocarlo. Sin ponerlo, manda `freegeneration freesync` |
| `FG_Log` | 0 o 1 (0) | Solo Linux. Medidas cada segundo en `journalctl --user` |

- Cada juego empieza con lo de su línea; lo que no se diga queda de serie.
- **Con el juego abierto**, en una terminal: `FG_Multiplier=3 freegeneration` cambia solo eso, al momento (`FG_Flow_Scale` reinicia la
  interpolación un instante; `FG_FreeSync` vale desde el próximo encendido). `freegeneration` a secas enseña los ajustes.
- Un valor malo o un nombre mal escrito no impide abrir el juego: sale un aviso y se usa el de serie.
- `freegeneration 3` y `freegeneration 2 %command%` siguen valiendo: son atajos de `FG_Multiplier`.
- **En Windows** son variables de entorno del programa que carga la DLL y se leen al cargarla: `set FG_Multiplier=3` antes de `host.exe`.

Opciones de LSFG que aquí no existen: fp16, versión del algoritmo, DLL y *shaders* propios, y las
que tocan la presentación del juego (`PACING_MODE`, `OVERRIDE_PRESENT_MODE`, `DEDICATED_PRESENT`, `GPU_HEADROOM`…).
`TARGET_CAP` lo cubre el tope de MangoHud de arriba.

## Windows: compilar y usar
Windows 10 1903 o posterior, Visual Studio 2022 con «Desarrollo para el escritorio con C++» y SDK de Windows 11.

    cmake -S . -B build -A x64
    cmake --build build --config Release
    build\Release\freegeneration-gui.exe

La ventana nativa (`freegeneration-gui.exe`) se queda en la bandeja del sistema, guarda perfiles por ejecutable (`.exe`) y un perfil global en `%LOCALAPPDATA%\freegeneration\config.ini`, puede activarse automáticamente al enfocar un juego con perfil y también permite activar/desactivar manualmente con **Ctrl+Alt+S**. También sigue disponible el cargador de consola (`build\Release\host.exe 2 0.5`).
En Windows ya funcionan `FG_Smooth`, `FG_Adaptive=2`, selección automática de la GPU del monitor del juego, recorte del área cliente (sin barra de título ni bordes), escalado rápido (`FG_Scale=rapido`, Lanczos3 + RCAS) y de calidad (`FG_Scale=calidad`, CuNNy 3×12 DS), y HDR scRGB opcional (`FG_HDR=0|1`, autodetección por defecto).

**Instalador de Windows desde Linux (mingw-w64):** genera `dist/freegeneration-setup-x64.exe` (instalador/desinstalador nativo Win32 sin permisos de administrador, con `freegeneration-gui.exe` en el menú Inicio, modo silencioso `/S` y desinstalación `/U`) y `dist/freegeneration-windows-x64.zip`:

    bash windows/build-installer.sh

| Función | Qué hace |
|---|---|
| `HRESULT Init()` | Trabaja sobre la ventana activa. `S_FALSE` si ya estaba en marcha. Si el juego se cierra, se puede volver a llamar |
| `void SetMultiplier(int)` | 1 a 4 cuadros mostrados por cada real (por defecto 2) |
| `void SetFlowScale(float)` | Resolución del flujo, 0,25 a 1 (por defecto 0,5) |
| `void SetPerformance(int)` / `SetUiThreshold(float)` / `SetAdaptive(int)` / `SetTargetFps(int)` / `SetSmooth(int)` / `SetScale(int)` | Cambios en vivo desde la GUI o un cargador propio |
| `void GetStats(int*, float*, float*, int*)` | Estado activo, FPS reales, FPS en pantalla y multiplicador actual |
| `void Shutdown()` | Quita el overlay y libera todo. Llámela antes de `FreeLibrary` |

## Archivos
- `ajustes.h`: las variables `FG_*`, comunes a los dos sistemas.
- `dllmain.cpp`: API, overlay y ritmo de presentación.
- `capture.h`: captura (Windows Graphics Capture).
- `interpolator.h` y `fg.hlsl`: interpolación con compute shaders de D3D11.
- `host.cpp`: cargador de ejemplo.
- `test.cpp`: banco de calidad y tiempo de GPU.
- `linux/fuera.cpp`: el programa de Linux: captura, ritmo y ventana encima.
- `linux/layer.cpp`: la capa de Vulkan que va dentro del juego. Duerme si el lanzador no la despierta. Mientras trabaja deja `~/.cache/freegeneration/dentro`, y `fuera` no entra.
- `linux/interpolator_vk.h`: las mismas pasadas de `interpolator.h`, en Vulkan.
- `linux/escala_vk.h` y `linux/escala/`: el agrandado. FSR 1 es de AMD (MIT) y CuNNy, de funnyplanter (LGPL-3); sus licencias van al lado y se instalan.
- `linux/video.cpp` y `probar.fish`: interpolan un vídeo.
- `linux/ventana.py` y `ventana.qml`: la ventana de ajustes (datos y aspecto).
- `linux/freegeneration`: el comando; carga el perfil del juego y pasa las `FG_*` a `~/.cache/freegeneration/ajustes`.
- `linux/prueba.sh`: prueba del comando, los ajustes, el multiplicador adaptativo y el ritmo de `FG_Smooth`.

## Cómo funciona
1. **Captura.** En Linux, KWin entrega solo la ventana del juego. En Windows, WGC con `CreateForWindow` entrega solo la ventana del juego. Desktop Duplication captura el
   escritorio completo, incluido nuestro overlay, y se realimentaría.
2. **Flujo.** Pirámide de luminancia. En cada nivel, bloques de 8×8 cada 4 píxeles: búsqueda, dos pasos de
   Lucas-Kanade y mediana 3×3. Si nada cercano encaja, prueba también 24 movimientos de zonas más lejanas del nivel anterior, porque una línea fina
   no se ve en pequeño y heredaría el del fondo. Se calcula en los dos sentidos.
   El cambio medio de luz de cada bloque casi no cuenta, así que un fundido no se confunde con movimiento. No es RAFT: una red neuronal costaría más GPU.
3. **Generación.** Cada píxel prueba 11 movimientos (quieto, los suyos y los de sus vecinos) y los promedia según
   su coste. Si los dos flujos no coinciden, el punto está tapado en un cuadro y el color sale del otro.
   Eso reduce los halos en los bordes. El color se lee con Catmull-Rom, que no ablanda la imagen como la lectura bilineal.
   En un cambio de plano no se mezcla: se enseña el cuadro real más cercano. Cuenta como corte si cambian a la vez la imagen
   y el movimiento, y el movimiento salta respecto al cuadro anterior; así una cámara rápida no lo dispara.
4. **Presentación.** Generados en `0, dt/M, …` y el real en `dt·(M−1)/M`, con un temporizador de alta resolución.

## Dependencias en Windows (todas del sistema)
| Biblioteca | Para qué |
|---|---|
| D3D11 (`d3d11`) | Texturas, compute shaders y puente con WGC |
| DXGI (`dxgi`) | Cadena de presentación *flip*, tearing, cola de 1 cuadro y prioridad de GPU |
| D3DCompiler (`d3dcompiler_47.dll`) | Compila `fg.hlsl` (va dentro de la DLL) al arrancar |
| WinRT (`runtimeobject`) | Windows Graphics Capture |
| DWM (`dwmapi`) | Posición real de la ventana, sin la sombra |

WGC según la versión: quitar el marco amarillo exige Windows 11; capturar a más de 60 FPS en 24H2 exige
[`MinUpdateInterval`](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession),
que ya se pone a 1 ms ([detalle](https://github.com/robmikh/Win32CaptureSample/issues/82)).

## Comparación con LSFG 4 en Linux (23-dic-2026)
RX 9070 XT, 2560x1440, 2x. LSFG es `lsfg-vk`, que va dentro del juego. Todo está medido en una pantalla virtual con programas de prueba y con vídeo,
no en un monitor con un juego comercial.

GPU por cuadro real en la 9070 XT (24 cuadros de vídeo): freegeneration **0,77 ms** (antes 1,37) y 0,59 con `FG_Performance=1` (antes 0,87).
LSFG dio ~1,52 ms en una medida anterior con otra escena, en la que freegeneration daba 1,50. Se deja de probar movimientos cuando el primero
ya encaja; en escenas que no encajan ahorra menos. En la gráfica integrada: 55,4 → 27,3 ms y 31,9 → 21,0.
Todo esto es **anterior a la búsqueda lejana**, que en la 9070 XT suma de 0,04 a 0,12 ms por cuadro real
(mediana de 6 en 4 vídeos y 4 escenas dibujadas: de 0,66–0,88 a 0,70–0,94 ms; con `FG_Performance=1`, de 0,58–0,67 a 0,63–0,74). En la integrada, entre un 1,4 y un 7 % más.

**Bordes finos** (dibujados sobre foto, 1440p 2x, media de 5 movimientos), PSNR en el borde / en el resto: antes 27,68 / 46,97, después 29,93 / 48,51, ahora **31,86 / 51,16**, LSFG
26,15 / 43,32 (medido una vez, no repetido). Salían dentados porque una línea fina en movimiento lento se tomaba por HUD quieto.
Lo último lo da la búsqueda lejana: el objeto que se cruza pasa de 24,81 a 31,94 dB en el borde. En vídeo real no cambia (43,96 → 43,97) y con
`FG_Performance=1` también mejora de media, aunque dos casos pierden algo (−0,2 dB en el borde de un cruce; 2,7 puntos más de píxeles malos en un rebote).
El umbral se eligió con estas mismas escenas.

**Cámara rápida con algo fino delante** (fondo a 45–85 px por cuadro, 15 escenas dibujadas), PSNR en el borde / en el resto: antes 21,41 / 40,65, ahora **24,14 / 42,43**, LSFG 23,45 / 38,74.
Gana en 11 de 15. Detrás del objeto encajan a la vez el fondo y el propio objeto, y se elegía mal; la pasada `Layers` separa las dos capas por zona. Lo que cuesta y lo que no arregla:
- GPU por cuadro real en la 9070 XT: de 0,70–0,94 a 0,81–1,15 ms; con `FG_Performance=1`, de 0,64–0,74 a 0,74–1,00.
- LSFG sigue ganando con la cámara más rápida y ciertas separaciones entre barras (la peor: 14,07 frente a 23,55 dB), y en un vídeo con fundido de brillo (cifras abajo).
- En una de las dos fotos empeora frente a lo de antes, de 0,8 a 8,9 dB en el borde, aunque sigue por encima de LSFG en 4 de 5. En vídeo real cambia de −0,7 a +0,2 dB.
- Los umbrales se eligieron con estas mismas escenas.

**Rejas y barandas** (barras cada 30–50 px, 6 escenas dibujadas, 24-dic-2026), PSNR en el borde / en el resto: antes 23,93 / 38,23, ahora **29,51 / 44,39**, LSFG 21,28 / 34,92.
- El movimiento saltaba a la barra de al lado, que encaja casi igual. Ahora, si el dibujo se repite, gana el movimiento de lo que hay alrededor. En HDR mejora lo mismo.
- Con barras cada 50 px y el fondo muy rápido sigue mal (16,56 dB; LSFG 14,69). El borde baja hasta 1,3 dB en algunas escenas (la peor, un cruce que parpadea 31,19 → 29,86). Vídeo real, igual (42,72 → 42,71).
- Cuesta de 0,04 a 0,20 ms por cuadro real en la RX 9070 XT. **Con `FG_Performance=1` no actúa**: se queda en 22,62 / 36,98 en estas escenas, porque ese modo se salta la segunda vuelta.

**Cambios de brillo** (16 escenas dibujadas), PSNR en el borde / en el resto: antes 18,04 / 24,65, ahora **21,72 / 28,59**, LSFG 17,92 / 26,21.
- Fundidos y parpadeos: por ejemplo, un cruce que funde a negro pasa de 20,89 a 33,41 dB en el borde (LSFG 13,45).
- Destellos, apagones y focos bruscos (9 de las 16): igual que antes e **igual que LSFG**. Se toman por corte y se enseña el cuadro real. Interpolarlos subía la media a 27,66 / 30,78,
  pero dejaba manchas de luz a la vista y estropeaba el HUD, así que se descartó.
- LSFG sigue ganando en el vídeo real con fundido (35,11 frente a 38,14 dB; antes 32,87).
- 19 vídeos reales: 42,56 → 42,73 dB (LSFG 41,76). Las 15 escenas rápidas: 24,14 / 42,43 → 25,94 / 42,43, aunque tres pierden entre 2 y 4 dB en el borde.
  Los 6 bordes finos: 30,05 / 49,60 → 30,37 / 49,17; con `FG_Performance=1` pierden algo (28,41 / 47,02 → 28,18 / 46,19).
- GPU por cuadro real en la 9070 XT: de 0,83–1,22 a 0,93–1,34 ms; con `FG_Performance=1`, de 0,70–1,03 a 0,79–1,13.
- Ajustado con estas mismas escenas. Sin medir en un juego real.

**Retraso añadido dentro del juego**, mediana en ms hasta que la imagen puede salir en un monitor FreeSync de 180 Hz. El monitor está simulado a partir de
los instantes de entrega. De 1 a 4 tandas cortas por caso. **Medido antes de repartir los cuadros a partes iguales** (ver «Reparto» abajo):

| Caso | LSFG | `FG_Inside=1` |
|---|---|---|
| 60 → 120 | **7,1–7,5** | 6,9–7,0; ya no vale: ahora ~9,5 (calculado) |
| 60 → 120, GPU cargada | **8,1** | 7,6–7,8; ya no vale: ahora ~10 (calculado) |
| 88 → 176 | 7,2–7,5 | **7,0–7,1** |
| 88 → 176, GPU cargada | 8,0 | **7,4** |
| 60 → 3x | 13,1–13,2 | **12,9** |
| 45 → 4x | **18,6** | 18,7 |

- Donde queda ventaja es pequeña (0,1–0,6 ms). Sin contar el monitor, LSFG entrega antes (1,6–5,6 ms frente a 6,7–7,6 en 2x), pero saca los cuadros tan juntos que el monitor los hace esperar.
- **Movimiento** (desviación entre lo que se ve y cuándo se ve): a 60 → 120, LSFG 33 % y freegeneration 0–3 %; a 88 → 176, empate (3–4 % y 2–3 %);
  a 3x y 4x gana LSFG (0 % frente a 3–4 %).
- **Reparto:** antes el cuadro real salía en cuanto la pantalla lo admitía. Ganaba retraso, pero a 60 → 120 los cuadros duraban 5,6 y 11,1 ms, y eso
  se ve como un serrucho en la gráfica de tiempos. Ahora todos duran lo mismo. Coste calculado, sin medir: +0,7 ms a 80 → 160 y +2,8 a 60 → 120, donde
  LSFG vuelve a ir por delante. Cuando los FPS por el multiplicador llenan los Hz (88 → 176, 60 → 3x, 45 → 4x) casi no cambia. El movimiento no se ha vuelto a medir.
- **Por fuera** (KDE virtual de 180 Hz), de captura a pantalla: 11,1 ms en régimen a 60 → 120 y 90 → 180; 16,7 a 3x; 22–28 a 4x. Sigue detrás de LSFG. En frío, o tras
  un tropiezo, puede estar en 16,7 ms unos segundos (22,2 a 3x); antes podía quedarse así hasta cerrar. 11,1 son dos refrescos, el mínimo práctico a 180 Hz.

### Suavizar
`FG_Smooth=1` guarda medio cuadro más y reparte las imágenes a ritmo fijo. Por dentro acorta los tirones; por fuera, además, llena todos los refrescos: a 80 FPS y 2x
en 180 Hz enseña 180 imágenes por segundo en vez de 160 (genera más, gasta algo más de GPU). Un parón más largo que esa reserva se sigue notando.

RX 9070 XT, 720p, juego de prueba a 80 FPS y 2x. Tiempo entre imágenes en ms: desviación / peor.

| Caso | Dentro, antes | Dentro, ahora | Dentro, `FG_Smooth=1` | Fuera | Fuera, `FG_Smooth=1` |
|---|---|---|---|---|---|
| Parejo | 0,94 / 7,41 | 0,09 / 6,48 | **0,01 / 6,28** | 1,84 / 11,13 | **0,00 / 5,56** |
| Tirón de 7 ms cada 20 cuadros | 1,57 / 14,34 | 1,74 / 13,19 | **0,50 / 12,57** | 2,01 / 11,13 | **0,83–0,93 / 11,13** |
| Tirón de 25 ms cada 20 cuadros | 4,31 / 32,24 | 4,79 / 32,15 | **2,94 / 29,01** | 3,84 / 27,82 | **1,62–2,11 / 22,26** |

- **Retraso por fuera**, de captura a pantalla: 16,7 → 22,3 ms a 80 y a 90 FPS, 16,7 → 27,8 a 60, 27,8 → 38,9 a 45 con 4x. Por dentro son unos 6 ms más a 80, calculados.
- Por fuera, 80 × 2 = 160 no encaja en 180 Hz fijos: sin `FG_Smooth` siempre hay serrucho. Con 90 FPS encaja solo.
- Falta probarlo con un juego de verdad y en un monitor con FreeSync.

**Imagen, 20 tríos de un solo juego** (Longshot, 1080p), PSNR total / en zonas móviles. Ganamos en 17 de 20:

| LSFG | Versión anterior | Ahora |
|---|---|---|
| 40,14 / 31,93 | 41,32 / 33,83 | **41,45 / 33,88** |

Los tres que gana LSFG (por 0,3 a 1,5 dB) tienen partículas y haces translúcidos, estructura repetida entre niebla o suelo mojado a mucha velocidad.

**HUD fijo con cámara rápida** (dibujado: texto, barra de vida, aro, mira y panel translúcido, fondo a 24–110 px por cuadro), PSNR en el HUD / en el resto:

| Caso | LSFG | Antes | Ahora |
|---|---|---|---|
| 8 escenas con las que se eligió el arreglo | 34,66 / 38,87 | 30,23 / 43,24 | **35,53 / 43,63** |
| 6 escenas reservadas, no usadas para elegir | 40,51 / 41,83 | 39,80 / **48,57** | **41,49** / 48,45 |

- La separación en capas trataba el HUD quieto como un objeto y mordía las letras. Ya no, y la máscara mira también a 12 px para cubrir letras gruesas y barras.
- LSFG sigue ganando en algunas escenas: la peor, un HUD con fondo a (40,−20) px, 34,71 frente a 32,93 dB. Queda una franja junto a los paneles translúcidos con cámara rápida.
- Un objeto fino que pasa sobre fondo quieto pierde 1,4 dB en el borde (32,84 → 31,47; LSFG, 19,52). Los 6 bordes finos: 30,37 → 30,24. Vídeo real, igual (42,73 → 42,72).
- GPU por cuadro real en la 9070 XT: de 0 a 0,06 ms más. Sin medir en un juego real.

**HUD fijo con cámara normal** (letras, retícula y aros puestos sobre vídeo), PSNR en el HUD / en el resto. Es un HUD simulado: falta medir uno de un juego.
Tabla anterior al recorte; con él, el HUD cambia menos de 0,25 dB y el resto, como mucho 0,1 a la baja.

| Caso | LSFG (perfil con HUD protegido) | De serie | `FG_Performance=1` |
|---|---|---|---|
| Fondo a 40 px por cuadro | **44,59** / 45,76 | 44,22 / **49,93** | 44,22 / 49,27 |
| Fondo a 12 px por cuadro | 50,95 / 53,36 | **51,54** / **58,34** | 52,09 / 57,73 |
| HrlCastle | 37,48 / **40,22** | **37,71** / 40,05 | 37,74 / 40,04 |
| Kokiri | 53,11 / 46,41 | **53,41** / **46,50** | 53,40 / 46,35 |
| FinalBattle | 48,44 / 41,43 | **49,24** / **41,68** | 49,11 / 41,66 |
| SageRoom | **56,37** / 46,28 | 56,15 / **47,22** | 55,90 / 47,33 |

En negrita, el mejor entre LSFG y el modo de serie: ganamos 9 de 12. `FG_Performance=1` pierde como mucho 0,66 dB frente al de serie en estos clips;
en bordes con mucho movimiento puede notarse más.

## Mediciones en un monitor real (Linux, versión del 22-dic-2026, anterior a los cambios de arriba)
Monitor de 2560x1440 a 180 Hz, con vkcube en gamescope. **La versión actual está sin medir en monitor:**

| Caso | FPS en pantalla | Intervalo | De captura a pantalla |
|---|---|---|---|
| Sin bordes, 90 → 2x | 180 | 5,56 ±0,00 ms | 19,8 ms |
| Sin bordes, 60 → 2x | 120 | 8,33 ±2,78 ms (120 no divide a 180 Hz) | 21,8 ms |
| Sin bordes, 45 → 4x | 180 | ±0,00 ms tras el primer segundo | 37–42 ms |
| Pantalla completa con FreeSync, 60 y 90 → 2x | 60 y 90: **no interpola** | | 13,9 y 17,5 ms |
| Pantalla completa sin FreeSync, 90 → 2x | 180 | 5,56 ±0,00 ms | 19,4–23,3 ms |
| Pantalla completa sin FreeSync, 60 → 2x | 120–121 | ±2,87–2,96 ms | 18,3–18,8 ms |

Con el PC en uso a la vez, una pasada bajó a 165–169 FPS, con un segundo a 110; no se ha investigado. Usaba unos 317 MB de VRAM.

**Filtro Catmull-Rom frente a bilineal**, omitiendo uno de cada dos cuadros de vídeo y comparando con el real (1280x720, 4 clips, 59 cuadros cada uno):

| Clip | PSNR bilineal → Catmull-Rom | Nitidez respecto al cuadro real |
|---|---|---|
| HrlCastle | 29,40 → 29,33 dB | 88 → 94 % |
| Kokiri | 39,40 → 39,34 dB | 82 → 90 % |
| FinalBattle | 39,20 → 39,05 dB | 79 → 91 % |
| SageRoom | 46,32 → 47,83 dB | 92 → 98 % |

## Mediciones de la versión Windows (1080p, RX 9070 XT, Wine + DXVK en Linux, 22-dic-2026)

**Ritmo**, con captura falsa a 60 o 40 FPS y el código real de overlay y presentación:

| Caso | FPS de salida | Intervalo p1–p99 | Retardo del cuadro real |
|---|---|---|---|
| 60 → 2x | 120,0 | 8,11–8,47 ms | 8,37 ms |
| 40 → 3x | 120,0 | 8,07–8,54 ms | 16,70 ms |
| 60 → 4x | 240,0 | 4,11–4,20 ms | 12,53 ms |

**GPU por cuadro real en 2x** (flujo + generar):

| flowScale | ms | Carga a 60 FPS base | PSNR validación |
|---|---|---|---|
| 1 | 2,59 | 15,6 % | 40,96 dB |
| **0,5** | **1,30** | **7,8 %** | **41,01 dB** |
| 0,35 | 1,05 | 6,3 % | 40,84 dB |

Cada cuadro extra (3x, 4x) suma unos 0,5 ms. En una GPU más lenta la carga sube en proporción.

**Calidad** frente a Lossless Scaling (su DLL, flujo al 100 %, modo calidad). PSNR total / PSNR en zonas móviles / SSIM:

| Conjunto | Este prototipo (0,5) | Lossless |
|---|---|---|
| Juego real, ajuste | 39,22 / 32,49 / 0,9685 | 38,64 / 31,60 / 0,9691 |
| Juego real, validación | 41,01 / 33,09 / 0,9864 | 40,34 / 32,08 / 0,9858 |
| Sintético | 40,07 / 38,79 / 0,9810 | 36,72 / 35,29 / 0,9631 |

Los conjuntos reales son 17 tríos de **un solo juego** (Longshot): es buena señal, no una prueba general.
Estas tablas son de la versión del 22-dic-2026, anterior a la actual.

## Latencia frente a calidad
- **El retardo mínimo es física, no código.** Interpolar exige tener el cuadro siguiente, así que el real espera
  `dt·(M−1)/M`:

  | FPS base | 2x | 3x | 4x |
  |---|---|---|---|
  | 30 | 16,7 ms | 22,2 ms | 25,0 ms |
  | 60 | **8,3 ms** | 11,1 ms | 12,5 ms |
  | 90 | 5,6 ms | 7,4 ms | 8,3 ms |
  | 120 | 4,2 ms | 5,6 ms | 6,3 ms |

  El objetivo de 10 ms en 2x se cumple desde unos 51 FPS base, antes de sumar la captura y la composición de
  Windows. Esa parte no está medida y puede pasar de 10 ms a 60 FPS base.
- **Extrapolar** en vez de interpolar quitaría esa espera, pero inventa lo que aún no se ve: más fallos en bordes. No está hecho.
- **flowScale:** 0,5 da casi la calidad de 1 con la mitad de GPU. Suba a 1 si ve temblar objetos finos; baje a 0,35 en GPU modestas.
- **Multiplicador:** no pase de los Hz del monitor. En Windows sobran cuadros. En Linux por dentro, sin `FG_Smooth`, el juego se frena a Hz ÷ multiplicador (en 60 Hz, 27 FPS con 4x bajan a 15); con `FG_Smooth=1` mantiene sus FPS y se descartan generados. La ventana ya enseña la cifra real.
- **Limite los FPS del juego** a Hz ÷ multiplicador: ritmo estable y GPU libre. Con la GPU al 100 %, los generados llegan tarde.

### Rellenar

`FG_Adaptive=2`: el juego va suelto, cada cuadro real se muestra una sola vez en el turno más cercano y solo se generan los turnos vacíos, hasta el 98 % de los Hz. Si el juego ya llega, no se genera nada.

Longshot (lo limita la CPU) a 1440p, RX 9070 XT, su benchmark de 175 s en una pantalla virtual de 180 Hz, por dentro, una pasada por fila (24-dic-2026):

| | Reales | 1 % peor | En pantalla |
|---|---|---|---|
| Sin generar | 132 | 84 | 132 |
| `FG_Adaptive=2` | 126 | 85 | 175 |
| `FG_Adaptive=2 FG_Performance=1` | 131 | 89 | 175 |
| LSFG x2 | 88 | 61 | sin medir |

El desvío del ritmo es de 0,5 ms de media, con saltos de hasta 200 ms en los cambios de zona. Sin probar en un monitor real, a 4K, por fuera con un juego, ni con el retraso medido.

A cambio, cada cuadro real puede salir hasta medio turno antes o después de su momento (2,8 ms a 180 Hz). Si la imagen se ve menos pareja que con x2, usa `FG_Adaptive=1`.

### Agrandar
`FG_Scale` toma un juego en ventana sin bordes, a menos resolución que la pantalla, y lo agranda hasta llenarla sin deformarlo (barras negras si hace falta). `rapido` es FSR 1 de AMD; `calidad` es CuNNy 3x12 DS, una red neuronal pequeña. Medido el 24-dic-2026 en la RX 9070 XT, de 1440p a 4K:

| | ms por cuadro mostrado | PSNR fotos | VMAF fotos | PSNR 3D suave | PSNR 3D con dientes de sierra |
|---|---|---|---|---|---|
| Bilineal (lo que hace el escritorio) | casi 0 | 42,02 | 96,22 | 32,03 | 27,82 |
| `rapido` | 0,32 | 42,68 | 97,59 | 33,05 | 26,68 |
| `calidad` | 1,57–1,70 (antes 2,98) | 43,32 | 97,67 | 35,47 | 26,09 |
| LS1 (Lossless Scaling) | 0,59 | 43,33 | 97,54 | 34,11 | 25,49 |
| FSR 4 sin datos del juego | 1,5 | 42,44 | 97,09 | 33,14 | 30,30 |

- `calidad` corre en cada cuadro mostrado: a 144 Hz son unos 235 ms de GPU por segundo (~23 %, antes 43 % gracias al Lanczos separable + `R16F` en luma + Catmull-Rom de croma). Si el juego ya usa toda la tarjeta, bajará sus fps. `rapido` gasta un 5 %.
- Ninguno arregla dientes de sierra: conviene dejar puesto el antialias del juego. Solo FSR 4 los suaviza, pero pierde en imagen limpia; no está incluido.
- Si hay que agrandar 1,3 veces o menos, o la tarjeta no admite cálculo de 16 bits, `calidad` usa `rapido`.
- Con ratón, el cursor no coincide con la imagen agrandada: mejor con mando. A pantalla completa no hace nada: ahí ya agrandan KDE o Proton.
- La cifra «GPU» de `FG_Log` no incluye el agrandado.
- Probado con vkcube en un KDE virtual: 60 -> 120 fps de 1440p a 4K, sin cuadros descartados en ninguno de los dos modos. Sin probar con un juego ni en la TV.
- El FSR 1 incluido lleva un arreglo propio: el original divide 0 entre 0 junto a colores al tope y deja píxeles sueltos mal.

## Límites conocidos
- **Linux:** solo KDE Plasma en Wayland. Probado a mano en un juego comercial (Clair Obscur), sin medir. Sin probar en la TV ni con otra GPU. Por fuera añade más latencia que
  dentro del juego (cifras arriba).
- **Aviso de anticheat:** probado con carpetas simuladas; el paso de dentro a por fuera, con un programa mínimo en un KWin virtual. Ningún juego con anticheat probado.
- **Dentro del juego:** probado con vkcube y con programas mínimos de D3D11 y D3D12 en Wine, y a mano en Clair Obscur, sin medir. Nunca con un anticheat.
- **Sin probar en Windows:** las mediciones de arriba son anteriores al detector de cambios de plano y al filtro Catmull-Rom. El algoritmo actual compila con mingw-w64 sin avisos y en Wine da casi lo mismo que Linux (diferencia media de 0,045 niveles de 255 o menos en cuatro escenas; en píxeles sueltos llega a 129), pero no se ha compilado con MSVC ni capturado un
  juego real. Wine no tiene Windows Graphics Capture.
- `FG_Adaptive` y los cambios en vivo están probados con vkcube a 20 fps en un KDE virtual de 60 Hz (gráfica integrada, 1280x720), no con un juego: adaptativo y 3x con `FG_Performance=1` dan 60 fps, 2x da 40. Con 3x sin `FG_Performance` esa gráfica no llega y se queda en 20.
- Fallan más las partículas, transparencias, niebla oscura junto al borde y líneas finas repetidas.
- Si la tarjeta tarda más de 5 segundos en responder, freegeneration se apaga y el juego sigue sin interpolar hasta reiniciarlo; la ventana de ajustes dice el motivo.
  Probado con vkcube y atascos provocados en la gráfica integrada, no con un cuelgue real. Si el atasco cae dentro del controlador al presentar, manda el controlador.
- HDR en Linux (dentro y por fuera vía `wp_color_management_v1` + `VK_EXT_swapchain_colorspace`: HDR10 y scRGB, compatible también con `FG_Scale`) y opcional en Windows (scRGB). HLG y Dolby Vision no se admiten y la ventana de ajustes lo dice.
  Probado con un programa mínimo en un KDE virtual de 60 Hz (gráfica integrada, 640x360): HDR10 y scRGB pasan de 27 a 54 fps. Sin probar con un juego ni con una pantalla HDR.
  En 12 escenas (actualizado 24-dic-2026 tras corregir el manejo de canales negativos BT.2020 en `Hud` y mover el parche 8×8 de `Search` a memoria compartida LDS sin *spills*): SDR `27,43 / 41,89 dB`, HDR10 `27,12 / 41,88 dB`, scRGB `29,47 / 42,20 dB` (líneas finas sobre fondo quieto en scRGB pasó de `24,74` a **`32,29 dB`**, +7,55 dB).
  Coste en la RX 9070 XT: **−6 % a −14 %** en 1440p SDR (`0,72–1,18 ms` en vídeos), **−13 % a −14 %** en 1440p scRGB (`1,06–1,38 ms`) y **−8 % a −15 %** en 4K (`1,65–2,30 ms` SDR; `1,88–2,50 ms` scRGB).
- No hay pantalla completa exclusiva en Windows ni elección manual de GPU en Linux (en Windows se selecciona automáticamente la GPU del monitor del juego).
- El HUD se detecta píxel a píxel por estar quieto y resaltar de lo que tiene a 2 o 12 px. Si se mueve, es translúcido o apenas contrasta con el fondo, puede temblar.
- Si la ventana lleva marco, el marco también se captura y se interpola.

## Licencia
El código de **freegeneration** se distribuye bajo licencia **MIT** (ver [`LICENSE`](LICENSE)): puedes usarlo, modificarlo y redistribuirlo libremente.
Los escaladores de terceros en `linux/escala/` mantienen sus licencias originales: AMD FidelityFX FSR 1 (**MIT**, `LICENCIA-FSR1.txt`) y CuNNy 3x12 DS (**LGPL-3.0**, `LICENCIA-CuNNy.txt` y `LICENCIA-GPL3.txt`).
