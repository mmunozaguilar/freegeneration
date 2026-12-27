#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

// Proyectar solo aumentos persistentes del tiempo de composición. El margen
// expira si la carga vuelve a la normalidad y jamás supera 1/16 de refresco.
struct DeliveryTrend {
    double fast = 0, slow = 0;
    int samples = 0;
    void observe(double elapsed) {
        if (!(elapsed > 0 && elapsed <= 3)) return;
        if (!samples) fast = slow = elapsed;
        double clipped = std::clamp(elapsed, slow - 0.2, slow + 0.2);
        fast += (clipped - fast) * 0.20;
        slow += (clipped - slow) * 0.04;
        samples = std::min(samples + 1, 16);
    }
    double reserve() const {
        return samples < 16 ? 0 : std::clamp(fast - slow - 0.04, 0., 0.0625);
    }
};

// Una ranura por refresco. El centro evita el corte de KWin aunque se mueva un poco.
struct SlotClock {
    int64_t last = 0, lastRecovery = 0, holdUntil = 0;
    double spare = 0, margin = 0.1;

    int64_t next(int64_t ready, double dt, int64_t vblank, int64_t period, double lead, int64_t lastAt) {
        const int64_t zero = vblank - int64_t(lead * period);
        auto slot = [&](int64_t t, double m) { return int64_t(std::floor(double(t - zero) / period + m)); };
        const double turns = dt / period;
        int64_t n = slot(ready, margin);
        margin = n > slot(ready, 0) ? 0.3 : 0.1;
        // A ritmo entero, mantener la distancia entre reales. Si no, seguir al último generado.
        const int64_t want = last && std::abs(turns - std::round(turns)) < 0.05
            ? slot(last, 0) + std::llround(turns) : lastAt ? slot(lastAt, 0) + 1 : n;

        // A dos refrescos por real, adelantar uno y volver a perderlo deja un
        // hueco visible. Si eso se repite, pedir un segundo limpio antes de
        // volver a adelantar. Se conserva como máximo UN refresco, nunca se
        // espera si el cuadro ya llegó tarde. No reducir el margen de KWin.
        const bool pair = std::abs(turns - 2) < 0.05;
        if (!pair) holdUntil = lastRecovery = 0;
        if (pair && last && n == want + 1) {
            if (lastRecovery && ready - lastRecovery < 1'000'000'000)
                holdUntil = ready + 2'000'000'000;
            lastRecovery = 0;
        }
        const double limit = ready < holdUntil ? 1e9 : 250e6;
        if (want == n + 1) {
            spare += std::max(dt, double(period));
            if (spare < limit) n = want;
            else { spare = 0; lastRecovery = pair ? ready : 0; }
        } else spare = 0;
        return last = zero + n * period + period / 2;
    }
};
