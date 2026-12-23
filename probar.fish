#!/usr/bin/env fish
# Prueba en Linux: fish probar.fish video.mp4 [multiplicador=2] [flowScale=0.5] [inicio=0] [segundos=20]
# Quita cuadros al vídeo (deja 1 de cada M), los reconstruye con freegeneration y abre la comparación:
# mitad izquierda sin interpolar, mitad derecha interpolada.
set -l src $argv[1]
set -l m 2; set -q argv[2]; and set m $argv[2]
set -l fs 0.5; set -q argv[3]; and set fs $argv[3]
set -l ini 0; set -q argv[4]; and set ini $argv[4]
set -l dur 20; set -q argv[5]; and set dur $argv[5]
test -f "$src"; or begin; echo "Uso: fish probar.fish video.mp4 [multiplicador] [flowScale] [inicio] [segundos]"; exit 1; end
contains -- $m 2 3 4; or begin; echo "El multiplicador debe ser 2, 3 o 4"; exit 1; end

set -l aqui (path dirname (path resolve (status filename)))
set -l b ~/.cache/freegeneration/build
cmake -S $aqui/linux -B $b >/dev/null; and cmake --build $b --target video >/dev/null; or begin; echo "No compila"; exit 1; end

set -l info (ffprobe -v error -select_streams v:0 -show_entries stream=width,height,avg_frame_rate -of default=nw=1:nk=1 $src)
set -l alto (math "min(1080, $info[2])"); set alto (math "$alto - $alto % 2")
set -l ancho (math -s0 "$info[1] * $alto / $info[2] / 2"); set ancho (math "$ancho * 2")
set -l r $info[3]
set -l base "fps=fps=$r/$m,scale=$ancho:$alto"
set -l nombre (path change-extension '' (path basename $src))
set -l dir (path dirname (path resolve $src))
set -l full "$dir/$nombre-interp.mp4"
set -l comp "$dir/$nombre-comparacion.mp4"
echo "$ancho x $alto, base $r / $m FPS, flowScale $fs"

set -l yuv "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p"
set -l enc -c:v libx264 -preset fast -crf 16 -colorspace bt709 -color_primaries bt709 -color_trc bt709 -movflags +faststart
ffmpeg -v error -ss $ini -t $dur -i $src -an -vf $base -pix_fmt rgba -f rawvideo - \
    | $b/video $ancho $alto $fs $m \
    | ffmpeg -v error -stats -y -f rawvideo -pix_fmt rgba -s {$ancho}x{$alto} -r $r -i - -ss $ini -t $dur -i $src -filter_complex \
        "[0:v]split[a][b];[1:v]$base,fps=fps=$r,format=gbrp,crop=iw/2:ih:0:0[l];[b][l]overlay=0:0:format=gbrp:shortest=1,drawbox=x=iw/2-1:w=2:h=ih:color=white:t=fill,$yuv"'[c];[a]'"$yuv"'[f]' \
        -map "[f]" $enc $full -map "[c]" $enc $comp
set -l est $pipestatus
if test "$est" != "0 0 0"
    echo "Falló (ffmpeg video ffmpeg): $est"; exit 1
end
echo "Interpolado: $full"
echo "Comparación: $comp"
set -q SIN_ABRIR; or mpv --loop $comp
