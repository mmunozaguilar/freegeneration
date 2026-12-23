// Ajustes FG_*, iguales en Linux y Windows. En Linux los escribe el lanzador «freegeneration»; en Windows son variables de entorno.
#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <unistd.h>
using Clock = std::chrono::steady_clock;
#endif

struct Settings {
    int mult = 2;           // 1 (sin generar) a 4
    float flow = 0.5f;      // resolución del flujo óptico respecto al juego: 0,25 a 1
    bool perf = false;      // más barato, algo peor
    float ui = 0.5f;        // protección del HUD: 0 nada, 1 máxima
    bool adaptive = false;  // elige el multiplicador entero que más se acerca al objetivo
    int target = 0;         // objetivo de adaptive, en fps; 0 = los Hz de la pantalla
    int limit = 0;          // fps del juego, sin contar los generados; 0 = automático. Solo lo aplica la capa de Linux
    int freesync = -1;      // 0 = apagarlo mientras interpola, 1 = no tocarlo, -1 = lo que diga «freegeneration freesync»
    bool inside = false;    // solo Linux: la capa de Vulkan dentro del juego en vez del programa aparte
    bool off = false;       // no es una variable: con inside, el atajo la ha apagado
    bool log = false;

    // Un valor que no vale se ignora y devuelve false.
    bool set(const char* name, const char* value) {
        char* end; const float v = strtof(value, &end);
        if (end == value || *end) { if (strcmp(name, "FG_TARGET_FPS") || strcmp(value, "auto")) return false; target = 0; return true; }
        auto is = [&](const char* n, float lo, float hi, bool whole) { return !strcmp(name, n) && v >= lo && v <= hi && (!whole || v == (int)v); };
        if (is("FG_MULTIPLIER", 1, 4, true)) mult = (int)v;
        else if (is("FG_FLOW_SCALE", 0.25f, 1, false)) flow = v;
        else if (is("FG_PERFORMANCE", 0, 1, true)) perf = v;
        else if (is("FG_UI_THRESHOLD", 0, 1, false)) ui = v;
        else if (is("FG_ADAPTIVE", 0, 1, true)) adaptive = v;
        else if (is("FG_TARGET_FPS", 0, 1000, true)) target = (int)v;
        else if (is("FG_FPS_LIMIT", 0, 1000, true)) limit = (int)v;
        else if (is("FG_FREESYNC", 0, 1, true)) freesync = (int)v;
        else if (is("FG_INSIDE", 0, 1, true)) inside = v;
        else if (is("FG_LOG", 0, 1, true)) log = v;
        else return false;
        return true;
    }
};

// Duración media de un cuadro del juego. Al empezar es la media exacta: con 0,05 fijo, un primer cuadro raro tardaba segundos en olvidarse.
struct FrameMean {
    double value = 0; int n = 0;
    double add(double gap) { n = std::min(n + 1, 20); return value += (gap - value) / n; }
};

// ratio = objetivo / fps del juego. No pasa del objetivo, y necesita alejarse un 15 % para bajar: así no baila entre dos.
inline int adaptiveMultiplier(double ratio, int current) {
    int m = std::clamp((int)(ratio + 0.05), 1, 4);
    return m < current && ratio > current - 0.15 ? current : m;
}

#ifndef _WIN32
inline std::string cache(const char* file) { const char* h = getenv("HOME"); return std::string(h ? h : "") + "/.cache/freegeneration/" + file; }

// ~/.cache/freegeneration/ajustes, una línea NOMBRE=valor por ajuste: se puede cambiar con el juego abierto.
inline Settings settings() {
    static std::mutex m; static Clock::time_point next; static Settings value;
    std::lock_guard l(m);
    if (Clock::now() >= next) {
        next = Clock::now() + std::chrono::milliseconds(250);
        value = {};
        value.off = !access(cache("parado").c_str(), F_OK);
        if (FILE* f = fopen(cache("ajustes").c_str(), "r")) {
            char n[32], v[32]; while (fscanf(f, " %31[^=\n]=%31[^\n]", n, v) == 2) value.set(n, v);
            fclose(f);
        }
    }
    return value;
}
#endif
