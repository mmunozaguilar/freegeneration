#pragma once
#include "../fps.h"
#include "../ajustes.h"
#include <cairo.h>
#include <cstdlib>
#include <string>
#include <vector>

namespace contador {
struct Info {
    std::string gpu;
    uint32_t api = 0, vendor = 0, device = 0;
    int width = 0, height = 0, hdr = 0, scaler = 0;
    bool inside = false, fp16 = false, feedback = false, direct = false;
    double hz = 0, memory = 0, capacity = 0, processing = 0;
    double latency = 0, latencyMax = 0, arrival = 0, queue = 0, composer = 0;
    int lost = 0, omitted = 0, repeated = 0, timeouts = 0, holes = 0;
    Settings cfg{};
    float shown[1024]{};
    unsigned cursor = 0;
    void present(double ms) {
        if (ms > 1000) cursor = 0;
        else if (ms > 0) shown[cursor++ % 1024] = float(ms);
    }
};
struct Picture {
    unsigned w = 0, h = 0;
    std::vector<uint32_t> pixels;
};

static constexpr unsigned green = 0x51ff79, white = 0xf6fbff, blue = 0x75baff,
    violet = 0xcb9aff, coral = 0xff805e, black = 0x071019;
struct Pen {
    cairo_t* cr;
    void color(unsigned rgb, double a = 1) {
        cairo_set_source_rgba(cr, (rgb >> 16) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255., a);
    }
    void text(double x, double y, int size, unsigned rgb, const char* str, bool right = false, double limit = 540) {
        cairo_save(cr);
        cairo_set_font_size(cr, size);
        cairo_text_extents_t e{};
        cairo_text_extents(cr, str, &e);
        if (e.x_advance > limit) {
            cairo_set_font_size(cr, size * limit / e.x_advance);
            cairo_text_extents(cr, str, &e);
        }
        cairo_move_to(cr, x - (right ? e.x_advance : 0), y);
        cairo_text_path(cr, str);
        color(black,.96);
        cairo_set_line_width(cr, size > 32 ? 5 : 3.4);
        cairo_stroke_preserve(cr);
        color(rgb); cairo_fill(cr);
        cairo_restore(cr);
    }
    void dot(double x, double y, unsigned rgb) {
        cairo_arc(cr,x,y,4,0,6.284); color(black); cairo_set_line_width(cr,2);
        cairo_stroke_preserve(cr); color(rgb); cairo_fill(cr);
    }
};

template<typename... A> static std::string format(const char* fmt, A... args) {
    char str[160];
    std::snprintf(str,sizeof str,fmt,args...);
    return str;
}

// Dos segundos en 126 columnas. Conservar el máximo aunque haya varios cuadros en una columna.
struct Trace {
    struct Bin { float sum = 0, peak = 0; unsigned n = 0; bool spike = false; };
    Bin bins[126]{};
    int samples = 0, spikes = 0;
    double total = 0, worst = 0, sum2 = 0;
    Trace(const float* gaps, unsigned cap, unsigned pos, unsigned count, double threshold) {
        for (unsigned i = 0; i < count && total < 2000; ++i) {
            float g = gaps[(pos + cap - i - 1) % cap];
            // Todas las columnas que duró el intervalo; el punto de tirón, solo en la del centro.
            int first = int(total * 126 / 2000), last = std::clamp(int(std::ceil((total + g) * 126 / 2000)) - 1, first, 125);
            for (int k = first; k <= last; ++k) {
                auto& b = bins[125 - k];
                b.sum += g; b.peak = std::max(b.peak,g); ++b.n;
            }
            if (g > threshold) bins[125 - (first + last) / 2].spike = true;
            ++samples; total += g; sum2 += g*g; worst = std::max(worst, double(g));
            if (g > threshold) ++spikes;
        }
    }
    double mean() const { return total / std::max(1,samples); }
    double jitter() const { return std::sqrt(std::max(0.,sum2/std::max(1,samples)-mean()*mean())); }
    void draw(Pen p, int base, int height, double ms, bool input) const {
        auto c = p.cr;
        p.text(44,base-height+9,17,white,format("%.0f",ms).c_str(),true);
        auto y = [&](double v){ return base - height * std::min(1.,v/ms); };
        p.color(black,.65); cairo_set_line_width(c,2); cairo_move_to(c,54,base); cairo_line_to(c,558,base); cairo_stroke(c);
        for (int i=0;i<126;++i) {
            const auto& b = bins[i];
            if (!b.n) continue;
            double x=54+4*i, top=y(b.peak), avg=y(b.sum/b.n);
            p.color(input ? 0x4279d7 : 0x8452b9,.88);
            cairo_rectangle(c,x,top,4,base-top); cairo_fill(c);
            p.color(input ? blue : violet,.89);
            cairo_rectangle(c,x,avg,4,base-avg); cairo_fill(c);
            if (input && b.spike) p.dot(x+2,base-height-2,coral);
        }
        // Una polilínea por tramo. No inventar datos a la izquierda al arrancar.
        for (int pass=0;pass<2;++pass) {
            bool start=true;
            for (int i=0;i<126;++i) {
                const auto& b=bins[i];
                if (!b.n) continue;
                if (start) cairo_move_to(c,56+4*i,y(b.peak));
                else cairo_line_to(c,56+4*i,y(b.peak));
                start=false;
            }
            p.color(pass ? (input ? green : 0xedd6ff) : black);
            cairo_set_line_width(c,pass ? 2.3 : 4.2); cairo_stroke(c);
        }
    }
};

static std::string cpuName() {
    std::string s;
    if (auto f = fopen("/proc/cpuinfo","r")) {
        char line[256];
        while (fgets(line,sizeof line,f)) if (!std::strncmp(line,"model name",10)) {
            if (auto v = std::strstr(line,": ")) { s = v+2; s.resize(s.find_last_not_of(" \r\n")+1); }
            break;
        }
        fclose(f);
    }
    return s;
}

// Igual que ventana.py, no atribuir a la GPU activa datos de otra tarjeta idéntica.
static long long readNumber(const std::string& path) {
    FILE* f=std::fopen(path.c_str(),"r");
    if (!f) return -1;
    char buf[64]{};
    char* end=nullptr;
    auto v=std::fgets(buf,sizeof buf,f) ? std::strtoll(buf,&end,0) : -1;
    std::fclose(f);
    return end==buf ? -1 : v;
}
static std::string cardDir(const Info& a) {
    std::string result;
    for (int i=0;i<32;i++) {
        auto dir=format("/sys/class/drm/card%d/device/",i);
        if (readNumber(dir+"vendor")!=a.vendor || readNumber(dir+"device")!=a.device) continue;
        if (!result.empty()) return {};
        result=dir;
    }
    return result;
}

static Picture render(const FpsPanel& p, const Info& info, int width, int height, bool rec) {
    const bool stats = p.mode == FpsPanel::Stats;
    const int logicalH = stats ? 1200 : p.mode == FpsPanel::Detail ? 334 : p.mode == FpsPanel::Timing ? 124 : 80;
    const int logicalW = p.mode <= FpsPanel::Compact && !rec ? 240 : 576;
    double scale = std::min({height / 1440.,(width-4.)/logicalW,1.5});
    Picture pic;
    if (scale <= 0) return pic;
    pic.w = unsigned(std::ceil(logicalW*scale)); pic.h = unsigned(std::ceil(logicalH*scale));
    pic.pixels.resize(pic.w*pic.h);
    auto surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pic.pixels.data()),
        CAIRO_FORMAT_ARGB32,pic.w,pic.h,pic.w*4);
    cairo_t* c=cairo_create(surface);
    cairo_scale(c,scale,scale);
    cairo_set_line_join(c,CAIRO_LINE_JOIN_ROUND);
    cairo_select_font_face(c,"DejaVu Sans",CAIRO_FONT_SLANT_NORMAL,CAIRO_FONT_WEIGHT_BOLD);
    Pen pen{c};
    int right=logicalW-18;
    if (rec) pen.text(p.mode ? 12 : right,53,22,coral,"REC",!p.mode);
    if (p.mode) {
        pen.text(right,63,24,green,"FPS",true);
        pen.text(right-61,62,53,green,p.out ? format("%d",p.out).c_str() : "--",true);
        if (p.mode >= FpsPanel::Dual)
            pen.text(335,60,25,white,format("%d entrada",p.real).c_str(),true,228);
    }
    if (p.mode >= FpsPanel::Timing) {
        pen.text(284,103,24,green,p.real ? format("%.1f ms",1000./p.real).c_str() : "-- ms",true);
        pen.text(right,103,23,white,p.low ? format("1%% bajo 10 s  %.1f ms",p.lowMs).c_str() : "1% bajo 10 s  --",true,258);
    }
    if (p.mode >= FpsPanel::Detail) {
        double threshold=std::max(16.,p.medianMs*1.5);
        Trace in(p.gaps,p.N,p.pos,p.count,threshold);
        Trace out(info.shown,1024,info.cursor,std::min(info.cursor,1024u),threshold);
        double range = p.medianMs > 22 ? 64 : 32;
        in.draw(pen,227,94,range,true);
        out.draw(pen,288,44,range,false);
        pen.dot(62,312,blue); pen.text(75,319,18,white,"Entrada");
        pen.dot(181,312,violet); pen.text(194,319,18,white,info.feedback ? "Pantalla" : "Envíos");
        pen.text(558,319,18,in.worst>threshold ? coral : white,format("Pico 2 s  %.1f ms",in.worst).c_str(),true);
        if (stats) {
            int y=354;
            auto row=[&](const char* label, std::string value, unsigned rgb=white){
                pen.text(54,y,20,white,label,false,267);
                pen.text(558,y,20,rgb,value.c_str(),true,227); y+=25;
            };
            auto ms=[](double v){return format("%.2f ms",v);};
            auto num=[](int n){return format("%d",n);};
            row("Intervalo de entrada",ms(in.mean()),blue);
            row("Variación de entrada",ms(in.jitter()));
            row("Tirones en 2 s",num(in.spikes),in.spikes ? coral : green);
            row("Umbral de tirón",ms(threshold));
            if (out.samples) {
                row("Intervalo de salida",ms(out.mean()),violet);
                row("Variación de salida",ms(out.jitter()));
                row("Peor salida",ms(out.worst));
            }
            row("Factor observado",p.real ? format("%.2f×",double(p.out)/p.real) : "--");
            if (info.hz>0) row("Monitor",format("%.1f Hz",info.hz));
            row("Proceso FreeGen",ms(info.processing));
            if (info.feedback) {
                row("Llegada de captura",ms(info.arrival));
                row("Cola de salida",ms(info.queue));
                if (info.latency>0) {
                    row("Compositor",ms(info.composer));
                    row("Captura a pantalla",ms(info.latency));
                    row("Latencia máxima",ms(info.latencyMax));
                }
                row("Huecos / descartes",format("%d / %d",info.holes,info.lost));
                row("Omitidos / retirados",format("%d / %d",info.omitted,info.repeated));
                row("Esperas agotadas",num(info.timeouts));
                row("Presentación directa",info.direct ? "Sí" : "No");
            }
            auto& cfg=info.cfg;
            row("Modo",info.inside ? "Vulkan interno" : "Wayland externo");
            row("Interpolación",cfg.off ? "Pausa" : cfg.adaptive==2 ? "Rellenar" : cfg.adaptive==1 ? "Auto" : num(cfg.mult)+"×");
            row("Flujo óptico",format("%.0f %%",cfg.flow*100));
            row("Nitidez",format("%.0f %%",cfg.sharpen*100));
            static const char* names[]={"Nativo","FSR 1","FGNet","Híbrido","Entero","Anime"};
            row("Escalado",names[std::clamp(info.scaler,0,5)]);
            row("Entrada",format("%d × %d",info.width,info.height));
            row("Salida",format("%d × %d",width,height));
            row("Color / cálculo",format("%s / %s",info.hdr==1 ? "HDR10" : info.hdr==2 ? "scRGB" : "SDR",info.fp16 ? "FP16" : "FP32"));
            row("Memoria interpolador",format("%.1f MiB",info.memory));
            auto card=cardDir(info);
            auto used=card.empty() ? -1 : readNumber(card+"mem_info_vram_used");
            auto total=card.empty() ? -1 : readNumber(card+"mem_info_vram_total");
            auto busy=card.empty() ? -1 : readNumber(card+"gpu_busy_percent");
            if (used>=0 && total>0)
                row("VRAM del sistema",format("%.2f / %.2f GiB",used/1073741824.,total/1073741824.));
            else row("Memoria local GPU",format("%.1f GiB",info.capacity));
            if (busy>=0 && busy<=100) row("Uso total GPU",format("%lld %%",busy));
            y+=8;
            pen.text(558,y,20,white,info.gpu.c_str(),true,510);
            static const std::string cpu=cpuName();
            pen.text(558,y+26,19,white,cpu.c_str(),true,510);
            pen.text(558,y+52,18,white,format("FreeGen   ·   Vulkan %u.%u.%u",info.api>>22,(info.api>>12)&1023,info.api&4095).c_str(),true);
        }
    }
    auto success = cairo_status(c) == CAIRO_STATUS_SUCCESS && cairo_surface_status(surface)==CAIRO_STATUS_SUCCESS;
    cairo_destroy(c); cairo_surface_flush(surface); cairo_surface_destroy(surface);
    if (!success) return {};
    return pic;
}
} // namespace contador
