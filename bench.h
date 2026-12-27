// Grabador de telemetría por cuadro (CSV + resumen con percentiles 1%/0.1% low y jitter de pacing).
// 0 coste cuando está inactivo; durante la grabación acumula en RAM (sin I/O en el hilo de presentación)
// y vuelca al disco al detener o al cerrar la sesión. Formato numérico siempre con '.' (independiente de locale).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fg_bench {

struct Sample {
    double tsMs = 0.0;       // ms desde el inicio de la grabación
    double presentMs = 0.0;  // intervalo entre presentaciones consecutivas (ms)
    double realDtMs = 0.0;   // intervalo del cuadro real del juego (ms)
    double gpuMs = 0.0;      // latencia GPU estimada del interpolador (ms)
    double e2eMs = 0.0;      // latencia captura -> pantalla si disponible (ms)
    float t = 1.0f;          // 1.0 real, (0,1) interpolado, >1 extrapolado
    uint16_t mult = 1;       // multiplicador / cuadros planeados
    uint8_t isReal = 1;      // 1 = cuadro real, 0 = generado
    uint8_t dropped = 0;     // 1 = descartado/saltado, 0 = presentado
};

struct Meta {
    std::string mode;        // "layer", "fuera", "windows"
    std::string game;        // clave de perfil o título (opcional)
    uint32_t width = 0;
    uint32_t height = 0;
    double hz = 0.0;
    int mult = 2;
    int adaptive = 0;
    int targetFps = 0;
    bool smooth = false;
    bool lowLatency = false;
    bool extrapolate = false;
    bool perf = false;
    float flow = 0.5f;
    bool fp16 = false;
    bool antiLag = false;
    bool presentWait = false;
    bool fifoRelaxed = false;
    bool hdr = false;
};

struct Summary {
    size_t samples = 0;
    size_t presented = 0;
    size_t reals = 0;
    size_t generated = 0;
    size_t dropped = 0;
    double durationSec = 0.0;
    double realFps = 0.0;
    double outFps = 0.0;
    double effectiveMult = 0.0;
    double meanMs = 0.0;
    double stdMs = 0.0;
    double minMs = 0.0;
    double maxMs = 0.0;
    double p50Ms = 0.0;
    double p95Ms = 0.0;
    double p99Ms = 0.0;
    double p999Ms = 0.0;
    double low1Fps = 0.0;
    double low01Fps = 0.0;
    double p99Fps = 0.0;
    double pacingJitterMs = 0.0;
    double stutterPct = 0.0;
    double gpuMeanMs = 0.0;
    double gpuP95Ms = 0.0;
    double e2eMeanMs = 0.0;
    double e2eP95Ms = 0.0;
};

struct Result {
    bool ok = false;
    std::string csvPath;
    std::string txtPath;
    Summary summary{};
};

// Formateo decimal independiente de LC_NUMERIC (algunos juegos llaman setlocale con coma decimal).
inline void appendInt(std::string& dst, int64_t v) {
    char buf[32];
    if (v == 0) { dst.push_back('0'); return; }
    uint64_t u = v < 0 ? static_cast<uint64_t>(-(v + 1)) + 1u : static_cast<uint64_t>(v);
    if (v < 0) dst.push_back('-');
    int n = 0;
    while (u > 0) { buf[n++] = static_cast<char>('0' + (u % 10u)); u /= 10u; }
    while (n > 0) dst.push_back(buf[--n]);
}

inline void appendFixed(std::string& dst, double v, int decimals) {
    if (!std::isfinite(v)) v = 0.0;
    if (v < 0.0) { dst.push_back('-'); v = -v; }
    double scale = 1.0;
    for (int i = 0; i < decimals; i++) scale *= 10.0;
    const uint64_t scaled = static_cast<uint64_t>(std::llround(v * scale));
    const uint64_t div = static_cast<uint64_t>(scale);
    appendInt(dst, static_cast<int64_t>(scaled / div));
    if (decimals <= 0) return;
    dst.push_back('.');
    uint64_t frac = scaled % div;
    char fbuf[16];
    for (int i = decimals - 1; i >= 0; i--) {
        fbuf[i] = static_cast<char>('0' + (frac % 10u));
        frac /= 10u;
    }
    dst.append(fbuf, static_cast<size_t>(decimals));
}

inline std::string fmtFixed(double v, int decimals) {
    std::string s;
    s.reserve(24);
    appendFixed(s, v, decimals);
    return s;
}

inline double percentileSorted(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    const size_t n = sorted.size();
    const double raw = std::ceil(p * static_cast<double>(n));
    const size_t idx = raw <= 1.0 ? 0u : std::min(n - 1u, static_cast<size_t>(raw) - 1u);
    return sorted[idx];
}

inline double tailMeanSorted(const std::vector<double>& sorted, double frac) {
    if (sorted.empty()) return 0.0;
    const size_t n = sorted.size();
    const size_t k = std::clamp<size_t>(static_cast<size_t>(std::ceil(static_cast<double>(n) * frac)), 1u, n);
    double sum = 0.0;
    for (size_t i = n - k; i < n; i++) sum += sorted[i];
    return sum / static_cast<double>(k);
}

inline Summary computeSummary(const std::vector<Sample>& samples) {
    Summary s{};
    s.samples = samples.size();
    if (samples.empty()) return s;

    std::vector<double> dts;
    std::vector<double> gpus;
    std::vector<double> e2es;
    dts.reserve(samples.size());
    gpus.reserve(samples.size());

    double firstTs = -1.0, lastTs = 0.0;
    double sumDt = 0.0, sumDt2 = 0.0;
    double sumDiff = 0.0;
    size_t diffCount = 0;
    double prevDt = -1.0;

    for (const auto& m : samples) {
        if (firstTs < 0.0) firstTs = m.tsMs;
        lastTs = m.tsMs;
        if (m.dropped) {
            s.dropped++;
            continue;
        }
        s.presented++;
        if (m.isReal) s.reals++;
        else s.generated++;

        if (m.presentMs > 0.0 && std::isfinite(m.presentMs)) {
            dts.push_back(m.presentMs);
            sumDt += m.presentMs;
            sumDt2 += m.presentMs * m.presentMs;
            if (prevDt > 0.0) {
                sumDiff += std::fabs(m.presentMs - prevDt);
                diffCount++;
            }
            prevDt = m.presentMs;
        }
        if (m.gpuMs > 0.0 && std::isfinite(m.gpuMs)) gpus.push_back(m.gpuMs);
        if (m.e2eMs > 0.0 && std::isfinite(m.e2eMs)) e2es.push_back(m.e2eMs);
    }

    const double spanSec = (lastTs > firstTs) ? ((lastTs - firstTs) / 1000.0) : 0.0;
    s.durationSec = spanSec > 0.0 ? spanSec : (sumDt / 1000.0);
    if (s.durationSec > 1e-6) {
        s.outFps = static_cast<double>(s.presented) / s.durationSec;
        s.realFps = static_cast<double>(s.reals) / s.durationSec;
    }
    if (s.reals > 0) s.effectiveMult = static_cast<double>(s.presented) / static_cast<double>(s.reals);

    if (!dts.empty()) {
        const double dn = static_cast<double>(dts.size());
        s.meanMs = sumDt / dn;
        s.stdMs = std::sqrt(std::max(0.0, sumDt2 / dn - s.meanMs * s.meanMs));
        if (diffCount > 0) s.pacingJitterMs = sumDiff / static_cast<double>(diffCount);

        std::vector<double> sorted = dts;
        std::sort(sorted.begin(), sorted.end());
        s.minMs = sorted.front();
        s.maxMs = sorted.back();
        s.p50Ms = percentileSorted(sorted, 0.50);
        s.p95Ms = percentileSorted(sorted, 0.95);
        s.p99Ms = percentileSorted(sorted, 0.99);
        s.p999Ms = percentileSorted(sorted, 0.999);
        if (s.p99Ms > 1e-6) s.p99Fps = 1000.0 / s.p99Ms;
        const double slow1 = tailMeanSorted(sorted, 0.01);
        const double slow01 = tailMeanSorted(sorted, 0.001);
        if (slow1 > 1e-6) s.low1Fps = 1000.0 / slow1;
        if (slow01 > 1e-6) s.low01Fps = 1000.0 / slow01;

        if (s.p50Ms > 1e-6) {
            size_t stutters = 0;
            const double thresh = 0.25 * s.p50Ms;
            for (double dt : dts) if (std::fabs(dt - s.p50Ms) > thresh) stutters++;
            s.stutterPct = 100.0 * static_cast<double>(stutters) / dn;
        }
    }

    if (!gpus.empty()) {
        double gsum = 0.0;
        for (double g : gpus) gsum += g;
        s.gpuMeanMs = gsum / static_cast<double>(gpus.size());
        std::sort(gpus.begin(), gpus.end());
        s.gpuP95Ms = percentileSorted(gpus, 0.95);
    }

    if (!e2es.empty()) {
        double esum = 0.0;
        for (double e : e2es) esum += e;
        s.e2eMeanMs = esum / static_cast<double>(e2es.size());
        std::sort(e2es.begin(), e2es.end());
        s.e2eP95Ms = percentileSorted(e2es, 0.95);
    }

    return s;
}

inline void mkdirP(const std::string& path) {
    if (path.empty()) return;
    std::string cur;
    cur.reserve(path.size());
    for (size_t i = 0; i < path.size(); i++) {
        const char ch = path[i];
        cur.push_back(ch);
        const bool sep = (ch == '/' || ch == '\\');
        if ((sep && i > 0 && !(i == 2 && cur[1] == ':')) || i + 1 == path.size()) {
#ifdef _WIN32
            _mkdir(cur.c_str());
#else
            mkdir(cur.c_str(), 0755);
#endif
        }
    }
}

inline bool fileExists(const std::string& path) {
#ifdef _WIN32
    return _access(path.c_str(), 0) == 0;
#else
    return access(path.c_str(), F_OK) == 0;
#endif
}

inline std::string defaultBenchDir() {
    if (const char* env = std::getenv("FG_BENCH_DIR"); env && *env) return std::string(env);
#ifdef _WIN32
    if (const char* la = std::getenv("LOCALAPPDATA"); la && *la)
        return std::string(la) + "\\freegeneration\\bench";
    if (const char* up = std::getenv("USERPROFILE"); up && *up)
        return std::string(up) + "\\freegeneration_bench";
    return "freegeneration_bench";
#else
    const char* h = std::getenv("HOME");
    return std::string(h ? h : "/tmp") + "/.cache/freegeneration/bench";
#endif
}

inline std::string sanitizeToken(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')
            out.push_back(static_cast<char>(c));
        else if (c == ' ' || c == '.')
            out.push_back('_');
        if (out.size() >= 32) break;
    }
    return out;
}

inline std::string timestampNow() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d%02d%02d_%02d%02d%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return std::string(buf);
}

inline std::string formatSummaryText(const Meta& meta, const Summary& s, const std::string& csvPath) {
    std::string out;
    out.reserve(1024);
    out += "freegeneration benchmark summary\n";
    out += "================================\n";
    out += "Modo:          " + (meta.mode.empty() ? std::string("desconocido") : meta.mode) + "\n";
    if (!meta.game.empty()) out += "Juego/perfil:  " + meta.game + "\n";
    if (meta.width > 0 && meta.height > 0) {
        out += "Resolucion:    " + std::to_string(meta.width) + "x" + std::to_string(meta.height);
        if (meta.hz > 1.0) out += " @ " + fmtFixed(meta.hz, 1) + " Hz";
        if (meta.hdr) out += " (HDR)";
        out += "\n";
    }
    out += "Ajustes:       mult=" + std::to_string(meta.mult) +
           " adaptive=" + std::to_string(meta.adaptive) +
           " target=" + (meta.targetFps > 0 ? std::to_string(meta.targetFps) : std::string("auto")) +
           " smooth=" + (meta.smooth ? "1" : "0") +
           " lowLat=" + (meta.lowLatency ? "1" : "0") +
           " extrap=" + (meta.extrapolate ? "1" : "0") +
           " perf=" + (meta.perf ? "1" : "0") +
           " flow=" + fmtFixed(meta.flow, 2) + "\n";
    out += "Backend:       " + std::string(meta.fp16 ? "FP16" : "FP32");
    if (meta.antiLag) out += " Anti-Lag";
    if (meta.presentWait) out += " PresentWait";
    if (meta.fifoRelaxed) out += " FIFO_RELAXED";
    out += "\n";
    if (!csvPath.empty()) out += "CSV:           " + csvPath + "\n";
    out += "\n";
    out += "Duracion:      " + fmtFixed(s.durationSec, 2) + " s\n";
    out += "Cuadros:       " + std::to_string(s.presented) + " presentados (" +
           std::to_string(s.reals) + " reales, " + std::to_string(s.generated) + " generados, " +
           std::to_string(s.dropped) + " descartados)\n";
    out += "FPS:           " + fmtFixed(s.realFps, 1) + " real -> " + fmtFixed(s.outFps, 1) +
           " salida (ratio " + fmtFixed(s.effectiveMult, 2) + "x)\n";
    out += "1% / 0.1% low: " + fmtFixed(s.low1Fps, 1) + " / " + fmtFixed(s.low01Fps, 1) +
           " FPS (p99 " + fmtFixed(s.p99Fps, 1) + " FPS)\n";
    out += "Frametime ms:  media " + fmtFixed(s.meanMs, 3) + " +- " + fmtFixed(s.stdMs, 3) +
           " | min " + fmtFixed(s.minMs, 3) + " | p50 " + fmtFixed(s.p50Ms, 3) +
           " | p95 " + fmtFixed(s.p95Ms, 3) + " | p99 " + fmtFixed(s.p99Ms, 3) +
           " | p99.9 " + fmtFixed(s.p999Ms, 3) + " | max " + fmtFixed(s.maxMs, 3) + "\n";
    out += "Pacing:        jitter consecutivo " + fmtFixed(s.pacingJitterMs, 3) +
           " ms | saltos >25%: " + fmtFixed(s.stutterPct, 2) + "%\n";
    if (s.gpuMeanMs > 0.0) {
        out += "GPU FG ms:     media " + fmtFixed(s.gpuMeanMs, 3) + " | p95 " + fmtFixed(s.gpuP95Ms, 3) + "\n";
    }
    if (s.e2eMeanMs > 0.0) {
        out += "Latencia e2e:  media " + fmtFixed(s.e2eMeanMs, 2) + " ms | p95 " + fmtFixed(s.e2eP95Ms, 2) + " ms\n";
    }
    return out;
}

inline bool writeTextFile(const std::string& path, const std::string& data) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = (data.empty() || std::fwrite(data.data(), 1, data.size(), f) == data.size()) && std::fflush(f) == 0 && !std::ferror(f);
    return std::fclose(f) == 0 && ok;
}

class Recorder {
    static constexpr size_t INITIAL_RESERVE = 16384;
    static constexpr size_t MAX_SAMPLES = 360000; // ~30 min a 200 FPS (~17 MB RAM)

    bool recording = false;
    double startMs = 0.0;
    double lastPresentTsMs = -1.0;
    Meta meta{};
    std::vector<Sample> samples;
    std::string outDir;

public:
    Recorder() = default;
    ~Recorder() {
        if (recording) stop();
    }

    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    bool active() const { return recording; }
    size_t count() const { return samples.size(); }

    double elapsedSec(double nowMs) const {
        if (!recording || nowMs <= startMs) return 0.0;
        return (nowMs - startMs) / 1000.0;
    }

    void start(const Meta& m, double nowMs, const std::string& customDir = {}) {
        if (recording) stop();
        meta = m;
        outDir = customDir.empty() ? defaultBenchDir() : customDir;
        startMs = nowMs;
        lastPresentTsMs = -1.0;
        samples.clear();
        if (samples.capacity() < INITIAL_RESERVE) samples.reserve(INITIAL_RESERVE);
        recording = true;
    }

    // Registra un evento de cuadro. Si presentMs < 0, se calcula automáticamente respecto al cuadro presentado anterior.
    void record(double nowMs, double presentMs, double realDtMs, double gpuMs,
                bool isReal, float t, int mult, bool dropped = false, double e2eMs = 0.0) {
        if (!recording) return;
        if (samples.size() >= MAX_SAMPLES) {
            stop();
            return;
        }
        double pms = presentMs;
        if (!dropped) {
            if (pms < 0.0) pms = (lastPresentTsMs >= 0.0 && nowMs >= lastPresentTsMs) ? (nowMs - lastPresentTsMs) : 0.0;
            lastPresentTsMs = nowMs;
        } else if (pms < 0.0) {
            pms = 0.0;
        }
        Sample s{};
        s.tsMs = nowMs >= startMs ? (nowMs - startMs) : 0.0;
        s.presentMs = pms;
        s.realDtMs = realDtMs > 0.0 ? realDtMs : 0.0;
        s.gpuMs = gpuMs > 0.0 ? gpuMs : 0.0;
        s.e2eMs = e2eMs > 0.0 ? e2eMs : 0.0;
        s.t = t;
        s.mult = static_cast<uint16_t>(std::clamp(mult, 0, 65535));
        s.isReal = isReal ? 1u : 0u;
        s.dropped = dropped ? 1u : 0u;
        samples.push_back(s);
    }

    Result stop() {
        Result res{};
        if (!recording) return res;
        recording = false;
        res.summary = computeSummary(samples);
        if (samples.empty()) return res;

        const std::string dir = outDir.empty() ? defaultBenchDir() : outDir;
        mkdirP(dir);

#ifdef _WIN32
        const char sep = '\\';
#else
        const char sep = '/';
#endif
        std::string stem = "fg_" + timestampNow();
        if (!meta.mode.empty()) stem += "_" + sanitizeToken(meta.mode);
        const std::string gtok = sanitizeToken(meta.game);
        if (!gtok.empty()) stem += "_" + gtok;

        std::string base = dir + sep + stem;
        for (int n = 1; fileExists(base + ".csv") && n < 1000; n++) {
            base = dir + sep + stem + "_" + std::to_string(n);
        }
        res.csvPath = base + ".csv";
        res.txtPath = base + ".txt";

        std::string csv;
        csv.reserve(samples.size() * 64 + 128);
        csv += "ts_ms,present_ms,real_dt_ms,gpu_ms,is_real,t,mult,dropped,e2e_ms\n";
        for (const auto& s : samples) {
            appendFixed(csv, s.tsMs, 3); csv.push_back(',');
            appendFixed(csv, s.presentMs, 3); csv.push_back(',');
            appendFixed(csv, s.realDtMs, 3); csv.push_back(',');
            appendFixed(csv, s.gpuMs, 3); csv.push_back(',');
            csv.push_back(s.isReal ? '1' : '0'); csv.push_back(',');
            appendFixed(csv, static_cast<double>(s.t), 4); csv.push_back(',');
            appendInt(csv, static_cast<int64_t>(s.mult)); csv.push_back(',');
            csv.push_back(s.dropped ? '1' : '0'); csv.push_back(',');
            appendFixed(csv, s.e2eMs, 3); csv.push_back('\n');
        }

        const std::string txt = formatSummaryText(meta, res.summary, res.csvPath);
        const bool okCsv = writeTextFile(res.csvPath, csv);
        const bool okTxt = writeTextFile(res.txtPath, txt);
        res.ok = okCsv && okTxt;

#ifndef _WIN32
        if (res.ok) {
            const char* home = std::getenv("HOME");
            const std::string cacheDir = std::string(home ? home : "/tmp") + "/.cache/freegeneration";
            mkdirP(cacheDir);
            const std::string lastTmp = cacheDir + "/bench-last.tmp";
            const std::string lastPath = cacheDir + "/bench-last";
            const std::string lastInfo = res.txtPath + "\n" + res.csvPath + "\n";
            if (writeTextFile(lastTmp, lastInfo)) {
                std::rename(lastTmp.c_str(), lastPath.c_str());
            }
        }
#endif
        samples.clear();
        return res;
    }
};

} // namespace fg_bench
