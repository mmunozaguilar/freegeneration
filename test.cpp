// Banco de calidad y tiempo: test.exe W H flowScale lista.txt [rendimiento 0|1] [umbral HUD 0-1]
// Cada línea de la lista: f0.raw f2.raw correcto.raw salida.raw|-   (RGBA8 crudo; sin espacios en las rutas)
#include "interpolator.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
using Microsoft::WRL::ComPtr;

static void check(HRESULT hr, const char* what) {
    if (FAILED(hr)) { fprintf(stderr, "%s: 0x%08lx\n", what, (unsigned long)hr); exit(1); }
}

int main(int argc, char** argv) {
    if (argc < 5) { puts("uso: test W H flowScale lista.txt [rendimiento] [umbral HUD]"); return 1; }
    UINT W = atoi(argv[1]), H = atoi(argv[2]);
    size_t bytes = (size_t)W * H * 4;
    ComPtr<ID3D11Device> dev; ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx), "dispositivo");
    HRSRC r = FindResource(nullptr, MAKEINTRESOURCE(1), RT_RCDATA);
    Interpolator ip;
    if (argc > 5) ip.perf = atoi(argv[5]);
    if (argc > 6) ip.hudOpt = 2 * (float)atof(argv[6]);
    check(ip.init(dev.Get(), W, H, DXGI_FORMAT_R8G8B8A8_UNORM, (float)atof(argv[3]), (const char*)LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r)), "init");

    CD3D11_TEXTURE2D_DESC td(DXGI_FORMAT_R8G8B8A8_UNORM, W, H, 1, 1, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS);
    ComPtr<ID3D11Texture2D> in[2], out, stg; ComPtr<ID3D11UnorderedAccessView> uav;
    for (auto& x : in) check(dev->CreateTexture2D(&td, nullptr, &x), "textura");
    check(dev->CreateTexture2D(&td, nullptr, &out), "textura"); check(dev->CreateUnorderedAccessView(out.Get(), nullptr, &uav), "uav");
    CD3D11_TEXTURE2D_DESC rd(DXGI_FORMAT_R8G8B8A8_UNORM, W, H, 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    check(dev->CreateTexture2D(&rd, nullptr, &stg), "lectura");
    ComPtr<ID3D11Query> dis, q0, q1, q2;
    CD3D11_QUERY_DESC qd(D3D11_QUERY_TIMESTAMP_DISJOINT), qt(D3D11_QUERY_TIMESTAMP);
    dev->CreateQuery(&qd, &dis); dev->CreateQuery(&qt, &q0); dev->CreateQuery(&qt, &q1); dev->CreateQuery(&qt, &q2);

    auto load = [&](const std::string& p) {
        std::vector<unsigned char> v(bytes); std::ifstream f(p, std::ios::binary);
        if (!f.read((char*)v.data(), bytes)) { fprintf(stderr, "no puedo leer %s\n", p.c_str()); exit(1); }
        return v;
    };
    std::ifstream list(argv[4]); std::string line, a, b, m, o; double sum = 0; int n = 0;
    std::vector<double> msFlow, msGen, msWall;
    while (std::getline(list, line)) {
        if (!(std::istringstream(line) >> a >> b >> m >> o)) continue;
        auto fa = load(a), fb = load(b), fm = load(m);
        ctx->UpdateSubresource(in[0].Get(), 0, nullptr, fa.data(), W * 4, 0);
        ctx->UpdateSubresource(in[1].Get(), 0, nullptr, fb.data(), W * 4, 0);
        for (int rep = 0; rep < (n ? 1 : 20); rep++) { // la primera vez calienta la GPU
            ip.push(in[0].Get());
            auto w0 = std::chrono::steady_clock::now();
            ctx->Begin(dis.Get()); ctx->End(q0.Get());
            ip.push(in[1].Get()); ctx->End(q1.Get());
            ip.render(0.5f, uav.Get()); ctx->End(q2.Get()); ctx->End(dis.Get());
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj; UINT64 t0, t1, t2;
            while (ctx->GetData(dis.Get(), &dj, sizeof dj, 0) != S_OK) Sleep(0);
            msWall.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count());
            ctx->GetData(q0.Get(), &t0, 8, 0); ctx->GetData(q1.Get(), &t1, 8, 0); ctx->GetData(q2.Get(), &t2, 8, 0);
            msFlow.push_back((t1 - t0) * 1e3 / dj.Frequency); msGen.push_back((t2 - t1) * 1e3 / dj.Frequency);
        }
        ctx->CopyResource(stg.Get(), out.Get());
        D3D11_MAPPED_SUBRESOURCE ms; check(ctx->Map(stg.Get(), 0, D3D11_MAP_READ, 0, &ms), "map");
        std::vector<unsigned char> px(bytes); double e = 0;
        for (UINT y = 0; y < H; y++) memcpy(&px[(size_t)y * W * 4], (char*)ms.pData + (size_t)y * ms.RowPitch, W * 4);
        ctx->Unmap(stg.Get(), 0);
        for (size_t i = 0; i < bytes; i++) if (i % 4 != 3) { double d = double(px[i]) - fm[i]; e += d * d; }
        double psnr = e ? 10 * std::log10(65025 * (bytes * 0.75) / e) : 99;
        printf("%s %.2f\n", a.c_str(), psnr); sum += psnr; n++;
        if (o != "-") std::ofstream(o, std::ios::binary).write((char*)px.data(), bytes);
    }
    auto med = [](std::vector<double> v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; };
    if (!n) return 1;
    printf("MEDIA %.3f dB en %d casos | GPU ms (mediana): flujo %.3f + generar %.3f | reloj %.3f\n", sum / n, n, med(msFlow), med(msGen), med(msWall));
}
