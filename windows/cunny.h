// Escalado de calidad en D3D11 compute (cs_5_0) para Windows: CuNNy 3x12 DS + Lanczos2 separable + Catmull-Rom 5-tap.
// Compatible con SDR (R8G8B8A8_UNORM) y HDR scRGB (R16G16B16A16_FLOAT). Shaders en recurso RT_RCDATA #2 (windows/cunny.hlsl).
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>

#ifndef FG_TRY
#define FG_TRY(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) return hr_; } while (0)
#endif

class CunnyScaler {
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    enum { P_LUMA, P_C0, P_C1, P_C2, P_C3, P_C4, P_UNEH, P_UNEV, PASSES };
    struct Tex { Com<ID3D11Texture2D> t; Com<ID3D11ShaderResourceView> s; Com<ID3D11UnorderedAccessView> u; };
    struct Consts {
        UINT srcW, srcH;
        UINT dstW, dstH;
        UINT viewX, viewY;
        UINT viewW, viewH;
        UINT isHdr;
        UINT pad[3];
    };

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> cs[PASSES];
    Com<ID3D11Buffer> cb;
    Com<ID3D11SamplerState> smp;
    Tex interTex;        // entrada donde Interpolator::render escribe (srcW x srcH)
    Tex out[PASSES - 1]; // 0=luma, 1..4=conv0..3, 5=luma2x, 6=uneH
    Consts c{};
    bool ready = false;
    bool compiledHdr = false;

    HRESULT makeTex(UINT w, UINT h, DXGI_FORMAT fmt, Tex& x) {
        CD3D11_TEXTURE2D_DESC d(fmt, w, h, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
        FG_TRY(dev->CreateTexture2D(&d, nullptr, &x.t));
        FG_TRY(dev->CreateShaderResourceView(x.t.Get(), nullptr, &x.s));
        return dev->CreateUnorderedAccessView(x.t.Get(), nullptr, &x.u);
    }

    void dispatch(int p, ID3D11ShaderResourceView* s0, ID3D11ShaderResourceView* s1, ID3D11UnorderedAccessView* uav, UINT gx, UINT gy) {
        ID3D11ShaderResourceView* none[2] = {};
        ID3D11UnorderedAccessView* noUav = nullptr;
        ID3D11ShaderResourceView* srvs[2] = { s0, s1 };
        ctx->CSSetShaderResources(0, 2, none);
        ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
        ctx->CSSetShaderResources(0, 2, srvs);
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
        ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->CSSetSamplers(0, 1, smp.GetAddressOf());
        ctx->CSSetShader(cs[p].Get(), nullptr, 0);
        ctx->Dispatch((gx + 7) / 8, (gy + 7) / 8, 1);
        ctx->CSSetUnorderedAccessViews(0, 1, &noUav, nullptr);
        ctx->CSSetShaderResources(0, 2, none);
    }

public:
    void reset() {
        ready = false;
        interTex = {};
        for (auto& x : out) x = {};
    }

    bool isReady() const { return ready; }
    ID3D11UnorderedAccessView* inputUav() const { return interTex.u.Get(); }

    HRESULT init(ID3D11Device* device, UINT srcW, UINT srcH, UINT dstW, UINT dstH, DXGI_FORMAT fmt, bool hdr, const char* hlsl, size_t hlslSize) {
        reset();
        if (!hlsl || !hlslSize) return E_INVALIDARG;
        dev = device;
        dev->GetImmediateContext(&ctx);
        const char* entries[PASSES] = { "CunnyLuma", "Cunny0", "Cunny1", "Cunny2", "Cunny3", "Cunny4", "CunnyUneH", "CunnyUneV" };
        if (!cs[0] || compiledHdr != hdr) {
            for (auto& s : cs) s.Reset();
            const D3D_SHADER_MACRO macros[] = {
                { hdr ? "FG_SCALE_HDR" : "FG_SCALE_SDR", "1" },
                { nullptr, nullptr }
            };
            for (int i = 0; i < PASSES; i++) {
                Com<ID3DBlob> code, err;
                HRESULT hr = D3DCompile(hlsl, hlslSize, "cunny.hlsl", macros, nullptr, entries[i], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
                if (FAILED(hr)) { if (err) OutputDebugStringA((const char*)err->GetBufferPointer()); return hr; }
                FG_TRY(dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs[i]));
            }
            compiledHdr = hdr;
        }
        if (!cb) {
            CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
            FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        }
        if (!smp) {
            CD3D11_SAMPLER_DESC sd(D3D11_DEFAULT);
            FG_TRY(dev->CreateSamplerState(&sd, &smp));
        }

        const double fit = std::min((double)dstW / (double)srcW, (double)dstH / (double)srcH);
        const UINT vw = std::min<UINT>(dstW, std::max<UINT>(1, (UINT)std::lround(srcW * fit)));
        const UINT vh = std::min<UINT>(dstH, std::max<UINT>(1, (UINT)std::lround(srcH * fit)));
        c.srcW = srcW; c.srcH = srcH;
        c.dstW = dstW; c.dstH = dstH;
        c.viewW = vw; c.viewH = vh;
        c.viewX = (dstW - vw) / 2;
        c.viewY = (dstH - vh) / 2;
        c.isHdr = hdr ? 1u : 0u;
        c.pad[0] = c.pad[1] = c.pad[2] = 0;

        FG_TRY(makeTex(srcW, srcH, fmt, interTex));
        FG_TRY(makeTex(srcW, srcH, DXGI_FORMAT_R16_FLOAT, out[P_LUMA]));
        FG_TRY(makeTex(3 * srcW, srcH, DXGI_FORMAT_R16G16B16A16_FLOAT, out[P_C0]));
        FG_TRY(makeTex(3 * srcW, srcH, DXGI_FORMAT_R16G16B16A16_FLOAT, out[P_C1]));
        FG_TRY(makeTex(3 * srcW, srcH, DXGI_FORMAT_R16G16B16A16_FLOAT, out[P_C2]));
        FG_TRY(makeTex(3 * srcW, srcH, DXGI_FORMAT_R16G16B16A16_FLOAT, out[P_C3]));
        FG_TRY(makeTex(2 * srcW, 2 * srcH, DXGI_FORMAT_R16_FLOAT, out[P_C4]));
        FG_TRY(makeTex(vw, 2 * srcH, DXGI_FORMAT_R16_FLOAT, out[P_UNEH]));
        ready = true;
        return S_OK;
    }

    void apply(ID3D11UnorderedAccessView* backbufferUav) {
        if (!ready) return;
        dispatch(P_LUMA, interTex.s.Get(), nullptr, out[P_LUMA].u.Get(), c.srcW, c.srcH);
        dispatch(P_C0,   out[P_LUMA].s.Get(), nullptr, out[P_C0].u.Get(), c.srcW, c.srcH);
        dispatch(P_C1,   out[P_C0].s.Get(),   nullptr, out[P_C1].u.Get(), c.srcW, c.srcH);
        dispatch(P_C2,   out[P_C1].s.Get(),   nullptr, out[P_C2].u.Get(), c.srcW, c.srcH);
        dispatch(P_C3,   out[P_C2].s.Get(),   nullptr, out[P_C3].u.Get(), c.srcW, c.srcH);
        dispatch(P_C4,   out[P_C3].s.Get(),   out[P_LUMA].s.Get(), out[P_C4].u.Get(), c.srcW, c.srcH);
        dispatch(P_UNEH, out[P_C4].s.Get(),   nullptr, out[P_UNEH].u.Get(), c.viewW, 2 * c.srcH);
        dispatch(P_UNEV, interTex.s.Get(),    out[P_UNEH].s.Get(), backbufferUav, c.dstW, c.dstH);
    }
};
