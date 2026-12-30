// Prueba en CPU del reloj usado por fuera.cpp. No requiere GPU ni un compositor.
#include "../ajustes.h"
#include "pacing.h"
#include <cassert>
#include <cstdio>
#include <deque>
#include <map>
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
        c.shown((v + 1) * p);
        if (v >= from) { r.fps++; r.wait += v + 1 - last; n++; }
    }
    r.wait /= std::max(n, 1); r.fps /= seconds - settle; r.lost /= seconds - settle;
    return r;
}

// Modo normal a 90 -> 180 como en fuera.cpp: la GPU tarda más o menos según la escena y retrasa lo que se entrega mientras calcula. Tirados por segundo.
static double replaySmooth(double take, double gpuMs, int seed) {
    const double p = 5.555556; const int64_t P = 5'555'556; const int seconds = 40;
    std::mt19937 rng(seed); std::normal_distribution<double> N(0, 1);
    struct Frame { double at, ready; };
    struct Seen { double at; bool lost; int64_t v; };
    DeliveryCut c; Smoother flow; std::deque<Frame> q; std::deque<Seen> told;
    double lat = 0; int lost = 0;
    for (int64_t v = 1; v < seconds * 180; v++) {
        for (; !told.empty() && told.front().v <= v; told.pop_front())
            if (told.front().lost) c.lost(int64_t(told.front().at * P), v * P); else c.shown(v * P);
        if (v % 2 == 0) {
            const double came = v + 0.02, done = came + std::max(0.8, gpuMs + 0.6 * std::sin(v / 180. * 1.4 + seed) + 0.3 * N(rng)) / p;
            if (flow.live && flow.next) { const double L = c.lane(); flow.next = (std::llround(flow.next / p - L) + L) * p; }
            Smoother::Out o[Smoother::MAX]; const int n = flow.plan(came * p, lat, 2, p, o);
            c.ready(done);
            const double l = (done - came) * p; lat += (l - lat) * (lat == 0 ? 1 : l > lat ? 0.3 : 0.05);
            for (Frame& f : q) if (f.at >= came && f.at < done) f.ready = done;
            for (int k = 0; k < n; k++) { const double at = std::max(o[k].at / p, done); q.push_back({ at, at }); }
        }
        const double latch = v + 1 - take - 0.1 * std::sin(v / 180. * 0.9 + seed) - 0.06 * std::fabs(N(rng));
        double last = -1;
        for (; !q.empty() && q.front().ready <= latch; q.pop_front()) {
            if (last >= 0) { told.push_back({ last, true, v + 1 }); lost += v > 3 * 180; }
            last = q.front().at;
        }
        if (last >= 0) told.push_back({ last, false, v + 1 });
    }
    return lost / double(seconds - 3);
}

static void testSmoothLoad() {
    for (double take : {0.35, 0.6, 1.25, 1.4, 1.7})
        for (double gpu : {3.3, 4.4}) {
            double sum = 0; for (int s = 1; s <= 8; s++) sum += replaySmooth(take, gpu, s) / 8;
            std::printf("Normal, toma %.2f, GPU %.1f ms: %.1f tirados/s\n", take, gpu, sum);
            assert(sum < 1.5);
        }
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

// Baja latencia a 90 -> 180 con la GPU cargada a tramos: el generado tarda genMs en estar pintado y el real 0,5. Peor cuenta de tirados en medio segundo.
static int replayLead(double kwin, double genMs, double gpuMs, double phase) {
    const int64_t P = 5'555'556;
    struct Frame { int64_t at; bool real; };
    std::mt19937 rng(1);
    std::normal_distribution<double> noise(0, 0.12);
    std::map<int64_t, std::vector<Frame>> latch; // refresco -> cuadros que llegan a él; KWin enseña el último
    SlotClock clock; LeadClock leads; DeliveryTrend trend;
    int64_t lastAt = 0, vblank = 0;
    int lost = 0, worst = 0;
    for (int i = 1; i < 3600; i++) {
        const bool busy = (i / 180) % 2;
        const int64_t t = int64_t((2 * i + phase) * P) + int64_t(((busy ? gpuMs : 1.5) + noise(rng)) * 1e6);
        while (!latch.empty() && latch.begin()->first * P <= t) {
            const auto [k, q] = *latch.begin(); latch.erase(latch.begin());
            vblank = k * P;
            if (q.size() > 1) { lost += int(q.size()) - 1; leads.learn(double(vblank - q[0].at) / P, q[0].real); }
            const double e = double(vblank - q.back().at) / P;
            leads.learn(e, q.back().real); trend.observe(e);
        }
        const int64_t safe = clock.next(t, 2.0 * P, vblank, P, leads.mid() + trend.reserve(), lastAt, leads.narrow());
        for (int k = 0; k < 2; k++) {
            int64_t at = safe + k * P;
            if (at < lastAt + P / 2) { if (!k) continue; at = lastAt + P; }
            if (at > t + (k + 2) * P) continue;
            lastAt = at;
            const int64_t send = std::max(at, t);
            const double paint = std::max(0.05, (!k && busy ? genMs : 0.5) + noise(rng)) * 1e6;
            latch[int64_t(std::ceil((send + paint) / P + kwin))].push_back({send, k == 1});
        }
        if (i % 45 == 0) { worst = std::max(worst, lost); lost = 0; }
    }
    return worst;
}

static void testLead() {
    int worst = 0;
    for (double kwin : {1.2, 1.5, 1.8, 2.1})
        for (double genMs : {0.5, 2.0, 3.0, 4.0})
            for (double gpuMs : {3.0, 4.5, 5.0})
                for (int ph = 0; ph < 10; ph++) worst = std::max(worst, replayLead(kwin, genMs, gpuMs, ph / 10.0));
    std::printf("Baja latencia con la GPU cargada: peor medio segundo, %d tirados de 90\n", worst);
    assert(worst < 15); // con un solo adelanto para reales y generados: 45, todos los generados

    LeadClock one; // si dejan de salir reales, su adelanto no se queda viejo
    one.lead[1] = 3;
    for (int i = 0; i < 100; i++) one.learn(1.5, false);
    assert(one.narrow() == 0);
}

// Pantalla en cola (FIFO): KWin enseña un cuadro por refresco, en orden. Un tirón de la GPU deja cuadros en cola; hay que vaciarla sin tocar nada más.
struct Queue { int skipped = 0, late = 0; }; // late: refrescos de cola que quedan 5 s después del último tirón
static Queue replayQueue(bool generated, int hitches, double paint, bool twice = false, bool busy = false) { // twice: otro tirón justo al saltar; busy: la cola vuelve tras cada salto
    const int64_t P = 5'555'556;
    std::mt19937 rng(1); std::normal_distribution<double> noise(0, 0.05);
    std::deque<std::pair<int64_t, int64_t>> q; // entregado, listo
    QueueGuard guard; Queue r; int64_t free = 0, again = 0;
    for (int64_t v = 1; v < 3600; v++) {
        const int64_t T = v * P;
        if (!q.empty() && q.front().second <= T) {
            const double e = double(T - q.front().first) / P, clean = guard.shown(e, T);
            assert(clean <= e && (hitches || clean == e));
            if (v > 3000) r.late = std::max(r.late, int(std::lround(e + 0.1 - std::ceil(paint + 0.1))));
            q.pop_front();
        }
        const int64_t at = T + P / 10;
        if (guard.skip(at, !generated || v % 2)) { if (!r.skipped++ && twice) again = v + 1; if (busy) again = v + 6; continue; }
        const bool hitch = (hitches && v < 2600 && v % (2600 / hitches) == 300) || v == again;
        free = std::max(free, at + int64_t((paint + noise(rng) + (hitch ? 3 : 0)) * P));
        q.push_back({at, free});
    }
    return r;
}

static void testQueue() {
    for (double paint : {0.2, 0.5, 0.7, 1.3})
        for (bool generated : {true, false}) {
            assert(!replayQueue(generated, 0, paint).skipped); // sin tirones no se salta nada
            const Queue r = replayQueue(generated, 3, paint);
            std::printf("Cola tras 3 tirones (%s, GPU %.1f): %d saltados, quedan %d\n", generated ? "generados" : "solo reales", paint, r.skipped, r.late);
            assert(!r.late && r.skipped <= 12);
            assert(!replayQueue(generated, 1, paint, true).late); // la cola no se da por normal
            const int busy = replayQueue(generated, 1, paint, false, true).skipped;
            std::printf("Cola que vuelve siempre: %d saltados en 20 s\n", busy);
            assert(busy <= 14); // saltar sin parar cuesta un cuadro cada vez
        }
}

int main() {
    testCut();
    testQueue();
    testSmoothLoad();
    testLead();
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
