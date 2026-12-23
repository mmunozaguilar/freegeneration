// DLL: captura la ventana activa, genera cuadros y los presenta en un overlay encima del juego.
// No toca el proceso del juego: ni inyección, ni hooks, ni lectura de su memoria.
#include <initguid.h>
#include "interpolator.h"
#include "capture.h"
#include "ajustes.h"
#include <dwmapi.h>
#include <dxgi1_5.h>
#include <d3d10.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>

using Microsoft::WRL::ComPtr;

static HINSTANCE g_dll;
static SRWLOCK g_lock = SRWLOCK_INIT;
static HANDLE g_thread, g_stop, g_ready;
static HWND g_target;
static HRESULT g_result;
// Variables FG_* del proceso que carga la DLL. Las funciones SetX mandan sobre ellas.
static const Settings g_env = [] {
    Settings s;
    for (auto n : { "FG_MULTIPLIER", "FG_FLOW_SCALE", "FG_PERFORMANCE", "FG_UI_THRESHOLD", "FG_ADAPTIVE", "FG_TARGET_FPS" })
        if (const char* v = getenv(n); v && !s.set(n, v)) fprintf(stderr, "freegeneration: %s=%s no vale; uso el de serie\n", n, v);
    return s;
}();
static std::atomic<int> g_mult{ g_env.mult };
static std::atomic<float> g_scale{ g_env.flow };

static INT64 now() { // 100 ns
    LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f);
    return (INT64)(c.QuadPart * 1e7 / f.QuadPart);
}

struct Engine {
    HWND wnd = nullptr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11UnorderedAccessView> back;
    std::unique_ptr<Interpolator> ip;
    Capture cap;
    HANDLE arrived = nullptr, timer = nullptr;
    SIZE size{};
    float scale = 0;
    UINT flags = 0;
    bool visible = false;

    // Estado del ritmo
    int frames = 0;            // cuadros reales seguidos (hacen falta 2 para interpolar)
    int step = 0, steps = 0;   // presentaciones hechas y previstas para el cuadro actual
    int chosen = 1;            // multiplicador en uso
    double goal = 60;          // fps que busca FG_ADAPTIVE
    INT64 lastTime = 0, base = 0;
    double dt = 0;             // duración media de un cuadro real, en 100 ns

    HRESULT buildSize(SIZE s) {
        if (s.cx < 64 || s.cy < 64) return E_INVALIDARG;
        back.Reset();
        if (swap) FG_TRY(swap->ResizeBuffers(0, s.cx, s.cy, DXGI_FORMAT_UNKNOWN, flags));
        else {
            ComPtr<IDXGIDevice1> dx; ComPtr<IDXGIAdapter> ad; ComPtr<IDXGIFactory2> fac; ComPtr<IDXGIFactory5> f5;
            FG_TRY(dev.As(&dx)); FG_TRY(dx->GetAdapter(&ad)); FG_TRY(ad->GetParent(IID_PPV_ARGS(&fac)));
            dx->SetMaximumFrameLatency(1);
            dx->SetGPUThreadPriority(7); // el juego satura la GPU: sin prioridad, los cuadros generados llegan tarde
            BOOL tear = FALSE;
            if (SUCCEEDED(fac.As(&f5))) f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof tear);
            flags = tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
            DXGI_SWAP_CHAIN_DESC1 d{};
            d.Width = s.cx; d.Height = s.cy; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1; d.BufferCount = 3;
            d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_UNORDERED_ACCESS;
            d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Flags = flags;
            FG_TRY(fac->CreateSwapChainForHwnd(dev.Get(), wnd, &d, nullptr, nullptr, &swap));
            fac->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
        }
        ComPtr<ID3D11Texture2D> bb;
        FG_TRY(swap->GetBuffer(0, IID_PPV_ARGS(&bb)));
        FG_TRY(dev->CreateUnorderedAccessView(bb.Get(), nullptr, &back));
        size = s;
        return buildFlow();
    }

    HRESULT buildFlow() {
        scale = g_scale; frames = steps = step = 0;
        HRSRC r = FindResource(g_dll, MAKEINTRESOURCE(1), RT_RCDATA);
        ip.reset(new Interpolator);
        ip->perf = g_env.perf; ip->hudOpt = 2 * g_env.ui;
        MONITORINFOEXW mi{}; mi.cbSize = sizeof mi; DEVMODEW dm{}; dm.dmSize = sizeof dm;
        if (g_env.target) goal = g_env.target;
        else if (GetMonitorInfoW(MonitorFromWindow(g_target, MONITOR_DEFAULTTONEAREST), &mi) && EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
            goal = dm.dmDisplayFrequency;
        return ip->init(dev.Get(), size.cx, size.cy, Capture::DXGI, scale, (const char*)LockResource(LoadResource(g_dll, r)), SizeofResource(g_dll, r));
    }

    HRESULT init() {
        WNDCLASSW wc{}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = g_dll; wc.lpszClassName = L"FreegenerationOverlay";
        RegisterClassW(&wc);
        wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                              wc.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, g_dll, nullptr);
        if (!wnd) return HRESULT_FROM_WIN32(GetLastError());
        SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA); // opaca, pero los clics pasan al juego
        arrived = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        timer = CreateWaitableTimerExW(nullptr, nullptr, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        if (!arrived || !timer) return HRESULT_FROM_WIN32(GetLastError());
        // shortcut: usa la GPU predeterminada; en portátiles con dos GPU habría que elegir la del monitor del juego
        FG_TRY(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx));
        ComPtr<ID3D10Multithread> mt; // la captura usa el dispositivo desde un hilo de Windows
        if (SUCCEEDED(dev.As(&mt))) mt->SetMultithreadProtected(TRUE);
        SIZE s{};
        FG_TRY(cap.start(dev.Get(), g_target, arrived, s));
        return buildSize(s);
    }

    void setVisible(bool v) {
        if (v == visible) return;
        visible = v;
        ShowWindow(wnd, v ? SW_SHOWNOACTIVATE : SW_HIDE);
    }

    // Sigue al juego. Devuelve false si no es la ventana activa: entonces no se dibuja nada encima.
    bool follow() {
        HWND fg = GetForegroundWindow(); // NULL un instante mientras Windows cambia de ventana: no cuenta
        if ((fg && fg != g_target && fg != wnd) || IsIconic(g_target)) { setVisible(false); frames = steps = step = 0; return false; }
        RECT r, own;
        if (FAILED(DwmGetWindowAttribute(g_target, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(g_target, &r);
        r.right = r.left + size.cx; r.bottom = r.top + size.cy;
        GetWindowRect(wnd, &own);
        if (!EqualRect(&r, &own)) SetWindowPos(wnd, HWND_TOPMOST, r.left, r.top, size.cx, size.cy, SWP_NOACTIVATE);
        return true;
    }

    HRESULT onFrame() {
        ComPtr<ID3D11Texture2D> tex; SIZE s; INT64 time;
        HRESULT hr = cap.latest(tex, s, time);
        if (hr != S_OK) return hr;
        if (s.cx != size.cx || s.cy != size.cy) { // el siguiente cuadro ya llega con el tamaño nuevo
            tex.Reset(); cap.release();
            if (s.cx < 64 || s.cy < 64) return S_FALSE;
            FG_TRY(cap.resize(s));
            return buildSize(s);
        }
        if (scale != g_scale) FG_TRY(buildFlow());
        if (!follow()) { cap.release(); return S_FALSE; }

        ip->push(tex.Get());
        tex.Reset(); cap.release();
        double d = double(time - lastTime);
        lastTime = time;
        bool steady = ++frames > 1 && d > 0 && d < 1e6; // parones de más de 100 ms: no se interpola
        if (!steady) dt = 0;
        else dt = dt > 0 && std::fabs(d - dt) < dt * 0.5 ? dt + (d - dt) * 0.2 : d;
        if (steady) chosen = g_env.adaptive ? adaptiveMultiplier(dt / 1e7 * goal, chosen) : g_mult.load();
        base = now(); step = 0; steps = steady ? chosen : 1;
        return present();
    }

    // Reparte los cuadros: generado en base, base + dt/M, ... y el real al final (base + dt·(M-1)/M).
    HRESULT present() {
        while (step < steps) {
            INT64 wait = base + (INT64)(dt * step / steps) - now();
            if (wait > 500) { // más de 50 µs
                LARGE_INTEGER due; due.QuadPart = -wait;
                SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
                return S_OK;
            }
            step++;
            ip->render((float)step / steps, back.Get());
            HRESULT hr = swap->Present(0, flags ? DXGI_PRESENT_ALLOW_TEARING : 0);
            if (FAILED(hr)) return hr;
            setVisible(true);
        }
        return S_OK;
    }

    HRESULT loop() {
        HANDLE h[] = { g_stop, arrived, timer };
        for (;;) {
            DWORD w = MsgWaitForMultipleObjects(3, h, FALSE, 100, QS_ALLINPUT);
            if (w == WAIT_OBJECT_0 || !IsWindow(g_target)) return S_OK;
            HRESULT hr = S_OK;
            if (w == WAIT_OBJECT_0 + 1) hr = onFrame(); // un cuadro nuevo anula lo que quedara del anterior
            else if (w == WAIT_OBJECT_0 + 2) hr = follow() ? present() : S_OK;
            else if (w == WAIT_TIMEOUT) follow();
            else if (w == WAIT_FAILED) return HRESULT_FROM_WIN32(GetLastError());
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) DispatchMessageW(&m);
            if (FAILED(hr)) return hr; // p. ej. controlador reiniciado: se quita el overlay y el juego sigue
        }
    }

    ~Engine() {
        cap.stop();
        if (wnd) DestroyWindow(wnd);
        UnregisterClassW(L"FreegenerationOverlay", g_dll);
        if (arrived) CloseHandle(arrived);
        if (timer) CloseHandle(timer);
    }
};

static DWORD WINAPI worker(void*) {
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
    {
        Engine e;
        HRESULT hr = g_result = e.init();
        SetEvent(g_ready);
        if (SUCCEEDED(hr)) hr = e.loop();
        if (FAILED(hr)) { char m[64]; wsprintfA(m, "freegeneration: 0x%08lx\n", (unsigned long)hr); OutputDebugStringA(m); }
    }
    if (SUCCEEDED(ro)) RoUninitialize();
    return 0;
}

static void stopLocked() {
    if (!g_thread) return;
    SetEvent(g_stop);
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread); CloseHandle(g_stop); CloseHandle(g_ready);
    g_thread = nullptr;
}

#define FG_API extern "C" __declspec(dllexport)

// Empieza a trabajar sobre la ventana que esté activa al llamar. S_FALSE: ya estaba en marcha.
FG_API HRESULT Init() {
    AcquireSRWLockExclusive(&g_lock);
    HRESULT hr = S_FALSE;
    if (!g_thread || WaitForSingleObject(g_thread, 0) == WAIT_OBJECT_0) {
        stopLocked(); // limpia una sesión que acabó sola (juego cerrado)
        g_target = GetForegroundWindow();
        hr = g_target ? S_OK : HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
        if (g_target) {
            g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            g_thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
            if (g_thread) {
                WaitForSingleObject(g_ready, INFINITE);
                hr = g_result;
                if (FAILED(hr)) stopLocked();
            } else {
                hr = HRESULT_FROM_WIN32(GetLastError());
                CloseHandle(g_stop); CloseHandle(g_ready);
            }
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    return hr;
}

// Cuadros mostrados por cada cuadro real: 1 (sin generar) a 4.
FG_API void SetMultiplier(int m) { g_mult = std::min(std::max(m, 1), 4); }

// Resolución del flujo óptico respecto al juego: 0,25 a 1.
FG_API void SetFlowScale(float s) { if (s == s) g_scale = std::min(std::max(s, 0.25f), 1.0f); }

// Llámela antes de FreeLibrary, nunca desde un DllMain.
FG_API void Shutdown() {
    AcquireSRWLockExclusive(&g_lock);
    stopLocked();
    ReleaseSRWLockExclusive(&g_lock);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) { g_dll = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}
