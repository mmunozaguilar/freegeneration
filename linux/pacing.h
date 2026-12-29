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

// Rellenar + Baja latencia a los Hz de la pantalla, con el juego entre la mitad y el total. KWin captura al ritmo de la pantalla:
// cada real llega 1 o 2 refrescos después del anterior. Guardar siempre uno deja sitio para generar justo el que falte; sin él, al notar el hueco ya pasó.
struct FillClock {
    double margin = 0.1;
    bool on = false;

    // turns: refrescos por cuadro del juego. Más lento (mitad de los Hz o menos) lo lleva mejor FractionalPacer.
    bool fits(double turns) { return on = turns < (on ? 1.95 : 1.85); }

    // Escribe el instante de cada imagen (la última es la real) y su t. Devuelve cuántas; 0: el real no cabe.
    int plan(int64_t ready, int64_t vblank, int64_t period, double lead, int64_t lastAt, int room, int64_t* at, float* t) {
        const int64_t zero = vblank - int64_t(lead * period);
        auto slot = [&](int64_t v, double m) { return int64_t(std::floor(double(v - zero) / period + m)); };
        const int64_t n = slot(ready, margin);
        margin = n > slot(ready, 0) ? 0.3 : 0.1;
        const int64_t before = lastAt ? slot(lastAt, 0) : n, real = std::max(n + 1, before + 1);
        if (real > n + 2) return 0; // nunca acumular cola
        const int made = int(std::clamp<int64_t>(real - std::max(before + 1, n), 0, room));
        for (int k = 0; k <= made; k++) {
            const int64_t s = real - made + k;
            at[k] = zero + s * period + period / 2;
            t[k] = k == made ? 1.0f : float(double(s - before) / double(real - before));
        }
        return made + 1;
    }
};

// En qué punto del refresco (0-1) se entregan los cuadros (phase) y en cuál empieza KWin a componer (cut): lo entregado después sale un refresco más tarde.
struct DeliveryCut {
    double phase = 0, cut = 0.5;
    double lateRun = 0; // cuadros tarde hace poco (se olvidan en 20 a tiempo): uno suelto (GPU, KWin) no mueve el corte; varios salteados, sí
    int64_t retryAt = 0, retryGap = 2'000'000'000; // cuándo volver a probar si se llega antes del corte
    // Con KWin tardando más de un refresco, cut no dice dónde está su toma: si tira cuadros seguidos, es que cae sobre la entrega, y esta se atrasa «dodge».
    double dodge = 0, streak = 0;
    int64_t movedAt = 0, restUntil = 0, rest = 2'000'000'000;

    // Si no se llega antes del corte, se entrega bien pasado: sale en el mismo refresco y no baila.
    bool early() const { return phase <= cut - 0.1; }
    double lane() const { return early() ? phase : std::max(phase, cut + 0.3) + dodge; }

    // e: refrescos que tardó en verse un cuadro mostrado en t.
    void shown(double e, int64_t t) {
        streak = std::max(0.0, streak - 0.02);
        // Vuelve poco a poco, para no saltarse un refresco; si la toma sigue ahí, la roza y se aparta otra vez.
        if (dodge > 0 && t > restUntil && (dodge = std::max(0.0, dodge - 0.001)) == 0) rest = 2'000'000'000;
        if (e > 0 && e < 1) { lateRun = std::max(0.0, lateRun - 0.05); if (early()) cut = std::max(cut, 1 - e); } // llegó a tiempo: el corte es posterior
        else if (e >= 1 && e < 2) { if (++lateRun > 1.5) cut = std::min(cut, 2 - e); } // dos tarde casi juntos: el corte es anterior (un tropiezo suelto no lo baja)
        else lateRun = 0;
        // KWin mueve el corte según lo que tarda en componer: un tropiezo suelto no puede costar un refresco para siempre. Cada prueba espera el doble.
        if (early() || phase > 0.7) retryAt = 0;
        else if (!retryAt) retryAt = t + retryGap;
        else if (t > retryAt) { cut = phase + 0.11; lateRun = 0; retryAt = 0; retryGap = std::min<int64_t>(retryGap * 2, 64'000'000'000); }
    }
    // KWin tiró un cuadro entregado en at. Los que ya estaban en cola al apartarse no cuentan.
    void lost(int64_t at, int64_t t) {
        if (at < movedAt) return;
        if (++streak <= 1.5 && !(dodge > 0 && t > restUntil)) return; // al volver, uno basta: ya está rozando la toma
        streak = 0; movedAt = t + 20'000'000;
        if (early()) { cut = phase; return; } // no se llegaba antes del corte
        dodge += 0.3; if (dodge >= 1) dodge -= 1;
        restUntil = t + rest; rest = std::min<int64_t>(rest * 2, 64'000'000'000);
    }
};
