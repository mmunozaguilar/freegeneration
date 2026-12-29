// Escalado rápido en D3D11 compute (cs_5_0) para Windows: Lanczos3 + RCAS con letterbox.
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
    float sharp;     // 0 = suave, 1 = nítido (RCAS típico ~0.75-1.0)
    uint  isHdr;     // 0 = SDR [0,1], 1 = scRGB lineal (no recorta >1)
    uint  intFactor; // factor entero k >= 1 para ScaleInteger
    uint  pad;
};
Texture2D<float4> Src : register(t0);
#ifdef FG_SCALE_HDR
RWTexture2D<float4> Dst : register(u0);
#else
RWTexture2D<unorm float4> Dst : register(u0);
#endif

float3 clampColor(float3 c) {
    return isHdr ? c : saturate(c);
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
    float2 rel = (float2(id.xy - viewPos) + 0.5) * (float2(srcSize) / float2(viewSize)) - 0.5;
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
            row += Src.Load(int3(sx, sy, 0)).rgb * wx[x];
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
    float3 lo = min(min(a, b), min(c, d));
    float3 hi = max(max(a, b), max(c, d));
    float3 margin = (hi - lo) * 0.15;
    float3 col = clamp(sum * invWy, lo - margin, hi + margin);
    Dst[id.xy] = float4(clampColor(col), 1);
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

    float3 mn = min(min(b, d), min(f, h));
    float3 mx = max(max(b, d), max(f, h));
    float3 mn2 = min(mn, e);
    float3 mx2 = max(mx, e);

    // Límite seguro de peso negativo (evita invertir contraste o disparar brillo).
    float3 hiDen = max(mx2, 1e-5);
    float3 rHi = (1.0 - mx2) / (4.0 * hiDen);
    float3 rLo = mn2 / (4.0 * hiDen);
    float3 lim = isHdr ? max(rLo, 0.0) : max(min(rHi, rLo), 0.0);
    float amp = min(min(lim.r, lim.g), lim.b);
    float k = -min(amp, 0.125) * saturate(sharp);
    float3 r = (e + (b + d + f + h) * k) / (1.0 + 4.0 * k);
    Dst[id.xy] = float4(clampColor(r), 1);
}

// Pase entero (pixel art): factor entero exacto k sin difuminar (point/nearest) y centrado con barras negras.
[numthreads(8, 8, 1)] void ScaleInteger(uint3 id : SV_DispatchThreadID) {
    if (id.x >= dstSize.x || id.y >= dstSize.y) return;
    if (id.x < viewPos.x || id.y < viewPos.y || id.x >= viewPos.x + viewSize.x || id.y >= viewPos.y + viewSize.y) {
        Dst[id.xy] = float4(0, 0, 0, 1);
        return;
    }
    uint k = max(1u, intFactor);
    uint2 sp = min((id.xy - viewPos) / k, srcSize - 1u);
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
        float sharp;
        UINT isHdr;
        UINT intFactor;
        UINT pad;
    };

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> csScale, csRcas, csInteger;
    Com<ID3D11Buffer> cb;
    Com<ID3D11Texture2D> interTex, midTex;
    Com<ID3D11ShaderResourceView> interSrv, midSrv;
    Com<ID3D11UnorderedAccessView> interUav, midUav;
    Consts c{};
    bool ready = false;
    bool rcasOnly = false;
    bool integerMode = false;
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

public:
    static bool computeIntegerRect(UINT srcW, UINT srcH, UINT dstW, UINT dstH,
                                   UINT& outK, UINT& outViewX, UINT& outViewY, UINT& outViewW, UINT& outViewH) {
        if (srcW == 0 || srcH == 0 || dstW < srcW || dstH < srcH) return false;
        const UINT k = std::min(dstW / srcW, dstH / srcH);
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
        interUav.Reset(); interSrv.Reset(); interTex.Reset();
        midUav.Reset(); midSrv.Reset(); midTex.Reset();
    }

    bool isReady() const { return ready; }
    bool isRcasOnly() const { return ready && rcasOnly; }
    bool isInteger() const { return ready && integerMode; }
    UINT outW() const { return c.dstW; }
    UINT outH() const { return c.dstH; }
    ID3D11UnorderedAccessView* inputUav() const { return interUav.Get(); }

    void setSharpness(float sharpness) {
        c.sharp = std::clamp(sharpness, 0.0f, 1.0f);
    }

    HRESULT initInteger(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr) {
        UINT k = 1, vx = 0, vy = 0, vw = 0, vh = 0;
        if (!device || !computeIntegerRect(srcW, srcH, dstW, dstH, k, vx, vy, vw, vh))
            return E_INVALIDARG;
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
        c.sharp = 0.0f;
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = k;
        c.pad = 0;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex, interSrv, interUav));
        rcasOnly = false;
        integerMode = true;
        ready = true;
        return S_OK;
    }

    HRESULT initRcas(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT fmt, bool hdr, float sharpness) {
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
        c.sharp = std::clamp(sharpness, 0.0f, 1.0f);
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = 1u;
        c.pad = 0;

        FG_TRY(makeTex(w, h, fmt, interTex, interSrv, interUav));
        rcasOnly = true;
        integerMode = false;
        ready = true;
        return S_OK;
    }

    HRESULT init(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr, float sharpness = 0.85f) {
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

        const double fit = std::min((double)dstW / (double)srcW, (double)dstH / (double)srcH);
        const UINT vw = std::min<UINT>(dstW, std::max<UINT>(1, (UINT)std::lround(srcW * fit)));
        const UINT vh = std::min<UINT>(dstH, std::max<UINT>(1, (UINT)std::lround(srcH * fit)));
        c.srcW = srcW; c.srcH = srcH;
        c.dstW = dstW; c.dstH = dstH;
        c.viewW = vw; c.viewH = vh;
        c.viewX = (dstW - vw) / 2;
        c.viewY = (dstH - vh) / 2;
        c.sharp = std::clamp(sharpness, 0.0f, 1.0f);
        c.isHdr = hdr ? 1u : 0u;
        c.intFactor = 1u;
        c.pad = 0;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex, interSrv, interUav));
        FG_TRY(makeTex(dstW, dstH, fmt, midTex, midSrv, midUav));
        rcasOnly = false;
        integerMode = false;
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
        } else {
            dispatch(csScale.Get(), interSrv.Get(), midUav.Get());
            dispatch(csRcas.Get(), midSrv.Get(), backbufferUav);
        }
    }
};
