#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>


// Medidas de entrada y salida separadas. Shift+F3 solo modifica esta sesión.
struct FpsPanel {
    enum { Off, Compact, Dual, Timing, Detail, Stats, Count };
    int mode = Off, real = 0, out = 0, low = 0;
    double medianMs=0, lowMs=0;
    bool enabled = false;
    uint64_t revision = 1;
    static constexpr unsigned N = 4096;
    float gaps[N]{};
    unsigned pos = 0, count = 0;
    float bars[48]{};
    void clear() { medianMs=lowMs=0; pos = count = 0; low = real = out = 0; std::fill_n(bars, 48, 0.f); ++revision; }
    void sync(bool show) {
        if (enabled != show) { enabled = show; mode = show ? Compact : Off; ++revision; }
    }
    void next() {
#ifdef __linux__
        mode = (mode + 1) % Count;
#else
        mode = (mode + 1) % Stats;
#endif
        if (mode == Timing) update(real, out);
        else ++revision;
    }
    void sample(double ms) {
        if (!(ms > 0)) return;
        // El contador incluye tirones aunque el interpolador descarte ese intervalo.
        if (ms > 1000) { clear(); return; }
        gaps[pos] = float(ms);
        pos = (pos + 1) % N;
        count = std::min(N, count + 1);
    }
    void update(double input, double output) {
        real = int(std::lround(std::clamp(input, 0., 9999.)));
        out = int(std::lround(std::clamp(output, 0., 9999.)));
        ++revision;
        if (mode < Timing) return;
        // Media del 1 % de intervalos más largos, últimos 10 s como máximo.
        float tmp[N], total = 0;
        unsigned n = 0;
        std::fill_n(bars, 48, 0.f);
        while (n < count) {
            float g = gaps[(pos + N - 1 - n) % N];
            if (total + g > 10000) break;
            if (n < 48) bars[47 - n] = g;
            tmp[n++] = g;
            total += g;
        }
        low = 0;
        lowMs = medianMs = 0;
        if (n) {
            std::nth_element(tmp,tmp+n/2,tmp+n);
            medianMs=tmp[n/2];
        }
        if (n < 100) return;
        unsigned k = (n + 99) / 100;
        std::nth_element(tmp, tmp + k, tmp + n, [](float a, float b) { return a > b; });
        double slow = 0;
        for (unsigned i = 0; i < k; ++i) slow += tmp[i];
        lowMs = slow/k;
        low = int(std::min(9999., std::round(1000 * k / slow)));
    }

    static constexpr unsigned Width = 77, Height = 28;
    static_assert(Width >= 4 * (sizeof("9999 > 9999 FPS REC") - 1) + 1);
    unsigned w = 0, h = 0;
    char line[2][32]{};
    void layout(bool rec) {
        std::memset(line, 0, sizeof line);
        const char* suffix = rec ? " REC" : "";
        if (!mode || !out) std::snprintf(line[0], 32, "%s", rec ? "REC" : "-- FPS");
        else if (mode == Compact) std::snprintf(line[0], 32, "%d FPS%s", out, suffix);
        else std::snprintf(line[0], 32, "%d > %d FPS%s", real, out, suffix);
        line[1][0] = 0;
        if (mode >= Timing && real) {
            char value[8] = "--";
            if (low) std::snprintf(value, sizeof value, "%d", low);
            std::snprintf(line[1], 32, "%.1f MS  1%% %s", 1000. / real, value);
        }
        w = 1 + 4 * unsigned(std::max(std::strlen(line[0]), std::strlen(line[1])));
        if (mode == Detail) w = std::max(w, 50u);
        h = mode == Detail ? Height : line[1][0] ? 14 : 7;
    }
    static int glyph(char c) {
        static constexpr uint16_t digits[] = {075557,026227,071747,071717,055711,074717,074757,071111,075757,075717};
        if (c >= '0' && c <= '9') return digits[c - '0'];
        switch (c) {
            case 'F': return 074744; case 'P': return 075744; case 'S': return 074717;
            case 'R': return 075765; case 'E': return 074747; case 'C': return 074447;
            case 'M': return 057755; case '>': return 042124; case '.': return 000002;
            case '%': return 051245; case '-': return 000700; default: return 0;
        }
    }
    // 0 fondo, 1 blanco, 2 verde, 3 rojo. La gráfica cubre 0–50 ms.
    unsigned ink(unsigned x, unsigned y) const {
        if (!x || x + 1 >= w) return 0;
        if (y >= 14) {
            float g = bars[(x - 1) * 48 / (w - 2)];
            return y < 27 && g > 0 && (26 - y) * 50 < g * 13 ? (g > 25 ? 3 : 2) : 0;
        }
        int row = int(y % 7) - 1, col = (x - 1) / 4, bit = (x - 1) % 4;
        if (row < 0 || row >= 5 || bit == 3) return 0;
        char c = line[y / 7][col];
        if (!(glyph(c) >> (14 - row * 3 - bit) & 1)) return 0;
        if (c == 'R' || c == 'E' || c == 'C') return 3;
        return mode > Compact && y < 7 && (c == '>' || std::memchr(line[0], '>', col)) ? 2 : 1;
    }
    enum Format { BGRA, RGBA, RGB10, RGBA16 };
    void paint(uint8_t* dst, unsigned scale, Format fmt, bool hdr) const {
        for (unsigned y = 0; y < h * scale; ++y) for (unsigned x = 0; x < w * scale; ++x) {
            unsigned c = ink(x / scale, y / scale);
            unsigned i = y * w * scale + x;
            uint64_t white = fmt == RGBA16 ? (hdr ? 0x4114 : 0x3c00) : fmt == RGB10 ? (hdr ? 594 : 1023) : 255;
            uint64_t r = (c == 1 || c == 3) ? white : 0, g = (c == 1 || c == 2) ? white : 0, b = c == 1 ? white : 0;
            if (fmt == RGBA16) {
                uint64_t v = 0x3c00000000000000ULL | r | (g << 16) | (b << 32);
                std::memcpy(dst + i * 8, &v, 8);
            } else {
                if (fmt == BGRA) std::swap(r, b);
                uint32_t v = fmt == RGB10 ? 0xc0000000u | r | (g << 10) | (b << 20)
                                          : 0xff000000u | r | (g << 8) | (b << 16);
                std::memcpy(dst + i * 4, &v, 4);
            }
        }
    }
};
