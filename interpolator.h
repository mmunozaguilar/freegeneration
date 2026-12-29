// Núcleo: flujo óptico + generación de cuadros en D3D11 compute. No sabe nada de ventanas ni de captura.
#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <utility>
#include <vector>

#define FG_TRY(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) return hr_; } while (0)

class Interpolator {
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    struct Tex { Com<ID3D11Texture2D> t; Com<ID3D11ShaderResourceView> s; Com<ID3D11UnorderedAccessView> u; UINT w = 0, h = 0; };
    struct Level { Tex luma[2], flow[2], tmp; }; // luma[cuadro], flow[sentido]
    struct Consts { float w, h, lw = 0, lh = 0, t = 0, scale = 1; UINT coarsest = 0; float opt = 0; };
    enum { LUMA, DOWN, SEARCH, MEDIAN, CUT, HUD, LAYERS, CONF, RENDER, RENDER2, SHADERS };

    Com<ID3D11Device> dev;
    Com<ID3D11DeviceContext> ctx;
    Com<ID3D11ComputeShader> cs[SHADERS];
    Com<ID3D11Buffer> cb;
    Com<ID3D11SamplerState> smp;
    Tex color[2], hud[2], layers, conf;
    std::vector<Level> lv;
    int cur = 0, history = 0;
    Tex old;        // luma de dos cuadros antes, para detectar cambios de plano
    size_t cut = 0; // nivel del que sale: el más parecido a la rejilla de 64x36

    HRESULT make(Tex& x, UINT w, UINT h, DXGI_FORMAT f, bool uav) {
        x.w = w; x.h = h;
        CD3D11_TEXTURE2D_DESC d(f, w, h, 1, 1, D3D11_BIND_SHADER_RESOURCE | (uav ? D3D11_BIND_UNORDERED_ACCESS : 0));
        FG_TRY(dev->CreateTexture2D(&d, nullptr, &x.t));
        FG_TRY(dev->CreateShaderResourceView(x.t.Get(), nullptr, &x.s));
        return uav ? dev->CreateUnorderedAccessView(x.t.Get(), nullptr, &x.u) : S_OK;
    }

    void run(int shader, ID3D11UnorderedAccessView* out, Consts c, std::initializer_list<ID3D11ShaderResourceView*> in, ID3D11UnorderedAccessView* out2 = nullptr) {
        ID3D11ShaderResourceView* none[7] = {};
        ID3D11UnorderedAccessView* uavs[2] = { out, out2 };
        ID3D11UnorderedAccessView* noUavs[2] = {};
        UINT uavCount = out2 ? 2u : 1u;
        ctx->CSSetShaderResources(0, 7, none); // antes de escribir en una textura que se acaba de leer
        ctx->CSSetUnorderedAccessViews(0, uavCount, uavs, nullptr);
        ctx->CSSetShaderResources(0, (UINT)in.size(), in.begin());
        ctx->UpdateSubresource(cb.Get(), 0, nullptr, &c, 0, 0);
        ctx->CSSetConstantBuffers(0, 1, cb.GetAddressOf());
        ctx->CSSetSamplers(0, 1, smp.GetAddressOf());
        ctx->CSSetShader(cs[shader].Get(), nullptr, 0);
        ctx->Dispatch(((UINT)c.w + 7) / 8, ((UINT)c.h + 7) / 8, 1);
        ctx->CSSetUnorderedAccessViews(0, uavCount, noUavs, nullptr);
    }

    Consts full(float t, float opt) const { return { (float)color[0].w, (float)color[0].h, (float)lv[0].luma[0].w, (float)lv[0].luma[0].h, t, 1, 0, opt }; }

    void search(Level& l, int dir, ID3D11ShaderResourceView* from, float scale, bool coarsest) {
        Consts c{ (float)l.tmp.w, (float)l.tmp.h, (float)l.luma[0].w, (float)l.luma[0].h, (!coarsest && scale > 1) ? (dir ? 1.0f : -1.0f) : 0.0f, scale, coarsest, (float)perf };
        int a = dir ? cur : 1 - cur; // sentido 0: anterior -> nuevo; 1: nuevo -> anterior
        run(SEARCH, l.tmp.u.Get(), c, { l.luma[a].s.Get(), l.luma[1 - a].s.Get(), from, l.flow[1].s.Get() });
        run(MEDIAN, l.flow[dir].u.Get(), c, { nullptr, nullptr, l.tmp.s.Get() });
    }

public:
    bool perf = false; float hudOpt = 1; // más barato y algo peor; protección del HUD, 1 = normal

    HRESULT init(ID3D11Device* device, UINT w, UINT h, DXGI_FORMAT fmt, float flowScale, const char* hlsl, size_t hlslSize) {
        dev = device;
        dev->GetImmediateContext(&ctx);
        const char* entry[SHADERS] = { "Luma", "Down", "Search", "Median", "Cut", "Hud", "Layers", "Conf", "Render", "Render2" };
        const D3D_SHADER_MACRO macros[] = {
            { "FG_HDR_MODE", fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? "2" : "0" },
            { nullptr, nullptr }
        };
        for (int i = 0; i < SHADERS; i++) {
            Com<ID3DBlob> code, err;
            HRESULT hr = D3DCompile(hlsl, hlslSize, "fg.hlsl", macros, nullptr, entry[i], "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
            if (FAILED(hr)) { if (err) OutputDebugStringA((char*)err->GetBufferPointer()); return hr; }
            FG_TRY(dev->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs[i]));
        }
        CD3D11_BUFFER_DESC bd(sizeof(Consts), D3D11_BIND_CONSTANT_BUFFER);
        FG_TRY(dev->CreateBuffer(&bd, nullptr, &cb));
        CD3D11_SAMPLER_DESC sd(D3D11_DEFAULT);
        FG_TRY(dev->CreateSamplerState(&sd, &smp));
        for (auto& c : color) FG_TRY(make(c, w, h, fmt, false));
        for (auto& hTex : hud) FG_TRY(make(hTex, w, h, DXGI_FORMAT_R16_FLOAT, true));
        const float zero[4] = {};
        for (auto& hTex : hud) ctx->ClearUnorderedAccessViewFloat(hTex.u.Get(), zero);
        cur = 0; history = 0;

        UINT lw = std::max(16u, (UINT)(w * flowScale)), lh = std::max(16u, (UINT)(h * flowScale));
        do {
            lv.emplace_back();
            Level& l = lv.back();
            for (auto& x : l.luma) FG_TRY(make(x, lw, lh, DXGI_FORMAT_R16_FLOAT, true));
            for (Tex* x : { &l.flow[0], &l.flow[1], &l.tmp }) FG_TRY(make(*x, (lw + 3) / 4, (lh + 3) / 4, DXGI_FORMAT_R16G16_FLOAT, true));
            if (lv.size() == 1) {
                FG_TRY(make(layers, (lw + 7) / 8, (lh + 7) / 8, DXGI_FORMAT_R16G16B16A16_FLOAT, true));
                FG_TRY(make(conf, (lw + 1) / 2, (lh + 1) / 2, DXGI_FORMAT_R16G16B16A16_FLOAT, true));
            }
            lw = (lw + 1) / 2; lh = (lh + 1) / 2;
        } while (std::min(lw, lh) >= 16);
        while (cut + 1 < lv.size() && lv[cut + 1].luma[0].h >= 32) cut++;
        return make(old, lv[cut].luma[0].w, lv[cut].luma[0].h, DXGI_FORMAT_R16_FLOAT, false);
    }

    // Guarda el cuadro nuevo y calcula el flujo contra el anterior.
    // srcBox opcional permite recortar el área cliente cuando la captura incluye bordes o barra de título.
    void push(ID3D11Texture2D* frame, const D3D11_BOX* srcBox = nullptr) {
        cur = 1 - cur;
        ctx->CopyResource(old.t.Get(), lv[cut].luma[cur].t.Get()); // antes de pisarla
        D3D11_BOX box{ 0, 0, 0, color[cur].w, color[cur].h, 1 };
        ctx->CopySubresourceRegion(color[cur].t.Get(), 0, 0, 0, 0, frame, 0, srcBox ? srcBox : &box);
        for (size_t i = 0; i < lv.size(); i++) {
            Tex& o = lv[i].luma[cur];
            run(i ? DOWN : LUMA, o.u.Get(), { (float)o.w, (float)o.h }, { i ? lv[i - 1].luma[cur].s.Get() : color[cur].s.Get() });
        }
        for (int dir = 0; dir < 2; dir++)
            for (size_t i = lv.size(); i--;) {
                bool top = i + 1 == lv.size();
                search(lv[i], dir, top ? nullptr : lv[i + 1].flow[dir].s.Get(), 2, top);
                if (i == 1 || (!i && !perf)) search(lv[i], dir, lv[i].flow[dir].s.Get(), 1, false); // segunda vuelta: los vecinos corrigen los bordes
            }
        run(CUT, lv[0].flow[0].u.Get(), { 1, 1 }, { lv[cut].luma[1 - cur].s.Get(), lv[cut].luma[cur].s.Get(), old.s.Get() });
        run(HUD, hud[cur].u.Get(), full(history >= 2 ? 1.0f : 0.0f, hudOpt), { color[1 - cur].s.Get(), color[cur].s.Get(), lv[0].flow[0].s.Get(), lv[0].flow[1].s.Get(), hud[1 - cur].s.Get() });
        history = std::min(history + 1, 2);
        run(LAYERS, layers.u.Get(), { (float)layers.w, (float)layers.h, (float)lv[0].luma[0].w, (float)lv[0].luma[0].h }, { lv[0].luma[1 - cur].s.Get(), lv[0].luma[cur].s.Get(), lv[0].flow[0].s.Get(), lv[0].flow[1].s.Get() });
        run(CONF, conf.u.Get(), { (float)conf.w, (float)conf.h, (float)lv[0].luma[0].w, (float)lv[0].luma[0].h, 0, 1, 0, (float)perf }, { lv[0].luma[1 - cur].s.Get(), lv[0].luma[cur].s.Get(), lv[0].flow[0].s.Get(), lv[0].flow[1].s.Get(), hud[cur].s.Get(), layers.s.Get() });
    }

    // t en (0,1): cuadro interpolado; t = 1: el cuadro real más nuevo; t > 1: cuadro extrapolado hacia adelante.
    void render(float t, ID3D11UnorderedAccessView* out) {
        run(RENDER, out, full(t, (float)perf), { color[1 - cur].s.Get(), color[cur].s.Get(), lv[0].flow[0].s.Get(), lv[0].flow[1].s.Get(), hud[cur].s.Get(), layers.s.Get(), conf.s.Get() });
    }

    // Dos cuadros interpolados en una sola pasada (t0, t1 en (0, 1)).
    void render2(float t0, float t1, ID3D11UnorderedAccessView* o0, ID3D11UnorderedAccessView* o1) {
        if (t0 >= 1.0f || t1 >= 1.0f) { render(t0, o0); render(t1, o1); return; }
        Consts c = full(t0, (float)perf);
        c.scale = t1;
        run(RENDER2, o0, c, { color[1 - cur].s.Get(), color[cur].s.Get(), lv[0].flow[0].s.Get(), lv[0].flow[1].s.Get(), hud[cur].s.Get(), layers.s.Get(), conf.s.Get() }, o1);
    }

    ID3D11ShaderResourceView* flowFwdSrv() const { return lv.empty() ? nullptr : lv[0].flow[0].s.Get(); }
    ID3D11ShaderResourceView* flowBwdSrv() const { return lv.empty() ? nullptr : lv[0].flow[1].s.Get(); }
    ID3D11ShaderResourceView* hudMaskSrv() const { return hud[cur].s.Get(); }
    UINT lumaW() const { return lv.empty() ? 0 : lv[0].luma[0].w; }
    UINT lumaH() const { return lv.empty() ? 0 : lv[0].luma[0].h; }
};
