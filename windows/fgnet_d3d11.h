// Escaladores 100% MIT para Windows D3D11 (cs_5_0):
//   FGNetD3D11:  red CNN espacial 4 pases + Catmull-Rom 5-tap + Lanczos2 (no-2x) + RCAS.
//   FGTempD3D11: acumulador temporal-espacial reutilizando flowFwd/flowBwd/hudMask de Interpolator + RCAS MIT.
// Compatible con SDR (R8G8B8A8_UNORM / B8G8R8A8_UNORM) y HDR scRGB (R16G16B16A16_FLOAT).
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

namespace fg_up_d3d11 {

template <class T> using Com = Microsoft::WRL::ComPtr<T>;

struct Tex {
    Com<ID3D11Texture2D> t;
    Com<ID3D11ShaderResourceView> s;
    Com<ID3D11UnorderedAccessView> u;
    UINT w = 0, h = 0;
    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;

    void reset() { u.Reset(); s.Reset(); t.Reset(); w = h = 0; fmt = DXGI_FORMAT_UNKNOWN; }
};

inline HRESULT makeTex(ID3D11Device* dev, UINT w, UINT h, DXGI_FORMAT fmt, bool uav, Tex& out) {
    out.reset();
    out.w = w; out.h = h; out.fmt = fmt;
    CD3D11_TEXTURE2D_DESC d(fmt, w, h, 1, 1,
        D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0));
    FG_TRY(dev->CreateTexture2D(&d, nullptr, &out.t));
    FG_TRY(dev->CreateShaderResourceView(out.t.Get(), nullptr, &out.s));
    if (uav) FG_TRY(dev->CreateUnorderedAccessView(out.t.Get(), nullptr, &out.u));
    return S_OK;
}

inline HRESULT compileCS(ID3D11Device* dev, const char* src, size_t len, const char* name,
                         const D3D_SHADER_MACRO* macros, const char* entry, Com<ID3D11ComputeShader>& out) {
    Com<ID3DBlob> code, err;
    HRESULT hr = D3DCompile(src, len, name, macros, nullptr, entry, "cs_5_0",
                            D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr)) {
        if (err) OutputDebugStringA((const char*)err->GetBufferPointer());
        return hr;
    }
    return dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out);
}

inline void computeLetterbox(UINT srcW, UINT srcH, UINT dstW, UINT dstH,
                             UINT& viewX, UINT& viewY, UINT& viewW, UINT& viewH) {
    const double fit = std::min((double)dstW / (double)srcW, (double)dstH / (double)srcH);
    viewW = std::min<UINT>(dstW, std::max<UINT>(1u, (UINT)std::lround(srcW * fit)));
    viewH = std::min<UINT>(dstH, std::max<UINT>(1u, (UINT)std::lround(srcH * fit)));
    viewX = (dstW - viewW) / 2u;
    viewY = (dstH - viewH) / 2u;
}

inline void presentToBack(ID3D11DeviceContext* ctx, ID3D11Texture2D* srcTex,
                          ID3D11Texture2D* dstTex, ID3D11UnorderedAccessView* dstUav,
                          UINT dstW, UINT dstH, UINT viewX, UINT viewY, UINT viewW, UINT viewH) {
    if (!srcTex || !dstTex) return;
    if (viewW == dstW && viewH == dstH) {
        ctx->CopyResource(dstTex, srcTex);
    } else {
        if (dstUav) {
            const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            ctx->ClearUnorderedAccessViewFloat(dstUav, black);
        }
        D3D11_BOX box{ 0, 0, 0, viewW, viewH, 1 };
        ctx->CopySubresourceRegion(dstTex, 0, viewX, viewY, 0, srcTex, 0, &box);
    }
}

} // namespace fg_up_d3d11

class FGNetD3D11 {
    template <class T> using Com = fg_up_d3d11::Com<T>;
    using Tex = fg_up_d3d11::Tex;

    struct CB {
        UINT inW, inH, outW, outH;
        float sharp;
        float pad0, pad1, pad2;
    };

    static constexpr UINT NUM_FEAT = 4;

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> csP1, csP2, csP3, csP4, csDownH, csDownV, csRcas;
    Com<ID3D11Buffer> cb;
    Com<ID3D11SamplerState> smp;

    Tex inTex, featA[NUM_FEAT], featB[NUM_FEAT], y2x, lumH, outBase, outSharp;

    UINT inW_ = 0, inH_ = 0, viewW_ = 0, viewH_ = 0, dstW_ = 0, dstH_ = 0, viewX_ = 0, viewY_ = 0;
    bool exact2x_ = false, hasSharp_ = false, compiledHdr_ = false, compiledExact2x_ = false, ready_ = false;
    float sharp_ = 0.0f;

    void unbind() {
        ID3D11ShaderResourceView* noSrv[5] = {};
        ID3D11UnorderedAccessView* noUav[4] = {};
        ctx->CSSetUnorderedAccessViews(0, 4, noUav, nullptr);
        ctx->CSSetShaderResources(0, 5, noSrv);
    }

    void updateCB() {
        CB c{ inW_, inH_, viewW_, viewH_, sharp_, 0.0f, 0.0f, 0.0f };
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
        ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->CSSetSamplers(0, 1, smp.GetAddressOf());
    }

public:
    void reset() {
        ready_ = false;
        inTex.reset();
        for (UINT i = 0; i < NUM_FEAT; i++) { featA[i].reset(); featB[i].reset(); }
        y2x.reset(); lumH.reset(); outBase.reset(); outSharp.reset();
    }

    bool isReady() const { return ready_; }
    UINT viewW() const { return viewW_; }
    UINT viewH() const { return viewH_; }
    UINT viewX() const { return viewX_; }
    UINT viewY() const { return viewY_; }
    UINT outW() const { return dstW_; }
    UINT outH() const { return dstH_; }
    ID3D11UnorderedAccessView* inputUav() const { return inTex.u.Get(); }
    ID3D11ShaderResourceView* inputSrv() const { return inTex.s.Get(); }
    ID3D11ShaderResourceView* baseSrv() const { return outBase.s.Get(); }
    ID3D11Texture2D* baseTex() const { return outBase.t.Get(); }
    void setSharpness(float s) { sharp_ = std::clamp(s, 0.0f, 1.0f); }

    HRESULT init(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH,
                 DXGI_FORMAT fmt, bool hdr, const char* hlsl, size_t hlslSize, bool withRcas) {
        reset();
        if (!device || !hlsl || !hlslSize || srcW < 16 || srcH < 16 || dstW < srcW || dstH < srcH)
            return E_INVALIDARG;

        dev = device;
        dev->GetImmediateContext(&ctx);
        inW_ = srcW; inH_ = srcH; dstW_ = dstW; dstH_ = dstH;
        fg_up_d3d11::computeLetterbox(srcW, srcH, dstW, dstH, viewX_, viewY_, viewW_, viewH_);
        exact2x_ = (viewW_ == srcW * 2u && viewH_ == srcH * 2u);
        hasSharp_ = withRcas;

        const bool needCompile = !csP1 || !csP4 || compiledHdr_ != hdr || compiledExact2x_ != exact2x_ || (withRcas && !csRcas);
        if (needCompile) {
            csP1.Reset(); csP2.Reset(); csP3.Reset(); csP4.Reset();
            csDownH.Reset(); csDownV.Reset(); csRcas.Reset();
            const D3D_SHADER_MACRO macros[] = {
                { "HDR", hdr ? "2" : "0" },
                { nullptr, nullptr }
            };
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetPass1", csP1));
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetPass2", csP2));
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetPass3", csP3));
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, exact2x_ ? "FGNetPass4_2x" : "FGNetPass4_Y2x", csP4));
            if (!exact2x_) {
                FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetDownH", csDownH));
                FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetDownV", csDownV));
            }
            if (withRcas) {
                FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgnet.hlsl", macros, "FGNetRcas", csRcas));
            }
            compiledHdr_ = hdr;
            compiledExact2x_ = exact2x_;
        }

        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(CB), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }
        if (!smp) {
            CD3D11_SAMPLER_DESC sd(D3D11_DEFAULT);
            sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            FG_TRY(dev->CreateSamplerState(&sd, &smp));
        }

        const DXGI_FORMAT featFmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), inW_, inH_, fmt, true, inTex));
        for (UINT i = 0; i < NUM_FEAT; i++) {
            FG_TRY(fg_up_d3d11::makeTex(dev.Get(), inW_, inH_, featFmt, true, featA[i]));
            FG_TRY(fg_up_d3d11::makeTex(dev.Get(), inW_, inH_, featFmt, true, featB[i]));
        }
        if (!exact2x_) {
            FG_TRY(fg_up_d3d11::makeTex(dev.Get(), inW_ * 2u, inH_ * 2u, DXGI_FORMAT_R16_FLOAT, true, y2x));
            FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, inH_ * 2u, DXGI_FORMAT_R16_FLOAT, true, lumH));
        }
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, viewH_, fmt, true, outBase));
        if (withRcas) {
            FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, viewH_, fmt, true, outSharp));
        }

        ready_ = true;
        return S_OK;
    }

    // Ejecuta los 4 pases CNN (+ DownH/DownV si no es 2x exacto).
    // Devuelve la textura base (outBase) o con RCAS (outSharp) si withRcas && sharp_ > 0.01f.
    ID3D11Texture2D* run(bool applyRcas) {
        if (!ready_) return nullptr;
        const UINT gxIn = (inW_ + 15u) / 16u, gyIn = (inH_ + 15u) / 16u;
        const UINT gxIn8 = (inW_ + 7u) / 8u, gyIn8 = (inH_ + 7u) / 8u;
        const UINT gxOut = (viewW_ + 15u) / 16u, gyOut = (viewH_ + 15u) / 16u;

        updateCB();

        // Pass 1: inTex -> featA[0..3]
        {
            unbind();
            ID3D11ShaderResourceView* s0 = inTex.s.Get();
            ID3D11UnorderedAccessView* u[4] = { featA[0].u.Get(), featA[1].u.Get(), featA[2].u.Get(), featA[3].u.Get() };
            ctx->CSSetShaderResources(0, 1, &s0);
            ctx->CSSetUnorderedAccessViews(0, 4, u, nullptr);
            ctx->CSSetShader(csP1.Get(), nullptr, 0);
            ctx->Dispatch(gxIn, gyIn, 1);
        }
        // Pass 2: featA[0..3] -> featB[0..3] (8x8 + tile LDS 10x10)
        {
            unbind();
            ID3D11ShaderResourceView* s[4] = { featA[0].s.Get(), featA[1].s.Get(), featA[2].s.Get(), featA[3].s.Get() };
            ID3D11UnorderedAccessView* u[4] = { featB[0].u.Get(), featB[1].u.Get(), featB[2].u.Get(), featB[3].u.Get() };
            ctx->CSSetShaderResources(0, 4, s);
            ctx->CSSetUnorderedAccessViews(0, 4, u, nullptr);
            ctx->CSSetShader(csP2.Get(), nullptr, 0);
            ctx->Dispatch(gxIn8, gyIn8, 1);
        }
        // Pass 3: featB[0..3] -> featA[0..3] (8x8 + tile LDS 10x10)
        {
            unbind();
            ID3D11ShaderResourceView* s[4] = { featB[0].s.Get(), featB[1].s.Get(), featB[2].s.Get(), featB[3].s.Get() };
            ID3D11UnorderedAccessView* u[4] = { featA[0].u.Get(), featA[1].u.Get(), featA[2].u.Get(), featA[3].u.Get() };
            ctx->CSSetShaderResources(0, 4, s);
            ctx->CSSetUnorderedAccessViews(0, 4, u, nullptr);
            ctx->CSSetShader(csP3.Get(), nullptr, 0);
            ctx->Dispatch(gxIn8, gyIn8, 1);
        }
        // Pass 4: featA[0..3] + tSrc(t4) -> outBase (2x) o y2x (no-2x)
        {
            unbind();
            ID3D11ShaderResourceView* s[5] = { featA[0].s.Get(), featA[1].s.Get(), featA[2].s.Get(), featA[3].s.Get(), inTex.s.Get() };
            ID3D11UnorderedAccessView* u0 = exact2x_ ? outBase.u.Get() : y2x.u.Get();
            ctx->CSSetShaderResources(0, 5, s);
            ctx->CSSetUnorderedAccessViews(0, 1, &u0, nullptr);
            ctx->CSSetShader(csP4.Get(), nullptr, 0);
            ctx->Dispatch(gxIn, gyIn, 1);
        }
        if (!exact2x_) {
            // DownH: y2x -> lumH
            unbind();
            ID3D11ShaderResourceView* sh = y2x.s.Get();
            ID3D11UnorderedAccessView* uh = lumH.u.Get();
            ctx->CSSetShaderResources(0, 1, &sh);
            ctx->CSSetUnorderedAccessViews(0, 1, &uh, nullptr);
            ctx->CSSetShader(csDownH.Get(), nullptr, 0);
            ctx->Dispatch(gxOut, (inH_ * 2u + 15u) / 16u, 1);

            // DownV: lumH(t0) + inTex(t1) -> outBase
            unbind();
            ID3D11ShaderResourceView* sv[2] = { lumH.s.Get(), inTex.s.Get() };
            ID3D11UnorderedAccessView* uv = outBase.u.Get();
            ctx->CSSetShaderResources(0, 2, sv);
            ctx->CSSetUnorderedAccessViews(0, 1, &uv, nullptr);
            ctx->CSSetShader(csDownV.Get(), nullptr, 0);
            ctx->Dispatch(gxOut, gyOut, 1);
        }
        if (applyRcas && hasSharp_ && sharp_ > 0.01f && csRcas) {
            unbind();
            ID3D11ShaderResourceView* sr = outBase.s.Get();
            ID3D11UnorderedAccessView* ur = outSharp.u.Get();
            ctx->CSSetShaderResources(0, 1, &sr);
            ctx->CSSetUnorderedAccessViews(0, 1, &ur, nullptr);
            ctx->CSSetShader(csRcas.Get(), nullptr, 0);
            ctx->Dispatch(gxOut, gyOut, 1);
            unbind();
            return outSharp.t.Get();
        }
        unbind();
        return outBase.t.Get();
    }

    void present(ID3D11Texture2D* dstTex, ID3D11UnorderedAccessView* dstUav) {
        ID3D11Texture2D* src = run(true);
        if (src) fg_up_d3d11::presentToBack(ctx.Get(), src, dstTex, dstUav, dstW_, dstH_, viewX_, viewY_, viewW_, viewH_);
    }
};

class FGTempD3D11 {
    template <class T> using Com = fg_up_d3d11::Com<T>;
    using Tex = fg_up_d3d11::Tex;

    struct CB {
        float inW, inH;
        float outW, outH;
        float lumaW, lumaH;
        float flowUvScaleX, flowUvScaleY;
        UINT  flags;
        float param0, param1, pad0;
    };

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> csAccum, csRcas;
    Com<ID3D11Buffer> cb;
    Com<ID3D11SamplerState> smp;

    Tex hist[2], rcasOut, dummyFlow, dummyHud;

    UINT inW_ = 0, inH_ = 0, viewW_ = 0, viewH_ = 0, dstW_ = 0, dstH_ = 0, viewX_ = 0, viewY_ = 0;
    UINT lumaW_ = 0, lumaH_ = 0;
    float flowUvScaleX_ = 1.0f, flowUvScaleY_ = 1.0f;
    float alphaMin_ = 0.16f, alphaMax_ = 0.28f;
    bool historyValid_ = false, compiledHdr_ = false, ready_ = false;
    int ping_ = 0;

    void unbind() {
        ID3D11ShaderResourceView* noSrv[6] = {};
        ID3D11UnorderedAccessView* noUav = nullptr;
        ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
        ctx->CSSetShaderResources(0, 6, noSrv);
    }

    void updateCB(const CB& c) {
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
        ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->CSSetSamplers(0, 1, smp.GetAddressOf());
    }

public:
    void reset() {
        ready_ = false;
        historyValid_ = false;
        ping_ = 0;
        hist[0].reset(); hist[1].reset();
        rcasOut.reset(); dummyFlow.reset(); dummyHud.reset();
    }

    void resetHistory() { historyValid_ = false; }
    bool isReady() const { return ready_; }

    HRESULT init(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH,
                 UINT flowLumaW, UINT flowLumaH, DXGI_FORMAT fmt, bool hdr,
                 const char* hlsl, size_t hlslSize) {
        reset();
        if (!device || !hlsl || !hlslSize || srcW < 16 || srcH < 16 || dstW < srcW || dstH < srcH)
            return E_INVALIDARG;

        dev = device;
        dev->GetImmediateContext(&ctx);
        inW_ = srcW; inH_ = srcH; dstW_ = dstW; dstH_ = dstH;
        fg_up_d3d11::computeLetterbox(srcW, srcH, dstW, dstH, viewX_, viewY_, viewW_, viewH_);
        lumaW_ = flowLumaW ? flowLumaW : srcW;
        lumaH_ = flowLumaH ? flowLumaH : srcH;
        const UINT gridW = (lumaW_ + 3u) / 4u, gridH = (lumaH_ + 3u) / 4u;
        flowUvScaleX_ = float(lumaW_) / float(gridW * 4u);
        flowUvScaleY_ = float(lumaH_) / float(gridH * 4u);

        if (!csAccum || !csRcas || compiledHdr_ != hdr) {
            csAccum.Reset(); csRcas.Reset();
            const D3D_SHADER_MACRO macros[] = {
                { "FG_HDR_MODE", hdr ? "2" : "0" },
                { nullptr, nullptr }
            };
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgtemp.hlsl", macros, "TemporalAccum", csAccum));
            FG_TRY(fg_up_d3d11::compileCS(dev.Get(), hlsl, hlslSize, "fgtemp.hlsl", macros, "RcasMit", csRcas));
            compiledHdr_ = hdr;
        }
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(CB), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }
        if (!smp) {
            CD3D11_SAMPLER_DESC sd(D3D11_DEFAULT);
            sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            FG_TRY(dev->CreateSamplerState(&sd, &smp));
        }

        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, viewH_, fmt, true, hist[0]));
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, viewH_, fmt, true, hist[1]));
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), viewW_, viewH_, fmt, true, rcasOut));
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), 1, 1, DXGI_FORMAT_R16G16_FLOAT, true, dummyFlow));
        FG_TRY(fg_up_d3d11::makeTex(dev.Get(), 1, 1, DXGI_FORMAT_R16_FLOAT, true, dummyHud));

        const float z[4] = { 0, 0, 0, 0 };
        ctx->ClearUnorderedAccessViewFloat(hist[0].u.Get(), z);
        ctx->ClearUnorderedAccessViewFloat(hist[1].u.Get(), z);
        ctx->ClearUnorderedAccessViewFloat(dummyFlow.u.Get(), z);
        ctx->ClearUnorderedAccessViewFloat(dummyHud.u.Get(), z);

        historyValid_ = false;
        ping_ = 0;
        ready_ = true;
        return S_OK;
    }

    // En cuadros reales acumula en hist[]; en interpolados solo aplica RCAS MIT sin tocar el historial.
    void present(ID3D11ShaderResourceView* srcLowSrv, ID3D11Texture2D* spatialTex, ID3D11ShaderResourceView* spatialSrv,
                 ID3D11ShaderResourceView* flowFwdSrv, ID3D11ShaderResourceView* flowBwdSrv, ID3D11ShaderResourceView* hudMaskSrv,
                 bool isRealFrame, float sharp, ID3D11Texture2D* dstTex, ID3D11UnorderedAccessView* dstUav) {
        if (!ready_ || !spatialTex || !spatialSrv) return;

        ID3D11Texture2D* curTex = spatialTex;
        ID3D11ShaderResourceView* curSrv = spatialSrv;
        const UINT gx = (viewW_ + 7u) / 8u, gy = (viewH_ + 7u) / 8u;

        if (isRealFrame) {
            const Tex& histPrev = hist[ping_];
            const Tex& histCurr = hist[1 - ping_];
            const bool hasFlow = (flowFwdSrv && flowBwdSrv);
            const bool hasHud = (hudMaskSrv != nullptr);
            const bool doReset = (!historyValid_ || !hasFlow);
            const UINT flags = (doReset ? 1u : 0u) | (hasFlow ? 2u : 0u) | (hasHud ? 4u : 0u);

            CB c{ float(inW_), float(inH_), float(viewW_), float(viewH_),
                  float(lumaW_), float(lumaH_), flowUvScaleX_, flowUvScaleY_,
                  flags, alphaMin_, alphaMax_, 0.0f };
            unbind();
            updateCB(c);
            ID3D11ShaderResourceView* srvs[6] = {
                srcLowSrv,
                spatialSrv,
                histPrev.s.Get(),
                hasFlow ? flowFwdSrv : dummyFlow.s.Get(),
                hasFlow ? flowBwdSrv : dummyFlow.s.Get(),
                hasHud  ? hudMaskSrv : dummyHud.s.Get()
            };
            ID3D11UnorderedAccessView* u0 = histCurr.u.Get();
            ctx->CSSetShaderResources(0, 6, srvs);
            ctx->CSSetUnorderedAccessViews(0, 1, &u0, nullptr);
            ctx->CSSetShader(csAccum.Get(), nullptr, 0);
            ctx->Dispatch(gx, gy, 1);
            unbind();

            historyValid_ = true;
            ping_ = 1 - ping_;
            curTex = histCurr.t.Get();
            curSrv = histCurr.s.Get();
        }

        const float s = std::clamp(sharp, 0.0f, 1.0f);
        if (s > 0.01f) {
            CB c{ float(inW_), float(inH_), float(viewW_), float(viewH_),
                  float(lumaW_), float(lumaH_), flowUvScaleX_, flowUvScaleY_,
                  0u, s, 0.0f, 0.0f };
            unbind();
            updateCB(c);
            ID3D11UnorderedAccessView* u0 = rcasOut.u.Get();
            ctx->CSSetShaderResources(0, 1, &curSrv);
            ctx->CSSetUnorderedAccessViews(0, 1, &u0, nullptr);
            ctx->CSSetShader(csRcas.Get(), nullptr, 0);
            ctx->Dispatch(gx, gy, 1);
            unbind();
            curTex = rcasOut.t.Get();
        }

        fg_up_d3d11::presentToBack(ctx.Get(), curTex, dstTex, dstUav, dstW_, dstH_, viewX_, viewY_, viewW_, viewH_);
    }
};
