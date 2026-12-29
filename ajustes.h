// Ajustes FG_*, iguales en Linux y Windows. En Linux los escribe el lanzador «freegeneration»; en Windows son variables de entorno.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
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
    int mult = 2;           // 1 (sin generar) a 6
    float flow = 0.5f;      // resolución del flujo óptico respecto al juego: 0,25 a 1
    bool perf = false;      // más barato, algo peor
    int balance = 0;        // 0 manual, 1 carga estimada por juego, 2 ahorro
    static float effectiveFlow(int mode, float requested) { return mode == 2 ? std::min(requested, 0.375f) : requested; }
    float ui = 0.5f;        // protección del HUD: 0 nada, 1 máxima
    int scale = 0;                         // 0 no, 1 rápido (FSR 1 / Lanczos3), 2 calidad (FGNet), 3 máximo (Híbrido: FGNet + FGTemp), 4 entero (pixel art / nearest), 5 anime (2D/cel)
    int aspect = 0;                        // solo Linux por fuera con FG_Scale: 0 mantener (barras), 1 llenar (recorta sobrante), 2 estirar
    int cropTop = -1;       // solo Linux por fuera: -1 auto (metadatos compositor), 0 no recortar barra, 1..256 píxeles desde arriba
    int adaptive = 0;       // 1: elige el multiplicador entero que más se acerca al objetivo. 2 (solo Linux): el juego va suelto y solo se generan los cuadros que faltan
    int target = 0;         // objetivo de adaptive, en fps; 0 = los Hz de la pantalla
    int limit = 0;          // fps del juego, sin contar los generados; 0 = automático. Solo lo aplica la capa de Linux
    int freesync = -1;      // 0 = apagarlo mientras interpola, 1 = no tocarlo, -1 = lo que diga «freegeneration freesync»
    bool inside = false;    // solo Linux: la capa de Vulkan dentro del juego en vez del programa aparte
    bool smooth = false;    // solo Linux: ritmo de salida constante a cambio de medio cuadro más de retraso
    bool lowLatency = false;// menor retención / tearing opcional (ideal con VRR)
    bool extrapolate = false;// extrapolación experimental (t > 1): latencia mínima, más artefactos en bordes
    bool video = false;     // modo vídeo/anime 24 fps: prioriza ritmo constante y tolerancia a pulldown 3:2 / cadencias irregulares
    bool cursorScale = true;// solo Linux por fuera con FG_Scale: incluye el cursor embebido en la captura para escalarlo con la imagen
    bool off = false;       // no es una variable: con inside, el atajo la ha apagado
    bool showFps = false;   // los fps que salen por la pantalla, en una esquina (Linux por fuera y por dentro con el menú cerrado)
    float sharpen = 0.0f;   // nitidez RCAS sobre lo que sale por la pantalla: 0 apagada, 1 máxima
    bool log = false;

    // Un valor que no vale se ignora y devuelve false.
    bool set(const char* name, const char* value) {
        char* end; const float v = strtof(value, &end);
        if (end == value || *end) {
            if (!strcmp(name, "FG_TARGET_FPS") && !strcmp(value, "auto")) { target = 0; return true; }
            if (!strcmp(name, "FG_CROP_TOP") && !strcmp(value, "auto")) { cropTop = -1; return true; }
            if (!strcmp(name, "FG_SCALE")) {
                if (!strcmp(value, "anime") || !strcmp(value, "2d") || !strcmp(value, "2D")) { scale = 5; return true; }
            }
            if (!strcmp(name, "FG_VIDEO")) {
                if (!strcmp(value, "true")) { video = true; return true; }
                if (!strcmp(value, "false")) { video = false; return true; }
            }
            if (!strcmp(name, "FG_CURSOR_SCALE")) {
                if (!strcmp(value, "true")) { cursorScale = true; return true; }
                if (!strcmp(value, "false")) { cursorScale = false; return true; }
            }
            if (!strcmp(name, "FG_ASPECT")) {
                if (!strcmp(value, "mantener") || !strcmp(value, "keep")) { aspect = 0; return true; }
                if (!strcmp(value, "llenar") || !strcmp(value, "fill")) { aspect = 1; return true; }
                if (!strcmp(value, "estirar") || !strcmp(value, "stretch")) { aspect = 2; return true; }
            }
            return false;
        }
        auto is = [&](const char* n, float lo, float hi, bool whole) { return !strcmp(name, n) && v >= lo && v <= hi && (!whole || v == (int)v); };
        if (is("FG_MULTIPLIER", 1, 6, true)) mult = (int)v;
        else if (is("FG_FLOW_SCALE", 0.25f, 1, false)) flow = v;
        else if (is("FG_PERFORMANCE", 0, 1, true)) perf = v;
        else if (is("FG_BALANCE", 0, 2, true)) balance = (int)v;
        else if (is("FG_UI_THRESHOLD", 0, 1, false)) ui = v;
        else if (is("FG_ADAPTIVE", 0, 2, true)) adaptive = (int)v;
        else if (is("FG_TARGET_FPS", 0, 1000, true)) target = (int)v;
        else if (is("FG_FPS_LIMIT", 0, 1000, true)) limit = (int)v;
        else if (is("FG_FREESYNC", 0, 1, true)) freesync = (int)v;
        else if (is("FG_INSIDE", 0, 1, true)) inside = v;
        else if (is("FG_SMOOTH", 0, 1, true)) smooth = v;
        else if (is("FG_LOW_LATENCY", 0, 1, true)) lowLatency = v;
        else if (is("FG_EXTRAPOLATE", 0, 1, true)) extrapolate = v;
        else if (is("FG_VIDEO", 0, 1, true)) video = v;
        else if (is("FG_CURSOR_SCALE", 0, 1, true)) cursorScale = v;
        else if (is("FG_SCALE", 0, 5, true)) scale = (int)v;
        else if (is("FG_ASPECT", 0, 2, true)) aspect = (int)v;
        else if (is("FG_CROP_TOP", 0, 256, true)) cropTop = (int)v;
        else if (is("FG_SHOW_FPS", 0, 1, true)) showFps = v;
        else if (is("FG_SHARPEN", 0, 1, false)) sharpen = v;
        else if (is("FG_LOG", 0, 1, true)) log = v;
        else return false;
        return true;
    }
};

// Recorte seguro de área cliente sobre una captura (prioriza SPA_META_VideoCrop, luego FG_CROP_TOP y por último
// la geometría cliente real reportada por KWin en org_kde_plasma_window::client_geometry).
struct CropRect { int x = 0, y = 0; uint32_t w = 0, h = 0; };

inline CropRect computeClientCrop(uint32_t capW, uint32_t capH,
                                  bool hasMetaCrop, int metaX, int metaY, uint32_t metaW, uint32_t metaH,
                                  bool hasWinClient, int winX, int winY, int winW, int winH,
                                  int cliX, int cliY, int cliW, int cliH,
                                  int cropTopSetting, double monScale = 0.0) {
    CropRect r{ 0, 0, capW, capH };
    if (capW < 64 || capH < 64) return r;

    if (hasMetaCrop && metaX >= 0 && metaY >= 0 && metaW >= 64 && metaH >= 64 &&
        uint32_t(metaX) + metaW <= capW && uint32_t(metaY) + metaH <= capH) {
        r = { metaX, metaY, metaW, metaH };
    }

    if (cropTopSetting == 0) return r;
    if (cropTopSetting > 0) {
        if (r.h <= 64) return r;
        const uint32_t top = std::min<uint32_t>(uint32_t(cropTopSetting), r.h - 64);
        r.y += int(top);
        r.h -= top;
        return r;
    }

    if (hasWinClient && winW >= 64 && winH >= 64 && cliW >= 64 && cliH >= 64 &&
        cliX >= winX && cliY >= winY &&
        (cliX - winX) + cliW <= winW && (cliY - winY) + cliH <= winH &&
        (cliW < winW || cliH < winH)) {
        const double sx = double(r.w) / double(winW);
        const double sy = double(r.h) / double(winH);
        const double maxS = std::max(sx, sy);
        if (maxS > 0.0 && std::fabs(sx - sy) <= 0.03 * maxS) {
            bool alreadyClient = false;
            if (monScale > 0.0) {
                const double errCli = std::fabs(double(r.w) - cliW * monScale) + std::fabs(double(r.h) - cliH * monScale);
                const double errWin = std::fabs(double(r.w) - winW * monScale) + std::fabs(double(r.h) - winH * monScale);
                if (errCli <= 2.0 && errWin > 4.0) alreadyClient = true;
            }
            if (!alreadyClient) {
                const uint32_t dx = uint32_t(std::max(0L, std::lround((cliX - winX) * sx)));
                const uint32_t dy = uint32_t(std::max(0L, std::lround((cliY - winY) * sy)));
                if (dx + 64 <= r.w && dy + 64 <= r.h) {
                    const uint32_t dw = std::clamp<uint32_t>(uint32_t(std::lround(cliW * sx)), 64u, r.w - dx);
                    const uint32_t dh = std::clamp<uint32_t>(uint32_t(std::lround(cliH * sy)), 64u, r.h - dy);
                    r.x += int(dx);
                    r.y += int(dy);
                    r.w = dw;
                    r.h = dh;
                }
            }
        }
    }
    return r;
}

// Escalado por múltiplos enteros (FG_Scale=4 / entero): k >= 2 agranda exacto sin emborronar; k < 2 queda 1x centrado.
struct IntegerScaleLayout { int k = 1; uint32_t upW = 0, upH = 0; int32_t offX = 0, offY = 0; };

inline IntegerScaleLayout computeIntegerScale(uint32_t inW, uint32_t inH, uint32_t screenW, uint32_t screenH) {
    IntegerScaleLayout out{};
    if (!inW || !inH) return out;
    const int k = std::min(int(screenW / inW), int(screenH / inH));
    out.k = std::max(1, k);
    out.upW = out.k >= 2 ? inW * uint32_t(out.k) : std::min(inW, screenW);
    out.upH = out.k >= 2 ? inH * uint32_t(out.k) : std::min(inH, screenH);
    out.offX = screenW >= out.upW ? int32_t(screenW - out.upW) / 2 : 0;
    out.offY = screenH >= out.upH ? int32_t(screenH - out.upH) / 2 : 0;
    return out;
}

// Geometría de escalado según relación de aspecto (FG_ASPECT: 0 mantener, 1 llenar, 2 estirar) y si es escalado entero (nearest).
// Para !isInteger: srcX/srcY/copyW/copyH son coordenadas en la imagen escalada (upW x upH) al copiar a screenW x screenH.
// Para isInteger:  srcX/srcY/srcW/srcH son coordenadas en la imagen de entrada (inW x inH) para vkCmdBlitImage(VK_FILTER_NEAREST).
struct AspectScaleLayout {
    int k = 1;
    uint32_t upW = 0, upH = 0;
    int32_t srcX = 0, srcY = 0;
    uint32_t srcW = 0, srcH = 0;
    int32_t dstX = 0, dstY = 0;
    uint32_t copyW = 0, copyH = 0;
    bool needsClear = false;
};

inline AspectScaleLayout computeAspectScale(uint32_t inW, uint32_t inH, uint32_t screenW, uint32_t screenH, int aspect, bool isInteger = false) {
    AspectScaleLayout out{};
    if (!inW || !inH || !screenW || !screenH) return out;
    const int mode = std::clamp(aspect, 0, 2);
    if (isInteger) {
        if (mode == 0) {
            const auto lay = computeIntegerScale(inW, inH, screenW, screenH);
            out.k = lay.k;
            out.upW = lay.upW; out.upH = lay.upH;
            out.srcX = 0; out.srcY = 0;
            out.srcW = inW; out.srcH = inH;
            out.dstX = lay.offX; out.dstY = lay.offY;
            out.copyW = lay.upW; out.copyH = lay.upH;
            out.needsClear = (lay.upW < screenW || lay.upH < screenH);
        } else if (mode == 1) {
            const double fit = std::max(double(screenW) / double(inW), double(screenH) / double(inH));
            out.k = std::max(1, int(std::floor(fit + 1e-6)));
            out.upW = std::max<uint32_t>(screenW, uint32_t(std::lround(inW * fit)));
            out.upH = std::max<uint32_t>(screenH, uint32_t(std::lround(inH * fit)));
            out.srcW = std::clamp<uint32_t>(uint32_t(std::lround(double(screenW) / fit)), 1u, inW);
            out.srcH = std::clamp<uint32_t>(uint32_t(std::lround(double(screenH) / fit)), 1u, inH);
            out.srcX = int32_t(inW - out.srcW) / 2;
            out.srcY = int32_t(inH - out.srcH) / 2;
            out.dstX = 0; out.dstY = 0;
            out.copyW = screenW; out.copyH = screenH;
            out.needsClear = false;
        } else {
            out.k = std::max(1, std::min(int(screenW / inW), int(screenH / inH)));
            out.upW = screenW; out.upH = screenH;
            out.srcX = 0; out.srcY = 0;
            out.srcW = inW; out.srcH = inH;
            out.dstX = 0; out.dstY = 0;
            out.copyW = screenW; out.copyH = screenH;
            out.needsClear = false;
        }
        return out;
    }

    if (mode == 0) {
        const double fit = std::min(double(screenW) / double(inW), double(screenH) / double(inH));
        out.upW = std::clamp<uint32_t>(uint32_t(std::lround(inW * fit)), 1u, screenW);
        out.upH = std::clamp<uint32_t>(uint32_t(std::lround(inH * fit)), 1u, screenH);
        out.srcX = 0; out.srcY = 0;
        out.srcW = out.upW; out.srcH = out.upH;
        out.dstX = int32_t(screenW - out.upW) / 2;
        out.dstY = int32_t(screenH - out.upH) / 2;
        out.copyW = out.upW; out.copyH = out.upH;
        out.needsClear = (out.upW < screenW || out.upH < screenH);
    } else if (mode == 1) {
        const double fit = std::max(double(screenW) / double(inW), double(screenH) / double(inH));
        out.upW = std::max<uint32_t>(screenW, uint32_t(std::lround(inW * fit)));
        out.upH = std::max<uint32_t>(screenH, uint32_t(std::lround(inH * fit)));
        out.srcX = int32_t(out.upW - screenW) / 2;
        out.srcY = int32_t(out.upH - screenH) / 2;
        out.srcW = screenW; out.srcH = screenH;
        out.dstX = 0; out.dstY = 0;
        out.copyW = screenW; out.copyH = screenH;
        out.needsClear = false;
    } else {
        out.upW = screenW; out.upH = screenH;
        out.srcX = 0; out.srcY = 0;
        out.srcW = screenW; out.srcH = screenH;
        out.dstX = 0; out.dstY = 0;
        out.copyW = screenW; out.copyH = screenH;
        out.needsClear = false;
    }
    return out;
}

// Duración media de un cuadro del juego. Al empezar es la media exacta: con 0,05 fijo, un primer cuadro raro tardaba segundos en olvidarse.
struct FrameMean {
    double value = 0; int n = 0;
    bool light = false;
    double add(double gap) { n = std::min(n + 1, 20); return value += (gap - value) / n; }
    bool performance(int mode, double pixels, double ms, int mult) {
        if (mode != 1) { light = false; return mode == 2; }
        // Megapíxeles generados/s. Umbrales provisionales con histéresis.
        if (n >= 12 && ms > 0) {
            const double load = pixels * std::max(0, mult - 1) / (ms * 1000.0);
            if (load > 320) light = true;
            else if (load < 240) light = false;
        }
        return light;
    }
};

// Solo dos intervalos extremos en la misma dirección confirman un cambio de ritmo.
// Un retraso seguido de un cuadro adelantado puede ser una entrega en ráfaga.
struct PaceDt {
    double value = 0;
    int odd = 0;
    void reset() { value = 0; odd = 0; }
    double add(double gap, double low = 0.5, double high = 1.5, double weight = 0.2) {
        if (gap <= 0) return value;
        if (value <= 0) value = gap;
        else if (gap > value * low && gap < value * high) value += (gap - value) * weight;
        else {
            const int direction = gap > value ? 1 : -1;
            if (odd != direction) {
                odd = direction;
                return value;
            }
            value = gap;
        }
        odd = 0;
        return value;
    }
};

// FG_VIDEO=1: deduplicación de cuadros repetidos (anime 12->24 fps 2:2, pulldown 3:2).
// Acumula el intervalo real A -> B saltando duplicados exactos hasta maxDupRun; si una escena
// es realmente estática (>maxDupRun duplicados seguidos), deja pasar para no congelar la salida.
struct VideoCadenceDedup {
    int maxDupRun = 4;
    int dupRun = 0;
    double pendingDt = 0.0;
    int totalDups = 0;
    int totalUnique = 0;

    struct Step { bool skip; double effectiveDt; };

    void reset() {
        dupRun = 0;
        pendingDt = 0.0;
    }

    Step feed(bool isExactDup, double gap) {
        const double g = gap > 0.0 ? gap : 0.0;
        if (!isExactDup) {
            totalUnique++;
            dupRun = 0;
            const double eff = pendingDt + g;
            pendingDt = 0.0;
            return { false, eff };
        }
        if (dupRun < maxDupRun) {
            dupRun++;
            totalDups++;
            pendingDt += g;
            return { true, 0.0 };
        }
        const double eff = pendingDt + g;
        pendingDt = 0.0;
        return { false, eff };
    }
};

// ratio = objetivo / fps del juego. No pasa del objetivo, y necesita alejarse un 15 % para bajar: así no baila entre dos.
inline int adaptiveMultiplier(double ratio, int current) {
    int m = std::clamp((int)(ratio + 0.05), 1, 6);
    return m < current && ratio > current - 0.15 ? current : m;
}

// FG_Adaptive=2: ¿le faltan cuadros al juego para llegar al objetivo? Con margen, para no entrar y salir cuando va justo.
inline bool fillGaps(double ratio, bool on) { return ratio > (on ? 1.02 : 1.05); }

// FG_Low_Latency en Windows: separación entre cuadros. Más corta, pero nunca menos de un refresco (caerían dos en el mismo y uno se perdería) ni más que el paso normal.
inline double lowLatencyGap(double step, double refresh) { return std::min(step, std::max(step * 0.67, refresh)); }

// FG_Smooth: las imágenes salen a paso fijo aunque los cuadros del juego lleguen a destiempo, y cada una se calcula para el instante en que se verá.
// Todo en ms, con el origen que quiera quien llama.
struct Smoother {
    static constexpr int MAX = 7;      // hasta seis generadas y la real: cubre hasta 6x con margen ante un cuadro algo largo
    struct Out { double at; float t; }; // t = 1: la imagen real; si no, qué parte del camino entre la anterior y esta
    FrameMean mean; double last = 0;   // cuánto dura un cuadro del juego
    double came = 0, due = 0;          // llegada (sin el temblor) y salida del último cuadro real
    double next = 0;                   // instante de la próxima imagen
    double shift = 0;                  // con refresco fijo: cuánto se mueven los cuadros reales para caer en uno
    bool live = false;                 // false: el próximo cuadro empieza de cero y sale enseguida

    // Cuadro llegado en `at` y listo en `at + lat`. refresh: 0, o los ms de un refresco si las imágenes solo pueden durar refrescos enteros.
    // pace: con FG_Adaptive=2, los ms entre dos imágenes, y M no cuenta. Cada cuadro real sale una vez, en el turno más cercano al suyo; los demás turnos se generan.
    // Devuelve cuántas imágenes tocan antes de que salga el siguiente; puede ser 0.
    int plan(double at, double lat, int M, double refresh, Out* o, double pace = 0) {
        const double gap = at - last, before = due; last = at;
        if (!live) { live = true; mean = {}; came = at; due = at + lat; next = shift = 0; o[0] = { due, 1 }; return 1; }
        const double g = std::max(gap, 1e-3);
        const double dt = mean.add(mean.n ? std::min(g, mean.value * 1.5) : g); // un tirón suelto no cambia el paso; g > 0 evita dividir por 0
        if (pace > 0) { pace = std::max(pace, dt / (MAX - 1)); if (refresh > 0) pace = refresh * std::ceil(pace / refresh - 0.05); }
        const double step = pace > 0 ? pace : refresh > 0 ? refresh * std::max(1.0, std::floor(dt / M / refresh + 0.05)) : dt / M;
        const double want = came + dt, e = at - want;
        came = std::fabs(e) < (refresh > 0 ? refresh * 1.25 : dt * 0.15) ? want + e * 0.1 : at;
        due = pace > 0 ? std::max(came + lat + dt - step / 2 + dt * 0.3, before + step) // 0,3: con un 15 % de temblor llega tarde menos del 0,5 % de las imágenes
                       : std::max(came + lat + dt - step + dt / 2 + shift, before + step / 2); // dt - step: lo que ya tardaba; dt / 2: la reserva
        if (!next) next = before + step;
        const double miss = 0.1 * std::remainder(due - next, step); // que las reales caigan en su sitio
        if (pace > 0) {} else if (refresh > 0) shift = std::remainder(shift - miss, step); else next += miss;
        while (next < at + lat - step / 2) next += step; // un parón más largo que la reserva: esas ya no llegan
        int n = 0, made = 0;
        const double tol = pace > 0 ? step / 2 : step / 4; // no llamar «near»: macro de windef.h en Windows
        for (; next <= due + tol; next += step) {
            const bool real = pace > 0 ? next > due - tol : next >= due - tol;
            if (n == MAX || (!real && made == MAX - 1)) continue; // shortcut: a 4x, tras un tirón falta alguna; con más huecos en Interpolator (VRAM) cabrían
            made += !real;
            o[n++] = { next, real ? 1.f : std::max(0.f, float((next - before) / (due - before))) };
        }
        return n;
    }
};

// FG_Adaptive=2 + FG_Low_Latency=1: acumulador de fase fraccional sin la reserva (+0,3 * dt) de Smoother.
// Suaviza el ratio con EMA asimétrica (baja más rápido que sube para no sobrepasar los Hz/objetivo) y calcula
// cada t según la distancia real en ms hasta el cuadro real. Instantes `at` en ms relativos al fin de GPU.
struct FractionalPacer {
    double ratio = 1.0;
    double phase = 0.0;
    bool live = false;

    void reset() { ratio = 1.0; phase = 0.0; live = false; }

    int plan(double dtMs, double paceMs, double refreshMs, Smoother::Out* o, int maxOut = Smoother::MAX - 1) {
        const int cap = std::clamp(maxOut, 0, Smoother::MAX - 1) + 1;
        if (dtMs <= 0 || paceMs <= 0 || cap <= 1) {
            reset();
            o[0] = { 0.0, 1.0f };
            return 1;
        }
        const double raw = std::clamp(dtMs / paceMs, 1.0, (double)cap);
        if (!live) {
            ratio = raw;
            phase = 0.0;
            live = true;
        } else {
            const double alpha = raw < ratio ? 0.30 : 0.22; // baja más rápido que sube
            ratio += (raw - ratio) * alpha;
        }
        const double total = phase + ratio;
        const int count = std::clamp((int)std::floor(total), 1, cap);
        phase = std::clamp(total - count, 0.0, 0.999999);
        if (count == 1) {
            o[0] = { 0.0, 1.0f };
            return 1;
        }
        double step = std::min(paceMs, dtMs / count);
        if (refreshMs > 0) step = std::max(refreshMs, std::round(step / refreshMs) * refreshMs);
        const double realAt = (count - 1) * step;
        const double span = std::max(dtMs, realAt + step * 0.25); // garantiza t estrictamente creciente en (0, 1)
        for (int k = 0; k < count; k++) {
            const double at = k * step;
            o[k] = { at, k + 1 == count ? 1.0f : std::clamp(float(1.0 - (realAt - at) / span), 0.05f, 0.95f) };
        }
        return count;
    }
};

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
        value.flow = Settings::effectiveFlow(value.balance, value.flow);
    }
    return value;
}
#endif
