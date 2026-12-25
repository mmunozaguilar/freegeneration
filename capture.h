// Captura de una ventana con Windows Graphics Capture (Windows 10 1903 o posterior).
// Captura solo esa ventana: nuestro overlay no se cuela en la imagen, cosa que sí pasa con Desktop Duplication.
#pragma once
#include <d3d11.h>
#include <dxgi1_2.h>
#include <roapi.h>
#include <winstring.h>
#ifdef __MINGW32__ // su cabecera define IReference<boolean> e IReference<BYTE>, que son el mismo tipo
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.h>
#include <wrl/client.h>
#include <cwchar>

#ifndef FG_TRY
#define FG_TRY(x) do { HRESULT hr_ = (x); if (FAILED(hr_)) return hr_; } while (0)
#endif

extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*, IInspectable**);

class Capture {
    template <class T> using Com = Microsoft::WRL::ComPtr<T>;
    using SizeI = ABI::Windows::Graphics::SizeInt32;
    using Pool = ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool;
    using Handler = ABI::Windows::Foundation::ITypedEventHandler<ABI::Windows::Graphics::Capture::Direct3D11CaptureFramePool*, IInspectable*>;

    // Declaradas aquí porque no todos los SDK las traen
    struct DxgiAccess : IUnknown { virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void**) = 0; };
    struct Session5 : IInspectable {
        virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(INT64*) = 0;
        virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(INT64) = 0;
    };

    struct Arrived final : Handler { // llega en un hilo de Windows: solo avisa al nuestro
        HANDLE ev = nullptr; LONG refs = 1; // copia propia: un aviso en vuelo puede llegar después de stop()
        explicit Arrived(HANDLE e) { DuplicateHandle(GetCurrentProcess(), e, GetCurrentProcess(), &ev, 0, FALSE, DUPLICATE_SAME_ACCESS); }
        virtual ~Arrived() { if (ev) CloseHandle(ev); }
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
            bool ok = id == __uuidof(IUnknown) || id == __uuidof(IAgileObject) || id == __uuidof(Handler);
            *out = ok ? this : nullptr;
            if (!ok) return E_NOINTERFACE;
            AddRef(); return S_OK;
        }
        ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
        ULONG STDMETHODCALLTYPE Release() override { LONG n = InterlockedDecrement(&refs); if (!n) delete this; return n; }
        HRESULT STDMETHODCALLTYPE Invoke(Pool*, IInspectable*) override { SetEvent(ev); return S_OK; }
    };

    Com<ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice> dev;
    Com<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem> item;
    Com<Pool> pool;
    Com<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession> session;
    EventRegistrationToken token{};
    ABI::Windows::Graphics::DirectX::DirectXPixelFormat pixelFormat = ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized;

    template <class T> static HRESULT factory(const wchar_t* name, Com<T>& out) {
        HSTRING_HEADER h; HSTRING s;
        FG_TRY(WindowsCreateStringReference(name, (UINT32)wcslen(name), &h, &s));
        return RoGetActivationFactory(s, IID_PPV_ARGS(&out));
    }
    template <class T> static void close(Com<T>& x) {
        Com<ABI::Windows::Foundation::IClosable> c;
        if (x && SUCCEEDED(x.As(&c))) c->Close();
        x.Reset();
    }

public:
    static constexpr DXGI_FORMAT DXGI = DXGI_FORMAT_B8G8R8A8_UNORM;
    static constexpr DXGI_FORMAT DXGI_HDR = DXGI_FORMAT_R16G16B16A16_FLOAT;

    DXGI_FORMAT dxgiFormat() const {
        return pixelFormat == ABI::Windows::Graphics::DirectX::DirectXPixelFormat_R16G16B16A16Float ? DXGI_HDR : DXGI;
    }

    HRESULT start(ID3D11Device* d3d, HWND target, HANDLE arrived, SIZE& size, bool hdr = false) {
        using namespace ABI::Windows::Graphics::Capture;
        using namespace ABI::Windows::Graphics::DirectX;
        pixelFormat = hdr ? DirectXPixelFormat_R16G16B16A16Float : DirectXPixelFormat_B8G8R8A8UIntNormalized;
        Com<IDXGIDevice> dxgi; Com<IInspectable> insp;
        FG_TRY(d3d->QueryInterface(IID_PPV_ARGS(&dxgi)));
        FG_TRY(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &insp));
        FG_TRY(insp.As(&dev));

        Com<IGraphicsCaptureItemInterop> interop;
        FG_TRY(factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", interop));
        FG_TRY(interop->CreateForWindow(target, IID_PPV_ARGS(&item)));
        SizeI sz; FG_TRY(item->get_Size(&sz));
        size = { sz.Width, sz.Height };

        Com<IDirect3D11CaptureFramePoolStatics2> pools;
        FG_TRY(factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", pools));
        HRESULT hrPool = pools->CreateFreeThreaded(dev.Get(), pixelFormat, 2, sz, &pool);
        if (FAILED(hrPool) && hdr) {
            // Si la captura HDR no está soportada en este equipo/sistema, caer de forma limpia a SDR.
            pixelFormat = DirectXPixelFormat_B8G8R8A8UIntNormalized;
            hrPool = pools->CreateFreeThreaded(dev.Get(), pixelFormat, 2, sz, &pool);
        }
        FG_TRY(hrPool);
        Com<Handler> h; h.Attach(new Arrived(arrived));
        FG_TRY(pool->add_FrameArrived(h.Get(), &token));
        FG_TRY(pool->CreateCaptureSession(item.Get(), &session));

        // Mejoras opcionales según la versión de Windows; si faltan, se sigue sin ellas
        Com<IGraphicsCaptureSession2> s2; Com<IGraphicsCaptureSession3> s3; Com<Session5> s5;
        if (SUCCEEDED(session.As(&s2))) s2->put_IsCursorCaptureEnabled(false); // el cursor real ya se ve encima
        if (SUCCEEDED(session.As(&s3))) s3->put_IsBorderRequired(false);       // sin marco amarillo (Windows 11)
        static const GUID IID5 = { 0x67c0ea62, 0x1f85, 0x5061, { 0x92, 0x5a, 0x23, 0x9b, 0xe0, 0xac, 0x09, 0xcb } };
        if (SUCCEEDED(session->QueryInterface(IID5, (void**)s5.GetAddressOf()))) s5->put_MinUpdateInterval(10000); // 1 ms; sin esto, tope de 60 FPS en 24H2
        return session->StartCapture();
    }

    // Último cuadro disponible; S_FALSE si no hay. time en unidades de 100 ns.
    HRESULT latest(Microsoft::WRL::ComPtr<ID3D11Texture2D>& tex, SIZE& content, INT64& time) {
        using namespace ABI::Windows::Graphics::Capture;
        Com<IDirect3D11CaptureFrame> f, n;
        while (SUCCEEDED(pool->TryGetNextFrame(&n)) && n) { close(f); f = n; n.Reset(); }
        if (!f) return S_FALSE;
        SizeI sz; ABI::Windows::Foundation::TimeSpan ts;
        FG_TRY(f->get_ContentSize(&sz)); FG_TRY(f->get_SystemRelativeTime(&ts));
        content = { sz.Width, sz.Height }; time = ts.Duration;
        Com<ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface> surf; Com<DxgiAccess> acc;
        FG_TRY(f->get_Surface(&surf));
        static const GUID IID_ACCESS = { 0xa9b3d012, 0x3df2, 0x4ee3, { 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1 } };
        FG_TRY(surf->QueryInterface(IID_ACCESS, (void**)acc.GetAddressOf()));
        FG_TRY(acc->GetInterface(IID_PPV_ARGS(&tex)));
        current = f; // se devuelve a la cola en release(), después de copiarlo
        return S_OK;
    }
    void release() { close(current); }

    HRESULT resize(SIZE s) { return pool->Recreate(dev.Get(), pixelFormat, 2, SizeI{ (INT32)s.cx, (INT32)s.cy }); }

    void stop() {
        if (pool) pool->remove_FrameArrived(token);
        close(current); close(session); close(pool);
        item.Reset(); dev.Reset();
    }

private:
    Com<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFrame> current;
};
