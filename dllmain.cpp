// DLL: captura la ventana activa, genera cuadros y los presenta en un overlay encima del juego.
// No toca el proceso del juego: ni inyección, ni hooks, ni lectura de su memoria.
#include <initguid.h>
#include "interpolator.h"
#include "capture.h"
#include "ajustes.h"
#include "bench.h"
#include "fps.h"
#include "windows/scaler.h"
#include "windows/fgnet_d3d11.h"
#include "windows/hud.h"
#include <dwmapi.h>
#include <dxgi1_4.h>
#include <dxgi1_5.h>
#include <dxgi1_6.h>
#include <d3d10.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

// Detectores C++17 SFINAE para activar automáticamente initAnime y el parámetro `aspect` de windows/scaler.h
// en cuanto se fusione la rama de escalado 2D/anime, manteniendo compilación limpia con la firma previa.
template <class T, class = void> struct has_initAnime : std::false_type {};
template <class T>
struct has_initAnime<T, std::void_t<decltype(std::declval<T&>().initAnime(
    std::declval<ID3D11Device*>(), 0u, 0u, 0u, 0u, DXGI_FORMAT_UNKNOWN, false, 0.35f, 0))>> : std::true_type {};

template <class T, class = void> struct has_initAspect : std::false_type {};
template <class T>
struct has_initAspect<T, std::void_t<decltype(std::declval<T&>().init(
    std::declval<ID3D11Device*>(), 0u, 0u, 0u, 0u, DXGI_FORMAT_UNKNOWN, false, 0.85f, 0))>> : std::true_type {};

template <class T, class = void> struct has_initIntegerAspect : std::false_type {};
template <class T>
struct has_initIntegerAspect<T, std::void_t<decltype(std::declval<T&>().initInteger(
    std::declval<ID3D11Device*>(), 0u, 0u, 0u, 0u, DXGI_FORMAT_UNKNOWN, false, 0))>> : std::true_type {};

template <class S>
static HRESULT callScalerInit(S& s, ID3D11Device* dev, UINT sw, UINT sh, UINT dw, UINT dh,
                              DXGI_FORMAT fmt, bool hdr, float sharp, int aspect) {
    if constexpr (has_initAspect<S>::value) {
        return s.init(dev, sw, sh, dw, dh, fmt, hdr, sharp, aspect);
    } else {
        (void)aspect;
        return s.init(dev, sw, sh, dw, dh, fmt, hdr, sharp);
    }
}

template <class S>
static HRESULT callScalerInitInteger(S& s, ID3D11Device* dev, UINT sw, UINT sh, UINT dw, UINT dh,
                                     DXGI_FORMAT fmt, bool hdr, int aspect) {
    if constexpr (has_initIntegerAspect<S>::value) {
        return s.initInteger(dev, sw, sh, dw, dh, fmt, hdr, aspect);
    } else {
        (void)aspect;
        return s.initInteger(dev, sw, sh, dw, dh, fmt, hdr);
    }
}

template <class S>
static HRESULT callScalerInitAnime(S& s, ID3D11Device* dev, UINT sw, UINT sh, UINT dw, UINT dh,
                                   DXGI_FORMAT fmt, bool hdr, float sharp, int aspect) {
    if constexpr (has_initAnime<S>::value) {
        return s.initAnime(dev, sw, sh, dw, dh, fmt, hdr, sharp, aspect);
    } else {
        (void)s; (void)dev; (void)sw; (void)sh; (void)dw; (void)dh;
        (void)fmt; (void)hdr; (void)sharp; (void)aspect;
        return E_NOTIMPL;
    }
}

static HINSTANCE g_dll;
static SRWLOCK g_lock = SRWLOCK_INIT;
static HANDLE g_thread, g_stop, g_ready;
static HWND g_target;
static HRESULT g_result;

// Variables FG_* del proceso que carga la DLL. Las funciones SetX mandan sobre ellas.
static const Settings g_env = [] {
    Settings s;
    for (auto n : { "FG_MULTIPLIER", "FG_FLOW_SCALE", "FG_PERFORMANCE", "FG_BALANCE", "FG_UI_THRESHOLD", "FG_ADAPTIVE", "FG_TARGET_FPS", "FG_SMOOTH" })
        if (const char* v = getenv(n); v && !s.set(n, v)) fprintf(stderr, "freegeneration: %s=%s no vale; uso el de serie\n", n, v);
    return s;
}();

// FG_SCALE: 0..5 (4 = Entero / pixel art, 5 = Anime / 2D) y aliases textuales ("anime", "2d", etc.).
static int readEnvScale() {
    if (const char* v = getenv("FG_SCALE")) {
        if (_stricmp(v, "no") == 0) return 0;
        if (_stricmp(v, "rapido") == 0) return 1;
        if (_stricmp(v, "calidad") == 0 || _stricmp(v, "fgnet") == 0) return 2;
        if (_stricmp(v, "maximo") == 0 || _stricmp(v, "hibrido") == 0) return 3;
        if (_stricmp(v, "entero") == 0 || _stricmp(v, "integer") == 0) return 4;
        if (_stricmp(v, "anime") == 0 || _stricmp(v, "2d") == 0) return 5;
        char* end = nullptr;
        long val = strtol(v, &end, 10);
        if (end != v && *end == '\0' && val >= 0 && val <= 5) return (int)val;
        fprintf(stderr, "freegeneration: FG_SCALE=%s no vale; uso 0\n", v);
    }
    return 0;
}

// FG_ASPECT: 0 mantener (barras), 1 llenar (recorta sobrante), 2 estirar.
static int readEnvAspect() {
    if (const char* v = getenv("FG_ASPECT")) {
        if (_stricmp(v, "mantener") == 0 || _stricmp(v, "keep") == 0) return 0;
        if (_stricmp(v, "llenar") == 0 || _stricmp(v, "fill") == 0) return 1;
        if (_stricmp(v, "estirar") == 0 || _stricmp(v, "stretch") == 0) return 2;
        char* end = nullptr;
        long val = strtol(v, &end, 10);
        if (end != v && *end == '\0' && val >= 0 && val <= 2) return (int)val;
        fprintf(stderr, "freegeneration: FG_ASPECT=%s no vale; uso 0\n", v);
    }
    return 0;
}

// FG_HDR opcional: 0 = forzar SDR, 1 = forzar HDR si el monitor/captura lo soportan, -1 = autodetección por monitor.
static const int g_envHdr = [] {
    if (const char* v = getenv("FG_HDR")) {
        if (strcmp(v, "1") == 0) return 1;
        if (strcmp(v, "0") == 0) return 0;
        fprintf(stderr, "freegeneration: FG_HDR=%s no vale; uso autodeteccion\n", v);
    }
    return -1;
}();

static int readEnvBool(const char* name) {
    if (const char* v = getenv(name)) {
        if (strcmp(v, "1") == 0 || _stricmp(v, "true") == 0) return 1;
        if (strcmp(v, "0") == 0 || _stricmp(v, "false") == 0) return 0;
        fprintf(stderr, "freegeneration: %s=%s no vale; uso 0\n", name, v);
    }
    return 0;
}

static float readEnvFloat(const char* name, float def, float lo, float hi) {
    if (const char* v = getenv(name)) {
        char* end = nullptr;
        float f = strtof(v, &end);
        if (end != v && *end == '\0' && std::isfinite(f) && f >= lo && f <= hi) return f;
        fprintf(stderr, "freegeneration: %s=%s no vale; uso %.2f\n", name, v, def);
    }
    return def;
}

// Ajustes en vivo (actualizables sin reiniciar la sesión).
static const int g_envExtrap = readEnvBool("FG_EXTRAPOLATE");
static std::atomic<int>   g_mult{ g_env.mult };
static std::atomic<float> g_flowScale{ g_env.flow };
static std::atomic<int>   g_perf{ g_env.perf ? 1 : 0 };
static std::atomic<int>   g_balance{ g_env.balance };
static std::atomic<float> g_ui{ g_env.ui };
static std::atomic<int>   g_adaptive{ g_env.adaptive };
static std::atomic<int>   g_targetFps{ g_env.target };
static std::atomic<int>   g_smooth{ g_envExtrap ? 0 : (g_env.smooth ? 1 : 0) };
static std::atomic<int>   g_scaleMode{ readEnvScale() };
static std::atomic<int>   g_aspectMode{ readEnvAspect() };
static std::atomic<int>   g_videoMode{ readEnvBool("FG_VIDEO") };
static std::atomic<int>   g_lowLatency{ readEnvBool("FG_LOW_LATENCY") };
static std::atomic<int>   g_extrapolate{ g_envExtrap };
static std::atomic<float> g_sharpen{ readEnvFloat("FG_SHARPEN", 0.0f, 0.0f, 1.0f) };
static std::atomic<int>   g_paused{ 0 };
static std::atomic<int>   g_hdrActive{ 0 };
static std::atomic<HWND>  g_overlayWnd{ nullptr };

static std::atomic<int>   g_hudKeyOk{ 1 };

// Preferencia de GPU para Dual-GPU offload (FG_GPU): "auto", "igpu"/"integrada", "secundaria"/"secondary"/"offload",
// índice numérico ("0", "1", ...) o subcadena del DXGI_ADAPTER_DESC1::Description. SetGpu manda sobre FG_GPU.
static SRWLOCK g_gpuLock = SRWLOCK_INIT;
static wchar_t g_gpuPref[128] = L"";
static bool    g_gpuSetByApi = false;

static std::wstring readGpuPreference() {
    std::wstring val;
    AcquireSRWLockShared(&g_gpuLock);
    const bool fromApi = g_gpuSetByApi;
    if (fromApi) val = g_gpuPref;
    ReleaseSRWLockShared(&g_gpuLock);
    if (!fromApi) {
        wchar_t envBuf[128]{};
        DWORD n = GetEnvironmentVariableW(L"FG_GPU", envBuf, (DWORD)(sizeof(envBuf) / sizeof(envBuf[0])));
        if (n > 0 && n < (DWORD)(sizeof(envBuf) / sizeof(envBuf[0]))) val.assign(envBuf, n);
    }
    return val;
}

// Texto que el HUD enseña en su título (qué perfil manda). Lo escribe la GUI y lo lee el hilo del motor.
static SRWLOCK g_labelLock = SRWLOCK_INIT;
static wchar_t g_label[96] = L"";
static void copyProfileLabel(wchar_t* out, int n) {
    AcquireSRWLockShared(&g_labelLock);
    lstrcpynW(out, g_label, n);
    ReleaseSRWLockShared(&g_labelLock);
}

static constexpr int  ID_HOTKEY_HUD      = 1;
static constexpr int  ID_HOTKEY_FPS = 3;
static constexpr int  ID_HOTKEY_BENCH    = 2;
static constexpr UINT WM_FG_TOGGLE_HUD   = WM_APP + 10;
static constexpr UINT WM_FG_TOGGLE_BENCH = WM_APP + 11;
static std::atomic<int> g_benchActive{ 0 };

// Estadísticas expuestas vía GetStats y HUD in-game.
static std::atomic<int>   g_statActive{ 0 };
static std::atomic<float> g_statRealFps{ 0.0f };
static std::atomic<float> g_statOutFps{ 0.0f };
static std::atomic<int>   g_statMult{ 1 };
static std::atomic<float> g_statGpuMs{ 0.0f };
static std::atomic<int>   g_statTearing{ 0 };

static INT64 now() { // 100 ns exactos con QPC entero de 64 bits
    static const INT64 freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? f.QuadPart : 10000000LL;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    const INT64 sec = c.QuadPart / freq;
    const INT64 rem = c.QuadPart % freq;
    return sec * 10000000LL + (rem * 10000000LL) / freq;
}

static bool rectIsValid(const RECT& r) { return r.right > r.left && r.bottom > r.top; }

// Obtiene el rectángulo del área cliente en coordenadas de pantalla (sin bordes ni barra de título).
// Si no está disponible o es inválido, cae a DWMWA_EXTENDED_FRAME_BOUNDS y luego GetWindowRect.
static bool getWindowFrameRect(HWND hwnd, RECT& out) {
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &out, sizeof(out))) || !rectIsValid(out)) {
        if (!GetWindowRect(hwnd, &out)) return false;
    }
    return rectIsValid(out);
}

static bool getClientScreenRect(HWND hwnd, RECT& out) {
    RECT c{};
    if (GetClientRect(hwnd, &c) && c.right >= 64 && c.bottom >= 64) {
        POINT p0{ c.left, c.top }, p1{ c.right, c.bottom };
        if (ClientToScreen(hwnd, &p0) && ClientToScreen(hwnd, &p1)) {
            out = { p0.x, p0.y, p1.x, p1.y };
            return rectIsValid(out);
        }
    }
    return getWindowFrameRect(hwnd, out);
}

// Busca el adaptador DXGI dueño del monitor donde reside la ventana del juego (útil en portátiles con iGPU + dGPU).
static ComPtr<IDXGIAdapter1> findAdapterForMonitor(HMONITOR mon, bool& outMonitorHdr) {
    outMonitorHdr = false;
    if (!mon) return nullptr;
    ComPtr<IDXGIFactory1> fac;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) return nullptr;

    ComPtr<IDXGIAdapter1> found;
    for (UINT ai = 0; ; ai++) {
        ComPtr<IDXGIAdapter1> ad;
        if (fac->EnumAdapters1(ai, &ad) == DXGI_ERROR_NOT_FOUND) break;
        for (UINT oi = 0; ; oi++) {
            ComPtr<IDXGIOutput> out;
            if (ad->EnumOutputs(oi, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(out->GetDesc(&desc)) && desc.Monitor == mon) {
                ComPtr<IDXGIOutput6> out6;
                if (SUCCEEDED(out.As(&out6))) {
                    DXGI_OUTPUT_DESC1 d1{};
                    if (SUCCEEDED(out6->GetDesc1(&d1))) {
                        outMonitorHdr = (d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                                         d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
                    }
                }
                found = ad;
                return found;
            }
        }
    }
    return nullptr;
}

static std::wstring toLowerW(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    return s;
}

static std::wstring trimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

static bool sameLuid(const LUID& a, const LUID& b) {
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

struct AdapterCandidate {
    std::wstring descLower;
    SIZE_T dedicatedVram = 0;
    LUID luid{};
    bool software = false;
};

static bool isLikelyIntegratedGpu(const AdapterCandidate& a) {
    const std::wstring& d = a.descLower;
    if (d.find(L"uhd") != std::wstring::npos ||
        d.find(L"iris") != std::wstring::npos ||
        d.find(L"hd graphics") != std::wstring::npos ||
        d.find(L"vega") != std::wstring::npos ||
        d.find(L"780m") != std::wstring::npos ||
        d.find(L"680m") != std::wstring::npos ||
        d.find(L"890m") != std::wstring::npos ||
        d.find(L"radeon(tm) graphics") != std::wstring::npos ||
        d.find(L"amd radeon graphics") != std::wstring::npos) {
        return true;
    }
    const SIZE_T oneGiB = (SIZE_T)1024u * 1024u * 1024u;
    if (a.dedicatedVram <= oneGiB &&
        d.find(L"geforce") == std::wstring::npos &&
        d.find(L"rtx") == std::wstring::npos &&
        d.find(L"gtx") == std::wstring::npos &&
        d.find(L"quadro") == std::wstring::npos &&
        d.find(L"rx ") == std::wstring::npos &&
        d.find(L"arc a") == std::wstring::npos &&
        d.find(L"arc b") == std::wstring::npos) {
        return true;
    }
    return false;
}

// Lógica pura de selección de adaptador hardware (índice dentro de `hw`, o -1 si "auto" / no encontrado).
static int selectHardwareAdapterIndex(const std::vector<AdapterCandidate>& hw, const std::wstring& reqRaw,
                                      bool hasMonitorLuid, const LUID& monitorLuid) {
    std::wstring req = toLowerW(trimW(reqRaw));
    if (req.empty() || req == L"auto" || hw.empty()) return -1;

    bool allDigits = true;
    for (wchar_t ch : req) {
        if (ch < L'0' || ch > L'9') { allDigits = false; break; }
    }
    if (allDigits) {
        wchar_t* end = nullptr;
        unsigned long idx = wcstoul(req.c_str(), &end, 10);
        if (end != req.c_str() && *end == L'\0' && idx < hw.size()) return (int)idx;
        if (req.size() < 3) return -1; // índice fuera de rango (no confundir "2" con un dígito suelto del nombre)
    }

    if (req == L"igpu" || req == L"integrada") {
        for (size_t i = 0; i < hw.size(); i++) {
            if (isLikelyIntegratedGpu(hw[i])) return (int)i;
        }
        return -1;
    }

    if (req == L"secundaria" || req == L"secondary" || req == L"offload") {
        int primaryIdx = -1;
        if (hasMonitorLuid) {
            for (size_t i = 0; i < hw.size(); i++) {
                if (sameLuid(hw[i].luid, monitorLuid)) { primaryIdx = (int)i; break; }
            }
        }
        if (primaryIdx < 0) {
            SIZE_T maxVram = 0;
            primaryIdx = 0;
            for (size_t i = 0; i < hw.size(); i++) {
                if (hw[i].dedicatedVram > maxVram) { maxVram = hw[i].dedicatedVram; primaryIdx = (int)i; }
            }
        }
        // Preferir otra dGPU distinta de la del monitor; si no, una iGPU distinta.
        for (size_t i = 0; i < hw.size(); i++) {
            if ((int)i == primaryIdx) continue;
            if (!isLikelyIntegratedGpu(hw[i])) return (int)i;
        }
        for (size_t i = 0; i < hw.size(); i++) {
            if ((int)i == primaryIdx) continue;
            return (int)i;
        }
        return -1;
    }

    for (size_t i = 0; i < hw.size(); i++) {
        if (hw[i].descLower.find(req) != std::wstring::npos) return (int)i;
    }
    return -1;
}

static ComPtr<IDXGIAdapter1> findRequestedAdapter(const std::wstring& reqRaw, IDXGIAdapter1* monitorAdapter) {
    std::wstring req = toLowerW(trimW(reqRaw));
    if (req.empty() || req == L"auto") return nullptr;

    ComPtr<IDXGIFactory1> fac;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&fac)))) return nullptr;

    bool hasMonLuid = false;
    LUID monLuid{};
    if (monitorAdapter) {
        DXGI_ADAPTER_DESC1 md{};
        if (SUCCEEDED(monitorAdapter->GetDesc1(&md))) {
            monLuid = md.AdapterLuid;
            hasMonLuid = true;
        }
    }

    std::vector<ComPtr<IDXGIAdapter1>> hwAdapters;
    std::vector<AdapterCandidate> hwInfo;
    for (UINT ai = 0; ; ai++) {
        ComPtr<IDXGIAdapter1> ad;
        if (fac->EnumAdapters1(ai, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 d{};
        if (FAILED(ad->GetDesc1(&d))) continue;
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        AdapterCandidate cand{};
        cand.descLower = toLowerW(d.Description);
        cand.dedicatedVram = d.DedicatedVideoMemory;
        cand.luid = d.AdapterLuid;
        cand.software = false;
        hwAdapters.push_back(ad);
        hwInfo.push_back(std::move(cand));
    }

    const int chosen = selectHardwareAdapterIndex(hwInfo, reqRaw, hasMonLuid, monLuid);
    if (chosen < 0 || (size_t)chosen >= hwAdapters.size()) {
        OutputDebugStringA("freegeneration: FG_GPU no coincide con ningun adaptador hardware; se usa el del monitor\n");
        return nullptr;
    }
    return hwAdapters[(size_t)chosen];
}

static bool sameAdapter(IDXGIAdapter1* a, IDXGIAdapter1* b) {
    if (!a || !b) return false;
    DXGI_ADAPTER_DESC1 da{}, db{};
    return SUCCEEDED(a->GetDesc1(&da)) && SUCCEEDED(b->GetDesc1(&db)) && sameLuid(da.AdapterLuid, db.AdapterLuid);
}

static float halfToFloat(uint16_t h) {
    const uint32_t s = uint32_t(h & 0x8000u) << 16, e = (h >> 10) & 0x1Fu, m = h & 0x03FFu;
    if (e == 0) return m ? std::ldexp(float(m), -24) * (s ? -1.0f : 1.0f) : (s ? -0.0f : 0.0f);
    const uint32_t bits = s | ((e == 31 ? 0xFFu : e + 112u) << 23) | (m << 13);
    float out; std::memcpy(&out, &bits, 4); return out;
}

static int decodeCutSignal(uint16_t rx, uint16_t ry) {
    const float x = halfToFloat(rx);
    const float y = halfToFloat(ry);
    if (!(x >= 59400.0f)) return 0;
    if (y < 0.5f) return 1;
    if (y < 1.5f) return 2;
    return 3;
}

static double queryMonitorRefresh(HWND hwnd) {
    MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
    DEVMODEW dm{}; dm.dmSize = sizeof(dm);
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
        dm.dmDisplayFrequency > 1) {
        return (double)dm.dmDisplayFrequency;
    }
    return 60.0;
}

struct Engine {
    HWND wnd = nullptr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> swap;
    ComPtr<ID3D11Texture2D> backTex;
    ComPtr<ID3D11UnorderedAccessView> back;
    std::unique_ptr<Interpolator> ip;
    FastScaler scaler;
    FastScaler rcasOnly;
    FGNetD3D11 fgnet;
    FGTempD3D11 fgtemp;
    Capture cap;
    InGameHud hud;
    fg_bench::Recorder bench;
    bool hotkeyReg = false;
    bool benchKeyReg = false, fpsKeyReg = false;
    FpsPanel fps;
    std::vector<uint8_t> fpsPixels;
    uint64_t fpsTag = 0;
    unsigned fpsScale = 0;
    double lastRealGapMs = 0.0;
    HANDLE arrived = nullptr, timer = nullptr;

    SIZE capSize{};       // tamaño de la textura capturada por WGC
    SIZE srcSize{};       // tamaño efectivo del área cliente (<= capSize)
    SIZE outSize{};       // tamaño del swapchain (srcSize o monitor si FG_Scale=1)
    D3D11_BOX cropBox{};  // recorte aplicado dentro de capSize
    bool hasCrop = false;

    float flowScale = 0;
    int scaleModeReq = 0;
    int scaleModeUsed = 0;
    int aspectModeUsed = 0;
    bool hdrActive = false;
    UINT flags = 0;
    bool visible = false;

    // Estado del ritmo y telemetría
    int frames = 0;
    int chosen = 1;
    double monitorHz = 60.0;
    INT64 lastCapTime = 0;
    INT64 birthTime = 0;
    double dt100 = 0;     // duración media entre cuadros reales, en 100 ns
    double latMs = 0;     // latencia media de captura + GPU, en ms
    FrameMean meanMs;
    PaceDt paceDt;
    Smoother smoother;
    FractionalPacer fracPacer;
    VideoCadenceDedup videoDedup;
    ComPtr<ID3D11Texture2D> cutStaging[2];
    bool cutStagingPending[2] = {};
    int cutStagingIdx = 0;
    bool lastVideoMode = false;
    Smoother::Out plan[Smoother::MAX]{};
    INT64 planBase100 = 0;
    int planIdx = 0, planCount = 0;
    bool usingSmoothPlan = false;

    // Modo clásico (sin FG_Smooth ni FG_Adaptive=2) / extrapolación / baja latencia
    INT64 base = 0;
    int step = 0, steps = 0;
    bool usingExtrapolate = false;
    bool usingLowLatency = false;

    // Estadísticas por ventana de tiempo (~0.5 s)
    INT64 statStart = 0;
    int statReal = 0, statOut = 0;

    void resetPacing() {
        frames = 0;
        planIdx = planCount = 0;
        step = steps = 0;
        dt100 = 0;
        meanMs = {};
        paceDt.reset();
        fracPacer.reset();
        videoDedup.reset();
        cutStagingPending[0] = cutStagingPending[1] = false;
        planBase100 = 0;
        smoother.live = false;
        smoother.next = 0;
        smoother.shift = 0;
        usingSmoothPlan = false;
        usingExtrapolate = false;
        usingLowLatency = false;
        fgtemp.resetHistory();
    }

    DXGI_FORMAT swapFormat() const {
        return hdrActive ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
    }

    void updateCropFromWindow() {
        RECT client{}, frame{};
        hasCrop = false;
        srcSize = capSize;
        cropBox = { 0, 0, (UINT)capSize.cx, (UINT)capSize.cy, 0, 1 };
        if (capSize.cx < 64 || capSize.cy < 64) return;
        if (!getClientScreenRect(g_target, client) || !getWindowFrameRect(g_target, frame)) return;

        LONG cw = client.right - client.left;
        LONG ch = client.bottom - client.top;
        LONG ox = client.left - frame.left;
        LONG oy = client.top - frame.top;
        if (cw >= 64 && ch >= 64 && ox >= 0 && oy >= 0 && ox + cw <= capSize.cx && oy + ch <= capSize.cy) {
            if (ox != 0 || oy != 0 || cw != capSize.cx || ch != capSize.cy) {
                cropBox = { (UINT)ox, (UINT)oy, 0, (UINT)(ox + cw), (UINT)(oy + ch), 1 };
                srcSize = { cw, ch };
                hasCrop = true;
            }
        }
    }

    SIZE computeTargetOutputSize(int scaleMode, int aspectMode) const {
        if (!scaleMode) return srcSize;
        MONITORINFO mi{}; mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(MonitorFromWindow(g_target, MONITOR_DEFAULTTONEAREST), &mi)) return srcSize;
        LONG mw = mi.rcMonitor.right - mi.rcMonitor.left;
        LONG mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
        if (mw < 64 || mh < 64) return srcSize;
        if (scaleMode == 4 && aspectMode == 0) {
            if (mw >= srcSize.cx && mh >= srcSize.cy && (mw > srcSize.cx || mh > srcSize.cy))
                return { mw, mh };
            return srcSize;
        }
        double fit = (aspectMode == 0)
            ? std::min((double)mw / (double)srcSize.cx, (double)mh / (double)srcSize.cy)
            : std::max((double)mw / (double)srcSize.cx, (double)mh / (double)srcSize.cy);
        if (fit > 1.01) return { mw, mh };
        return srcSize;
    }

    HRESULT createOrResizeSwap(SIZE targetOut) {
        if (targetOut.cx < 64 || targetOut.cy < 64) return E_INVALIDARG;
        back.Reset();
        backTex.Reset();
        const DXGI_FORMAT fmt = swapFormat();
        if (swap) {
            FG_TRY(swap->ResizeBuffers(0, (UINT)targetOut.cx, (UINT)targetOut.cy, fmt, flags));
        } else {
            ComPtr<IDXGIDevice1> dx; ComPtr<IDXGIAdapter> ad; ComPtr<IDXGIFactory2> fac; ComPtr<IDXGIFactory5> f5;
            FG_TRY(dev.As(&dx)); FG_TRY(dx->GetAdapter(&ad)); FG_TRY(ad->GetParent(IID_PPV_ARGS(&fac)));
            dx->SetMaximumFrameLatency(1);
            dx->SetGPUThreadPriority(7); // el juego satura la GPU: sin prioridad, los cuadros generados llegan tarde
            BOOL tear = FALSE;
            if (SUCCEEDED(fac.As(&f5))) f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof(tear));
            flags = tear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
            g_statTearing = (flags != 0) ? 1 : 0;
            DXGI_SWAP_CHAIN_DESC1 d{};
            d.Width = (UINT)targetOut.cx; d.Height = (UINT)targetOut.cy;
            d.Format = fmt; d.SampleDesc.Count = 1; d.BufferCount = tear ? 2 : 3;
            d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_UNORDERED_ACCESS;
            d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; d.Flags = flags;
            HRESULT hr = fac->CreateSwapChainForHwnd(dev.Get(), wnd, &d, nullptr, nullptr, &swap);
            if (FAILED(hr) && hdrActive) {
                // Si el swapchain HDR falla, volver a SDR sin romper el arranque.
                hdrActive = false;
                g_hdrActive = 0;
                d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                hr = fac->CreateSwapChainForHwnd(dev.Get(), wnd, &d, nullptr, nullptr, &swap);
            }
            FG_TRY(hr);
            fac->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
            if (hdrActive) {
                ComPtr<IDXGISwapChain3> sc3;
                UINT support = 0;
                if (SUCCEEDED(swap.As(&sc3)) &&
                    SUCCEEDED(sc3->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709, &support)) &&
                    (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)) {
                    sc3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709);
                }
            }
        }
        ComPtr<ID3D11Texture2D> bb;
        FG_TRY(swap->GetBuffer(0, IID_PPV_ARGS(&bb)));
        FG_TRY(dev->CreateUnorderedAccessView(bb.Get(), nullptr, &back));
        backTex = bb;
        outSize = targetOut;
        return S_OK;
    }

    void initCutStaging() {
        cutStaging[0].Reset();
        cutStaging[1].Reset();
        cutStagingPending[0] = cutStagingPending[1] = false;
        cutStagingIdx = 0;
        if (!dev) return;
        D3D11_TEXTURE2D_DESC sd{};
        sd.Width = 1; sd.Height = 1; sd.MipLevels = 1; sd.ArraySize = 1;
        sd.Format = DXGI_FORMAT_R16G16_FLOAT;
        sd.SampleDesc.Count = 1;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (int i = 0; i < 2; i++) {
            if (FAILED(dev->CreateTexture2D(&sd, nullptr, &cutStaging[i]))) cutStaging[i].Reset();
        }
    }

    void enqueueCutReadback() {
        if (!ctx || !ip || !cutStaging[cutStagingIdx]) return;
        ID3D11ShaderResourceView* fwdSrv = ip->flowFwdSrv();
        if (!fwdSrv) return;
        ComPtr<ID3D11Resource> fwdRes;
        fwdSrv->GetResource(&fwdRes);
        if (!fwdRes) return;
        D3D11_BOX b{ 0, 0, 0, 1, 1, 1 };
        ctx->CopySubresourceRegion(cutStaging[cutStagingIdx].Get(), 0, 0, 0, 0, fwdRes.Get(), 0, &b);
        cutStagingPending[cutStagingIdx] = true;
    }

    int pollCutSignalDeferred() {
        const int prevIdx = 1 - cutStagingIdx;
        if (!ctx || !cutStaging[prevIdx] || !cutStagingPending[prevIdx]) return 0;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = ctx->Map(cutStaging[prevIdx].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (FAILED(hr)) return 0; // GPU aún ocupada: cero stalls
        uint16_t raw[2]{};
        if (mapped.pData) std::memcpy(raw, mapped.pData, sizeof raw);
        ctx->Unmap(cutStaging[prevIdx].Get(), 0);
        cutStagingPending[prevIdx] = false;
        return decodeCutSignal(raw[0], raw[1]);
    }

    HRESULT buildFlow() {
        flowScale = Settings::effectiveFlow(g_balance.load(), g_flowScale.load());
        resetPacing();
        HRSRC r = FindResourceW(g_dll, MAKEINTRESOURCEW(1), RT_RCDATA);
        if (!r) return HRESULT_FROM_WIN32(GetLastError());
        HGLOBAL res = LoadResource(g_dll, r);
        if (!res) return HRESULT_FROM_WIN32(GetLastError());
        const char* hlsl = (const char*)LockResource(res);
        DWORD hlslSize = SizeofResource(g_dll, r);
        if (!hlsl || !hlslSize) return E_FAIL;

        ip.reset(new Interpolator);
        ip->perf = g_perf.load() != 0;
        ip->hudOpt = 2.0f * g_ui.load();
        monitorHz = queryMonitorRefresh(g_target);
        HRESULT hr = ip->init(dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy, cap.dxgiFormat(), flowScale, hlsl, hlslSize);
        if (SUCCEEDED(hr)) initCutStaging();
        return hr;
    }

    HRESULT buildSize(SIZE newCapSize) {
        if (newCapSize.cx < 64 || newCapSize.cy < 64) return E_INVALIDARG;
        capSize = newCapSize;
        updateCropFromWindow();
        rcasOnly.reset();
        scaleModeReq = std::clamp(g_scaleMode.load(), 0, 5);
        scaleModeUsed = scaleModeReq;
        aspectModeUsed = std::clamp(g_aspectMode.load(), 0, 2);
        SIZE desiredOut = computeTargetOutputSize(scaleModeUsed, aspectModeUsed);
        FG_TRY(createOrResizeSwap(desiredOut));
        scaler.reset();
        fgnet.reset();
        fgtemp.reset();
        const DXGI_FORMAT sFmt = hdrActive ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
        const bool wantScaleUp = scaleModeUsed && (outSize.cx > srcSize.cx || outSize.cy > srcSize.cy);
        const double fit = wantScaleUp ? std::min((double)outSize.cx / (double)srcSize.cx, (double)outSize.cy / (double)srcSize.cy) : 1.0;
        if (wantScaleUp) {
            HRESULT hrScale = E_FAIL;
            if (scaleModeUsed == 4) {
                hrScale = callScalerInitInteger(scaler, dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                                (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, aspectModeUsed);
            } else if (scaleModeUsed == 5) {
                const float animeSharp = g_sharpen.load() > 0.01f ? std::clamp(g_sharpen.load(), 0.0f, 1.0f) : 0.35f;
                hrScale = callScalerInitAnime(scaler, dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                              (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, animeSharp, aspectModeUsed);
                if (FAILED(hrScale)) {
                    scaler.reset();
                    const float initSharp = g_sharpen.load() > 0.01f ? std::clamp(g_sharpen.load(), 0.0f, 1.0f) : 0.85f;
                    hrScale = callScalerInit(scaler, dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                             (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, initSharp, aspectModeUsed);
                    if (SUCCEEDED(hrScale)) scaleModeUsed = 1;
                }
            } else {
                if ((scaleModeUsed == 2 || scaleModeUsed == 3) && fit > 1.2) {
                    HRSRC nr = FindResourceW(g_dll, MAKEINTRESOURCEW(2), RT_RCDATA);
                    HGLOBAL nres = nr ? LoadResource(g_dll, nr) : nullptr;
                    const char* nhlsl = nres ? (const char*)LockResource(nres) : nullptr;
                    DWORD nhlslSize = nr ? SizeofResource(g_dll, nr) : 0;
                    if (nhlsl && nhlslSize) {
                        hrScale = fgnet.init(dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                             (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, nhlsl, nhlslSize,
                                             scaleModeUsed == 2);
                        if (SUCCEEDED(hrScale)) fgnet.setSharpness(std::clamp(g_sharpen.load(), 0.0f, 1.0f));
                    }
                }
                if (FAILED(hrScale)) {
                    fgnet.reset();
                    const float initSharp = g_sharpen.load() > 0.01f ? std::clamp(g_sharpen.load(), 0.0f, 1.0f) : 0.85f;
                    hrScale = callScalerInit(scaler, dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                             (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, initSharp, aspectModeUsed);
                    if (SUCCEEDED(hrScale)) scaleModeUsed = 1;
                }
            }
            if (FAILED(hrScale)) {
                scaler.reset();
                fgnet.reset();
                scaleModeUsed = 0;
                FG_TRY(createOrResizeSwap(srcSize));
            }
        }
        FG_TRY(buildFlow());
        if (scaleModeUsed == 3 && fgnet.isReady() && ip) {
            HRSRC tr = FindResourceW(g_dll, MAKEINTRESOURCEW(3), RT_RCDATA);
            HGLOBAL tres = tr ? LoadResource(g_dll, tr) : nullptr;
            const char* thlsl = tres ? (const char*)LockResource(tres) : nullptr;
            DWORD thlslSize = tr ? SizeofResource(g_dll, tr) : 0;
            HRESULT hrTemp = E_FAIL;
            if (thlsl && thlslSize) {
                hrTemp = fgtemp.init(dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                     (UINT)outSize.cx, (UINT)outSize.cy, ip->lumaW(), ip->lumaH(),
                                     sFmt, hdrActive, thlsl, thlslSize);
            }
            if (FAILED(hrTemp)) {
                fgtemp.reset();
                HRSRC nr = FindResourceW(g_dll, MAKEINTRESOURCEW(2), RT_RCDATA);
                HGLOBAL nres = nr ? LoadResource(g_dll, nr) : nullptr;
                const char* nhlsl = nres ? (const char*)LockResource(nres) : nullptr;
                DWORD nhlslSize = nr ? SizeofResource(g_dll, nr) : 0;
                if (nhlsl && nhlslSize &&
                    SUCCEEDED(fgnet.init(dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                         (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, nhlsl, nhlslSize, true))) {
                    fgnet.setSharpness(std::clamp(g_sharpen.load(), 0.0f, 1.0f));
                    scaleModeUsed = 2;
                } else {
                    fgnet.reset();
                    const float initSharp = g_sharpen.load() > 0.01f ? std::clamp(g_sharpen.load(), 0.0f, 1.0f) : 0.85f;
                    if (SUCCEEDED(callScalerInit(scaler, dev.Get(), (UINT)srcSize.cx, (UINT)srcSize.cy,
                                                 (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, initSharp, aspectModeUsed))) {
                        scaleModeUsed = 1;
                    } else {
                        scaler.reset();
                        scaleModeUsed = 0;
                        FG_TRY(createOrResizeSwap(srcSize));
                    }
                }
            }
        }
        return S_OK;
    }

    void toggleHud(bool fromApi) {
        if (hud.isVisible()) {
            hud.hide(true);
            return;
        }
        if (!IsWindow(g_target) || IsIconic(g_target)) return;
        if (!fromApi) {
            HWND fg = GetForegroundWindow();
            if (fg && fg != g_target && fg != wnd && !hud.ownsWindow(fg)) return;
        }
        hud.show(g_target);
    }

    void finishBench() {
        if (!bench.active()) return;
        const auto res = bench.stop();
        g_benchActive = 0;
        if (res.ok) {
            char msg[512];
            std::snprintf(msg, sizeof msg, "freegeneration: benchmark guardado: %s (%.1f -> %.1f fps, 1%% low %.1f, p99 %.2f ms)\n",
                          res.txtPath.c_str(), res.summary.realFps, res.summary.outFps, res.summary.low1Fps, res.summary.p99Ms);
            OutputDebugStringA(msg);
        }
    }

    void toggleBench() {
        if (bench.active()) {
            finishBench();
            return;
        }
        fg_bench::Meta meta{};
        meta.mode = "windows";
        meta.width = static_cast<uint32_t>(outSize.cx > 0 ? outSize.cx : srcSize.cx);
        meta.height = static_cast<uint32_t>(outSize.cy > 0 ? outSize.cy : srcSize.cy);
        meta.hz = monitorHz;
        meta.mult = g_mult.load();
        meta.adaptive = g_adaptive.load();
        meta.targetFps = g_targetFps.load();
        meta.smooth = (g_smooth.load() != 0) || (g_videoMode.load() != 0);
        meta.lowLatency = (g_lowLatency.load() != 0) && (g_videoMode.load() == 0);
        meta.extrapolate = (g_extrapolate.load() != 0) && (g_videoMode.load() == 0);
        meta.perf = g_perf.load() != 0;
        meta.flow = g_flowScale.load();
        meta.hdr = hdrActive;
        bench.start(meta, now() / 1e4);
        g_benchActive = 1;
        OutputDebugStringA("freegeneration: benchmark CSV iniciado (F7 para detener)\n");
    }

    static LRESULT CALLBACK overlayWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto* self = reinterpret_cast<Engine*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self) {
            if (msg == WM_HOTKEY && wp == ID_HOTKEY_HUD) {
                self->toggleHud(false);
                return 0;
            }
            if (msg == WM_HOTKEY && wp == ID_HOTKEY_FPS) {
                self->fps.next();
                return 0;
            }
            if (msg == WM_HOTKEY && wp == ID_HOTKEY_BENCH) {
                self->toggleBench();
                return 0;
            }
            if (msg == WM_FG_TOGGLE_HUD) {
                self->toggleHud(true);
                return 0;
            }
            if (msg == WM_FG_TOGGLE_BENCH) {
                self->toggleBench();
                return 0;
            }
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    void resetGraphics() {
        scaler.reset();
        rcasOnly.reset();
        fgnet.reset();
        fgtemp.reset();
        cutStaging[0].Reset();
        cutStaging[1].Reset();
        cutStagingPending[0] = cutStagingPending[1] = false;
        videoDedup.reset();
        ip.reset();
        cap.stop();
        back.Reset();
        backTex.Reset();
        swap.Reset();
        ctx.Reset();
        dev.Reset();
        hdrActive = false;
        g_hdrActive = 0;
    }

    HRESULT initOnAdapter(IDXGIAdapter1* adapter, bool wantHdr) {
        resetGraphics();
        HRESULT hr = adapter
            ? D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                &dev, nullptr, &ctx)
            : D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                &dev, nullptr, &ctx);
        if (FAILED(hr)) return hr;

        ComPtr<ID3D10Multithread> mt; // la captura usa el dispositivo desde un hilo de Windows
        if (SUCCEEDED(dev.As(&mt))) mt->SetMultithreadProtected(TRUE);

        SIZE s{};
        hr = cap.start(dev.Get(), g_target, arrived, s, wantHdr);
        if (FAILED(hr)) { resetGraphics(); return hr; }
        hdrActive = (cap.dxgiFormat() == Capture::DXGI_HDR);
        g_hdrActive = hdrActive ? 1 : 0;
        fps.sync(readEnvBool("FG_SHOW_FPS") != 0);
        statStart = now();
        hr = buildSize(s);
        if (SUCCEEDED(hr) && !hdrActive && cap.dxgiFormat() == Capture::DXGI_HDR) {
            // El swapchain HDR hizo fallback a SDR: alinear captura e interpolador a SDR para no mezclar formatos.
            cap.stop();
            hr = cap.start(dev.Get(), g_target, arrived, s, false);
            if (SUCCEEDED(hr)) {
                hdrActive = false;
                g_hdrActive = 0;
                hr = buildSize(s);
            }
        }
        if (FAILED(hr)) resetGraphics();
        return hr;
    }

    HRESULT init() {
        WNDCLASSW wc{}; wc.lpfnWndProc = overlayWndProc; wc.hInstance = g_dll; wc.lpszClassName = L"FreegenerationOverlay";
        RegisterClassW(&wc);
        wnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                              wc.lpszClassName, L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, g_dll, this);
        if (!wnd) return HRESULT_FROM_WIN32(GetLastError());
        SetLayeredWindowAttributes(wnd, 0, 255, LWA_ALPHA); // opaca, pero los clics pasan al juego
        g_overlayWnd.store(wnd, std::memory_order_release);
        hotkeyReg = RegisterHotKey(wnd, ID_HOTKEY_HUD, MOD_NOREPEAT, VK_INSERT) != FALSE;
        benchKeyReg = RegisterHotKey(wnd, ID_HOTKEY_BENCH, MOD_NOREPEAT, VK_F7) != FALSE;
        g_hudKeyOk = hotkeyReg ? 1 : 0;

        HudCallbacks hcb{};
        hcb.mult        = &g_mult;
        hcb.flowScale   = &g_flowScale;
        hcb.perf        = &g_perf;
        hcb.ui          = &g_ui;
        hcb.adaptive    = &g_adaptive;
        hcb.targetFps   = &g_targetFps;
        hcb.smooth      = &g_smooth;
        hcb.scaleMode   = &g_scaleMode;
        hcb.lowLatency  = &g_lowLatency;
        hcb.extrapolate = &g_extrapolate;
        hcb.sharpen     = &g_sharpen;
        hcb.paused      = &g_paused;
        hcb.statActive  = &g_statActive;
        hcb.statRealFps = &g_statRealFps;
        hcb.statOutFps  = &g_statOutFps;
        hcb.statMult    = &g_statMult;
        hcb.statGpuMs   = &g_statGpuMs;
        hcb.statTearing = &g_statTearing;
        hcb.hdrActive   = &g_hdrActive;
        hcb.profileLabel = copyProfileLabel;
        hud.create(g_dll, hcb);

        arrived = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        timer = CreateWaitableTimerExW(nullptr, nullptr, 2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        if (!arrived || !timer) return HRESULT_FROM_WIN32(GetLastError());

        // Elegir la GPU pedida por FG_GPU (Dual-GPU offload) o la del monitor del juego; con fallback seguro.
        HMONITOR mon = MonitorFromWindow(g_target, MONITOR_DEFAULTTONEAREST);
        bool monHdr = false;
        ComPtr<IDXGIAdapter1> monitorAdapter = findAdapterForMonitor(mon, monHdr);
        const bool wantHdr = (g_envHdr == 1) || (g_envHdr == -1 && monHdr);
        const std::wstring gpuPref = readGpuPreference();
        ComPtr<IDXGIAdapter1> requestedAdapter = findRequestedAdapter(gpuPref, monitorAdapter.Get());

        HRESULT hr = E_FAIL;
        if (requestedAdapter && !sameAdapter(requestedAdapter.Get(), monitorAdapter.Get())) {
            hr = initOnAdapter(requestedAdapter.Get(), wantHdr);
            if (FAILED(hr)) {
                OutputDebugStringA("freegeneration: FG_GPU fallo en D3D11/WGC; volviendo a la GPU del monitor del juego\n");
            }
        }
        if (FAILED(hr) && monitorAdapter) {
            hr = initOnAdapter(monitorAdapter.Get(), wantHdr);
        }
        if (FAILED(hr)) {
            hr = initOnAdapter(nullptr, wantHdr);
        }
        return hr;
    }

    void setVisible(bool v) {
        if (v == visible) return;
        visible = v;
        if (v) fpsKeyReg = RegisterHotKey(wnd, ID_HOTKEY_FPS, MOD_SHIFT | MOD_NOREPEAT, VK_F3) != FALSE;
        else {
            if (fpsKeyReg) UnregisterHotKey(wnd, ID_HOTKEY_FPS);
            fpsKeyReg = false;
            fps.clear();
        }
        ShowWindow(wnd, v ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (v) hud.ensureTopmost();
        else g_statActive = 0;
    }

    // Sigue al área cliente del juego (o al monitor completo cuando escala).
    // Devuelve false si no es la ventana activa o está pausado: entonces no se dibuja nada encima.
    bool follow() {
        if (g_paused.load() != 0) {
            setVisible(false);
            resetPacing();
            return false;
        }
        HWND fg = GetForegroundWindow(); // NULL un instante mientras Windows cambia de ventana: no cuenta
        const bool ownFocus = (fg == g_target || fg == wnd || hud.ownsWindow(fg));
        if ((fg && !ownFocus) || IsIconic(g_target)) {
            setVisible(false);
            resetPacing();
            return false;
        }
        RECT r{}, own{};
        if (scaler.isReady() || fgnet.isReady()) {
            MONITORINFO mi{}; mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(MonitorFromWindow(g_target, MONITOR_DEFAULTTONEAREST), &mi)) return true;
            r = mi.rcMonitor;
        } else {
            if (!getClientScreenRect(g_target, r)) return true;
        }
        r.right = r.left + outSize.cx;
        r.bottom = r.top + outSize.cy;
        GetWindowRect(wnd, &own);
        if (!EqualRect(&r, &own)) {
            SetWindowPos(wnd, HWND_TOPMOST, r.left, r.top, outSize.cx, outSize.cy, SWP_NOACTIVATE);
            hud.ensureTopmost();
        }
        return true;
    }

    void updateStats(bool didReal, bool didOut) {
        if (didReal) statReal++;
        if (didOut) statOut++;
        INT64 tNow = now();
        double elapsedSec = (tNow - statStart) / 1e7;
        if (elapsedSec >= 0.5) {
            const bool paused = g_paused.load() != 0;
            g_statRealFps = (float)(statReal / elapsedSec);
            g_statOutFps = paused ? 0.0f : (float)(statOut / elapsedSec);
            fps.update(g_statRealFps.load(), g_statOutFps.load());
            g_statMult = paused ? 1 : chosen;
            g_statActive = (!paused && visible) ? 1 : 0;
            statReal = 0;
            statOut = 0;
            statStart = tNow;
        }
    }

    void drawFps() {
        if (!fps.mode || !fps.out || !backTex) return;
        const unsigned width = unsigned(outSize.cx), height = unsigned(outSize.cy);
        unsigned scale = std::max(1u, height / 288);
        const uint64_t tag = fps.revision * 2 + hdrActive;
        if (tag != fpsTag) fps.layout(false);
        while (scale > 1 && (fps.w + 2) * scale > width) --scale;
        unsigned w = fps.w * scale, h = fps.h * scale, edge = 2 * scale;
        if (w + edge > width || h + edge > height) return;
        unsigned pitch = w * (hdrActive ? 8 : 4);
        if (tag != fpsTag || scale != fpsScale) {
            fpsPixels.resize(pitch * h);
            fps.paint(fpsPixels.data(), scale, hdrActive ? FpsPanel::RGBA16 : FpsPanel::RGBA, hdrActive);
            fpsTag = tag;
            fpsScale = scale;
        }
        D3D11_BOX box{width - w - edge, edge, 0, width - edge, edge + h, 1};
        ctx->UpdateSubresource(backTex.Get(), 0, &box, fpsPixels.data(), pitch, 0);
    }

    void renderAndPresent(float t) {
        ID3D11UnorderedAccessView* finalOut = back.Get();
        ID3D11UnorderedAccessView* targetUav = fgnet.isReady()
            ? fgnet.inputUav()
            : (scaler.isReady() ? scaler.inputUav() : (rcasOnly.isReady() ? rcasOnly.inputUav() : finalOut));
        ip->render(t, targetUav);
        if (fgnet.isReady() && fgtemp.isReady()) {
            const bool isRealFrame = (std::fabs(t - 1.0f) < 0.001f);
            ID3D11Texture2D* baseTex = fgnet.run(false);
            fgtemp.present(fgnet.inputSrv(), baseTex, fgnet.baseSrv(),
                           ip->flowFwdSrv(), ip->flowBwdSrv(), ip->hudMaskSrv(),
                           isRealFrame, std::clamp(g_sharpen.load(), 0.0f, 1.0f),
                           backTex.Get(), finalOut);
        } else if (fgnet.isReady()) {
            fgnet.present(backTex.Get(), finalOut);
        } else if (scaler.isReady()) {
            scaler.apply(finalOut);
        } else if (rcasOnly.isReady()) {
            rcasOnly.apply(finalOut);
        }
        drawFps();
        ctx->Flush();
    }

    HRESULT onFrame() {
        ComPtr<ID3D11Texture2D> tex; SIZE s{}; INT64 capTime = 0;
        HRESULT hr = cap.latest(tex, s, capTime);
        if (hr != S_OK) return hr;
        if (s.cx != capSize.cx || s.cy != capSize.cy) { // el siguiente cuadro ya llega con el tamaño nuevo
            tex.Reset(); cap.release();
            if (s.cx < 64 || s.cy < 64) return S_FALSE;
            FG_TRY(cap.resize(s));
            return buildSize(s);
        }

        if (g_paused.load() != 0) {
            tex.Reset(); cap.release();
            setVisible(false);
            resetPacing();
            updateStats(true, false);
            return S_FALSE;
        }

        // Cambios en vivo desde la GUI / API externa
        const int wantScale = std::clamp(g_scaleMode.load(), 0, 5);
        const int wantAspect = std::clamp(g_aspectMode.load(), 0, 2);
        if (wantScale != scaleModeReq || wantAspect != aspectModeUsed) {
            tex.Reset(); cap.release();
            return buildSize(capSize);
        }
        if (std::fabs(flowScale - Settings::effectiveFlow(g_balance.load(), g_flowScale.load())) > 1e-4f) {
            if (fgtemp.isReady()) {
                tex.Reset(); cap.release();
                return buildSize(capSize);
            }
            FG_TRY(buildFlow());
        }
        ip->perf = g_perf.load() != 0 || meanMs.performance(g_balance.load(), double(srcSize.cx) * srcSize.cy, meanMs.value, chosen);
        ip->hudOpt = 2.0f * g_ui.load();

        // Nitidez RCAS en vivo: modo ligero RCAS-only sin coste cuando FG_SHARPEN <= 0.01.
        const float wantSharp = std::clamp(g_sharpen.load(), 0.0f, 1.0f);
        const bool needRcas = (wantSharp > 0.01f) && !scaler.isReady() && !fgnet.isReady();
        if (needRcas && (!rcasOnly.isReady() || rcasOnly.outW() != (UINT)outSize.cx || rcasOnly.outH() != (UINT)outSize.cy)) {
            const DXGI_FORMAT sFmt = hdrActive ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
            if (FAILED(rcasOnly.initRcas(dev.Get(), (UINT)outSize.cx, (UINT)outSize.cy, sFmt, hdrActive, wantSharp))) {
                rcasOnly.reset();
            }
        } else if (!needRcas && rcasOnly.isReady()) {
            rcasOnly.reset();
        }
        if (rcasOnly.isReady()) rcasOnly.setSharpness(wantSharp);
        if (scaler.isReady() && !scaler.isInteger())
            scaler.setSharpness(wantSharp > 0.01f ? wantSharp : (scaleModeUsed == 5 ? 0.35f : 0.85f));
        if (fgnet.isReady()) fgnet.setSharpness(wantSharp);

        // Actualizar recorte del área cliente si el usuario movió/cambió el borde de la ventana
        SIZE oldSrc = srcSize;
        updateCropFromWindow();
        if (srcSize.cx != oldSrc.cx || srcSize.cy != oldSrc.cy) {
            tex.Reset(); cap.release();
            return buildSize(capSize);
        }

        if (!follow()) { cap.release(); return S_FALSE; }

        const bool videoMode = g_videoMode.load() != 0;
        if (!videoMode && lastVideoMode) {
            videoDedup.reset();
            cutStagingPending[0] = cutStagingPending[1] = false;
        }
        lastVideoMode = videoMode;

        const INT64 t0 = now();
        ip->push(tex.Get(), hasCrop ? &cropBox : nullptr);
        if (videoMode) enqueueCutReadback();
        ctx->Flush();
        tex.Reset(); cap.release();
        const INT64 t1 = now();

        // Lectura diferida 1x1 R16G16_FLOAT con DO_NOT_WAIT (cero stalls en D3D11), solo bajo FG_VIDEO=1.
        int cutSigDeferred = 0;
        if (videoMode) {
            cutSigDeferred = pollCutSignalDeferred();
            cutStagingIdx = 1 - cutStagingIdx;
        }

        if (!birthTime) birthTime = t1; // mismo reloj QPC que now() en present()
        const double d100 = double(capTime - lastCapTime);
        lastCapTime = capTime;
        const double maxGap100 = videoMode ? 2.5e6 : 1e6; // vídeo/anime: tolerar hasta 250 ms (cadencia 12 fps / pausas cortas)
        const bool steady = ++frames > 1 && d100 > 0 && d100 < maxGap100;
        const double gapMs = d100 / 1e4;
        if (frames > 1) fps.sample(gapMs);
        lastRealGapMs = steady ? gapMs : 0.0;
        if (!steady) {
            paceDt.reset();
            videoDedup.reset();
            dt100 = 0;
            meanMs = {};
        } else if (videoMode) {
            if (cutSigDeferred == 1) videoDedup.reset(); // corte real de escena
            const auto dedup = videoDedup.feed(cutSigDeferred == 3, d100);
            if (!dedup.skip) {
                const double effD100 = dedup.effectiveDt;
                dt100 = paceDt.add(effD100, 0.30, 2.25, 0.08);
                meanMs.add(effD100 / 1e4);
                lastRealGapMs = effD100 / 1e4;
            }
        } else {
            dt100 = paceDt.add(d100);
            meanMs.add(gapMs);
        }

        const int cfgTarget = g_targetFps.load();
        const int cfgAdapt = g_adaptive.load();
        const double hz = monitorHz > 1.0 ? monitorHz : queryMonitorRefresh(g_target);
        const double goalFps = cfgTarget > 0 ? (double)cfgTarget : hz;
        const double goalMs = goalFps > 0 ? 1000.0 / goalFps : 0.0;
        const double refreshMs = hz > 1.0 ? 1000.0 / hz : 0.0;
        const bool fill = (cfgAdapt == 2 && goalMs > 0.0);

        if (steady) {
            const double ratio = goalMs > 0.0 ? (meanMs.value / goalMs) : 1.0;
            if (fill) chosen = 1 + fillGaps(ratio, chosen > 1);
            else if (cfgAdapt == 1 && goalMs > 0.0) chosen = adaptiveMultiplier(ratio, chosen);
            else chosen = g_mult.load();
        } else {
            chosen = 1;
        }
        g_statMult = chosen;

        // Latencia estimada del procesado de este cuadro
        const double curLat = std::max(0.0, (t1 - t0) / 1e4);
        latMs += (curLat - latMs) * (latMs == 0.0 ? 1.0 : (curLat > latMs ? 0.3 : 0.05));
        g_statGpuMs = (float)latMs;

        updateStats(true, false);

        // En modo vídeo/anime (FG_VIDEO=1) priorizamos ritmo suave (Smoother) y evitamos baja latencia / extrapolación.
        const bool wantExtrapolate = !videoMode && (g_extrapolate.load() != 0) && steady && chosen > 1;
        const bool wantFracLowLat = !videoMode && !wantExtrapolate && fill && (g_lowLatency.load() != 0) && (g_smooth.load() == 0) && chosen > 1 && dt100 > 0;
        const bool wantSmooth = !wantExtrapolate && !wantFracLowLat && (videoMode || ((g_extrapolate.load() == 0) && (g_smooth.load() != 0 || fill))) && chosen > 1;
        const bool wantLowLatency = !videoMode && !wantExtrapolate && !wantSmooth && !wantFracLowLat && (g_lowLatency.load() != 0) && steady && chosen > 1;
        if (wantFracLowLat) {
            usingSmoothPlan = true;
            usingExtrapolate = false;
            usingLowLatency = true;
            smoother.live = false;
            smoother.next = 0;
            smoother.shift = 0;
            planBase100 = t1;
            planCount = fracPacer.plan(dt100 / 1e4, std::max(goalMs, refreshMs), refreshMs, plan);
            planIdx = 0;
        } else if (wantSmooth) {
            usingSmoothPlan = true;
            usingExtrapolate = false;
            usingLowLatency = false;
            fracPacer.reset();
            planBase100 = birthTime;
            const double atMs = (t1 - birthTime) / 1e4;
            const double paceMs = fill ? std::max(goalMs, refreshMs) : 0.0;
            planCount = smoother.plan(atMs, latMs, chosen, refreshMs, plan, paceMs);
            planIdx = 0;
        } else {
            usingSmoothPlan = false;
            usingExtrapolate = wantExtrapolate;
            usingLowLatency = wantLowLatency;
            fracPacer.reset();
            if (!videoMode || frames <= 1 || d100 >= 2.5e6) {
                smoother.live = false;
                smoother.next = 0;
                smoother.shift = 0;
            }
            base = t1;
            step = 0;
            steps = steady ? chosen : 1;
        }
        return present();
    }

    // Espera híbrida: temporizador de alta resolución hasta ~0,4 ms antes + spin-tail corto con QPC/YieldProcessor.
    // Devuelve false si se armó el temporizador (volver al bucle de mensajes Win32); true si ya toca presentar.
    bool waitUntil(INT64 target100) {
        static constexpr INT64 kSpinThreshold100 = 5000; // 0,5 ms en unidades de 100 ns
        static constexpr INT64 kWakeLead100      = 4000; // despertar ~0,4 ms antes
        static constexpr INT64 kMaxSpin100       = 6000; // tope ~0,6 ms para no bloquear mensajes Win32

        INT64 cur = now();
        const INT64 wait = target100 - cur;
        if (wait <= 0) return true;
        if (wait > kSpinThreshold100) {
            LARGE_INTEGER due;
            due.QuadPart = -(wait - kWakeLead100);
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
            return false;
        }
        const INT64 spinLimit = cur + kMaxSpin100;
        for (;;) {
            cur = now();
            if (cur >= target100 || cur >= spinLimit) break;
            YieldProcessor();
        }
        return true;
    }

    HRESULT present() {
        if (usingSmoothPlan) {
            while (planIdx < planCount) {
                const INT64 target100 = planBase100 + (INT64)std::llround(plan[planIdx].at * 1e4);
                if (!waitUntil(target100)) return S_OK;
                const float t = plan[planIdx++].t;
                renderAndPresent(t);
                HRESULT hr = swap->Present(0, flags ? DXGI_PRESENT_ALLOW_TEARING : 0);
                if (FAILED(hr)) return hr;
                if (bench.active()) {
                    const bool isReal = (t == 1.0f);
                    bench.record(now() / 1e4, -1.0, isReal ? lastRealGapMs : 0.0, latMs, isReal, t, planCount, false, 0.0);
                }
                setVisible(true);
                updateStats(false, true);
            }
            return S_OK;
        }

        // Extrapolación experimental (t=1.0 inmediato, luego t=1+k/M) y modo clásico (normal o baja latencia VRR).
        while (step < steps) {
            const double gap100 = usingLowLatency ? lowLatencyGap(dt100 / steps, monitorHz > 1.0 ? 1e7 / monitorHz : 0.0) : dt100 / steps;
            const INT64 target100 = base + (INT64)(gap100 * step);
            if (!waitUntil(target100)) return S_OK;
            const float t = usingExtrapolate
                ? (step == 0 ? 1.0f : 1.0f + (float)step / steps)
                : (float)(step + 1) / steps;
            step++;
            renderAndPresent(t);
            HRESULT hr = swap->Present(0, flags ? DXGI_PRESENT_ALLOW_TEARING : 0);
            if (FAILED(hr)) return hr;
            if (bench.active()) {
                const bool isReal = (t == 1.0f);
                bench.record(now() / 1e4, -1.0, isReal ? lastRealGapMs : 0.0, latMs, isReal, t, steps, false, 0.0);
            }
            setVisible(true);
            updateStats(false, true);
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
            else if (w == WAIT_TIMEOUT) {
                follow();
                updateStats(false, false);
            }
            else if (w == WAIT_FAILED) return HRESULT_FROM_WIN32(GetLastError());
            for (MSG m; PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE);) {
                if (hud.translateMessage(&m)) continue;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (FAILED(hr)) return hr; // p. ej. controlador reiniciado: se quita el overlay y el juego sigue
        }
    }

    ~Engine() {
        finishBench();
        g_overlayWnd.store(nullptr, std::memory_order_release);
        if (wnd && fpsKeyReg) UnregisterHotKey(wnd, ID_HOTKEY_FPS);
        if (wnd && hotkeyReg) {
            UnregisterHotKey(wnd, ID_HOTKEY_HUD);
            hotkeyReg = false;
        }
        if (wnd && benchKeyReg) {
            UnregisterHotKey(wnd, ID_HOTKEY_BENCH);
            benchKeyReg = false;
        }
        hud.destroy();
        g_paused = 0;
        g_hdrActive = 0;
        g_statActive = 0;
        g_statRealFps = 0.0f;
        g_statOutFps = 0.0f;
        g_statMult = 1;
        g_statGpuMs = 0.0f;
        g_statTearing = 0;
        scaler.reset();
        rcasOnly.reset();
        fgnet.reset();
        fgtemp.reset();
        cutStaging[0].Reset();
        cutStaging[1].Reset();
        backTex.Reset();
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
    g_statActive = 0;
    g_statRealFps = 0.0f;
    g_statOutFps = 0.0f;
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

// Cuadros mostrados por cada cuadro real: 1 (sin generar) a 6.
FG_API void SetMultiplier(int m) { g_mult = std::min(std::max(m, 1), 6); }

// Resolución del flujo óptico respecto al juego: 0,25 a 1.
FG_API void SetFlowScale(float s) { if (s == s) g_flowScale = std::min(std::max(s, 0.25f), 1.0f); }

// Modo rendimiento: 0 normal, 1 rápido.
FG_API void SetPerformance(int p) { g_perf = p ? 1 : 0; }
FG_API void SetBalance(int mode) { g_balance = std::clamp(mode, 0, 2); }

// Protección del HUD: 0 a 1.
FG_API void SetUiThreshold(float u) { if (u == u) g_ui = std::min(std::max(u, 0.0f), 1.0f); }

// Modo adaptativo: 0 fijo, 1 adaptativo entero, 2 rellenar hasta objetivo.
FG_API void SetAdaptive(int a) { g_adaptive = std::min(std::max(a, 0), 2); }

// Objetivo de FPS para modos adaptativos (0 = Hz de la pantalla).
FG_API void SetTargetFps(int fps) { g_targetFps = std::min(std::max(fps, 0), 1000); }

// Suavizado de ritmo (FG_Smooth): 0 apagado, 1 encendido (ignorado si FG_EXTRAPOLATE=1).
FG_API void SetSmooth(int s) { g_smooth = (s && !g_extrapolate.load()) ? 1 : 0; }

// Escalado (FG_Scale): 0 no, 1 rápido (Lanczos3 + RCAS), 2 calidad (FGNet v2), 3 híbrido (FGNet v2 + FGTemp), 4 entero (pixel art), 5 anime (2D/cel).
FG_API void SetScale(int s) { g_scaleMode = std::clamp(s, 0, 5); }

// Relación de aspecto al escalar (FG_Aspect): 0 mantener (barras), 1 llenar (recorta sobrante), 2 estirar.
FG_API void SetAspect(int a) { g_aspectMode = std::clamp(a, 0, 2); }

// Modo Vídeo/Anime 24 fps (FG_Video): 0 apagado, 1 encendido (prioriza ritmo suave y tolerancia a pulldown 3:2).
FG_API void SetVideo(int v) { g_videoMode = v ? 1 : 0; }

// GPU para Dual-GPU offload (FG_GPU): "auto", "igpu"/"integrada", "secundaria"/"secondary"/"offload", índice ("0", "1"...) o subcadena.
// Aplica en el siguiente Init().
FG_API void SetGpu(const wchar_t* gpu) {
    std::wstring clean = gpu ? trimW(gpu) : L"";
    if (clean.empty()) clean = L"auto";
    AcquireSRWLockExclusive(&g_gpuLock);
    lstrcpynW(g_gpuPref, clean.c_str(), (int)(sizeof(g_gpuPref) / sizeof(g_gpuPref[0])));
    g_gpuSetByApi = true;
    ReleaseSRWLockExclusive(&g_gpuLock);
}

// GPU por índice numérico (< 0 equivale a "auto"). Aplica en el siguiente Init().
FG_API void SetGpuIndex(int idx) {
    if (idx < 0) {
        SetGpu(L"auto");
        return;
    }
    wchar_t buf[32]{};
    swprintf_s(buf, L"%d", idx);
    SetGpu(buf);
}

FG_API void fgGetGpu(wchar_t* out, int n) {
    if (!out || n <= 0) return;
    std::wstring cur = readGpuPreference();
    if (cur.empty()) cur = L"auto";
    lstrcpynW(out, cur.c_str(), n);
}

// Pausa o reanuda la interpolación sin detener el Engine ni el atajo Insert.
FG_API void SetPaused(int p) { g_paused = p ? 1 : 0; }

// Modo baja latencia (FG_LOW_LATENCY): 0 apagado, 1 encendido (adelanta el cuadro real; ideal con VRR).
FG_API void fgSetLowLatency(int v) { g_lowLatency = v ? 1 : 0; }
FG_API int  fgGetLowLatency() { return g_lowLatency.load(); }

// Extrapolación experimental (FG_EXTRAPOLATE): 0 apagado, 1 encendido (real al instante + t > 1; anula Suavizar).
FG_API void fgSetExtrapolate(int v) {
    const int on = v ? 1 : 0;
    g_extrapolate = on;
    if (on) g_smooth = 0;
}
FG_API int  fgGetExtrapolate() { return g_extrapolate.load(); }

// Nitidez RCAS opcional (FG_SHARPEN): 0.0 apagado (0 coste) a 1.0 máximo.
FG_API void  fgSetSharpen(float v) { if (std::isfinite(v)) g_sharpen = std::clamp(v, 0.0f, 1.0f); }
FG_API float fgGetSharpen() { return g_sharpen.load(); }

// Texto del título del menú in-game, p. ej. «Perfil: juego.exe» (vacío: título normal).
FG_API void fgSetProfileLabel(const wchar_t* s) {
    AcquireSRWLockExclusive(&g_labelLock);
    lstrcpynW(g_label, s ? s : L"", (int)(sizeof(g_label) / sizeof(g_label[0])));
    ReleaseSRWLockExclusive(&g_labelLock);
}

// 1 mientras el motor sigue vivo; 0 si se detuvo solo (juego cerrado, controlador reiniciado...).
FG_API int fgIsRunning() {
    AcquireSRWLockShared(&g_lock);
    const int alive = g_thread && WaitForSingleObject(g_thread, 0) == WAIT_TIMEOUT;
    ReleaseSRWLockShared(&g_lock);
    return alive;
}

// 0 si otro programa ya tenía cogida la tecla Insert.
FG_API int fgHudKeyOk() { return g_hudKeyOk.load(); }

// Muestra u oculta el menú HUD in-game (equivalente a pulsar Insert).
FG_API void ToggleHud() {
    HWND w = g_overlayWnd.load(std::memory_order_acquire);
    if (w && IsWindow(w)) PostMessageW(w, WM_FG_TOGGLE_HUD, 0, 0);
}

// Inicia o detiene la grabación de benchmark CSV (equivalente a pulsar F7).
FG_API void fgToggleBench() {
    HWND w = g_overlayWnd.load(std::memory_order_acquire);
    if (w && IsWindow(w)) PostMessageW(w, WM_FG_TOGGLE_BENCH, 0, 0);
}
FG_API int fgIsBenchActive() { return g_benchActive.load(); }

// Lee los ajustes actuales en vivo (incluyendo cambios hechos desde el HUD in-game).
FG_API void GetSettings(int* mult, float* flow, int* perf, float* ui, int* adaptive,
                        int* targetFps, int* smooth, int* scale, int* paused) {
    if (mult)      *mult      = g_mult.load();
    if (flow)      *flow      = g_flowScale.load();
    if (perf)      *perf      = g_perf.load();
    if (ui)        *ui        = g_ui.load();
    if (adaptive)  *adaptive  = g_adaptive.load();
    if (targetFps) *targetFps = g_targetFps.load();
    if (smooth)    *smooth    = g_smooth.load();
    if (scale)     *scale     = g_scaleMode.load();
    if (paused)    *paused    = g_paused.load();
}

// Estado y métricas actuales del motor en vivo.
FG_API void GetStats(int* active, float* realFps, float* outFps, int* mult) {
    if (active)  *active  = g_statActive.load();
    if (realFps) *realFps = g_statRealFps.load();
    if (outFps)  *outFps  = g_statOutFps.load();
    if (mult)    *mult    = g_statMult.load();
}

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
