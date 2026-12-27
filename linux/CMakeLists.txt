cmake_minimum_required(VERSION 3.16)
project(freegeneration_linux C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -Wno-missing-field-initializers)
find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)
find_program(GLSLANG NAMES glslangValidator glslang REQUIRED)

set(hlsl ${CMAKE_CURRENT_SOURCE_DIR}/../fg.hlsl)
foreach(e Luma Down Search Median Cut Hud Layers Render)
  set(o ${CMAKE_CURRENT_BINARY_DIR}/${e}.h)
  add_custom_command(OUTPUT ${o} DEPENDS ${hlsl} VERBATIM
    COMMAND ${GLSLANG} --quiet -D -V -S comp -e ${e} --shift-texture-binding 1 --shift-sampler-binding 7 --shift-image-binding 8 --shift-UAV-binding 8 --nsf --vn spv${e} ${hlsl} -o ${o})
  list(APPEND spv ${o})
endforeach()
foreach(e Median Layers)
  set(o ${CMAKE_CURRENT_BINARY_DIR}/${e}16.h)
  add_custom_command(OUTPUT ${o} DEPENDS ${hlsl} VERBATIM
    COMMAND ${GLSLANG} --quiet --target-env vulkan1.2 --hlsl-enable-16bit-types -DFG_FP16 -D -V -S comp -e ${e} --shift-texture-binding 1 --shift-sampler-binding 7 --shift-image-binding 8 --shift-UAV-binding 8 --nsf --vn spv${e}16 ${hlsl} -o ${o})
  list(APPEND spv ${o})
endforeach()
include_directories(${CMAKE_CURRENT_BINARY_DIR})
foreach(e Easu Rcas CunnyLuma Cunny0 Cunny1 Cunny2 Cunny3 Cunny4 CunnyUneH CunnyUneV) # escaladores, solo por fuera
  set(o ${CMAKE_CURRENT_BINARY_DIR}/${e}.h)
  set(x ${CMAKE_CURRENT_SOURCE_DIR}/escala/${e}.comp)
  add_custom_command(OUTPUT ${o} DEPENDS ${x} escala/ffx_a.h escala/ffx_fsr1.h VERBATIM COMMAND ${GLSLANG} --quiet --target-env vulkan1.2 -V -S comp --vn spv${e} ${x} -o ${o})
  list(APPEND escala ${o})
endforeach()

set(hud_spv ${CMAKE_CURRENT_BINARY_DIR}/HudOverlay.h)
add_custom_command(OUTPUT ${hud_spv} DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/hud.comp VERBATIM
  COMMAND ${GLSLANG} --quiet --target-env vulkan1.2 -V -S comp --vn spvHudOverlay ${CMAKE_CURRENT_SOURCE_DIR}/hud.comp -o ${hud_spv})

add_library(freegeneration_capa MODULE layer.cpp ${spv} ${hud_spv} ${CMAKE_CURRENT_BINARY_DIR}/Rcas.h)
# Sin -static-libgcc: Wine mata hilos con pthread_exit y dos copias del desenrollador acaban en abort() al cerrar el juego.
target_link_libraries(freegeneration_capa PRIVATE Vulkan::Headers Threads::Threads -static-libstdc++ -Wl,--no-undefined -Wl,--exclude-libs,ALL)
add_executable(video video.cpp ${spv} ${CMAKE_CURRENT_BINARY_DIR}/Rcas.h)
target_link_libraries(video PRIVATE Vulkan::Vulkan)
add_dependencies(video freegeneration_capa) # con make -j, los dos generarían los mismos .h a la vez

# Versión externa: captura la ventana y dibuja encima
find_package(PkgConfig REQUIRED)
pkg_check_modules(PW REQUIRED IMPORTED_TARGET libpipewire-0.3 wayland-client libdrm dbus-1)
pkg_get_variable(WP wayland-protocols pkgdatadir)
set(P ${CMAKE_CURRENT_SOURCE_DIR}/protocolos)
foreach(x zkde-screencast=${P}/zkde-screencast-unstable-v1.xml plasma-window=${P}/plasma-window-management.xml plasma-shell=${P}/plasma-shell.xml layer-shell=${P}/wlr-layer-shell-unstable-v1.xml
          color-management=${P}/color-management-v1.xml tearing-control=${P}/tearing-control-v1.xml
          xdg-shell=${WP}/stable/xdg-shell/xdg-shell.xml xdg-output=${WP}/unstable/xdg-output/xdg-output-unstable-v1.xml
          viewporter=${WP}/stable/viewporter/viewporter.xml presentation-time=${WP}/stable/presentation-time/presentation-time.xml)
  string(REPLACE "=" ";" x ${x})
  list(GET x 0 n)
  list(GET x 1 xml)
  add_custom_command(OUTPUT ${n}.h ${n}.c DEPENDS ${xml} COMMAND wayland-scanner client-header ${xml} ${n}.h COMMAND wayland-scanner private-code ${xml} ${n}.c)
  list(APPEND proto ${n}.h ${n}.c)
endforeach()
add_executable(fuera fuera.cpp ${proto} ${spv} ${escala})
target_link_libraries(fuera PRIVATE Vulkan::Vulkan PkgConfig::PW)
add_dependencies(fuera video)
