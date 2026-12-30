// Contador de FPS: los tirones de hasta 1 s cuentan en el 1 % bajo; una pausa más larga reinicia.
#include "contador.h"
int main() {
    static FpsPanel p;
    int bad = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("MAL: %s (1 %% bajo %d)\n", what, p.low); bad = 1; } };
    p.mode = FpsPanel::Detail;
    auto play = [&](double hitch) { for (int i = 0; i < 720; ++i) p.sample(i % 120 == 60 ? hitch : 1000. / 90); p.update(90, 180); };
    play(1000. / 90); check(p.low == 90, "ritmo parejo");
    p.clear(); play(150); check(p.low < 15, "tirones de 150 ms escondidos");
    p.clear(); play(900); check(p.low < 5, "tirones de 900 ms escondidos");
    p.sample(0); p.update(90, 180); check(p.low > 0, "un hueco 0 borra el historial");
    p.sample(5000); p.update(90, 180); check(!p.low, "una pausa de 5 s no reinicia");
    for (int m = 0; m < FpsPanel::Count; ++m) for (bool rec : { false, true }) {
        p.mode = m; p.update(9999, 9999); p.layout(rec);
        check(p.w <= FpsPanel::Width && p.h <= FpsPanel::Height, "el panel no cabe");
    }
    // Gráfica de 2 s: cada intervalo ocupa todo el tiempo que duró, sin columnas vacías entre cuadros.
    static float gaps[256];
    auto columns = [&](double ms, unsigned n) {
        std::fill_n(gaps, 256, float(ms));
        contador::Trace t(gaps, 256, 0, n, 50);
        int full = 0;
        for (auto& b : t.bins) full += b.n > 0;
        return full;
    };
    for (double ms : { 33.3, 16.7, 11.1 }) check(columns(ms, 256) == 126, "la gráfica sale a rayas");
    check(columns(33.3, 10) == 21, "la gráfica inventa datos al arrancar");
    p.clear(); for (int i = 0; i < 200; ++i) p.sample(33.3);
    contador::Info info;
    for (p.mode = FpsPanel::Compact; p.mode < FpsPanel::Count; ++p.mode) {
        p.update(30, 60);
        check(!contador::render(p, info, 2560, 1440, false).pixels.empty(), "el contador no se dibuja");
    }
    if (!bad) std::puts("Contador de FPS: bien");
    return bad;
}
