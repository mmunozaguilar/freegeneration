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

// Refrescos que pasan, como mínimo, entre entregar un cuadro y verlo: un cuadro tarda entre lead y lead + 1. KWin lo cambia con la carga, así que cada cuadro lo corrige en los dos sentidos.
// Real y generado aparte: con la GPU cargada, el que sale justo tras el cálculo tarda más en estar pintado. Con un solo valor, uno lo subía y el otro lo bajaba sin fin, y KWin tiraba todos los generados.
struct LeadClock {
    double lead[2] = { 0.3, 0.3 }, slow[2] = {};
    int idle[2] = {}; // cuadros seguidos del otro tipo

    void learn(double e, bool real) {
        if (e <= 0 || e > 4) return; // el tirado sale con el siguiente: hasta lead + 2
        double &l = lead[real], &s = slow[real];
        if (e < l) l = e;
        else if (e - 1 <= l) s = std::max(0.0, s - 0.05);
        else if (++s > 1.5) { // dos tarde casi juntos; uno suelto es un tropiezo
            l = e - 1; s = 0;
            lead[!real] = std::max(lead[!real], l - 0.4); // arrastra al otro: si no, el centro sube a mitades y se tiran cuadros medio segundo
        }
        idle[real] = 0;
        if (++idle[!real] > 60) { lead[!real] = l; slow[!real] = 0; } // ya no salen de ese tipo
    }
    // La franja que sirve a los dos va de max(lead) a min(lead) + 1: su centro, y lo que se estrecha por cada lado.
    double mid() const { return (lead[0] + lead[1]) / 2; }
    double narrow() const { return std::min(std::abs(lead[0] - lead[1]) / 2, 0.4); }
};

// Una ranura por refresco. El centro evita el corte de KWin aunque se mueva un poco.
struct SlotClock {
    int64_t last = 0, lastRecovery = 0, holdUntil = 0;
    double spare = 0, margin = 0.1;

    int64_t next(int64_t ready, double dt, int64_t vblank, int64_t period, double lead, int64_t lastAt, double narrow = 0) {
        const int64_t zero = vblank - int64_t(lead * period);
        auto slot = [&](int64_t t, double m) { return int64_t(std::floor(double(t - zero) / period + m)); };
        const double turns = dt / period;
        int64_t n = slot(ready, margin + narrow);
        margin = n > slot(ready, narrow) ? 0.3 : 0.1;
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

// En qué punto del refresco (0-1) se entregan los cuadros. Se queda quieto aunque baile lo que tarda la GPU (phase): seguirla lo metía una y otra vez en la toma de KWin.
// Si KWin tira cuadros, salta al punto donde menos se han perdido; en calma prueba a volver a phase, que es lo antes posible, y cada intento fallido espera el doble.
struct DeliveryCut {
    static constexpr int N = 10;
    double phase = 0, pos = -1, streak = 0;
    double cost[N] = {}; // cuadros perdidos en cada punto; se olvidan en unos 20 s
    int64_t movedAt = 0, lastLost = 0, restUntil = 0, rest = 2'000'000'000;
    bool trying = false;

    double lane() const { return pos < 0 ? phase : pos; }
    double wait() const { const double d = lane() - phase; return d - std::floor(d); } // de estar listo a entregarse, en refrescos
    void ready(double at) { // un cuadro listo en `at` (refrescos): sube de golpe y baja despacio
        double e = at - phase; e -= std::round(e);
        phase += e > 0 ? e : std::max(e, -0.002); phase -= std::floor(phase);
    }
    static int bin(double x) { return int((x - std::floor(x)) * N) % N; }
    static int apart(int a, int b) { const int d = std::abs(a - b); return std::min(d, N - d); }

    void shown(int64_t t) { // un cuadro visto en t
        streak = std::max(0.0, streak - 0.02);
        if (pos < 0) pos = phase;
        if (t < restUntil) return;
        if (trying) { trying = false; rest = 2'000'000'000; } // aguantó
        if (apart(bin(pos), bin(phase)) > 1) { pos = phase; trying = true; movedAt = t + 45'000'000; restUntil = t + 4'000'000'000; }
    }
    // KWin tiró un cuadro entregado en at. Los que ya estaban en cola al moverse no cuentan, y uno suelto tampoco (salvo al volver).
    void lost(int64_t at, int64_t t) {
        if (pos < 0 || at < movedAt) return;
        const double keep = std::exp(-double(t - lastLost) / 20e9); lastLost = t;
        for (double& c : cost) c *= keep;
        const int b = bin(pos);
        cost[b] += 1; cost[(b + 1) % N] += 0.3; cost[(b + N - 1) % N] += 0.3;
        if (++streak <= 1.5 && !trying) return;
        streak = 0;
        int best = b; double least = 1e18;
        for (int i = 0; i < N; i++) // a igual pérdida, lo más lejos posible
            if (const double c = cost[i] - 0.01 * apart(i, b); c < least) { least = c; best = i; }
        if (best != b) { pos = (best + 0.5) / N; movedAt = t + 45'000'000; }
        if (trying) rest = std::min<int64_t>(rest * 2, 64'000'000'000);
        trying = false; restUntil = t + rest;
    }
};

// Pantalla en cola (FIFO): KWin enseña todos los cuadros, uno por refresco. Tras un tirón queda cola, que es retraso, y no se vacía sola:
// aquí se nota (extra, en refrescos) y se salta un cuadro para quitarla. Si saltar no la baja, la GPU tarda más, o hubo otro
// tirón justo entonces: se da por normal hasta la próxima comprobación. Si se vacía pero vuelve enseguida (GPU muy cargada), cada
// salto cuesta un cuadro y no arregla nada: se espera cada vez más.
struct QueueGuard {
    double low = 0, before = 0; // lo que tarda un cuadro sin cola, en refrescos; before: lo que valía antes de darla por normal
    int extra = 0, run = 0, goal = 0, after = -1; // after: cuadros vistos desde el salto, -1 si no hay ninguno pendiente
    int64_t rest = 0, wait = 1'000'000'000;
    int64_t drained = 0, pause = 0, hold = 0; // cuándo se vació, cuánto esperar si vuelve, y hasta cuándo

    // Un cuadro visto en t, e refrescos después de entregarlo. Devuelve e sin la cola, que es lo que deben aprender los relojes.
    double shown(double e, int64_t t) {
        if (e <= 0 || e > 8) return e;
        if (before && t >= rest) { low = std::min(low, before); before = 0; }
        low = low == 0 || e < low ? e : low + (extra ? 0 : 0.0005); // con cola no se mueve: la daría por normal
        extra = int(e - low + 0.25);
        if (after >= 0 && (extra < goal || ++after > 16)) {
            const bool failed = extra >= goal;
            if (failed) { if (!before) before = low; low += 1; extra--; } else { wait = 1'000'000'000; drained = t; }
            rest = t + wait;
            if (failed) wait = std::min<int64_t>(wait * 2, 30'000'000'000);
            after = -1; run = 0;
        }
        if (drained && extra >= goal) {
            pause = t - drained < 300'000'000 ? std::clamp<int64_t>(pause * 2, 250'000'000, 8'000'000'000) : 0;
            hold = t + pause; drained = 0;
        }
        run = extra ? run + 1 : 0;
        return e - extra;
    }
    // ¿Saltar el cuadro que toca en t? Uno real, solo si no hay generados que saltar.
    bool skip(int64_t t, bool real) {
        if (after >= 0 || t < hold || run < (real ? 240 : extra > 1 ? 6 : 60) || (extra < 2 && t < rest)) return false;
        after = 0; goal = extra;
        return true;
    }
};
