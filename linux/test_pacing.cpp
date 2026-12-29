// Prueba en CPU del reloj usado por fuera.cpp. No requiere GPU ni un compositor.
#include "pacing.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>

// A dos refrescos por real, un paso de tres deja un hueco y uno de uno
// obliga a competir con el último generado. Medir los dos por separado.
struct Run { int gaps = 0, shortSteps = 0, lastDelay = 0; };
static Run replay(int hz, int distance, int spikeEvery, int duration) {
    const int64_t p = std::llround(1e9 / hz);
    SlotClock clock;
    Run r;
    int64_t prev = 0;
    for (int i = 1; i <= duration; ++i) {
        const int64_t pts = i * distance * p;
        const bool spike = spikeEvery && i % spikeEvery == spikeEvery / 3;
        const int64_t ready = pts + p * (spike ? 234 : 27) / 1000;
        const int64_t target = clock.next(ready, distance * p, pts, p, 0.67, prev ? prev + p : 0);
        if (prev) {
            const auto steps = (target - prev) / p;
            r.gaps += steps > distance;
            r.shortSteps += steps < distance;
        }
        r.lastDelay = int(std::llround(double(target - pts) / p));
        assert(r.lastDelay == 0 || r.lastDelay == 1);
        prev = target;
    }
    return r;
}

// KWin toma lo último entregado «take» refrescos antes de cada vblank y tira lo que quedó pisado.
struct Shown { double fps = 0, lost = 0, wait = 0; }; // por segundo; wait en refrescos
static Shown compose(DeliveryCut& c, double take, int64_t& v, int seconds, int settle) {
    const int64_t p = 5'555'556;
    static std::mt19937 rng(1);
    std::normal_distribution<double> kwin(0, 0.05), ours(0, 0.03);
    std::deque<double> queued; // instante de entrega, en refrescos
    Shown r; int n = 0;
    for (const int64_t end = v + seconds * 180, from = v + settle * 180; v < end; ++v) {
        queued.push_back(v + 2 + c.lane() + ours(rng)); // se decide dos refrescos antes de entregar
        std::sort(queued.begin(), queued.end());
        const double latch = v + 1 - take - kwin(rng);
        double last = -1;
        while (!queued.empty() && queued.front() <= latch) {
            if (last >= 0) { c.lost(int64_t(last * p), v * p); r.lost += v >= from; }
            last = queued.front(); queued.pop_front();
        }
        if (last < 0) continue;
        c.shown(v + 1 - last, (v + 1) * p);
        if (v >= from) { r.fps++; r.wait += v + 1 - last; n++; }
    }
    r.wait /= std::max(n, 1); r.fps /= seconds - settle; r.lost /= seconds - settle;
    return r;
}

static void testCut() {
    // Con KWin tardando más, su toma puede caer justo sobre la entrega: hay que apartarse, sea cual sea la fase.
    for (double phase : {0.05, 0.3, 0.55, 0.85, 0.98})
        for (int i = 6; i <= 36; ++i) {
            DeliveryCut c; c.phase = phase; int64_t v = 0;
            const Shown r = compose(c, i * 0.05, v, 20, 1);
            if (r.fps < 178 || r.lost > 2) std::printf("fase %.2f toma %.2f: %.1f fps, %.1f tirados/s\n", phase, i * 0.05, r.fps, r.lost);
            assert(r.fps >= 178 && r.lost <= 2);
        }
    // Al volver KWin a lo normal, la espera también vuelve.
    for (double phase : {0.05, 0.3, 0.55, 0.85, 0.98}) {
        DeliveryCut c; c.phase = phase; int64_t v = 0;
        const Shown before = compose(c, 0.5, v, 20, 10);
        compose(c, 1.15, v, 5, 1);
        const Shown after = compose(c, 0.5, v, 120, 20);
        std::printf("fase %.2f, espera en KWin: %.2f refrescos, tras un atasco %.2f\n", phase, before.wait, after.wait);
        assert(after.lost <= 2 && after.wait - before.wait < 0.2);
    }
    // Un descarte suelto no mueve la entrega.
    DeliveryCut c; c.phase = 0.85;
    const double lane = c.lane();
    c.lost(1'000'000'000, 1'000'000'000);
    assert(c.lane() == lane);
}

// Rellenar + Baja latencia: el juego va irregular por debajo de los Hz y KWin lo captura una vez por refresco. Devuelve la fracción de refrescos con imagen nueva.
static double fill(double fps, double wobble) {
    const int64_t p = 5'555'556;
    std::mt19937 rng(1); std::normal_distribution<double> gauss(0, 1);
    FillClock clock; double game = 0, delay = 0; int64_t lastAt = 0; int reals = 0, dropped = 0;
    const int total = 180 * 60; std::vector<bool> seen(total + 8);
    for (int64_t v = 1; v < total; v++) {
        bool fresh = false;
        while (game <= double(v * p)) { fresh = true; game += std::max(2e6, 1e9 / fps * (1 + wobble * gauss(rng))); }
        if (!fresh) continue;
        const int64_t pts = v * p, ready = pts + int64_t(p * (0.25 + 0.05 * std::fabs(gauss(rng))));
        int64_t at[3]; float t[3];
        const int64_t before = lastAt;
        const int n = clock.plan(ready, pts, p, 0.6, lastAt, 2, at, t);
        reals++; dropped += !n;
        for (int k = 0; k < n; k++) {
            assert(at[k] > lastAt && t[k] > (k ? t[k - 1] : 0.f) && t[k] <= 1);
            lastAt = at[k];
            seen[size_t(std::ceil(double(std::max(at[k], ready)) / p + 0.6))] = true;
        }
        if (n) { assert(t[n - 1] == 1); delay = double(lastAt - pts) / p; assert(delay < 3 && lastAt > before); }
    }
    assert(dropped * 100 <= reals);
    int out = 0; for (int v = 180; v < total; v++) out += seen[v];
    return double(out) / (total - 180);
}

static void testFill() {
    for (double fps : {120., 135., 150., 160., 170.})
        for (double wobble : {0., 0.1}) {
            const double full = fill(fps, wobble);
            std::printf("Rellenar, juego a %.0f fps (temblor %.0f %%): %.1f de 180\n", fps, wobble * 100, full * 180);
            assert(full > 0.99);
        }
    FillClock c;
    assert(c.fits(1.5) && c.fits(1.9) && !c.fits(2) && !c.fits(1.9));
}

int main() {
    testCut();
    testFill();
    DeliveryTrend trend;
    for (int i = 0; i < 40; i++) trend.observe(0.8);
    trend.observe(1.9);
    assert(trend.reserve() == 0); // un pico aislado
    for (int i = 0; i < 10; i++) trend.observe(1.0);
    assert(trend.reserve() > 0 && trend.reserve() <= 0.0625);
    for (int i = 0; i < 100; i++) trend.observe(0.8);
    assert(trend.reserve() == 0);
    for (int hz : {60, 120, 144, 180, 240}) {
        for (int distance : {2, 3, 4}) {
            const Run clean = replay(hz, distance, 0, 900);
            assert(!clean.gaps && !clean.shortSteps && !clean.lastDelay);
        }
        const int fps = hz / 2;
        const Run isolated = replay(hz, 2, fps, fps * 3 / 4);
        assert(isolated.gaps == 1 && isolated.shortSteps == 1 && !isolated.lastDelay);
        const Run repeated = replay(hz, 2, fps, fps * 10);
        std::printf("%d Hz, 10 picos, %d pasos largos, %d cortos\n", hz, repeated.gaps, repeated.shortSteps);
        assert(repeated.gaps <= 4 && repeated.shortSteps == repeated.gaps && !repeated.lastDelay);
        const Run other = replay(hz, 3, fps, fps * 10);
        assert(other.gaps == 10 && other.shortSteps == 10);
    }
}
