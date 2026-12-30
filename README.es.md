# freegeneration: generación de cuadros en GPU para Windows y Linux

[![CI](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml/badge.svg)](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml) [![Release](https://img.shields.io/github/v/release/mmunozaguilar/freegeneration)](https://github.com/mmunozaguilar/freegeneration/releases) [![Licencia MIT](https://img.shields.io/github/license/mmunozaguilar/freegeneration)](LICENSE)

**Idioma:** [English](README.md) | Español

Prototipo tipo Lossless Scaling: calcula flujo óptico en la GPU y presenta cuadros generados entre los reales.
**No** lee memoria ni vectores del juego, **no** toca sus archivos y **no** elude anticheats.

En **Windows** va siempre **por fuera** del juego: captura la ventana y dibuja encima en una ventana transparente a los clics.
En **Linux** va también por fuera de serie, salvo que pidas explícitamente [dentro del juego](#dentro-o-por-fuera), que tiene menos retraso. Aun por fuera, algún anticheat puede rechazar ventanas superpuestas.

- **Windows (10 1903+ / 11 x64):** DLL con Windows Graphics Capture y D3D11 (`BufferCount=2` con `ALLOW_TEARING`, `Flush` inmediato, temporizador híbrido + *spin-tail*, multiplicadores `1x`–`6x`, nitidez RCAS-only opcional vía `FG_SHARPEN`, escaladores MIT y grabador CSV `F7`) + interfaz nativa Win32 (`freegeneration-gui.exe`), HUD in-game (`Insert`) con telemetría GPU/tearing/HDR en vivo, bandeja del sistema, perfiles por juego y atajo global `Ctrl+Alt+S`.
- **Linux (Wayland):** programa aparte (`fuera`) para **KDE Plasma 6** nativo (con *direct scanout* vía `wl_surface_set_opaque_region`, soporte `wp_tearing_control_v1`, selector Dual-GPU `FG_GPU`, recorte de área cliente y escaladores MIT incluyendo `entero`) y respaldo automático vía **XDG Desktop Portal** (`ScreenCast` y `GlobalShortcuts`) para **GNOME, Hyprland y Sway** + capa Vulkan implícita opcional (`FG_Inside=1`, con limitador *just-in-time* + *spin-tail*, tope automático dinámico `99,5 % → 98 %` según cola, `VK_AMD_anti_lag` / `VK_KHR_present_wait` automáticos, multiplicadores `1x`–`6x` con pipeline split en `3x`–`6x`, FP16 opcional en `Median`/`Layers`, nitidez RCAS opcional vía `FG_SHARPEN`, mini-pill `FG_Show_FPS`, telemetría en vivo en HUD, grabador CSV `F7` / `freegeneration bench`, `VK_PRESENT_MODE_FIFO_RELAXED_KHR`, prioridad alta de cola de cómputo y soporte para Gamescope/SteamOS). Para juegos limpios de un jugador en modo externo sin MangoHud, el lanzador usa automáticamente un modo ligero **solo limitador JIT** (`FREEGENERATION_CAP_ONLY=1`).

Los dos sistemas comparten el mismo algoritmo (`fg.hlsl`).

## Tabla de contenidos

- [Inicio rápido e instalación](#inicio-rápido-e-instalación)
  - [Linux](#linux-instalar)
  - [Windows](#windows-instalar)
- [Guía de comandos en Linux](#guía-de-comandos-en-linux)
  - [Subcomandos](#subcomandos)
  - [Ejemplos listos para copiar](#ejemplos-listos-para-copiar)
  - [Todas las variables `FG_*`](#todas-las-variables-fg_)
- [Guía de la interfaz gráfica](#guía-de-la-interfaz-gráfica)
  - [Interfaz en Linux (`freegeneration ventana`)](#interfaz-en-linux-freegeneration-ventana)
  - [Interfaz en Windows (`freegeneration-gui.exe`)](#interfaz-en-windows-freegeneration-guiexe)
- [Consejos y solución de problemas](#consejos-y-solución-de-problemas)
- [Arquitectura técnica, mediciones y límites conocidos](#arquitectura-técnica-mediciones-y-límites-conocidos)
- [Licencia](#licencia)

---

## Inicio rápido e instalación

### Linux (instalar)

#### Opción A: AppImage (portable)

Descarga `freegeneration-x86_64.AppImage` de la [última versión](https://github.com/mmunozaguilar/freegeneration/releases/latest), dale permiso de ejecución y ábrela. O genérala tú (`dist/freegeneration-x86_64.AppImage`, necesita `appimagetool`):

```bash
bash linux/build-appimage.sh
```

| Flag | Qué hace |
|---|---|
| *(sin argumentos)* | Sincroniza el motor en `~/.local` (necesario para la captura de KWin y la capa Vulkan) y abre la ventana de ajustes. |
| `--instalar` | Instala o actualiza el motor, el atajo `Ctrl+Alt+S`, las entradas de escritorio y la capa Vulkan en `~/.local`. |
| `--quitar` | Desinstala el motor de `~/.local` conservando los perfiles de juegos en `~/.config/freegeneration`. |
| `--solo-ventana` | Abre la ventana de ajustes sin tocar `~/.local`. |
| `--help` / `-h` | Muestra la ayuda de la AppImage. |
| *`<otros argumentos>`* | Se reenvían directamente a `~/.local/bin/freegeneration` (p. ej. `%command%` o `FG_Multiplier=3`). |

#### Opción B: Arch Linux / CachyOS (`PKGBUILD`)

Instala el paquete del sistema (`/usr/bin/freegeneration`, `/usr/lib/freegeneration/` y `/usr/share/vulkan/implicit_layer.d/`) usando [`packaging/aur/PKGBUILD`](packaging/aur/PKGBUILD):

```bash
mkdir -p /tmp/freegeneration-aur && cp packaging/aur/PKGBUILD /tmp/freegeneration-aur/
cd /tmp/freegeneration-aur && makepkg -si
```

Dependencias opcionales (`optdepends`): `python-pyqt6` y `qt6-declarative` (ventana de ajustes), `mangohud` (límite automático de FPS y contador en pantalla), `gamescope` (micro-compositor y HDR), `kscreen` (control automático de FreeSync en KDE Plasma) y `libnotify` (avisos de escritorio).

#### Opción C: Compilar desde fuente (sin `sudo`)

Necesita `cmake`, un compilador de C++, `glslang` y cabeceras de Vulkan, Wayland, PipeWire y D-Bus (`dbus-1`). Para la ventana de ajustes necesita además PyQt6 con QtQuick (`python-pyqt6` y `qt6-declarative` en Arch/CachyOS).

```fish
fish linux/instalar.fish
```

Para desinstalar todo lo instalado desde fuente:

```fish
fish linux/instalar.fish quitar
```

> **Nota:** KWin solo deja capturar a programas registrados en un `.desktop`. Tanto el instalador como la AppImage crean las entradas necesarias en `~/.local/share/`.

### Windows (instalar)

#### Opción A: Instalador nativo (`freegeneration-setup-x64.exe`)

No requiere permisos de administrador (sin UAC). Se instala en `%LOCALAPPDATA%\freegeneration` y crea los accesos en el menú Inicio (`freegeneration`, `freegeneration consola (2x)`, `freegeneration consola (3x)` y `Desinstalar freegeneration`).

| Comando | Qué hace |
|---|---|
| `freegeneration-setup-x64.exe` | Instalador gráfico interactivo. |
| `freegeneration-setup-x64.exe /S` | Instalación silenciosa en `%LOCALAPPDATA%\freegeneration`. |
| `freegeneration-setup-x64.exe /U` | Desinstalación interactiva (también automática si el ejecutable se llama `desinstalar.exe`). |
| `freegeneration-setup-x64.exe /U /S` | Desinstalación silenciosa. |

**Primeros pasos:**

1. Descarga el instalador de la [última versión](https://github.com/mmunozaguilar/freegeneration/releases/latest) y ábrelo. Como el programa no está firmado, Windows SmartScreen avisará: *Más información* → *Ejecutar de todas formas*, solo si lo bajaste de la página oficial de este repositorio.
2. Pon el juego en **ventana sin bordes** (la pantalla completa exclusiva no se puede capturar).
3. Con el juego delante, pulsa **`Ctrl+Alt+S`**. `Insert` abre el menú dentro del juego.
4. Cambia lo que quieras en ese menú: se crea el perfil de ese juego y la próxima vez se enciende solo.

#### Opción B: ZIP portable

Extrae `dist/freegeneration-windows-x64.zip` donde prefieras y abre `freegeneration-gui.exe` (o `host.exe 2 0.5`).

#### Opción C: Compilar desde fuente

- **MSVC (Windows 10 1903+ / 11, Visual Studio 2022 + SDK de Windows 11):**
  ```powershell
  cmake -S . -B build -A x64
  cmake --build build --config Release
  build\Release\freegeneration-gui.exe
  ```
- **Compilación cruzada desde Linux (`mingw-w64`):** genera `dist/freegeneration-setup-x64.exe` y `dist/freegeneration-windows-x64.zip`:
  ```bash
  bash windows/build-installer.sh
  ```

### Actualizar

Al abrir la ventana de ajustes (en Windows, la aplicación) se pregunta a GitHub cuál es la última versión, sin enviar nada más. Si hay una más nueva aparece el botón **Actualizar**: la descarga, comprueba su SHA-256 con el `SHA256SUMS.txt` de esa versión, la instala y vuelve a abrir la ventana. Tus perfiles se conservan. No se descarga nada hasta que lo pulsas, y en Linux hay que cerrar antes el juego.

La suma detecta una descarga dañada; no es una firma. El ZIP portable abre la página de versiones, y los paquetes de la distribución (`PKGBUILD`) y las copias compiladas sin etiquetas de git no comprueban nada. Hasta la v0.6.0 no existe este botón: la siguiente hay que instalarla a mano.

---

## Contador de FPS con Shift+F3

Cada pulsación de **Shift+F3** pasa por compacto, doble, tiempos, gráfica, detalle técnico en Linux y oculto. El cambio dura una sesión. `FG_SHOW_FPS=1` inicia en compacto. F7 y la grabación son independientes. En Linux también sirve `freegeneration fps`.

- **Doble** muestra entrada y salida con la generación incluida. En Linux por fuera, la salida usa las presentaciones de pantalla cuando están disponibles. Sin ese protocolo, en la capa Vulkan y en Windows cuenta envíos, que el compositor podría descartar.
- **Tiempos** añade los ms medios por cuadro de entrada y el 1 % bajo (en milisegundos en Linux y en FPS en Windows). Se calcula a partir de la media del 1 % de intervalos más largos de los últimos 10 segundos, hasta 4096 muestras. Aparece tras 100 intervalos. No mide la latencia del mando.
- **Gráfica en Linux** dibuja los últimos dos segundos. Azul para entrada, violeta para salida. La base clara muestra la media por columna y la capa oscura llega al máximo. Los puntos naranjas señalan intervalos de entrada superiores a 1,5 veces la mediana, con un umbral mínimo de 16 ms. El pico numérico incluye lo que sobrepasa la escala.
- **Detalle técnico** añade métricas de FreeGen, dispositivo y memoria. Con presentación Wayland incluye tiempos de cola y compositor, descartes y captura a pantalla. El uso de GPU y la VRAM son globales cuando el controlador los ofrece. FreeGen no puede ver las operaciones internas del motor del juego.
- Al compilar en Linux se requieren las cabeceras de Cairo. Si la superposición transparente no está disponible se conserva el contador básico. Windows conserva la gráfica de 48 muestras.

En Plasma, el ayudante opcional `fps-key` requiere KF6 GlobalAccel al compilar y al ejecutar. Solicita Shift+F3 solo mientras la superposición está visible y si está libre. Otros escritorios dependen del portal de atajos. La capa Vulkan usa las mismas entradas que F7. Si otro programa usa Shift+F3, se puede cambiar la vista con el comando de Linux.

## Guía de comandos en Linux

### Subcomandos

| Comando | Qué hace exactamente |
|---|---|
| `freegeneration %command%` | Carga el perfil del juego desde `~/.config/freegeneration/perfiles/`, aplica las `FG_*` de la línea, exporta `DISABLE_LSFGVK=1` para no chocar con `lsfg-vk`, configura MangoHud/tope de FPS, lanza `fuera` (salvo con `FG_Inside=solo`) y ejecuta el juego. Por fuera se activa ~2 s tras enfocar la ventana; por dentro, desde el primer cuadro. |
| `freegeneration ventana` | Abre la ventana de ajustes PyQt6/QtQuick (`ventana.py`). |
| `freegeneration hud [--in-game]` | Abre o cierra el panel HUD flotante compacto (`ventana.py --hud`, ratón + teclado, sirve dentro y por fuera del juego; atajo `Ctrl+Alt+O` en KDE/Portal). Con `--in-game` (o sin GUI/PyQt6), alterna el HUD Vulkan compute dentro de juegos con `FG_Inside=1` (`~/.cache/freegeneration/hud-toggle`). |
| `freegeneration bench [--last]` | Inicia o detiene la grabación de telemetría por cuadro en el juego activo (también con tecla **`F7`**), guardando CSV + resumen (`1% / 0.1% low`, `p99`, `jitter`, `GPU ms`, `e2e ms`) en `~/.cache/freegeneration/bench/` (o `FG_BENCH_DIR`). Con `--last` muestra el último resumen guardado. |
| `freegeneration gpus` | Lista las GPUs Vulkan detectadas (índice, tipo y nombre) para elegir una con `FG_GPU` en modo externo (*Dual-GPU offload*). |
| `freegeneration vigia [--stop \| --status]` | Vigila en segundo plano (cada 2 s) juegos con perfil guardado en `~/.config/freegeneration/perfiles/` (sin `FG_Inside=1` ni `FG_Auto=0`) y arranca `fuera` automáticamente sin modificar las opciones de Steam. |
| `freegeneration video [programa…]` | Abre un reproductor (`mpv`, navegador, etc.) en **modo vídeo / anime 24 fps** (`FG_VIDEO=1`, `FG_SMOOTH=1`, `FG_LOW_LATENCY=0` y `FG_ADAPTIVE=2` si no fijaste multiplicador). |
| `freegeneration freesync` | Activa o desactiva apagar FreeSync en KDE Plasma (`kscreen-doctor`) mientras interpola. Viene desactivado; si se va la luz a medias, lo restaura en el siguiente encendido. |
| `freegeneration anticheat <carpeta> <id>` | Comprobación interna usada por la ventana: busca archivos de anticheats conocidos (EasyAntiCheat, BattlEye, GameGuard, EQU8, XIGNCODE, PunkBuster, etc.) y revisa IDs de Steam de CS2 (`730`), TF2 (`440`), Dota 2 (`570`) y Overwatch 2 (`2357570`). Imprime `anticheat`, `limpio` o `desconocido`. |
| `FG_X=valor … freegeneration` | Cambia solo esos ajustes en marcha (incluso con el juego abierto). `FG_Flow_Scale` reinicia la interpolación un instante; `FG_FreeSync` vale desde el próximo encendido. |
| `freegeneration` *(sin args)* | Muestra la ayuda y los valores `FG_*` activos actualmente. |
| `freegeneration <N> [programa…]` | Atajo de `FG_Multiplier=N [programa…]` (`1`–`6`, p. ej. `freegeneration 3 %command%`). |
| `freegeneration --help` / `-h` | Muestra todas las variables `FG_*` y sus valores de serie. |

**Orden de detección de Hz:** `kscreen-doctor -j` → `GAMESCOPE_REFRESH` → `wlr-randr` → `xrandr --current` → `/sys/class/drm/*/modes` → respaldo `60 Hz`.

### Ejemplos listos para copiar

**Steam (genérico, gestionado desde la ventana de ajustes):**
```text
~/.local/bin/freegeneration %command%
```
*(Si lo instalaste desde el `PKGBUILD` de Arch/CachyOS, puedes usar `freegeneration %command%`.)*

**Steam con MangoHud y multiplicador 2x:**
```text
MANGOHUD=1 FG_Multiplier=2 ~/.local/bin/freegeneration %command%
```

**Steam por dentro (solo un jugador, menos retraso):**
```text
FG_Inside=1 FG_Multiplier=2 ~/.local/bin/freegeneration %command%
```

**Heroic Games Launcher:**
Ajustes del juego → Avanzado → **Wrapper**:
```text
~/.local/bin/freegeneration
```

**Lutris:**
Configurar juego → Opciones del sistema → **Prefijo de comando**:
```text
~/.local/bin/freegeneration
```

**Emuladores (Cemu, Ryujinx, Eden, Dolphin, RPCS3, PCSX2, RetroArch):**
```bash
~/.local/bin/freegeneration ryujinx
~/.local/bin/freegeneration cemu
~/.local/bin/freegeneration dolphin-emu
```

**Gamescope (p. ej. 1440p a 120 Hz):**
```bash
~/.local/bin/freegeneration gamescope -W 2560 -H 1440 -r 120 -f -- %command%
```

**Dual-GPU offload por fuera (listar GPUs y delegar la interpolación):**
```bash
freegeneration gpus
FG_GPU=igpu ~/.local/bin/freegeneration %command%
FG_GPU=secundaria ~/.local/bin/freegeneration %command%
```

**Grabar telemetría CSV en juego (`F7` o terminal) y ver resumen:**
```bash
freegeneration bench        # inicia / detiene la grabación (o pulsa F7 en juego)
freegeneration bench --last # muestra 1%/0.1% low, p99, jitter, GPU ms y e2e ms
```

**Cambios en vivo desde terminal con el juego abierto:**
```bash
FG_Multiplier=3 freegeneration
FG_Performance=1 freegeneration
FG_Smooth=1 freegeneration
FG_Low_Latency=1 freegeneration
FG_Extrapolate=1 freegeneration
FG_Sharpen=0.4 freegeneration
FG_Scale=entero freegeneration
freegeneration # ver ajustes actuales
```

**Comparación de calidad con un vídeo** (izquierda original, derecha interpolada):
```fish
fish probar.fish video.mp4 2
```

### Todas las variables `FG_*`

Da igual usar mayúsculas o minúsculas (también acepta los alias `FG_PERFORMANCE_MODE` / `FG_PERF` → `FG_PERFORMANCE` y `FG_ADAPTIVE_FG` → `FG_ADAPTIVE`). Un valor erróneo avisa y usa el de serie sin impedir abrir el juego.

| Variable | Valores (de serie) | Dónde / Cuándo | Qué hace |
|---|---|---|---|
| `FG_Multiplier` | `1`–`6` (`2`) | Linux y Windows · en vivo | Cuadros en pantalla por cada cuadro real. `1` = sin generar. En `3x`–`6x` (capa Vulkan), el envío dividido (*pipeline split*) entrega el primer cuadro generado sin esperar al resto. |
| `FG_BALANCE` | `0`–`2` (`0`) | Linux y Windows · por juego | 0 manual. 1 activa Rendimiento según resolución, fps y multiplicador. 2 fuerza Rendimiento y limita el flujo al 37,5 % en cada eje. Se conserva el detalle solicitado al salir de Ahorro. El ahorro energético no se ha medido. |
| `FG_Performance` | `0` o `1` (`0`) | Linux y Windows · en vivo | Ahorra ~20 % de GPU en 2x con una pequeña pérdida de calidad (medida abajo). |
| `FG_Flow_Scale` | `0.25`–`1` (`0.5`) | Linux y Windows · en vivo | Resolución a la que busca el movimiento. Cambiarla en vivo reinicia un instante la interpolación. |
| `FG_UI_Threshold` | `0`–`1` (`0.5`) | Linux y Windows · en vivo | Protección del HUD: `0` = ninguna, `1` = máxima. Súbela si los marcadores tiemblan. |
| `FG_Adaptive` | `0`, `1` o `2` (`0`) | Linux y Windows · en vivo | `0` = multiplicador fijo (con tope automático en Linux dentro a `99,5 %` de los Hz, bajando a `98 %` mientras la cola lleva retraso). `1` = elige solo multiplicador entero (`1x` a `6x`) para acercarse a `FG_Target_FPS` sin pasarlo. `2` = *Rellenar*: el juego va suelto y solo genera los cuadros que faltan hasta ~98 % de los Hz. |
| `FG_Target_FPS` | `auto` o `0`–`1000` (`auto`) | Linux y Windows · en vivo | Objetivo de `FG_Adaptive=1` o `2`. `auto` = Hz de la pantalla. |
| `FG_Smooth` | `0` o `1` (`0`) | Linux y Windows · en vivo | Guarda medio cuadro más para ritmo parejo y tirones más cortos, a cambio de algo más de retraso (ver [Suavizar](#suavizar)). Se desactiva y bloquea automáticamente mientras `FG_Extrapolate=1`. |
| `FG_Low_Latency` | `0` o `1` (`0`) | Linux y Windows · en vivo | Modo baja latencia: suelta antes el cuadro real (`0,65×` dentro/fuera en Linux, `0,67×` en Windows, sin bajar de un refresco; ~2,7–2,9 ms menos de retención a 60→120 FPS) y reduce cola / habilita tearing (`minImageCount=2` + `wp_tearing_control_v1` + `IMMEDIATE` en Linux por fuera; `BufferCount=2` + `ALLOW_TEARING` en Windows). Ideal con VRR/FreeSync; con `FG_Smooth=1` o `FG_Extrapolate=1` ya no adelanta el cuadro real, pero la cola corta y el tearing siguen activos. |
| `FG_Extrapolate` | `0` o `1` (`0`) | Linux y Windows · en vivo | **Extrapolación experimental (`t > 1`):** muestra el cuadro real al instante y proyecta hacia adelante sin esperar al siguiente cuadro del juego. Latencia mínima a cambio de bastante más artefactos en bordes, desoclusiones y giros rápidos que la interpolación normal. Desactiva/bloquea `FG_Smooth` y tiene prioridad sobre `FG_Low_Latency`. En Linux por fuera no actúa con `FG_Adaptive=2`. |
| `FG_Sharpen` | `0`–`1` (`0`) | Linux y Windows · en vivo | Nitidez RCAS opcional (`0` = apagado, 0 coste de GPU/VRAM). Compatible con SDR, HDR10 PQ y scRGB (`Rcas.comp` antes del HUD en Linux dentro; pase ligero RCAS-only D3D11 en Windows, ajustando también la nitidez de Lanczos3 cuando escala). Acepta separador decimal `.` o `,`. Con escalado rápido por fuera, el valor positivo sustituye la intensidad RCAS del escalador (con `<= 0,01` se omite el pase RCAS en FSR 1). |
| `FG_Scale` | `no`, `rapido`, `calidad`/`fgnet`, `maximo`/`hibrido`, `entero`/`4`, `anime`/`2d`/`5` (`no`) | Linux (por fuera) y Windows · en vivo | Agranda el juego en ventana sin bordes hasta llenar la pantalla: `rapido` = FSR 1 (Linux) / Lanczos3+RCAS (Windows); `calidad` = **FGNet v2** (CNN FP16 de 4 pases, MIT); `hibrido` = **FGHíbrido** (FGNet v2 + acumulador temporal **FGTemp** reutilizando flujo y máscara de HUD solo en cuadros reales, MIT); `entero` (`4` / `integer`) = **Integer Scaling** para *pixel art* (factor entero máximo `k ≥ 2` centrado con filtrado *nearest*/punto y bandas negras limpias, sin pases extra; si `k < 2` conserva `1×` sin emborronar); `anime` (`5` / `2d`) = escalador específico para anime, 2D y *cel-shading* (realza líneas y rellenos planos sin halos). Sin efecto con `FG_Inside=1`. |
| `FG_Aspect` | `mantener`/`0`, `llenar`/`1`, `estirar`/`2` (`mantener`) | Linux (por fuera) y Windows · en vivo | Relación de aspecto al escalar con `FG_Scale > 0`: `mantener`/`keep` (conserva proporción con bandas negras), `llenar`/`fill` (llena la pantalla recortando sobrante) o `estirar`/`stretch` (ocupa toda la pantalla sin bandas). |
| `FG_Cursor_Scale` | `0` o `1` (`1`) | Linux (por fuera) · al escalar | Con `FG_Scale > 0`, embebe y escala el cursor junto con la imagen capturada para que el puntero coincida con el juego escalado. |
| `FG_Video` | `0` o `1` (`0`) | Linux y Windows · en vivo | **Modo vídeo / anime 24 fps:** prioriza un ritmo constante y suave para contenido de 23,976 / 24 / 25 / 29,97 / 30 fps (tipo SVP), evitando el *judder* y desactivando el recorte de baja latencia. En Linux también disponible vía `freegeneration video`. |
| `FG_Inside` | `0`, `1` o `solo` (`0`) | Linux · al abrir | `0` = por fuera (de serie). `1` = capa Vulkan dentro del juego (menos retraso; si no puede, cae a por fuera a los 10 s). `solo` = dentro y nunca por fuera (juegos con lanzador propio). **No usar `1`/`solo` en juegos en línea con anticheat.** |
| `FG_GPU` | `auto`, `igpu`, `secundaria`, `N` o `nombre` (`auto`) | Linux (por fuera) · al abrir | Selecciona la GPU Vulkan que calcula el flujo óptico y los cuadros generados en modo externo (*Dual-GPU offload*). Acepta `auto`, `igpu`/`integrada`, `secundaria`/`secondary`/`offload`, índice `N` o subcadena del nombre. Ejecuta `freegeneration gpus` para ver las GPUs detectadas. |
| `FG_FPS_Limit` | `auto` o `0`–`1000` (`auto`) | Linux · al abrir (por fuera)* | Tope de FPS reales del juego (sin contar generados); manda sobre el `fps_limit` de MangoHud. En modo externo sin MangoHud, en **juegos limpios** (sin anticheat ni `desconocido`) usa automáticamente el **limitador JIT** ligero (`FREEGENERATION_CAP_ONLY=1`); en el resto mantiene el respaldo seguro con MangoHud (`no_display,fps_limit=...`). |
| `FG_MangoHud` | `0` o `1` (`0`) | Linux · al abrir | `1` = activa `MANGOHUD=1`. MangoHud solo cuenta los cuadros del juego; vea `FG_Show_FPS`. |
| `FG_FreeSync` | `0` o `1` *(sin fijar)* | Linux · próximo encendido | `0` = apagar FreeSync mientras interpola, `1` = no tocarlo. Sin ponerlo, manda `freegeneration freesync`. |
| `FG_Show_FPS` | `0` o `1` (`1` con MangoHud, si no `0`) | Linux · en vivo | `1` = dibuja arriba a la derecha los FPS que salen al monitor (generados incluidos), sin `exec=` de MangoHud. Funciona tanto **por fuera** (`fuera`) como **dentro** (`FG_Inside=1`, mini-pill compacto compatible con HDR/4K en `hud.comp`, `< 0,01 ms`, 0 coste apagado). |
| `FG_Log` | `0` o `1` (`0`) | Linux · en vivo | Escribe medidas cada segundo en `journalctl --user`. |
| `FG_BENCH_DIR` | ruta *(opcional)* | Linux y Windows · al grabar | Carpeta de destino del grabador de telemetría CSV (`F7` o `freegeneration bench`). Por defecto `~/.cache/freegeneration/bench/` en Linux y `%LOCALAPPDATA%\freegeneration\bench\` en Windows. |
| `FG_HDR` | `0` o `1` *(auto)* | Windows · al abrir | Control opcional de HDR scRGB: `0` = forzar SDR, `1` = forzar HDR si el monitor/captura lo soportan. |

*\*En `FG_Inside=1` y `FREEGENERATION_CAP_ONLY=1`, cambiar `FG_FPS_Limit` actualiza el limitador JIT en vivo sin reiniciar el juego. En Linux y Windows, los ajustes **en vivo** se aplican al instante; los de **al abrir** (`FG_Inside`, `FG_GPU`, `FG_MangoHud`, `FG_HDR` y `FG_FPS_Limit` con MangoHud externo) solo aplican al volver a abrir el juego.*

En **Windows**, las variables `FG_*` se leen del entorno al iniciar `host.exe` (p. ej. `set FG_Multiplier=3 && host.exe 2 0.5`), o se cambian en vivo desde `freegeneration-gui.exe` o la API de la DLL.

> **Opciones de LSFG que aquí no existen:** interruptor manual de fp16 (Vulkan usa FP16 automáticamente en `Median`/`Layers` cuando la GPU soporta `shaderFloat16`, con respaldo a FP32), versión del algoritmo, DLL/*shaders* propios y flags que fuerzan presentación (`PACING_MODE`, `OVERRIDE_PRESENT_MODE`, `DEDICATED_PRESENT`, `GPU_HEADROOM`). `TARGET_CAP` lo cubren MangoHud o la capa Vulkan.

---

## Guía de la interfaz gráfica

### Interfaz en Linux (`freegeneration ventana`)

![Ventana de ajustes en Linux](docs/linux-ui.png)

Abre **«freegeneration»** en el menú de aplicaciones o ejecuta `freegeneration ventana`. Pulsa **F11** para pantalla completa (`Escape` para salir).

- **Detección automática y perfiles:** lee (sin modificar) juegos instalados de **Steam** (`libraryfolders.vdf`, `appmanifest_*.acf`, `localconfig.vdf`, `shortcuts.vdf`), **Heroic** (GOG, Legendary/Epic, Nile, sideload), **Lutris** (`pga.db`) y **emuladores en `PATH`** (`cemu`, `ryujinx`, `eden`, `citron`, `yuzu`, `dolphin-emu`, `retroarch`, `rpcs3`, `pcsx2-qt`). Los perfiles se guardan solos como texto (`FG_X=valor`) en `~/.config/freegeneration/perfiles/` y se aplican al momento si el juego está abierto. Lo que diga la línea de Steam manda sobre el perfil.
- **Franjas superiores:** muestran los cuadros reales del juego (blanco/tinta) y los generados (color de acento) con la paleta sacada del arte del juego. Enseñan el aviso en vivo (`Abierto: … en pantalla`) cuando el juego seleccionado está activo, y el cálculo de salida (`El juego dibuja X, usted ve Y`).
- **Controles principales:**
  - **Multiplicadores (`1x` a `6x`, `Auto`):** elige multiplicador fijo o modo adaptativo (`FG_Adaptive`).
  - **Límite del juego (`FG_FPS_LIMIT`):** selector `−` / `+` o `Automático` / `Sin límite`.
  - **Gastar menos GPU (`FG_PERFORMANCE`):** modo rendimiento.
  - **Suavizar (más retraso) (`FG_SMOOTH`):** ritmo parejo.
  - **Dentro del juego (`FG_INSIDE`):** cambia entre modo externo y capa Vulkan, mostrando el aviso automático si detecta anticheat.
- **Panel «Más ajustes»:**
  - **Detalle del movimiento (`FG_FLOW_SCALE`):** deslizador de 25 % a 100 %.
  - **Protección del HUD (`FG_UI_THRESHOLD`):** deslizador de 0 % a 100 %.
  - **Nitidez (RCAS) (`FG_SHARPEN`):** deslizador de 0 % a 100 % (paso `0,05`). Disponible en los dos modos.
  - **Fps que busca Auto (`FG_TARGET_FPS`)** y **Generar solo los que falten (`FG_ADAPTIVE=2`)**: activos cuando `Auto` está seleccionado.
  - **Agrandar hasta llenar la pantalla (`FG_SCALE`):** `No`, `Rápido` (FSR 1), `Calidad` (FGNet v2, MIT), `Híbrido` (FGNet v2 + FGTemp temporal, MIT), `Entero` (*Integer Scaling* para *pixel art*) o `Anime` (2D / *cel-shading*). Incluye selector de **Relación de aspecto (`FG_ASPECT`):** `Mantener`, `Llenar` o `Estirar`, y toggle **Cursor escalado (`FG_CURSOR_SCALE`)** para escalar el puntero junto con la imagen. Solo por fuera.
  - **GPU para calcular (`FG_GPU`):** selector Dual-GPU (*offload* en modo externo: `auto`, `secundaria`, `igpu` o GPU detectada vía `fuera --gpus`; deshabilitado con `FG_Inside=1`, aplica al abrir el juego).
  - **Baja latencia (VRR) (`FG_LOW_LATENCY`):** suelta antes el cuadro real y pide tearing/menos cola por fuera (`wp_tearing_control_v1`); recomendado con monitores VRR/FreeSync.
  - **Extrapolación (experimental) (`FG_EXTRAPOLATE`):** muestra el cuadro real al instante y proyecta hacia adelante (`t > 1`) para latencia mínima, con aviso claro sobre más artefactos en bordes y giros rápidos. Desactiva y bloquea automáticamente `Suavizar` (`FG_SMOOTH`).
  - **Modo vídeo / anime 24 fps (`FG_VIDEO`):** prioriza ritmo constante para películas y anime a 23,976/24/25/30 fps.
  - **Auto-vigía (`freegeneration vigia`):** interruptor para iniciar o detener el vigilante en segundo plano que detecta juegos con perfil guardado y activa el modo externo automáticamente sin tocar Steam.
  - **Pantalla para calcular Hz:** aparece cuando hay más de un monitor conectado para elegir los Hz usados en el cálculo.
  - **Abrir con MangoHud (`FG_MANGOHUD`)** y **Apagar FreeSync al interpolar (`FG_FREESYNC`, solo por fuera)**.
  - **Ver FPS en pantalla (`FG_SHOW_FPS`):** los que salen al monitor, generados incluidos; funciona dentro y por fuera (sin `exec=` de MangoHud).
  - **Guardar registro (`FG_LOG`):** para buscar fallos.
  - **Copiar línea para Steam** y **Valores de serie** (borra el perfil guardado).

### Interfaz en Windows (`freegeneration-gui.exe`)

![Ventana de ajustes en Windows](docs/windows-ui.png)

Aplicación nativa Win32 sin dependencias externas, consciente del DPI, que reside en la bandeja del sistema y guarda la configuración en `%LOCALAPPDATA%\freegeneration\config.ini` con secciones `[freegeneration]` (global), `[profiles]` y `[profile:<juego.exe>]`.

- **Estado y botón principal:** muestra `En espera · Pulse Ctrl+Alt+S sobre el juego` o, en marcha, el juego y si usa `Su perfil` o `Global`; si algo falla, lo explica ahí mismo. Si otro programa ya usa `Ctrl+Alt+S`, el atajo pasa a `Ctrl+Alt+G`. Al lado, el botón **Activar / Desactivar (`Ctrl+Alt+S`)**.
- **Perfiles por ejecutable:** selector con **`Global (por defecto)`** y cada `.exe` añadido. El perfil se elige solo por el nombre del `.exe` enfocado; sin perfil se usa `Global`. Se crea al cambiar algo en el menú `Insert`, con **`+ Este juego`** (con el juego en marcha) o con **`+ Añadir…`** para buscar el ejecutable; **`Quitar`** borra el perfil seleccionado.
- **Modo (`FG_ADAPTIVE`):** `Fijo (multiplicador)`, `Adaptativo (entero, 1x a 6x)` o `Rellenar hasta Hz objetivo`.
- **Multiplicador (`FG_MULTIPLIER`):** `1x (solo pasar)` a `6x` (activo en modo Fijo).
- **Objetivo FPS (`FG_TARGET_FPS`):** `auto` o valor numérico (activo en Adaptativo/Rellenar).
- **Flow Scale (`FG_FLOW_SCALE`):** deslizador `0.25`–`1.00` (de serie `0.50`).
- **Protección HUD (`FG_UI_THRESHOLD`):** deslizador `0.00`–`1.00` (de serie `0.50`).
- **Nitidez RCAS (`FG_SHARPEN`):** deslizador `0%`–`100%` en pasos de `10%` (de serie `0%`, 0 coste apagado).
- **Escalado (`FG_SCALE`):** `No (tamaño nativo)`, `Rápido (Lanczos3 + RCAS)`, `Calidad (FGNet v2)`, `Híbrido (FGNet v2 + temporal)`, `Entero (pixel art)` o `Anime (2D / cel-shading)`.
- **Relación de aspecto (`FG_ASPECT`):** `Mantener (barras)`, `Llenar (recortar)` o `Estirar` (activo con `FG_SCALE > 0`).
- **Casillas:**
  - `Forzar rendimiento` (`FG_PERFORMANCE`)
  - `Suavizar ritmo de salida (FG_Smooth)` (`FG_SMOOTH`, se desactiva y bloquea al marcar `Extrapolar`)
  - `Baja latencia (VRR)` (`FG_LOW_LATENCY`)
  - `Extrapolar (exp.)` (`FG_EXTRAPOLATE`)
  - `Modo vídeo 24 fps (FG_VIDEO)` (`FG_VIDEO`)
  - `Auto-activar este perfil al enfocar el juego` (`AutoActivate` por `.exe`)
  - `Activar automáticamente en juegos con perfil` (`AutoEnable` global, se activa tras ~1,5 s enfocado)
  - `Ocultar a la bandeja al cerrar/minimizar` (`HideOnClose`)
- **Bandeja del sistema:** clic/doble clic restaura la ventana; clic derecho abre `Mostrar/Ocultar ventana`, `Activar/Desactivar (Ctrl+Alt+S)`, `Menú dentro del juego (Insert)` y `Salir`.
- **Cargador de consola y API de `freegeneration.dll`:** `host.exe 2 0.5` sigue disponible. Un cargador propio puede enlazar estas funciones:

| Función | Qué hace |
|---|---|
| `HRESULT Init()` | Trabaja sobre la ventana activa (`S_FALSE` si ya estaba en marcha). Si el juego se cierra, se puede volver a llamar. |
| `void SetMultiplier(int)` | `1` a `6` cuadros mostrados por cada real (por defecto `2`). |
| `void SetFlowScale(float)` | Resolución del flujo, `0.25` a `1.0` (por defecto `0.5`). |
| `void SetPerformance(int)` / `SetUiThreshold(float)` / `SetAdaptive(int)` / `SetTargetFps(int)` / `SetSmooth(int)` / `SetScale(int)` / `SetAspect(int)` / `SetVideo(int)` / `SetPaused(int)` / `ToggleHud()` | Cambios en vivo, pausa/reanudación y menú HUD desde la GUI o un cargador propio. |
| `void fgSetLowLatency(int)` / `int fgGetLowLatency()` / `void fgSetExtrapolate(int)` / `int fgGetExtrapolate()` / `void fgSetSharpen(float)` / `float fgGetSharpen()` | Lectura y escritura en vivo del modo baja latencia (`FG_LOW_LATENCY`), extrapolación experimental (`FG_EXTRAPOLATE`) y nitidez RCAS (`FG_SHARPEN`). |
| `void GetStats(int*, float*, float*, int*)` / `GetSettings(...)` | Estado activo, FPS reales, FPS en pantalla, multiplicador actual y lectura de ajustes en vivo. |
| `void fgSetProfileLabel(const wchar_t*)` / `int fgIsRunning()` / `int fgHudKeyOk()` | Título del menú `Insert`, si el motor sigue vivo y si la tecla `Insert` está libre. |
| `void Shutdown()` | Quita el overlay y libera todo. Llámala antes de `FreeLibrary`. |

### Menú HUD dentro del juego (`Insert` / `Ctrl+Alt+O`, estilo OptiScaler)

Modifica los ajustes en vivo sin salir del juego — los cambios se aplican al instante y se guardan en el perfil activo:

- **Windows (`Insert`):** mientras la generación de cuadros está activa sobre un juego, pulsar **`Insert`** abre un panel HUD oscuro y compacto encima del juego (ratón + teclado, **`Insert`** o **`Esc`** cierra y devuelve el foco al juego). La cabecera muestra el perfil en uso (`Perfil: juego.exe` o `Ajustes globales`), los FPS en vivo y una línea compacta de telemetría (`GPU X.Xms · Tearing/Cola · HDR/SDR`). La interpolación sigue corriendo detrás del menú para comparar en tiempo real **Pausar / Reanudar**, `1x–6x`, `Fijo / Adaptativo / Rellenar`, `Objetivo FPS`, `Flow Scale`, `Protección HUD`, `Nitidez RCAS` (`0%–100%` en pasos de `10%`), `Escalado` (`No / Lanczos / FGNet / Híbrido / Entero / Anime`), `Aspecto` (`Mantener / Llenar / Estirar`), `Rendimiento`, `Suavizar` (desactivado y bloqueado al activar `Extrapolar`), `Baja latencia (VRR)`, `Extrapolar (exp.)` y `Modo vídeo 24 fps`. Pulsar **`F7`** inicia o detiene el grabador CSV en `%LOCALAPPDATA%\freegeneration\bench\`. Todos los cambios se sincronizan automáticamente con `freegeneration-gui.exe` y `config.ini`.
- **Linux — dentro del juego (`FG_Inside=1` → `Insert`):** menú HUD **100 % compute shader en Vulkan** (`linux/hud.comp`, cero dependencias externas, compatible con SDR / HDR10 PQ / scRGB y 0 coste de GPU cuando está cerrado) dibujado directo sobre el juego — funciona incluso en **Gamescope / SteamOS** y **GNOME** a pantalla completa. Se abre/cierra con **`Insert`** (vía `dlopen` X11 en Proton/XWayland, `/dev/input` opcional en Wayland nativo o `freegeneration hud --in-game`), navegas con **↑ / ↓**, cambias con **← / → / Enter** y cierras con **`Insert` / `Esc`**. Pulsar **`F7`** (o `freegeneration bench`) inicia o detiene la grabación de telemetría CSV en `~/.cache/freegeneration/bench/`. Incluye telemetría GPU y badges (`GPU 0.8ms | FP16 AL PW FR RCAS` o `FP32`), y controles en vivo para `Estado`, `Multiplicador`, `Modo`, `Objetivo FPS`, `Rendimiento`, `Suavizar` (se desactiva al activar `Extrapolar`), `Baja latencia`, `Extrapolar (exp)`, `Flujo (Flow Scale)`, `Proteccion HUD`, `Nitidez RCAS` (`OFF` / `10%–100%`) y `Log`. Con el menú cerrado y `FG_SHOW_FPS=1`, muestra un mini-pill compacto arriba a la derecha (`90->180 FPS`, `180 FPS` u `OFF`, `< 0,01 ms`, 0 coste apagado).
- **Linux · Medir y comparar**. Mantenga abierta la ventana de ajustes y juegue la misma escena con dos perfiles durante al menos 10 muestras válidas por perfil. La primera tras cada cambio se descarta. La calibración aplica el perfil con más muestras estables en proporción. En caso de empate prioriza menos huecos, más FPS y menor latencia. Guarda hasta 60 muestras por configuración durante la sesión. Personalizado recupera el último ajuste manual del juego.
- **Medición externa**. El gráfico muestra intervalos de presentación de Wayland. Una muestra estable requiere una diferencia de hasta 0,5 FPS respecto al refresco y cero huecos, descartes y esperas vencidas. La latencia abarca desde la captura hasta la presentación. Los datos caducan a los 2,5 segundos y el comparador identifica la última muestra. La GPU se muestra si el dispositivo Vulkan tiene un único contador compatible en sysfs.
- **Mando opcional con SDL2**. Con el panel activo use LB/RB para cambiar de pestaña, arriba/abajo para recorrer controles, izquierda/derecha para ajustar, A para activar y B para cerrar. El mando sigue disponible para el juego.
- **Linux — panel HUD flotante (`Ctrl+Alt+O` o `freegeneration hud`):** panel compacto y translúcido con ratón y teclado (`linux/hud.qml`) que funciona **tanto por dentro (`FG_Inside=1`) como por fuera (`fuera`)** en juegos Vulkan, Proton, OpenGL y emuladores, con Pausar/Reanudar, FPS en vivo, todos los ajustes en caliente (incluidos `Nitidez (RCAS)`, `Baja latencia (VRR)`, `Extrapolación (experimental)`, `Modo vídeo / anime 24 fps`, escalado `Anime`, `Relación de aspecto` y `Cursor escalado` con tooltips), indicador/interruptor de `Auto-vigía`, límite de fps, MangoHud y dentro/fuera (marcados como «se aplican al volver a abrir el juego») y acceso a la ventana completa.

---

## Consejos y solución de problemas

- **Pantallas 120 / 144 / 180 Hz y VRR:**
  - Si `FPS × M` divide exacto los Hz (p. ej. `90 × 2 = 180 Hz`, `60 × 2 = 120 Hz`, `45 × 4 = 180 Hz`), deja `FG_Smooth=0` para el menor retraso.
  - Si **no** divide exacto (p. ej. `80 × 2 = 160` en `180 Hz` fijos o `60 × 2 = 120` en `180 Hz`), activa **`FG_Smooth=1`** para evitar el serrucho en los tiempos de cuadro.
  - Limita siempre los FPS base a `Hz ÷ M` para dejar GPU libre a la interpolación.
  - En pantallas **VRR / FreeSync**, prueba **`FG_Low_Latency=1`** (`Baja latencia (VRR)`) para soltar antes el cuadro real y acortar la cola de presentación (`wp_tearing_control_v1` en Linux por fuera; `BufferCount=2` + `ALLOW_TEARING` en Windows).
  - Si buscas la mínima latencia en juegos de un jugador sensibles al control, puedes probar **`FG_Extrapolate=1`** (`Extrapolación (experimental)`), que muestra cada cuadro real al instante sin esperar al siguiente — ten en cuenta que genera bastantes más artefactos en bordes, desoclusiones y giros rápidos que la interpolación normal.
- **MangoHud y microstutter:**
  - El contador de MangoHud solo cuenta los cuadros del juego. Con `MANGOHUD=1` o `FG_MangoHud=1`, `freegeneration` dibuja él mismo, arriba a la derecha, los FPS que salen al monitor (generados incluidos), sin usar `exec=` de MangoHud (se quita con `FG_Show_FPS=0`). Funciona **tanto por fuera (`fuera`) como por dentro (`FG_Inside=1`)**.
  - En monitores de Hz fijos, combinar **MangoHud + modo externo (`fuera`)** puede provocar ligero **microstutter** por solapamiento de limitadores/superposiciones. Para juegos limpios de un jugador sin MangoHud, el lanzador activa automáticamente el **limitador JIT ligero** (`FREEGENERATION_CAP_ONLY=1`); en juegos marcados como `anticheat` o `desconocido` nunca carga la capa y mantiene el respaldo seguro con MangoHud (`no_display,fps_limit=...`).
  - En **modo dentro (`FG_Inside=1`)**, `freegeneration` pasa automáticamente `fps_limit=0` a MangoHud (el límite original se guarda en `FREEGENERATION_CAP` y lo aplica la capa Vulkan para no frenar los generados) y **neutraliza automáticamente `vsync=3`** en `MangoHud.conf` (común en GOverlay/MangoJuice) a **`vsync=0`** (Adaptive / `FIFO_RELAXED`) para evitar tirones y latencia extra, salvo que fijes `vsync=` explícitamente en `MANGOHUD_CONFIG`.
- **FreeSync en KDE Plasma:**
  - Con FreeSync activo a **pantalla completa**, KWin descarta los cuadros generados. Usa **ventana sin bordes** o ejecuta una vez `freegeneration freesync` para que lo apague mientras interpola y lo devuelva al salir (incluso si se va la luz, en el siguiente encendido).
- **Anticheat (por fuera vs dentro):**
  - Mantén **por fuera (`FG_Inside=0`, de serie)** para juegos en línea. Usa **`FG_Inside=1`** solo en juegos de un jugador.
  - El detector reconoce archivos comunes y algunos IDs de Steam (CS2, TF2, Dota 2, Overwatch 2), pero un anticheat propio con otro nombre puede no detectarse. Si avisa, vuelve a `FG_Inside=0`.
- **No combinar con `lsfg-vk`:** el lanzador de Linux exporta `DISABLE_LSFGVK=1` automáticamente para ese juego.

---

## Arquitectura técnica, mediciones y límites conocidos

<details>
<summary><strong>Desplegar detalles del algoritmo, mediciones reales y límites conocidos</strong></summary>

### Cómo funciona (`fg.hlsl`)

1. **Captura.** En Linux, KWin / XDG Desktop Portal entrega solo la ventana del juego. En Windows, WGC con `CreateForWindow` entrega solo la ventana del juego (Desktop Duplication capturaría nuestro propio overlay y se realimentaría).
2. **Flujo.** Pirámide de luminancia con bloques de 8×8 cada 4 píxeles: búsqueda, dos pasos de Lucas-Kanade y mediana 3×3. Si nada cercano encaja, prueba también 24 movimientos de zonas más lejanas del nivel anterior para que las líneas finas no hereden el fondo. Se calcula en ambos sentidos y el cambio medio de brillo casi no cuenta, para no confundir fundidos con movimiento.
3. **Generación.** Cada píxel prueba 11 movimientos (quieto, los suyos y los de sus vecinos) ponderados por coste. Si los dos flujos no coinciden (oclusión), toma el color del otro cuadro para reducir halos. El color se lee con **Catmull-Rom** para conservar nitidez. En un cambio de plano (salto simultáneo de imagen y movimiento) enseña el cuadro real más cercano.
4. **Presentación.** Generados en `0, dt/M, …` y el real en `dt·(M−1)/M`, con temporizador de alta resolución.

### Archivos del proyecto

- `ajustes.h`: variables `FG_*` comunes a ambos sistemas.
- `bench.h`: grabador de telemetría por cuadro (CSV + resumen con `1% / 0.1% low`, `p99`, `jitter`, `GPU ms` y `e2e ms`, activable con `F7` o `freegeneration bench`, 0 coste inactivo y sin I/O en el hilo de presentación).
- `dllmain.cpp`: API de Windows, overlay, ritmo, recorte de área cliente, selección automática de GPU y HDR scRGB opcional.
- `capture.h`: captura con Windows Graphics Capture.
- `interpolator.h` y `fg.hlsl`: interpolación con compute shaders D3D11.
- `windows/gui.cpp`, `windows/hud.h`, `windows/setup.cpp`, `windows/scaler.h`, `windows/fgnet_d3d11.h`, `windows/fgnet.hlsl`, `windows/fgtemp.hlsl`: GUI Win32, HUD in-game (`Insert`), instalador/desinstalador y escaladores de Windows (100% MIT).
- `host.cpp` y `test.cpp`: cargador de consola y banco de calidad/GPU.
- `linux/fuera.cpp` y `linux/protocolos/`: programa externo de Linux (captura, ritmo, protocolos Wayland `wp_tearing_control_v1`/HDR, Dual-GPU offload `FG_GPU`, recorte de área cliente, escalado `entero` y ventana encima).
- `linux/layer.cpp`, `linux/hud_vk.h` y `linux/hud.comp`: capa Vulkan implícita (duerme salvo `FREEGENERATION=1`; deja `~/.cache/freegeneration/dentro` mientras trabaja para que `fuera` no entre) y HUD 100 % compute en Vulkan.
- `linux/interpolator_vk.h`: versión Vulkan de `interpolator.h` (con pipelines FP16 automáticos y split `3x`–`6x`).
- `linux/escala_vk.h` y `linux/escala/`: FSR 1 (AMD, MIT), **FGNet v2** (CNN FP16 de 4 pases, MIT) y **FGTemp** (acumulador temporal-espacial + RCAS, MIT).
- `linux/ventana.py`, `linux/ventana.qml` y `linux/hud.qml`: ventana de ajustes PyQt6/QtQuick y HUD flotante.
- `linux/freegeneration`: lanzador (carga el perfil y escribe `~/.cache/freegeneration/ajustes`).
- `linux/video.cpp`, `probar.fish`, `linux/prueba.sh`: prueba en vídeo y batería de comprobación.

### Dependencias en Windows (todas del sistema)

| Biblioteca | Para qué |
|---|---|
| D3D11 (`d3d11`) | Texturas, compute shaders y puente con WGC |
| DXGI (`dxgi`) | Cadena *flip*, tearing, cola de 1 cuadro y prioridad de GPU |
| D3DCompiler (`d3dcompiler_47.dll`) | Compila `fg.hlsl` (incrustado en la DLL) al arrancar |
| WinRT (`runtimeobject`) | Windows Graphics Capture |
| DWM (`dwmapi`) | Posición real de la ventana sin sombra |

*Nota sobre WGC:* quitar el marco amarillo exige Windows 11; capturar a más de 60 FPS en 24H2 exige [`MinUpdateInterval`](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession), ya fijado a 1 ms ([detalle](https://github.com/robmikh/Win32CaptureSample/issues/82)).

### Comparación con LSFG 4 en Linux (23-dic-2026)

RX 9070 XT, 2560×1440, 2x. LSFG es `lsfg-vk` (dentro del juego). Medido en pantalla virtual con escenas sintéticas y vídeo, no en monitor físico con juego comercial.

- **GPU por cuadro real en 9070 XT (24 cuadros de vídeo):** freegeneration **0,77 ms** (antes 1,37) y **0,59 ms** con `FG_Performance=1` (antes 0,87). LSFG dio ~1,52 ms en una medida anterior con otra escena donde freegeneration daba 1,50. En integrada: 55,4 → 27,3 ms y 31,9 → 21,0 ms.
  - La **búsqueda lejana** suma 0,04–0,12 ms en 9070 XT (mediana de 6 en 4 vídeos y 4 escenas dibujadas: 0,66–0,88 → 0,70–0,94 ms; con `FG_Performance=1`: 0,58–0,67 → 0,63–0,74 ms). En integrada, +1,4 a +7 %.
- **Bordes finos** (sobre foto, 1440p 2x, media de 5 movimientos), PSNR borde / resto: antes 27,68 / 46,97 → 29,93 / 48,51 → ahora **31,86 / 51,16**, LSFG 26,15 / 43,32 (una pasada). La búsqueda lejana subió el objeto cruzado de 24,81 a 31,94 dB en el borde. Vídeo real igual (43,96 → 43,97).
- **Cámara rápida con algo fino delante** (fondo 45–85 px/cuadro, 15 escenas dibujadas), PSNR borde / resto: antes 21,41 / 40,65 → ahora **24,14 / 42,43**, LSFG 23,45 / 38,74 (gana 11 de 15). La pasada `Layers` separa las dos capas; GPU subió 0,70–0,94 → 0,81–1,15 ms (`FG_Performance=1`: 0,64–0,74 → 0,74–1,00 ms).
- **Rejas y barandas** (barras cada 30–50 px, 6 escenas dibujadas, 24-dic-2026), PSNR borde / resto: antes 23,93 / 38,23 → ahora **29,51 / 44,39**, LSFG 21,28 / 34,92. Cuesta +0,04 a +0,20 ms en RX 9070 XT. Desde el 28-dic-2026 el movimiento se repasa además a media resolución, también con `FG_Performance=1`. En otras 6 escenas del mismo tipo: normal 26,33 / 41,62 → 29,12 / 43,09; Rendimiento 20,57 / 36,08 → 23,29 / 38,19.
- **Cambios de brillo** (16 escenas dibujadas), PSNR borde / resto: antes 18,04 / 24,65 → ahora **21,72 / 28,59**, LSFG 17,92 / 26,21. Un cruce con fundido a negro pasa de 20,89 a 33,41 dB (LSFG 13,45). Destellos bruscos (9/16) disparan corte igual que LSFG. LSFG sigue ganando en un vídeo real con fundido (35,11 frente a 38,14 dB; antes 32,87). 19 vídeos reales: 42,56 → 42,73 dB (LSFG 41,76). GPU: 0,83–1,22 → 0,93–1,34 ms (`FG_Performance=1`: 0,70–1,03 → 0,79–1,13 ms).

**Retraso añadido dentro del juego** (mediana en ms hasta poder salir en monitor FreeSync de 180 Hz simulado, medido antes de repartir cuadros por igual):

| Caso | LSFG | `FG_Inside=1` |
|---|---|---|
| 60 → 120 | **7,1–7,5** | 6,9–7,0 (ahora ~9,5 calculado tras reparto) |
| 60 → 120, GPU cargada | **8,1** | 7,6–7,8 (ahora ~10 calculado) |
| 88 → 176 | 7,2–7,5 | **7,0–7,1** |
| 88 → 176, GPU cargada | 8,0 | **7,4** |
| 60 → 3x | 13,1–13,2 | **12,9** |
| 45 → 4x | **18,6** | 18,7 |

- **Movimiento:** a 60 → 120, LSFG 33 % vs freegeneration 0–3 %; a 88 → 176, empate (3–4 % vs 2–3 %); a 3x y 4x gana LSFG (0 % vs 3–4 %).
- **Reparto igualado:** pasó 60 → 120 de intervalos 5,6/11,1 ms a ritmo parejo (+2,8 ms calculados a 60 → 120, +0,7 a 80 → 160; casi nulo cuando `FPS × M ≈ Hz`).
- **Por fuera (KDE virtual 180 Hz):** 11,1 ms en régimen a 60 → 120 y 90 → 180; 16,7 ms a 3x; 22–28 ms a 4x.

### Suavizar (`FG_Smooth=1`)

RX 9070 XT, 720p, juego de prueba a 80 FPS y 2x. Tiempo entre imágenes en ms (desviación / peor):

| Caso | Dentro, antes | Dentro, ahora | Dentro, `FG_Smooth=1` | Fuera | Fuera, `FG_Smooth=1` |
|---|---|---|---|---|---|
| Parejo | 0,94 / 7,41 | 0,09 / 6,48 | **0,01 / 6,28** | 1,84 / 11,13 | **0,00 / 5,56** |
| Tirón de 7 ms cada 20 cuadros | 1,57 / 14,34 | 1,74 / 13,19 | **0,50 / 12,57** | 2,01 / 11,13 | **0,83–0,93 / 11,13** |
| Tirón de 25 ms cada 20 cuadros | 4,31 / 32,24 | 4,79 / 32,15 | **2,94 / 29,01** | 3,84 / 27,82 | **1,62–2,11 / 22,26** |

- **Retraso por fuera:** 16,7 → 22,3 ms a 80 y 90 FPS; 16,7 → 27,8 a 60; 27,8 → 38,9 a 45 con 4x. Por dentro suma ~6 ms calculados a 80 FPS.

**Imagen, 20 tríos (Longshot, 1080p)**, PSNR total / zonas móviles (gana 17 de 20):

| LSFG | Versión anterior | Ahora |
|---|---|---|
| 40,14 / 31,93 | 41,32 / 33,83 | **41,45 / 33,88** |

**HUD fijo con cámara rápida** (texto, barra de vida, aro, mira y panel translúcido; fondo 24–110 px/cuadro), PSNR HUD / resto:

| Caso | LSFG | Antes | Ahora |
|---|---|---|---|
| 8 escenas de ajuste | 34,66 / 38,87 | 30,23 / 43,24 | **35,53 / 43,63** |
| 6 escenas reservadas | 40,51 / 41,83 | 39,80 / **48,57** | **41,49** / 48,45 |

**HUD fijo con cámara normal** (HUD simulado sobre vídeo), PSNR HUD / resto (gana 9 de 12 frente a LSFG):

| Caso | LSFG (HUD protegido) | De serie | `FG_Performance=1` |
|---|---|---|---|
| Fondo 40 px/cuadro | **44,59** / 45,76 | 44,22 / **49,93** | 44,22 / 49,27 |
| Fondo 12 px/cuadro | 50,95 / 53,36 | **51,54** / **58,34** | 52,09 / 57,73 |
| HrlCastle | 37,48 / **40,22** | **37,71** / 40,05 | 37,74 / 40,04 |
| Kokiri | 53,11 / 46,41 | **53,41** / **46,50** | 53,40 / 46,35 |
| FinalBattle | 48,44 / 41,43 | **49,24** / **41,68** | 49,11 / 41,66 |
| SageRoom | **56,37** / 46,28 | 56,15 / **47,22** | 55,90 / 47,33 |

### Mediciones en monitor real (Linux, 22-dic-2026, anterior a cambios recientes)

2560×1440 a 180 Hz, `vkcube` en Gamescope (~317 MB de VRAM):

| Caso | FPS en pantalla | Intervalo | De captura a pantalla |
|---|---|---|---|
| Sin bordes, 90 → 2x | 180 | 5,56 ±0,00 ms | 19,8 ms |
| Sin bordes, 60 → 2x | 120 | 8,33 ±2,78 ms (120 no divide a 180 Hz) | 21,8 ms |
| Sin bordes, 45 → 4x | 180 | ±0,00 ms tras el primer segundo | 37–42 ms |
| Pantalla completa con FreeSync, 60 y 90 → 2x | 60 y 90 (**no interpola**) | — | 13,9 y 17,5 ms |
| Pantalla completa sin FreeSync, 90 → 2x | 180 | 5,56 ±0,00 ms | 19,4–23,3 ms |
| Pantalla completa sin FreeSync, 60 → 2x | 120–121 | ±2,87–2,96 ms | 18,3–18,8 ms |

**Catmull-Rom frente a bilineal** (720p, 4 clips, 59 cuadros cada uno):

| Clip | PSNR bilineal → Catmull-Rom | Nitidez respecto al real |
|---|---|---|
| HrlCastle | 29,40 → 29,33 dB | 88 → 94 % |
| Kokiri | 39,40 → 39,34 dB | 82 → 90 % |
| FinalBattle | 39,20 → 39,05 dB | 79 → 91 % |
| SageRoom | 46,32 → 47,83 dB | 92 → 98 % |

### Mediciones en Windows (1080p, RX 9070 XT, Wine + DXVK, 22-dic-2026)

**Ritmo** (captura sintética a 60/40 FPS con código real de overlay y presentación):

| Caso | FPS de salida | Intervalo p1–p99 | Retardo del cuadro real |
|---|---|---|---|
| 60 → 2x | 120,0 | 8,11–8,47 ms | 8,37 ms |
| 40 → 3x | 120,0 | 8,07–8,54 ms | 16,70 ms |
| 60 → 4x | 240,0 | 4,11–4,20 ms | 12,53 ms |

**GPU por cuadro real en 2x:**

| `flowScale` | ms | Carga a 60 FPS base | PSNR validación |
|---|---|---|---|
| 1 | 2,59 | 15,6 % | 40,96 dB |
| **0,5** | **1,30** | **7,8 %** | **41,01 dB** |
| 0,35 | 1,05 | 6,3 % | 40,84 dB |

Cada cuadro extra (3x, 4x) suma unos 0,5 ms.

**Calidad frente a Lossless Scaling** (su DLL, flujo al 100 %, modo calidad; PSNR total / móvil / SSIM):

| Conjunto | freegeneration (0,5) | Lossless |
|---|---|---|
| Juego real, ajuste (Longshot) | 39,22 / 32,49 / 0,9685 | 38,64 / 31,60 / 0,9691 |
| Juego real, validación (Longshot) | 41,01 / 33,09 / 0,9864 | 40,34 / 32,08 / 0,9858 |
| Sintético | 40,07 / 38,79 / 0,9810 | 36,72 / 35,29 / 0,9631 |

### Retardo mínimo físico (`dt·(M−1)/M`)

Interpolar exige esperar el siguiente cuadro real:

| FPS base | 2x | 3x | 4x | 5x | 6x |
|---|---|---|---|---|---|
| 30 | 16,7 ms | 22,2 ms | 25,0 ms | 26,7 ms | 27,8 ms |
| 60 | **8,3 ms** | 11,1 ms | 12,5 ms | 13,3 ms | 13,9 ms |
| 90 | 5,6 ms | 7,4 ms | 8,3 ms | 8,9 ms | 9,3 ms |
| 120 | 4,2 ms | 5,6 ms | 6,3 ms | 6,7 ms | 6,9 ms |

### Rellenar (`FG_Adaptive=2`)

Longshot (limitado por CPU) a 1440p, RX 9070 XT, benchmark de 175 s en pantalla virtual de 180 Hz, por dentro (24-dic-2026):

| Modo | Reales | 1 % peor | En pantalla |
|---|---|---|---|
| Sin generar | 132 | 84 | 132 |
| `FG_Adaptive=2` | 126 | 85 | 175 |
| `FG_Adaptive=2 FG_Performance=1` | 131 | 89 | 175 |
| LSFG x2 | 88 | 61 | sin medir |

Desvío medio del ritmo: 0,5 ms (saltos de hasta 200 ms en cambios de zona).

### Agrandar (`FG_Scale`)

RX 9070 XT, escaladores 100% MIT (27–28-dic-2026, 1440p FP16, `--sharp 0.5`). `FGNet v2` (CNN FP16 de 4 pases, 5.380 parámetros, pases ocultos `8×8`) y `FGHíbrido` (`FGNet v2` + `FGTemp` reutilizando flujo óptico y máscara de HUD solo en cuadros reales) reemplazan a CuNNy 3×12 DS (LGPL-3.0). Se suman además `entero` (`FG_Scale=4`) para *pixel art* (`VK_FILTER_NEAREST` / D3D11 *point*, centrado al mayor factor entero `k ≥ 2`, 0 pases extra), `anime` (`FG_Scale=5` / `2d`) para 2D / *cel-shading* y relación de aspecto configurable (`FG_Aspect=mantener|llenar|estirar`):

| Modo | Escenario | PSNR estático | PSNR movimiento | SSIM | HUD PSNR | GPU ms (1440p FP16) |
|---|---|---|---|---|---|---|
| `rapido` (FSR 1) | 720p / 1080p → 1440p | 22,84 *(1080p)* | 26,86 *(1080p)* | 0,9469 *(1080p)* | 24,90 *(1080p)* | **0,128–0,161** |
| `calidad` (**FGNet v2 `8×8`**) | 720p / 1080p → 1440p | — | — | — | — | **0,35–0,98** |
| `hibrido` (**FGHíbrido v2**) | 1080p → 1440p | **23,04** | **28,63** | **0,9513** | **29,32** | 1,19 *(1,188)* |
| `hibrido` (**FGHíbrido v2**) | 720p → 1440p | 21,25 | 24,75 | 0,8905 | **24,24** | **0,55** *(0,547)* |

- En movimiento `2×`, la mejora de manejo temporal de **FGHíbrido** suma **`+0,34 / +0,39 dB`** adicionales.
- Validación real reservada (6 imágenes incluyendo V Rising 2560×1440 nativo con y sin HUD, `--sharp 0.5`): `FSR 1` `37,699 / 0,95805`, `CuNNy` `38,390 / 0,95847`, `FGNet v2` **`38,696 / 0,96541`**.

*Nota:* si hay que agrandar 1,2× o menos, o la GPU no admite FP16 (Linux), `calidad`/`hibrido` usan `rapido`. Con `FG_Sharpen <= 0,01`, FSR 1 omite el pase RCAS. El FSR 1 incluido corrige una división entre cero junto a colores al tope.

### Mediciones reales recientes (28-dic-2026, RX 9070 XT, 180 Hz)

**Capa interna (`FG_Inside=1`) `×3` y `×4` frente a `lsfg-vk` (LSFG 4.0) en *Zelda* (Longshot) y *Rift* (180 Hz):**

| Modo | Latencia `FG_Inside=1` | Latencia `lsfg-vk` (LSFG 4.0) | Consumo GPU | Cadencia en 180 Hz |
|---|---|---|---|---|
| `×3` | **22–26 ms** | 53,6 ms | **4–12 W menor** | **179,1 fps** *(tope dinámico `99,5 % → 98 %`)* |
| `×4` | **27–31 ms** | 64,6 ms | **4–12 W menor** | **179,1 fps** *(tope dinámico `99,5 % → 98 %`)* |

- **Tope automático dinámico (`99,5 % → 98 %`):** en calma limita al `99,5 %` de los Hz (`179,1 fps` en 180 Hz, reduciendo cuadros repetidos); si la cola de pantalla (`behind`) supera medio refresco, baja temporalmente a `98 %` hasta drenar el retraso.
- **Fundidos y optimización `Search`/`Render` (`fg.hlsl`):** evaluación estructural en `cost()` y `Render` que separa el cambio global de brillo del movimiento real, subiendo el fundido real a **`35,97 dB`** con **`−35 %` a `−41 %` de tiempo GPU** en escenas de fundido.
- **Máscara HUD temporal (ping-pong, Vulkan + D3D11, `75829f9`):** acumula la estabilidad del HUD entre cuadros consecutivos para estabilizar UI translúcida; medido en RX 9070 XT con **`+0,21 dB`** en `hud_only_db` y **`0,00 dB`** de regresión en el resto.
- **Límites explícitos de estas mediciones:** **1 toma por modo**, sin capturas visuales pareadas de calidad `×3`/`×4` frente a LSFG todavía; las cifras de escaladores y fundidos corresponden a la RX 9070 XT en Linux Vulkan (sin pruebas equivalentes en Windows nativo aún).

### HDR y optimización Search LDS (24-dic-2026)

- Linux soporta HDR10 y scRGB (dentro y por fuera vía `wp_color_management_v1` + `VK_EXT_swapchain_colorspace`, compatible con `FG_Scale`). Windows soporta HDR scRGB opcional (`FG_HDR`). HLG y Dolby Vision no se admiten.
- Al corregir canales negativos BT.2020 en `Hud` y mover el parche 8×8 de `Search` a memoria compartida LDS (sin *spills*, **3× ocupación**):
  - En 12 escenas: SDR `27,43 / 41,89 dB`, HDR10 `27,12 / 41,88 dB`, scRGB `29,47 / 42,20 dB` (líneas finas sobre fondo quieto en scRGB pasó de `24,74` a **`32,29 dB`**, **+7,55 dB**).
  - Ganancia del predictor temporal en secuencias en movimiento: **+3,31 dB**.
  - Coste GPU en RX 9070 XT: **−6 % a −14 %** en 1440p SDR (`0,72–1,18 ms`), **−13 % a −14 %** en 1440p scRGB (`1,06–1,38 ms`) y **−8 % a −15 %** en 4K (`1,65–2,30 ms` SDR; `1,88–2,50 ms` scRGB).

### Suite de baja latencia, FP16 opcional en Vulkan y extrapolación experimental (25-dic-2026)

**Optimizaciones automáticas de baja latencia (siempre activas, sin configurar nada):**
- **Linux (`FG_Inside=1`):**
  - **Limitador de FPS *just-in-time* + *spin-tail* híbrido:** limita al juego justo dentro de `acquire()` (para que el juego muestree teclado/ratón/mando justo antes de renderizar) mediante espera híbrida (`target − 400 µs`) + *spin-wait* corto con pausa x86 (`preciseSleepUntil()`), logrando precisión submilisegundo tanto en el limitador como en el ritmo de presentación.
  - **`VK_AMD_anti_lag` y `VK_KHR_present_wait`:** activados automáticamente en `CreateDevice` con respaldo silencioso cuando el driver/GPU los soporta y el juego no los pidió ya. Llama `vkAntiLagUpdateAMD` en `INPUT` (`acquire`) y `PRESENT` (`present`), y utiliza `VkPresentIdKHR` + `vkWaitForPresentKHR` acotado para impedir acumulación de cola en el compositor con >1 presentación en vuelo.
  - **Pipeline split en `3x` / `4x`:** al generar ≥2 cuadros, `recordFlow()` + el primer cuadro generado (`recordGen(0, 1)`) se envían en un *submit* aparte del resto (`recordGen(1, n−1)`), permitiendo sacar el primer cuadro generado a pantalla sin esperar al resto (verificado bit-exacto frente a `record()` en SDR, HDR10 y scRGB).
  - **FP16 automático en Vulkan (`shaderFloat16`, respaldo a FP32):** activado selectivamente en los dos pases que demostraron ganancia real con **0,00 dB** de diferencia en RX 9070 XT (RADV GFX1201, 4K `3840×2160`):
    - **`Layers` (`half2`):** VGPRs `120 → 84` (**−30 %**), memoria scratch `50 → 25 KB` (**−50 %**), cláusulas VMEM `86 → 51` (**−41 %**), tiempo 4K `0,068 → 0,059 ms` (**−13,2 %**), `0,00 dB` de diferencia.
    - **`Median` (`half2`):** VGPRs pre-sched `26 → 16` (**−38 %**), VALU `475 → 394` (**−17 %**), tiempo 4K `0,070 → 0,067 ms` (**−4,3 %**), `0,00 dB` de diferencia.
    - Ahorro total A/B en 4K: `−0,008` a `−0,018 ms` (0 NaNs en SDR/HDR10/scRGB). `Search`, `Hud` y `Render` se mantienen deliberadamente en **FP32** (y `Hud` a resolución completa en 4K) porque las mediciones en RX 9070 XT mostraron que FP16 en esos pases era neutro o más lento y `Hud` a media resolución degradaba el HUD `−17,36 dB` y retículas de 1 px `−8,78 dB`.
- **Windows (`dllmain.cpp`):**
  - **`BufferCount=2` + `Flush` inmediato + *spin-tail* híbrido:** usa `BufferCount=2` siempre que `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` esté disponible (3 si no), llama `ctx->Flush()` justo tras `ip->push(...)` y `renderAndPresent()`, y marca el ritmo con QPC de 64 bits + `SetWaitableTimer` despertando ~0,4 ms antes seguido de un *spin-tail* corto con `YieldProcessor()` (tope ~0,6 ms para no frenar mensajes Win32).

**Modos opcionales de baja latencia:**
- **`FG_Low_Latency=1` (ideal con VRR):**
  - Acorta la retención del cuadro real en modo clásico (`0,65×` el paso dentro de Linux ≈ **−2,9 ms** a 60→120 FPS, con `minImageCount=2` en `FIFO_RELAXED` si se soporta; `0,67×` en Windows ≈ **−2,75 ms** a 60→120 FPS).
  - En Linux por fuera (`fuera`), conecta **`wp_tearing_control_v1`** (pista `ASYNC` cuando no es `IMMEDIATE`), prefiere `VK_PRESENT_MODE_IMMEDIATE_KHR` (respaldo `MAILBOX`/`FIFO`) y reduce las imágenes de swapchain de `4` a `3`, recargable en vivo.
- **`FG_Extrapolate=1` (proyección experimental hacia adelante, `t > 1`):**
  - Presenta el cuadro real del juego **al instante** (`t = 1,0`) sin esperar al siguiente cuadro real, y después genera `M−1` cuadros proyectados hacia adelante (`t = 1 + k/M`) desde el cuadro actual mediante proyección iterativa bidireccional, soporte de capas primer plano/fondo, respaldo del cuadro anterior en desoclusiones, bordes acotados y HUD estático fijado (la interpolación normal `t ≤ 1,0` queda intacta bit a bit).
  - **Compromiso honesto:** elimina por completo la espera de interpolación, pero como las zonas recién destapadas tras objetos en movimiento o que entran por los bordes aún no existen, la extrapolación produce **bastantes más artefactos en bordes, desoclusiones y giros rápidos** que la interpolación normal.

### v0.6.0: Auto-pausa en menús, desoclusiones, *direct scanout* y RCAS (25-dic-2026)

- **Auto-pausa en menús estáticos y cursor móvil (`fg.hlsl` `Cut` + `Render`):**
  - Rejilla adaptativa 64×36 sobre luminancia (`thr = min(0.35, 0.05 + 0.006 * max(l.x, l.y))`) que exige ≥96 % de celdas quietas (`gStill >= 2212`) y como mucho 4 zonas 4×4 activas (`az <= 4`), devolviendo `T1` bit-exacto tanto en `0 < t < 1` como en `t > 1`.
  - **Verificado en RX 9070 XT:** menú estático + cursor móvil pasó de `34,51 dB` (ghosting) a **`∞ dB`** (SDR `M=2`/`M=3`/`t=1.5`, HDR10 `M=2`, scRGB `M=2`). **0/19 falsos positivos** en vídeo real (`real.py`: `42,72 / 33,96 → 42,72 / 33,96 dB`), paneo lento oscuro preservado (`dark-pan`: **`56,14 dB`** frente a `48,71 dB` estático) y cortes de plano intactos (`cortes_gpu.py`: 20/20, `78,1 dB`).
- **Mejora de desoclusiones y halos (`fg.hlsl` `Render`):**
  - Comprobación de consistencia de flujo en `Layers` (`0 < t < 1`) y ponderación confirmada entre vecinos para limpiar halos del oclusor sin penalizar bordes ni fundidos (`disocc` alto contraste banda: `17,20 → 17,80 dB`, **`+0,60 dB`**).
  - Detector de estela recién destapada en extrapolación (`t > 1`) (`disocc` `t=1.5`: `18,40 → 18,75 dB`, **`+0,35 dB`**; 1440p `bench_extrap` 6 escenas borde/resto/disocc: `28,57/45,88/18,91 → 28,92/46,02/19,10 dB`, **`+0,35 / +0,14 / +0,19 dB`**).
  - **Coste GPU en RX 9070 XT:** `±0,01 ms` (`0,00 ms` de diferencia en `objeto`/`rapido` 1440p; 10/10 shaders SPIR-V válidos; 8/8 shaders D3D11 `cs_5_0` limpios).
- **Afinado de `fuera.cpp` (*direct scanout* y baja latencia en Linux):**
  - Declara `wl_surface_set_opaque_region(0, 0, layerW, layerH)` en cada cuadro real/generado presentado (y la retira en `hide()` / `resetPortalView()`), habilitando ***direct scanout* en KWin (`ZERO_COPY`)** manteniendo ocultación con alfa premultiplicado.
  - Baja el swapchain de `FG_LOW_LATENCY=1` de `3` a `minImageCount=2`, aplica pacing real `0,65×` sin espera a `lane()`, exige 2 cuadros tarde seguidos (`lateRun >= 2`) para bajar `cut`, corrige el redondeo de fase con `ceil()` en `snap()` y resincroniza `lastAt` al descartar cuadros en cola.
- **Paridad Linux y Windows:**
  - Pase opcional **`FG_SHARPEN` (`0..1`)** RCAS (0 coste cuando es `0.0`, compatible SDR/HDR10/scRGB): `Rcas.comp` antes del HUD en Linux dentro; pase ligero RCAS-only D3D11 en Windows (ajustando también la nitidez de Lanczos3 al escalar).
  - Telemetría en vivo en ambos HUD `Insert` (`GPU X.Xms | FP16 AL PW FR RCAS` en Linux; `GPU X.Xms · Tearing/Cola · HDR/SDR` en Windows) y mini-pill compacto `FG_SHOW_FPS=1` dentro del juego en Linux (`< 0,01 ms`, sin `exec=` de MangoHud).
  - **Limitador JIT ligero** (`FREEGENERATION_CAP_ONLY=1`) sin MangoHud para juegos limpios por fuera en Linux.
  - **Bloqueo coherente `Suavizar` + `Extrapolar`** en UI/HUD de Linux y en GUI/HUD/DLL de Windows (20 exports).

### Límites conocidos

- **Linux:** probado sobre todo en KDE Plasma Wayland (juegos comerciales como *Clair Obscur* probados a mano sin medir; *Zelda* (Longshot) y *Rift* medidos el 28-dic-2026 con **1 toma por modo** y aún **sin capturas visuales pareadas `×3`/`×4` frente a LSFG**; el respaldo XDG Desktop Portal cubre GNOME/Hyprland/Sway). Sin probar en TV. Por fuera añade más retraso que dentro.
- **Dual-GPU (`FG_GPU`):** el selector de GPU (`freegeneration gpus`, `FG_GPU=auto|igpu|secundaria|N|nombre`) está implementado para modo externo (`fuera`), pero **aún no se ha probado en vivo en un juego comercial con dos GPUs**.
- **Aviso de anticheat:** probado con carpetas simuladas y un programa mínimo; ningún juego con anticheat real probado.
- **Dentro del juego:** probado con `vkcube`, programas mínimos D3D11/D3D12 en Wine, *Zelda* (Longshot), *Rift* y a mano en *Clair Obscur*. Nunca con anticheat.
- **Windows:** las mediciones anteriores preceden al detector de cortes y Catmull-Rom. El código actual compila limpio con `mingw-w64` y en Wine da casi lo mismo que Linux (diferencia media ≤0,045/255 en 4 escenas; picos aislados hasta 129), pero **no se ha compilado con MSVC ni probado en un PC con Windows nativo** (Wine no tiene WGC).
- **`FG_Adaptive` y cambios en vivo:** probados con `vkcube` a 20 FPS en KDE virtual de 60 Hz (integrada, 720p), no aún con un juego comercial.
- **Artefactos:** fallan más las partículas, transparencias, niebla oscura junto al borde y líneas finas repetidas.
- **Protección contra cuelgues de GPU:** si la tarjeta tarda más de 5 s en responder, freegeneration se apaga para no congelar el juego y la ventana explica el motivo.
- **Ventana e instalador de Windows:** `bash windows/prueba.sh` los prueba en Wine con un motor y un juego simulados (perfiles, atajos, errores, instalar/actualizar/desinstalar). La captura real en un PC con Windows sigue sin probarse.
- **Sin pantalla completa exclusiva en Windows** (WGC requiere ventana o ventana sin bordes; Windows elige sola la GPU del monitor del juego).
- **Bordes de ventana y escalado `entero`:** Windows recorta automáticamente al área cliente; en Linux por fuera (`fuera`) se incorpora recorte de área cliente para evitar la barra de título de KWin y escalado `entero` (`FG_Scale=4`), pero conviene seguir usando **ventana sin bordes** y ambas funciones siguen pendientes de pruebas más amplias en juegos comerciales en ventana.
- **Detección de HUD:** actúa píxel a píxel buscando elementos quietos de alto contraste a 2 y 12 px. Un HUD móvil, translúcido o de bajo contraste puede temblar.

</details>

---

## Licencia

El código de **freegeneration** se distribuye bajo licencia **MIT** (ver [`LICENSE`](LICENSE)).
Todos los escaladores incluidos tienen licencia **MIT**:
- **AMD FidelityFX FSR 1:** MIT (`linux/escala/LICENCIA-FSR1.txt`)
- **FGNet v2 y FGTemp (FGHíbrido):** MIT
