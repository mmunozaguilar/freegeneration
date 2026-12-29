// Test unitario standalone (CPU) para la codificación/decodificación HDR (SDR, HDR10 PQ, scRGB)
// y pesos de luma de fg.hlsl, linux/escala/anime_*.comp y windows/scaler.h.
// Compilar: g++ -std=c++17 -O2 -Wall -Wextra -Werror linux/test_hdr.cpp -o /tmp/test_hdr && /tmp/test_hdr

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {

constexpr float PQ = 1.72f;

struct Vec3 {
    float x, y, z;
};

static inline uint32_t asuint(float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(u));
    return u;
}

static inline float asfloat(uint32_t u) {
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

static inline float dot3(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static inline float encScalar(float c, uint32_t hdr) {
    if (hdr == 1u) {
        const uint32_t u = asuint(c);
        const uint32_t a = u & 0x7fffffffu;
        const float s = (a > 0x7f800000u) ? 0.0f : asfloat(std::min(a, 0x40800000u) | (u & 0x80000000u));
        return s * PQ;
    }
    if (hdr == 2u) {
        const uint32_t u = asuint(c);
        const uint32_t absU = u & 0x7fffffffu;
        const bool isNan = absU > 0x7f800000u;
        const float a = isNan ? 0.0f : asfloat(std::min(absU, 0x42fa0000u)); // 125.0f = 10000 nits
        float y = std::sqrt(a * (80.0f / 203.0f));
        if (y > 1.0f) y = 1.0f + std::log2(std::max(y, 1.0f));
        const uint32_t signBit = isNan ? 0u : (u & 0x80000000u);
        return asfloat(asuint(y) | signBit);
    }
    return c;
}

static inline float decScalar(float c, uint32_t hdr) {
    if (hdr == 1u) {
        const uint32_t u = asuint(c);
        const uint32_t a = u & 0x7fffffffu;
        const float s = (a > 0x7f800000u) ? 0.0f : asfloat(std::min(a, 0x41000000u) | (u & 0x80000000u));
        return s / PQ;
    }
    if (hdr == 2u) {
        const uint32_t u = asuint(c);
        const uint32_t absU = u & 0x7fffffffu;
        const bool isNan = absU > 0x7f800000u;
        const float y = isNan ? 0.0f : asfloat(std::min(absU, 0x40c00000u)); // cap 6.0 (~200k nits)
        const float lin = (y > 1.0f) ? std::exp2(std::max(y - 1.0f, 0.0f)) : y;
        const float mag = lin * lin * (203.0f / 80.0f);
        return isNan ? 0.0f : (c < 0.0f ? -mag : mag);
    }
    return c;
}

static inline Vec3 enc(Vec3 c, uint32_t hdr) {
    return { encScalar(c.x, hdr), encScalar(c.y, hdr), encScalar(c.z, hdr) };
}

static inline Vec3 dec(Vec3 c, uint32_t hdr) {
    return { decScalar(c.x, hdr), decScalar(c.y, hdr), decScalar(c.z, hdr) };
}

static inline float sanitizeScRgbScalar(float c) {
    const uint32_t u = asuint(c);
    const uint32_t absU = u & 0x7fffffffu;
    return (absU > 0x7f800000u) ? 0.0f : asfloat(std::min(absU, 0x42fa0000u) | (u & 0x80000000u));
}

static inline Vec3 encHud(Vec3 c, uint32_t hdr) {
    if (hdr == 2u) {
        c = { sanitizeScRgbScalar(c.x), sanitizeScRgbScalar(c.y), sanitizeScRgbScalar(c.z) };
        c = {
            dot3(c, { 0.627404f, 0.329283f, 0.043313f }),
            dot3(c, { 0.069097f, 0.919540f, 0.011362f }),
            dot3(c, { 0.016391f, 0.088013f, 0.895595f }),
        };
    }
    return enc(c, hdr);
}

static inline float luma(Vec3 c, uint32_t hdr) {
    if (hdr == 1u) return dot3(c, { 0.2627f, 0.6780f, 0.0593f });
    if (hdr == 2u) return dot3(c, { 0.2126f, 0.7152f, 0.0722f });
    return dot3(c, { 0.299f, 0.587f, 0.114f });
}

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++gFailures;
    }
}

void testSdr() {
    const float samples[] = {
        0.0f, -0.0f, 1e-6f, 0.001f, 0.18f, 0.5f, 0.9999f, 1.0f,
        std::numeric_limits<float>::denorm_min()
    };
    for (float v : samples) {
        const uint32_t bits = asuint(v);
        const float e = encScalar(v, 0u);
        const float d = decScalar(e, 0u);
        if (asuint(e) != bits || asuint(d) != bits) {
            std::fprintf(stderr, "[FAIL] HDR==0 no es identidad bit-a-bit para v=%g (0x%08x -> 0x%08x -> 0x%08x)\n",
                         v, bits, asuint(e), asuint(d));
            ++gFailures;
        }
    }
    check(std::fabs(luma({ 1.0f, 1.0f, 1.0f }, 0u) - 1.0f) < 1e-6f, "HDR==0 luma(1,1,1) == 1.0");
    check(std::fabs(luma({ 1.0f, 0.0f, 0.0f }, 0u) - 0.299f) < 1e-6f, "HDR==0 luma R == 0.299");
    check(std::fabs(luma({ 0.0f, 1.0f, 0.0f }, 0u) - 0.587f) < 1e-6f, "HDR==0 luma G == 0.587");
    check(std::fabs(luma({ 0.0f, 0.0f, 1.0f }, 0u) - 0.114f) < 1e-6f, "HDR==0 luma B == 0.114");
}

void testHdr10Pq() {
    float maxErr = 0.0f;
    for (int i = 0; i <= 1000; ++i) {
        const float v = static_cast<float>(i) / 1000.0f;
        const float e = encScalar(v, 1u);
        const float d = decScalar(e, 1u);
        const float err = std::fabs(d - v);
        maxErr = std::max(maxErr, err);
        if (!std::isfinite(e) || !std::isfinite(d) || err >= 1e-5f) {
            std::fprintf(stderr, "[FAIL] HDR==1 round-trip v=%g e=%g d=%g err=%g\n", v, e, d, err);
            ++gFailures;
        }
    }
    check(maxErr < 1e-5f, "HDR==1 round-trip maxErr < 1e-5");
    check(std::fabs(luma({ 1.0f, 1.0f, 1.0f }, 1u) - 1.0f) < 1e-6f, "HDR==1 BT.2020 luma(1,1,1) == 1.0");
    check(std::fabs(luma({ 1.0f, 0.0f, 0.0f }, 1u) - 0.2627f) < 1e-6f, "HDR==1 BT.2020 luma R");
    check(std::fabs(luma({ 0.0f, 1.0f, 0.0f }, 1u) - 0.6780f) < 1e-6f, "HDR==1 BT.2020 luma G");
    check(std::fabs(luma({ 0.0f, 0.0f, 1.0f }, 1u) - 0.0593f) < 1e-6f, "HDR==1 BT.2020 luma B");

    const float bad[] = {
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        std::numeric_limits<float>::quiet_NaN(),
        -std::numeric_limits<float>::quiet_NaN()
    };
    for (float v : bad) {
        const float e = encScalar(v, 1u);
        const float d = decScalar(e, 1u);
        const float dDirect = decScalar(v, 1u);
        check(std::isfinite(e) && std::isfinite(d) && std::isfinite(dDirect), "HDR==1 sanitiza NaN/Inf");
    }
}

void testScRgb() {
    // 1. Puntos clave requeridos + BT.2020 negativos
    const float keyPoints[] = {
        0.0f, 0.001f, 0.18f, 1.0f, 2.5375f, 12.5f, 50.0f, 125.0f,
        -0.25f, -1.5f, -2.5375f, -12.5f, -50.0f, -125.0f
    };
    for (float v : keyPoints) {
        const float e = encScalar(v, 2u);
        const float d = decScalar(e, 2u);
        const float err = std::fabs(d - v);
        if (!std::isfinite(e) || !std::isfinite(d) || err >= 1e-5f) {
            std::fprintf(stderr, "[FAIL] HDR==2 round-trip v=%g e=%g d=%g err=%g\n", v, e, d, err);
            ++gFailures;
        }
        if (v < 0.0f && !(e < 0.0f && d < 0.0f)) {
            std::fprintf(stderr, "[FAIL] HDR==2 no preservó signo negativo para v=%g (e=%g, d=%g)\n", v, e, d);
            ++gFailures;
        }
    }

    // 2. Comprobación de la curva comprimida en 203 / 1000 / 4000 / 10000 nits
    const float e203   = encScalar(2.5375f, 2u);
    const float e1000  = encScalar(12.5f, 2u);
    const float e4000  = encScalar(50.0f, 2u);
    const float e10000 = encScalar(125.0f, 2u);
    check(std::fabs(e203 - 1.0f) < 1e-6f, "HDR==2 enc(203 nits) == 1.0");
    check(e1000 > 2.10f && e1000 < 2.20f, "HDR==2 enc(1000 nits) ~ 2.15");
    check(e4000 > 3.14f && e4000 < 3.16f, "HDR==2 enc(4000 nits) ~ 3.15 (comprimido desde 4.44)");
    check(e10000 > 3.80f && e10000 < 3.82f, "HDR==2 enc(10000 nits) ~ 3.81 (comprimido desde 7.02)");

    // 3. Continuidad en 203 nits (y = 1.0)
    const float eps = 1e-4f;
    const float eLeft  = encScalar(2.5375f - eps, 2u);
    const float eRight = encScalar(2.5375f + eps, 2u);
    check(std::fabs(e203 - eLeft) < 1e-3f && std::fabs(eRight - e203) < 1e-3f,
          "HDR==2 continuidad de enc() en 203 nits (y = 1.0)");
    check(eLeft < e203 && e203 < eRight, "HDR==2 estrictamente creciente al cruzar 203 nits");

    const float dLeft  = decScalar(1.0f - eps, 2u);
    const float dMid   = decScalar(1.0f, 2u);
    const float dRight = decScalar(1.0f + eps, 2u);
    check(std::fabs(dMid - dLeft) < 1e-3f && std::fabs(dRight - dMid) < 1e-3f,
          "HDR==2 continuidad de dec() en y = 1.0");
    check(dLeft < dMid && dMid < dRight, "HDR==2 dec() estrictamente creciente al cruzar y = 1.0");

    // 4. Monotonía estricta en [-125, 125] (malla densa + zonas críticas)
    std::vector<float> grid;
    for (int i = -1250; i <= 1250; ++i) grid.push_back(static_cast<float>(i) * 0.1f);
    for (int i = -200; i <= 200; ++i) grid.push_back(2.5375f + static_cast<float>(i) * 1e-3f);
    for (int i = -200; i <= 200; ++i) grid.push_back(-2.5375f + static_cast<float>(i) * 1e-3f);
    for (int i = -200; i <= 200; ++i) grid.push_back(static_cast<float>(i) * 1e-3f);
    std::sort(grid.begin(), grid.end());
    grid.erase(std::unique(grid.begin(), grid.end()), grid.end());

    for (size_t i = 1; i < grid.size(); ++i) {
        const float x0 = grid[i - 1], x1 = grid[i];
        const float y0 = encScalar(x0, 2u), y1 = encScalar(x1, 2u);
        if (!(y1 > y0)) {
            std::fprintf(stderr, "[FAIL] HDR==2 enc() no estrictamente creciente: enc(%g)=%g >= enc(%g)=%g\n",
                         x0, y0, x1, y1);
            ++gFailures;
            break;
        }
        const float r0 = decScalar(y0, 2u), r1 = decScalar(y1, 2u);
        if (!(r1 > r0)) {
            std::fprintf(stderr, "[FAIL] HDR==2 dec() no estrictamente creciente: dec(%g)=%g >= dec(%g)=%g\n",
                         y0, r0, y1, r1);
            ++gFailures;
            break;
        }
        const float tol = 1e-5f * std::max(1.0f, std::fabs(x0));
        if (std::fabs(r0 - x0) >= tol) {
            std::fprintf(stderr, "[FAIL] HDR==2 round-trip malla: x=%g r=%g err=%g tol=%g\n",
                         x0, r0, std::fabs(r0 - x0), tol);
            ++gFailures;
            break;
        }
    }

    // 5. BT.709 luma en scRGB
    check(std::fabs(luma({ 1.0f, 1.0f, 1.0f }, 2u) - 1.0f) < 1e-6f, "HDR==2 BT.709 luma(1,1,1) == 1.0");
    check(std::fabs(luma({ 1.0f, 0.0f, 0.0f }, 2u) - 0.2126f) < 1e-6f, "HDR==2 BT.709 luma R");
    check(std::fabs(luma({ 0.0f, 1.0f, 0.0f }, 2u) - 0.7152f) < 1e-6f, "HDR==2 BT.709 luma G");
    check(std::fabs(luma({ 0.0f, 0.0f, 1.0f }, 2u) - 0.0722f) < 1e-6f, "HDR==2 BT.709 luma B");

    // 6. Sanitización de NaN / +Inf / -Inf / desbordes > 125
    const float infP = std::numeric_limits<float>::infinity();
    const float infN = -std::numeric_limits<float>::infinity();
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float bad[] = { infP, infN, qnan, -qnan, 1e9f, -1e9f };
    for (float v : bad) {
        const float e = encScalar(v, 2u);
        const float d = decScalar(e, 2u);
        const float dDirect = decScalar(v, 2u);
        if (!std::isfinite(e) || !std::isfinite(d) || !std::isfinite(dDirect)) {
            std::fprintf(stderr, "[FAIL] HDR==2 produjo NaN/Inf para entrada v=%g (e=%g, d=%g, dDirect=%g)\n",
                         v, e, d, dDirect);
            ++gFailures;
        }
    }
    check(encScalar(qnan, 2u) == 0.0f && decScalar(qnan, 2u) == 0.0f, "HDR==2 NaN -> 0.0");
    check(std::fabs(decScalar(encScalar(infP, 2u), 2u) - 125.0f) < 1e-5f, "HDR==2 +Inf -> +125.0");
    check(std::fabs(decScalar(encScalar(infN, 2u), 2u) + 125.0f) < 1e-5f, "HDR==2 -Inf -> -125.0");

    // 7. encHud con NaN/Inf en un canal no contamina los otros canales
    const Vec3 hudBad = encHud({ qnan, 1.0f, infP }, 2u);
    check(std::isfinite(hudBad.x) && std::isfinite(hudBad.y) && std::isfinite(hudBad.z),
          "HDR==2 encHud sanitiza NaN/Inf antes de matriz BT.2020");

    // 8. Comportamiento de RCAS en HDR alrededor de un especular de 4000 nits (50.0)
    auto rcasHdr = [](float b, float d, float e, float f, float h, float sharp) {
        const float mn2 = std::min({ b, d, f, h, e });
        const float mx2 = std::max({ b, d, f, h, e });
        const float hiDen = std::max(mx2, 1e-5f);
        const float rHiHdr = (125.0f - mx2) / (4.0f * hiDen);
        const float rLo = mn2 / (4.0f * hiDen);
        float amp = std::max(std::min(rHiHdr, rLo), 0.0f);
        amp /= (1.0f + std::max(mx2 - 2.5375f, 0.0f) * 0.25f);
        const float k = -std::min(amp, 0.125f) * std::clamp(sharp, 0.0f, 1.0f);
        return (e + (b + d + f + h) * k) / (1.0f + 4.0f * k);
    };
    const float rHalo = rcasHdr(50.0f, 2.0f, 2.0f, 2.0f, 2.0f, 1.0f);
    check(rHalo > 1.90f && rHalo <= 2.0f, "RCAS HDR evita halo oscuro junto a especular de 4000 nits");
    const float rPeak = rcasHdr(12.5f, 12.5f, 50.0f, 12.5f, 12.5f, 1.0f);
    check(rPeak >= 50.0f && rPeak < 53.0f, "RCAS HDR acota sobreimpulso en especular de 4000 nits");
}

} // namespace

int main() {
    testSdr();
    testHdr10Pq();
    testScRgb();
    if (gFailures != 0) {
        std::fprintf(stderr, "FALLOS TOTALES: %d\n", gFailures);
        return 1;
    }
    std::printf("test_hdr: OK (SDR, HDR10 PQ, scRGB >1000 nits + BT.2020 + NaN/Inf)\n");
    return 0;
}
