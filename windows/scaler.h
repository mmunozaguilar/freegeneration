// Escalado rápido en D3D11 compute (cs_5_0) para Windows: Lanczos3, Anime (2D/cel-shading), Entero y RCAS con FG_ASPECT.
// Compatible con SDR (B8G8R8A8_UNORM) y HDR scRGB (R16G16B16A16_FLOAT).
// Sin dependencias externas ni cabeceras GPL: se incrusta como recurso RT_RCDATA en freegeneration.dll.
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#ifndef FG_TRY
#define FG_TRY(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) return hr_; } while (0)
#endif

static const char FG_SCALE_HLSL[] = R"HLSL(
cbuffer ScaleC : register(b0) {
    uint2 srcSize;
    uint2 dstSize;
    uint2 viewPos;
    uint2 viewSize;
    uint2 srcPos;
    uint2 srcCropSize;
    float sharp;      // 0 = suave, 1 = nítido (RCAS típico ~0.75-1.0)
    uint  isHdr;      // 0 = SDR [0,1], 1 = scRGB lineal (no recorta >1 ni negativos)
    uint  intFactor;  // factor entero k >= 1 para ScaleInteger (aspect = 0)
    uint  aspectMode; // 0 = mantener, 1 = llenar, 2 = estirar
};
Texture2D<float4> Src : register(t0);
#ifdef FG_SCALE_HDR
RWTexture2D<float4> Dst : register(u0);
#else
RWTexture2D<unorm float4> Dst : register(u0);
#endif

float3 sanitizeFinite(float3 c, float maxAbs) {
    uint3 u = asuint(c);
    uint3 absU = u & 0x7fffffffu;
    bool3 isNan = absU > (uint3)0x7f800000u;
    float3 infClamped = asfloat((u & 0x80000000u) | asuint(maxAbs));
    return isfinite(c) ? clamp(c, (float3)-maxAbs, (float3)maxAbs) : (isNan ? (float3)0.0 : infClamped);
}

float3 clampColor(float3 c) {
    if (isHdr) return sanitizeFinite(c, 125.0);
    return saturate(isfinite(c) ? c : (float3)0.0);
}

float3 encScRgb(float3 c) {
    uint3 u = asuint(c);
    uint3 absU = u & 0x7fffffffu;
    bool3 isNan = absU > (uint3)0x7f800000u;
    float3 a = isfinite(c) ? min(abs(c), (float3)125.0) : (isNan ? (float3)0.0 : (float3)125.0);
    float3 y = sqrt(a * (80.0 / 203.0));
    y = (y > (float3)1.0) ? ((float3)1.0 + log2(max(y, (float3)1.0))) : y;
    uint3 signBit = isNan ? (uint3)0u : (u & 0x80000000u);
    return asfloat(asuint(y) | signBit);
}

float3 decScRgb(float3 c) {
    uint3 u = asuint(c);
    uint3 absU = u & 0x7fffffffu;
    bool3 isNan = absU > (uint3)0x7f800000u;
    float3 y = isfinite(c) ? min(abs(c), (float3)6.0) : (isNan ? (float3)0.0 : (float3)6.0);
    float3 lin = (y > (float3)1.0) ? exp2(max(y - (float3)1.0, (float3)0.0)) : y;
    float3 mag = lin * lin * (203.0 / 80.0);
    return isNan ? (float3)0.0 : ((c < (float3)0.0) ? -mag : mag);
}

float3 encAnime(float3 c) {
    return isHdr ? encScRgb(c) : c;
}

float3 decAnime(float3 c) {
    return isHdr ? decScRgb(c) : saturate(c);
}

float lumaAnime(float3 c) {
    return dot(c, float3(0.2126, 0.7152, 0.0722));
}

float catmullW(float x) {
    x = abs(x);
    if (x < 1.0) return (1.5 * x - 2.5) * x * x + 1.0;
    if (x < 2.0) return ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0;
    return 0.0;
}

float3 sampleBilinEnc(float2 p, int2 maxIdx) {
    int2 b = int2(floor(p));
    float2 f = p - float2(b);
    int2 p0 = clamp(b, 0, maxIdx);
    int2 p1 = clamp(b + int2(1, 1), 0, maxIdx);
    float3 c00 = encAnime(Src.Load(int3(p0.x, p0.y, 0)).rgb);
    float3 c10 = encAnime(Src.Load(int3(p1.x, p0.y, 0)).rgb);
    float3 c01 = encAnime(Src.Load(int3(p0.x, p1.y, 0)).rgb);
    float3 c11 = encAnime(Src.Load(int3(p1.x, p1.y, 0)).rgb);
    return lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
}

// Aproximación rápida de sinc(pi * x) * sinc(pi * x / 3) (Lanczos3).
float lanczos3(float x) {
    x = abs(x);
    if (x < 1e-4) return 1.0;
    if (x >= 3.0) return 0.0;
    const float PI = 3.14159265359;
    float px = PI * x;
    return (sin(px) / px) * (sin(px / 3.0) / (px / 3.0));
}

// Pase 1: reescalado separable horizontal + vertical compacto (EASU-lite / Lanczos3) hacia el rectángulo útil.
[numthreads(8, 8, 1)] void ScaleLanczos(uint3 id : SV_DispatchThreadID) {
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    if (id.x < viewPos.x || id.y < viewPos.y || id.x >= viewPos.x + viewSize.x || id.y >= viewPos.y + viewSize.y) {
        Dst[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    float2 rel = float2(srcPos) + (float2(id.xy - viewPos) + 0.5) * (float2(srcCropSize) / float2(viewSize)) - 0.5;
    int2 base = int2(floor(rel));
    float2 f = rel - float2(base);
    int2 maxIdx = int2(srcSize) - 1;

    float wx[6], wy[6];
    float swx = 0, swy = 0;
    [unroll] for (int i = 0; i < 6; i++) {
        float o = float(i - 2);
        wx[i] = lanczos3(o - f.x); swx += wx[i];
        wy[i] = lanczos3(o - f.y); swy += wy[i];
    }
    float invWx = swx > 1e-5 ? 1.0 / swx : 1.0;
    float invWy = swy > 1e-5 ? 1.0 / swy : 1.0;

    float3 sum = 0;
    [unroll] for (int y = 0; y < 6; y++) {
        int sy = clamp(base.y + y - 2, 0, maxIdx.y);
        float3 row = 0;
        [unroll] for (int x = 0; x < 6; x++) {
            int sx = clamp(base.x + x - 2, 0, maxIdx.x);
            float3 s = Src.Load(int3(sx, sy, 0)).rgb;
            if (isHdr) s = sanitizeFinite(s, 125.0);
            row += s * wx[x];
        }
        sum += row * (wy[y] * invWx);
    }
    // Antianillo ligero: limita el sobreimpulso al rango 2x2 local.
    int2 c0 = clamp(base, 0, maxIdx);
    int2 c1 = clamp(base + int2(1, 1), 0, maxIdx);
    float3 a = Src.Load(int3(c0.x, c0.y, 0)).rgb;
    float3 b = Src.Load(int3(c1.x, c0.y, 0)).rgb;
    float3 c = Src.Load(int3(c0.x, c1.y, 0)).rgb;
    float3 d = Src.Load(int3(c1.x, c1.y, 0)).rgb;
    if (isHdr) {
        a = sanitizeFinite(a, 125.0);
        b = sanitizeFinite(b, 125.0);
        c = sanitizeFinite(c, 125.0);
        d = sanitizeFinite(d, 125.0);
    }
    float3 lo = min(min(a, b), min(c, d));
    float3 hi = max(max(a, b), max(c, d));
    float3 margin = (hi - lo) * 0.15;
    float3 col = clamp(sum * invWy, lo - margin, hi + margin);
    Dst[id.xy] = float4(clampColor(col), 1);
}

// Pase Anime (2D/cel-shading): Catmull-Rom + bilateral ligero en zonas planas + refinamiento de líneas guiado por gradiente con clamping local 3x3.
[numthreads(8, 8, 1)] void ScaleAnime(uint3 id : SV_DispatchThreadID) {
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    if (id.x < viewPos.x || id.y < viewPos.y || id.x >= viewPos.x + viewSize.x || id.y >= viewPos.y + viewSize.y) {
        Dst[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    float2 rel = float2(srcPos) + (float2(id.xy - viewPos) + 0.5) * (float2(srcCropSize) / float2(viewSize)) - 0.5;
    int2 base = int2(floor(rel));
    float2 f = rel - float2(base);
    int2 maxIdx = int2(srcSize) - 1;

    // 1. Reconstrucción Catmull-Rom 4x4 en espacio perceptual encAnime.
    float wx[4], wy[4];
    [unroll] for (int i = 0; i < 4; i++) {
        float o = float(i - 1);
        wx[i] = catmullW(o - f.x);
        wy[i] = catmullW(o - f.y);
    }
    float3 col = 0;
    float3 c00 = 0, c10 = 0, c01 = 0, c11 = 0;
    [unroll] for (int y = 0; y < 4; y++) {
        int sy = clamp(base.y + y - 1, 0, maxIdx.y);
        float3 row = 0;
        [unroll] for (int x = 0; x < 4; x++) {
            int sx = clamp(base.x + x - 1, 0, maxIdx.x);
            float3 s = encAnime(Src.Load(int3(sx, sy, 0)).rgb);
            row += s * wx[x];
            if (x == 1 && y == 1) c00 = s;
            if (x == 2 && y == 1) c10 = s;
            if (x == 1 && y == 2) c01 = s;
            if (x == 2 && y == 2) c11 = s;
        }
        col += row * wy[y];
    }
    float3 lo2 = min(min(c00, c10), min(c01, c11));
    float3 hi2 = max(max(c00, c10), max(c01, c11));
    float3 margin2 = (hi2 - lo2) * 0.06;
    col = clamp(col, lo2 - margin2, hi2 + margin2);

    // 2. Vecindad 3x3 alrededor del texel más cercano: Sobel + envolvente [min3, max3] + bilateral ligero en plano.
    int2 pNear = clamp(int2(floor(rel + 0.5)), 0, maxIdx);
    float3 n3[9];
    float y3[9];
    float3 min3 = 1e9;
    float3 max3 = -1e9;
    [unroll] for (int dy = -1; dy <= 1; dy++) {
        [unroll] for (int dx = -1; dx <= 1; dx++) {
            int idx = (dy + 1) * 3 + (dx + 1);
            float3 s = encAnime(Src.Load(int3(clamp(pNear + int2(dx, dy), 0, maxIdx), 0)).rgb);
            n3[idx] = s;
            y3[idx] = lumaAnime(s);
            min3 = min(min3, s);
            max3 = max(max3, s);
        }
    }

    float gx = ((y3[2] + 2.0 * y3[5] + y3[8]) - (y3[0] + 2.0 * y3[3] + y3[6])) * 0.25;
    float gy = ((y3[6] + 2.0 * y3[7] + y3[8]) - (y3[0] + 2.0 * y3[1] + y3[2])) * 0.25;
    float mag = length(float2(gx, gy));

    // Bilateral ligero solo en zonas muy planas (reduce banding de cel-shading sin tocar trazos).
    float flatWeight = (1.0 - smoothstep(0.035, 0.14, mag)) * 0.35;
    if (flatWeight > 1e-4) {
        static const float spW[9] = { 1.0, 2.0, 1.0, 2.0, 4.0, 2.0, 1.0, 2.0, 1.0 };
        const float invTwoSigma2 = 1.0 / (2.0 * 0.028 * 0.028);
        float3 acc = 0;
        float wSum = 0;
        [unroll] for (int i = 0; i < 9; i++) {
            float3 d = n3[i] - col;
            float w = spW[i] * exp(-dot(d, d) * invTwoSigma2);
            acc += n3[i] * w;
            wSum += w;
        }
        col = lerp(col, acc / max(wSum, 1e-5), flatWeight);
    }

    // 3. Refinamiento de líneas 2D/Anime guiado por gradiente con clamping estricto 3x3 (0 halos/ringing).
    float edgeMask = smoothstep(0.06, 0.26, mag);
    if (edgeMask > 1e-4) {
        float2 normal = float2(gx, gy) / max(mag, 1e-4);
        float2 stepP = normal * 0.45;
        float3 cPos = sampleBilinEnc(rel + stepP, maxIdx);
        float3 cNeg = sampleBilinEnc(rel - stepP, maxIdx);

        float yCol = lumaAnime(col);
        float yPos = lumaAnime(cPos);
        float yNeg = lumaAnime(cNeg);
        float3 cDark  = (yPos < yNeg) ? cPos : cNeg;
        float3 cLight = (yPos < yNeg) ? cNeg : cPos;
        float yDark  = min(yPos, yNeg);
        float yLight = max(yPos, yNeg);
        float span = yLight - yDark;

        if (span > 0.025) {
            float relY = saturate((yCol - yDark) / span);
            float strength = edgeMask * smoothstep(0.03, 0.18, span);
            float pushLight = smoothstep(0.52, 0.88, relY) * (1.0 - relY) * 0.65;
            float pushDark  = smoothstep(0.48, 0.12, relY) * relY * 0.55;
            float3 refined = col;
            refined = lerp(refined, cLight, clamp(pushLight * strength, 0.0, 0.40));
            refined = lerp(refined, cDark,  clamp(pushDark  * strength, 0.0, 0.35));

            float yAvg = 0.5 * (yPos + yNeg);
            float valley = smoothstep(0.02, 0.16, yAvg - yCol) * strength;
            float valleyScale = isHdr ? (1.0 - smoothstep(1.0, 2.0, max(yCol, yDark))) : 1.0;
            refined -= valley * 0.06 * min(span, 1.0) * valleyScale;

            col = clamp(refined, min3, max3);
        } else {
            col = clamp(col, min3, max3);
        }
    }

    Dst[id.xy] = float4(decAnime(col), 1);
}

// Pase 2: nitidez adaptativa de contraste (estilo RCAS, sin ringing ni desbordamientos HDR).
[numthreads(8, 8, 1)] void ScaleRcas(uint3 id : SV_DispatchThreadID) {
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    if (id.x < viewPos.x || id.y < viewPos.y || id.x >= viewPos.x + viewSize.x || id.y >= viewPos.y + viewSize.y) {
        Dst[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    int2 p = int2(id.xy);
    int2 loP = int2(viewPos);
    int2 hiP = int2(viewPos + viewSize) - 1;
    float3 b = Src.Load(int3(clamp(p + int2(0, -1), loP, hiP), 0)).rgb;
    float3 d = Src.Load(int3(clamp(p + int2(-1, 0), loP, hiP), 0)).rgb;
    float3 e = Src.Load(int3(p, 0)).rgb;
    float3 f = Src.Load(int3(clamp(p + int2(1, 0), loP, hiP), 0)).rgb;
    float3 h = Src.Load(int3(clamp(p + int2(0, 1), loP, hiP), 0)).rgb;
    if (isHdr) {
        b = sanitizeFinite(b, 125.0);
        d = sanitizeFinite(d, 125.0);
        e = sanitizeFinite(e, 125.0);
        f = sanitizeFinite(f, 125.0);
        h = sanitizeFinite(h, 125.0);
    }

    float3 mn = min(min(b, d), min(f, h));
    float3 mx = max(max(b, d), max(f, h));
    float3 mn2 = min(mn, e);
    float3 mx2 = max(mx, e);

    // Límite seguro de peso negativo (evita invertir contraste o disparar brillo).
    float3 hiDen = max(mx2, 1e-5);
    float3 rHi = (1.0 - mx2) / (4.0 * hiDen);
    float3 rLo = mn2 / (4.0 * hiDen);
    float3 lim;
    if (isHdr) {
        float3 rHiHdr = (125.0 - mx2) / (4.0 * hiDen);
        lim = max(min(rHiHdr, rLo), 0.0);
    } else {
        lim = max(min(rHi, rLo), 0.0);
    }
    float amp = min(min(lim.r, lim.g), lim.b);
    if (isHdr) {
        // Atenúa el peso negativo alrededor de especulares >203..1000+ nits para evitar halos oscuros.
        float peak = max(mx2.r, max(mx2.g, mx2.b));
        amp /= (1.0 + max(peak - 2.5375, 0.0) * 0.25);
    }
    float k = -min(amp, 0.125) * saturate(sharp);
    float3 r = (e + (b + d + f + h) * k) / (1.0 + 4.0 * k);
    Dst[id.xy] = float4(clampColor(r), 1);
}

// Pase entero (pixel art): factor entero exacto k (mantener) o nearest con FG_ASPECT (llenar / estirar).
[numthreads(8, 8, 1)] void ScaleInteger(uint3 id : SV_DispatchThreadID) {
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    if (id.x < viewPos.x || id.y < viewPos.y || id.x >= viewPos.x + viewSize.x || id.y >= viewPos.y + viewSize.y) {
        Dst[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    uint2 sp;
    if (aspectMode == 0u) {
        uint k = max(1u, intFactor);
        sp = min(srcPos + (id.xy - viewPos) / k, srcSize - 1u);
    } else {
        float2 rel = float2(srcPos) + (float2(id.xy - viewPos) + 0.5) * (float2(srcCropSize) / float2(viewSize));
        sp = min(uint2(max(rel, 0.0)), srcSize - 1u);
    }
    float3 col = Src.Load(int3(sp, 0)).rgb;
    Dst[id.xy] = float4(clampColor(col), 1);
}
)HLSL";

class FastScaler {
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Consts {
        UINT srcW, srcH;
        UINT dstW, dstH;
        UINT viewX, viewY;
        UINT viewW, viewH;
        UINT srcX, srcY;
        UINT srcCropW, srcCropH;
        float sharp;
        UINT isHdr;
        UINT intFactor;
        UINT aspectMode;
    };
    static_assert(sizeof(Consts) == 64, "ScaleC must be 16-byte aligned");

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> csScale, csAnime, csRcas, csInteger;
    Com<ID3D11Buffer> cb;
    Com<ID3D11Texture2D> interTex, midTex;
    Com<ID3D11ShaderResourceView> interSrv, midSrv;
    Com<ID3D11UnorderedAccessView> interUav, midUav;
    Consts c{};
    bool ready = false;
    bool rcasOnly = false;
    bool integerMode = false;
    bool animeMode = false;
    bool compiledHdr = false;

    HRESULT compileShader(const char* entry, bool hdr, Com<ID3D11ComputeShader>& out) {
        const D3D_SHADER_MACRO macros[] = {
            { hdr ? "FG_SCALE_HDR" : "FG_SCALE_SDR", "1" },
            { nullptr, nullptr }
        };
        Com<ID3DBlob> code, err;
        HRESULT hr = D3DCompile(FG_SCALE_HLSL, sizeof(FG_SCALE_HLSL) - 1, "scaler.hlsl", macros, nullptr, entry, "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
        if (FAILED(hr)) { if (err) OutputDebugStringA((const char*)err->GetBufferPointer()); return hr; }
        return dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out);
    }

    void resetShadersIfHdrChanged(bool hdr) {
        if (compiledHdr != hdr) {
            csScale.Reset();
            csAnime.Reset();
            csRcas.Reset();
            csInteger.Reset();
            compiledHdr = hdr;
        }
    }

    HRESULT compileRcas(bool hdr) {
        resetShadersIfHdrChanged(hdr);
        if (csRcas) return S_OK;
        return compileShader("ScaleRcas", hdr, csRcas);
    }

    HRESULT makeTex(UINT w, UINT h, DXGI_FORMAT fmt, Com<ID3D11Texture2D>& t, Com<ID3D11ShaderResourceView>& s, Com<ID3D11UnorderedAccessView>& u) {
        CD3D11_TEXTURE2D_DESC d(fmt, w, h, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
        FG_TRY(dev->CreateTexture2D(&d, nullptr, &t));
        FG_TRY(dev->CreateShaderResourceView(t.Get(), nullptr, &s));
        return dev->CreateUnorderedAccessView(t.Get(), nullptr, &u);
    }

    void dispatch(ID3D11ComputeShader* cs, ID3D11ShaderResourceView* inSrv, ID3D11UnorderedAccessView* outUav) {
        ID3D11ShaderResourceView* noSrv = nullptr;
        ID3D11UnorderedAccessView* noUav = nullptr;
        ctx->CSSetShaderResources(0, 1, &noSrv);
        ctx->CSSetUnorderedAccessViews(0, 1, &outUav, nullptr);
        ctx->CSSetShaderResources(0, 1, &inSrv);
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
        ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->CSSetShader(cs, nullptr, 0);
        ctx->Dispatch((c.dstW + 7) / 8, (c.dstH + 7) / 8, 1);
        ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
        ctx->CSSetShaderResources(0, 1, &noSrv);
    }

    static void computeAspectRect(UINT srcW, UINT srcH, UINT dstW, UINT dstH, int aspect, bool isInteger,
                                  UINT& outViewX, UINT& outViewY, UINT& outViewW, UINT& outViewH,
                                  UINT& outSrcX, UINT& outSrcY, UINT& outSrcCropW, UINT& outSrcCropH,
                                  UINT& outK) {
        const int mode = (std::clamp)(aspect, 0, 2);
        outK = 1u;
        if (isInteger && mode == 0) {
            const UINT k = (std::max)(1u, (std::min)(dstW / srcW, dstH / srcH));
            outK = k;
            outViewW = (std::min)(dstW, srcW * k);
            outViewH = (std::min)(dstH, srcH * k);
            outViewX = (dstW - outViewW) / 2u;
            outViewY = (dstH - outViewH) / 2u;
            outSrcX = 0u; outSrcY = 0u;
            outSrcCropW = srcW; outSrcCropH = srcH;
            return;
        }
        if (mode == 0) {
            const double fit = (std::min)((double)dstW / (double)srcW, (double)dstH / (double)srcH);
            const UINT rw = (UINT)(std::max)(1L, std::lround(srcW * fit));
            const UINT rh = (UINT)(std::max)(1L, std::lround(srcH * fit));
            outViewW = (std::min)(dstW, rw);
            outViewH = (std::min)(dstH, rh);
            outViewX = (dstW - outViewW) / 2u;
            outViewY = (dstH - outViewH) / 2u;
            outSrcX = 0u; outSrcY = 0u;
            outSrcCropW = srcW; outSrcCropH = srcH;
        } else if (mode == 1) {
            const double fit = (std::max)((double)dstW / (double)srcW, (double)dstH / (double)srcH);
            if (isInteger) outK = (std::max)(1u, (UINT)std::floor(fit + 1e-6));
            outViewX = 0u; outViewY = 0u;
            outViewW = dstW; outViewH = dstH;
            const UINT cw = (UINT)(std::max)(1L, std::lround((double)dstW / fit));
            const UINT ch = (UINT)(std::max)(1L, std::lround((double)dstH / fit));
            outSrcCropW = (std::clamp)(cw, 1u, srcW);
            outSrcCropH = (std::clamp)(ch, 1u, srcH);
            outSrcX = (srcW - outSrcCropW) / 2u;
            outSrcY = (srcH - outSrcCropH) / 2u;
        } else {
            if (isInteger) outK = (std::max)(1u, (std::min)(dstW / srcW, dstH / srcH));
            outViewX = 0u; outViewY = 0u;
            outViewW = dstW; outViewH = dstH;
            outSrcX = 0u; outSrcY = 0u;
            outSrcCropW = srcW; outSrcCropH = srcH;
        }
    }

public:
    static bool computeIntegerRect(UINT srcW, UINT srcH, UINT dstW, UINT dstH,
                                   UINT& outK, UINT& outViewX, UINT& outViewY, UINT& outViewW, UINT& outViewH) {
        if (srcW == 0 || srcH == 0 || dstW < srcW || dstH < srcH) return false;
        const UINT k = (std::min)(dstW / srcW, dstH / srcH);
        if (k < 1u) return false;
        outK = k;
        outViewW = srcW * k;
        outViewH = srcH * k;
        outViewX = (dstW - outViewW) / 2u;
        outViewY = (dstH - outViewH) / 2u;
        return true;
    }

    void reset() {
        ready = false;
        rcasOnly = false;
        integerMode = false;
        animeMode = false;
        interUav.Reset(); interSrv.Reset(); interTex.Reset();
        midUav.Reset(); midSrv.Reset(); midTex.Reset();
    }

    bool isReady() const { return ready; }
    bool isRcasOnly() const { return ready && rcasOnly; }
    bool isInteger() const { return ready && integerMode; }
    bool isAnime() const { return ready && animeMode; }
    UINT outW() const { return c.dstW; }
    UINT outH() const { return c.dstH; }
    ID3D11UnorderedAccessView* inputUav() const { return interUav.Get(); }

    void setSharpness(float sharpness) {
        c.sharp = (std::clamp)(sharpness, 0.0f, 1.0f);
    }

    HRESULT initInteger(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr, int aspect = 0) {
        const int mode = (std::clamp)(aspect, 0, 2);
        UINT k = 1, vx = 0, vy = 0, vw = 0, vh = 0, sx = 0, sy = 0, scw = srcW, sch = srcH;
        if (!device || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0)
            return E_INVALIDARG;
        if (mode == 0) {
            if (!computeIntegerRect(srcW, srcH, dstW, dstH, k, vx, vy, vw, vh))
                return E_INVALIDARG;
        } else {
            computeAspectRect(srcW, srcH, dstW, dstH, mode, true, vx, vy, vw, vh, sx, sy, scw, sch, k);
        }
        reset();
        dev = device;
        dev->GetImmediateContext(&ctx);
        resetShadersIfHdrChanged(hdr);
        if (!csInteger) {
            FG_TRY(compileShader("ScaleInteger", hdr, csInteger));
        }
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }

        c.srcW = srcW; c.srcH = srcH;
        c.dstW = dstW; c.dstH = dstH;
        c.viewX = vx;  c.viewY = vy;
        c.viewW = vw;  c.viewH = vh;
        c.srcX = sx;   c.srcY = sy;
        c.srcCropW = scw; c.srcCropH = sch;
        c.sharp = 0.0f;
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = k;
        c.aspectMode = (UINT)mode;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex, interSrv, interUav));
        rcasOnly = false;
        integerMode = true;
        animeMode = false;
        ready = true;
        return S_OK;
    }

    HRESULT initRcas(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT fmt, bool hdr, float sharpness) {
        if (!device || w == 0 || h == 0) return E_INVALIDARG;
        reset();
        dev = device;
        dev->GetImmediateContext(&ctx);
        FG_TRY(compileRcas(hdr));
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }

        c.srcW = w; c.srcH = h;
        c.dstW = w; c.dstH = h;
        c.viewX = 0; c.viewY = 0;
        c.viewW = w; c.viewH = h;
        c.srcX = 0; c.srcY = 0;
        c.srcCropW = w; c.srcCropH = h;
        c.sharp = (std::clamp)(sharpness, 0.0f, 1.0f);
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = 1u;
        c.aspectMode = 0u;

        FG_TRY(makeTex(w, h, fmt, interTex, interSrv, interUav));
        rcasOnly = true;
        integerMode = false;
        animeMode = false;
        ready = true;
        return S_OK;
    }

    HRESULT init(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr, float sharpness = 0.85f, int aspect = 0) {
        if (!device || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) return E_INVALIDARG;
        if (srcW == dstW && srcH == dstH) {
            return initRcas(device, srcW, srcH, fmt, hdr, sharpness);
        }
        reset();
        dev = device;
        dev->GetImmediateContext(&ctx);
        FG_TRY(compileRcas(hdr));
        if (!csScale) {
            FG_TRY(compileShader("ScaleLanczos", hdr, csScale));
        }
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }

        const int mode = (std::clamp)(aspect, 0, 2);
        UINT vx = 0, vy = 0, vw = 0, vh = 0, sx = 0, sy = 0, scw = srcW, sch = srcH, k = 1;
        computeAspectRect(srcW, srcH, dstW, dstH, mode, false, vx, vy, vw, vh, sx, sy, scw, sch, k);

        c.srcW = srcW; c.srcH = srcH;
        c.dstW = dstW; c.dstH = dstH;
        c.viewX = vx;  c.viewY = vy;
        c.viewW = vw;  c.viewH = vh;
        c.srcX = sx;   c.srcY = sy;
        c.srcCropW = scw; c.srcCropH = sch;
        c.sharp = (std::clamp)(sharpness, 0.0f, 1.0f);
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = 1u;
        c.aspectMode = (UINT)mode;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex, interSrv, interUav));
        FG_TRY(makeTex(dstW, dstH, fmt, midTex, midSrv, midUav));
        rcasOnly = false;
        integerMode = false;
        animeMode = false;
        ready = true;
        return S_OK;
    }

    HRESULT initAnime(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr, float sharpness = 0.35f, int aspect = 0) {
        if (!device || srcW == 0 || srcH == 0 || dstW == 0 || dstH == 0) return E_INVALIDARG;
        reset();
        dev = device;
        dev->GetImmediateContext(&ctx);
        FG_TRY(compileRcas(hdr));
        if (!csAnime) {
            FG_TRY(compileShader("ScaleAnime", hdr, csAnime));
        }
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }

        const int mode = (std::clamp)(aspect, 0, 2);
        UINT vx = 0, vy = 0, vw = 0, vh = 0, sx = 0, sy = 0, scw = srcW, sch = srcH, k = 1;
        computeAspectRect(srcW, srcH, dstW, dstH, mode, false, vx, vy, vw, vh, sx, sy, scw, sch, k);

        c.srcW = srcW; c.srcH = srcH;
        c.dstW = dstW; c.dstH = dstH;
        c.viewX = vx;  c.viewY = vy;
        c.viewW = vw;  c.viewH = vh;
        c.srcX = sx;   c.srcY = sy;
        c.srcCropW = scw; c.srcCropH = sch;
        c.sharp = (std::clamp)(sharpness, 0.0f, 1.0f);
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = 1u;
        c.aspectMode = (UINT)mode;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex, interSrv, interUav));
        FG_TRY(makeTex(dstW, dstH, fmt, midTex, midSrv, midUav));
        rcasOnly = false;
        integerMode = false;
        animeMode = true;
        ready = true;
        return S_OK;
    }

    // Reutiliza interTex (donde Interpolator::render escribió) y escribe el resultado en backbufferUav.
    void apply(ID3D11UnorderedAccessView* backbufferUav) {
        if (!ready) return;
        if (integerMode) {
            dispatch(csInteger.Get(), interSrv.Get(), backbufferUav);
        } else if (rcasOnly) {
            dispatch(csRcas.Get(), interSrv.Get(), backbufferUav);
        } else if (animeMode) {
            if (c.sharp > 0.01f) {
                dispatch(csAnime.Get(), interSrv.Get(), midUav.Get());
                dispatch(csRcas.Get(), midSrv.Get(), backbufferUav);
            } else {
                dispatch(csAnime.Get(), interSrv.Get(), backbufferUav);
            }
        } else {
            dispatch(csScale.Get(), interSrv.Get(), midUav.Get());
            dispatch(csRcas.Get(), midSrv.Get(), backbufferUav);
        }
    }
};
