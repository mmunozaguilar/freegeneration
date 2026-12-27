// Prueba en CPU del reloj usado por fuera.cpp. No requiere GPU ni un compositor.
#include "pacing.h"
#include <cassert>
#include <cstdio>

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

int main() {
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
