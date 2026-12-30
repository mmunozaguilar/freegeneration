// Interfaz gráfica nativa Win32 para freegeneration (Windows 10 1903+ / 11 x64).
// 0 dependencias externas, DPI-aware, bandeja del sistema, atajo global Ctrl+Alt+S,
// perfiles por juego (.exe), auto-activación y ajustes en vivo.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wininet.h>
#include <bcrypt.h>
#include <commdlg.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shlobj.h>
#include <objbase.h>
#include <objidl.h>
#include <gdiplus.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <initializer_list>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <string>
#include <vector>

static constexpr UINT WM_TRAY = WM_APP + 1;
static constexpr UINT WM_UPDATE = WM_APP + 2; // lo manda updateThread: wp = UPD_*, lp = std::wstring* que borra quien lo recibe
static constexpr UINT ID_TRAY_ICON = 1;
static constexpr UINT ID_TIMER_STATS = 1;
static constexpr int  ID_HOTKEY_TOGGLE = 1;
static constexpr int  AUTO_ACTIVATE_TICKS = 3; // ~1,5 s (timer de 500 ms)

// IDs de menú de bandeja
static constexpr UINT IDM_SHOW   = 1001;
static constexpr UINT IDM_TOGGLE = 1002;
static constexpr UINT IDM_EXIT   = 1003; // setup.cpp lo usa para cerrar el programa al actualizar
static constexpr UINT IDM_HUD    = 1004;
static constexpr UINT IDM_UPDATE = 1005;

#ifndef FG_VERSION // la pone build-installer.sh con la etiqueta de git; sin ella no se buscan versiones nuevas
#define FG_VERSION L""
#endif
#ifndef FG_UPDATE_API // prueba.sh las cambia por un servidor local
#define FG_UPDATE_API L"https://api.github.com/repos/mmunozaguilar/freegeneration/releases/latest"
#define FG_UPDATE_FILES L"https://github.com/mmunozaguilar/freegeneration/releases/download/"
#endif
#define FG_UPDATE_PAGE L"https://github.com/mmunozaguilar/freegeneration/releases/latest"

// IDs de controles
enum CtrlId {
    IDC_STATUS_BADGE   = 2001,
    IDC_BTN_TOGGLE     = 2002,
    IDC_PROFILE_COMBO  = 2003,
    IDC_BTN_ADD_PROF   = 2004,
    IDC_BTN_DEL_PROF   = 2005,
    IDC_MULT_COMBO     = 2006,
    IDC_ADAPT_COMBO    = 2007,
    IDC_TARGET_EDIT    = 2008,
    IDC_FLOW_SLIDER    = 2009,
    IDC_FLOW_VAL       = 2010,
    IDC_UI_SLIDER      = 2011,
    IDC_UI_VAL         = 2012,
    IDC_PERF_CHK       = 2013,
    IDC_SMOOTH_CHK     = 2014,
    IDC_SCALE_COMBO    = 2015,
    IDC_AUTO_PROF_CHK  = 2016,
    IDC_AUTO_GLOB_CHK  = 2017,
    IDC_HIDE_CHK       = 2018,
    IDC_LOWLAT_CHK     = 2019,
    IDC_EXTRAP_CHK     = 2020,
    IDC_SHARP_SLIDER   = 2021,
    IDC_SHARP_VAL      = 2022,
    IDC_GPU_COMBO      = 2023,
    IDC_ASPECT_COMBO   = 2024,
    IDC_VIDEO_CHK      = 2025,
    IDC_BALANCE_COMBO  = 2026,
    IDC_NOTICE         = 2027,
    IDC_FILL_CHK       = 2028,
    IDC_BTN_MORE       = 2029,
    IDC_PLATE_FIRST    = 2030  // 1x a 6x y Auto: 2030 a 2036
};

// Firmas de freegeneration.dll cargada dinámicamente
using FnInit             = HRESULT (WINAPI*)();
using FnShutdown         = void    (WINAPI*)();
using FnSetInt           = void    (WINAPI*)(int);
using FnGetInt           = int     (WINAPI*)();
using FnSetFloat         = void    (WINAPI*)(float);
using FnGetFloat         = float   (WINAPI*)();
using FnGetStats         = void    (WINAPI*)(int*, float*, float*, int*);
using FnToggleHud        = void    (WINAPI*)();
using FnSetText          = void    (WINAPI*)(const wchar_t*);
using FnGetSettings      = void    (WINAPI*)(int*, float*, int*, float*, int*, int*, int*, int*, int*);
using FnGetOpenFileNameW = BOOL    (WINAPI*)(LPOPENFILENAMEW);

struct DllApi {
    HMODULE mod = nullptr;
    FnInit        Init = nullptr;
    FnShutdown    Shutdown = nullptr;
    FnSetInt      SetMultiplier = nullptr;
    FnSetFloat    SetFlowScale = nullptr;
    FnSetInt      SetPerformance = nullptr;
    FnSetInt      SetBalance = nullptr;
    FnSetFloat    SetUiThreshold = nullptr;
    FnSetInt      SetAdaptive = nullptr;
    FnSetInt      SetTargetFps = nullptr;
    FnSetInt      SetSmooth = nullptr;
    FnSetInt      SetScale = nullptr;
    FnSetInt      SetAspect = nullptr;
    FnGetInt      fgGetAspect = nullptr;
    FnSetInt      SetVideo = nullptr;
    FnGetInt      fgGetVideo = nullptr;
    FnSetText     SetGpu = nullptr;
    FnSetInt      SetPaused = nullptr;
    FnSetInt      fgSetLowLatency = nullptr;
    FnGetInt      fgGetLowLatency = nullptr;
    FnSetInt      fgSetExtrapolate = nullptr;
    FnGetInt      fgGetExtrapolate = nullptr;
    FnSetFloat    fgSetSharpen = nullptr;
    FnGetFloat    fgGetSharpen = nullptr;
    FnToggleHud   ToggleHud = nullptr;
    FnSetText     fgSetProfileLabel = nullptr;
    FnGetInt      fgIsRunning = nullptr;
    FnGetInt      fgHudKeyOk = nullptr;
    FnGetSettings GetSettings = nullptr;
    FnGetStats    GetStats = nullptr;

    bool load() {
        if (mod) return true;
        wchar_t path[MAX_PATH * 2]{};
        DWORD n = GetModuleFileNameW(nullptr, path, (DWORD)(sizeof(path) / sizeof(path[0]) - 1));
        std::wstring dllPath(path, n);
        size_t pos = dllPath.find_last_of(L"\\/");
        dllPath = (pos == std::wstring::npos ? L"" : dllPath.substr(0, pos + 1)) + L"freegeneration.dll";
        mod = LoadLibraryW(dllPath.c_str());
        if (!mod) mod = LoadLibraryW(L"freegeneration.dll");
        if (!mod) return false;

        // C++17: GetProcAddress -> FARPROC -> puntero de función mediante copia explícita compatible con MSVC y MinGW (-Wcast-function-type limpio)
        auto bind = [this](const char* name, auto& out) {
            FARPROC p = GetProcAddress(mod, name);
            static_assert(sizeof(p) == sizeof(out));
            std::memcpy(&out, &p, sizeof(out));
        };
        bind("Init", Init);
        bind("Shutdown", Shutdown);
        bind("SetMultiplier", SetMultiplier);
        bind("SetFlowScale", SetFlowScale);
        bind("SetPerformance", SetPerformance);
        bind("SetBalance", SetBalance);
        bind("SetUiThreshold", SetUiThreshold);
        bind("SetAdaptive", SetAdaptive);
        bind("SetTargetFps", SetTargetFps);
        bind("SetSmooth", SetSmooth);
        bind("SetScale", SetScale);
        bind("SetAspect", SetAspect);
        bind("fgGetAspect", fgGetAspect);
        bind("SetVideo", SetVideo);
        bind("fgGetVideo", fgGetVideo);
        bind("SetGpu", SetGpu);
        bind("SetPaused", SetPaused);
        bind("fgSetLowLatency", fgSetLowLatency);
        bind("fgGetLowLatency", fgGetLowLatency);
        bind("fgSetExtrapolate", fgSetExtrapolate);
        bind("fgGetExtrapolate", fgGetExtrapolate);
        bind("fgSetSharpen", fgSetSharpen);
        bind("fgGetSharpen", fgGetSharpen);
        bind("ToggleHud", ToggleHud);
        bind("fgSetProfileLabel", fgSetProfileLabel);
        bind("fgIsRunning", fgIsRunning);
        bind("fgHudKeyOk", fgHudKeyOk);
        bind("GetSettings", GetSettings);
        bind("GetStats", GetStats);
        return Init && Shutdown;
    }

    void unload() {
        if (mod) {
            if (Shutdown) Shutdown();
            FreeLibrary(mod);
            mod = nullptr;
        }
    }
};

struct ProfileSettings {
    int mult = 2;       // 1..6
    int adaptive = 0;   // 0=Fijo, 1=Adaptativo, 2=Rellenar
    int targetFps = 0;  // 0=auto
    float flow = 0.50f; // 0.25..1.0
    float ui = 0.50f;   // 0.0..1.0
    int perf = 0;       // 0/1
    int balance = 0;
    int smooth = 0;     // 0/1
    int scale = 0;      // 0=no, 1=rapido, 2=calidad (FGNet), 3=hibrido (FGNet+FGTemp), 4=entero (pixel art), 5=anime (2D/cel)
    int aspect = 0;     // 0=mantener, 1=llenar, 2=estirar (FG_ASPECT)
    int video = 0;      // 0/1 (FG_VIDEO)
    int lowLatency = 0; // 0/1 (FG_LOW_LATENCY)
    int extrapolate = 0;// 0/1 (FG_EXTRAPOLATE)
    float sharpen = 0.0f;// 0.0..1.0 (FG_SHARPEN)
    std::wstring gpu = L"auto"; // FG_GPU: "auto", "igpu", "secundaria", índice o nombre DXGI
};

struct GpuOption {
    std::wstring value;
    std::wstring label;
};

struct GameProfile {
    std::wstring exe;      // nombre en minúsculas, p. ej. L"eldenring.exe"
    ProfileSettings s;
    int autoActivate = 1;  // 0/1
};

static HINSTANCE g_inst = nullptr;
static HWND g_hwnd = nullptr;
static HFONT g_font = nullptr;
static HFONT g_fontBold = nullptr;
static NOTIFYICONDATAW g_nid{};
static bool g_trayAdded = false;
static bool g_quitting = false;
static bool g_updatingUi = false;
static UINT g_dpi = 96;
static DllApi g_dll;

// Configuración y perfiles
static ProfileSettings g_globalCfg;
static int g_autoEnable = 1; // solo afecta a juegos con perfil propio
static int g_hideOnClose = 1;
static std::vector<GameProfile> g_profiles;
static int g_selectedProfileIdx = 0; // 0 = Global (por defecto), 1..N = g_profiles[idx - 1]
static std::wstring g_selfExe;

// Estado de ejecución y auto-activación
static bool g_running = false;
static bool g_enginePaused = false;
static bool g_autoStarted = false;
static HWND g_activeHwnd = nullptr;
static std::wstring g_activeExe;
static bool g_activeIsProfile = false;
static ULONGLONG g_startedAt = 0;
static std::wstring g_notice;             // último aviso, visible en la ventana mientras no haya motor en marcha
static std::wstring g_noticeText;         // su motivo y qué hacer
static std::wstring g_hotkey = L"Ctrl+Alt+S"; // vacío si todos los atajos estaban ocupados

static HWND g_focusCandidateHwnd = nullptr;
static std::wstring g_focusCandidateExe;
static int g_focusTicks = 0;

static HWND g_manualPausedHwnd = nullptr;
static std::wstring g_manualPausedExe;

// Handles de controles
static HWND g_lblStatus = nullptr;
static HWND g_btnToggle = nullptr;
static HWND g_lblNotice = nullptr;        // motivo del último aviso y qué hacer
static HWND g_chkFill = nullptr;
static HWND g_btnMore = nullptr;
static HWND g_btnUpdate = nullptr;
static std::wstring g_newTag;             // «v1.2.3» si hay una versión más nueva publicada
static bool g_updating = false;
static HWND g_cbProfile = nullptr;
static HWND g_btnAddProf = nullptr;
static HWND g_btnDelProf = nullptr;
static HWND g_cbMult = nullptr;
static HWND g_cbAdapt = nullptr;
static HWND g_edTarget = nullptr;
static HWND g_slFlow = nullptr;
static HWND g_lblFlow = nullptr;
static HWND g_slUi = nullptr;
static HWND g_lblUi = nullptr;
static HWND g_slSharp = nullptr;
static HWND g_lblSharp = nullptr;
static HWND g_chkPerf = nullptr;
static HWND g_cbBalance = nullptr;
static HWND g_chkSmooth = nullptr;
static HWND g_chkLowLat = nullptr;
static HWND g_chkExtrap = nullptr;
static HWND g_chkVideo = nullptr;
static HWND g_cbScale = nullptr;
static HWND g_cbAspect = nullptr;
static HWND g_cbGpu = nullptr;
static HWND g_chkAutoProf = nullptr;
static HWND g_chkAutoGlob = nullptr;
static HWND g_chkHide = nullptr;
static std::vector<GpuOption> g_gpuOptions;
static std::vector<std::wstring> g_gpuComboValues;

static int S(int px) { return MulDiv(px, (int)g_dpi, 96); }

static std::wstring toLowerW(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch)));
    return s;
}

static std::wstring baseNameLower(const std::wstring& fullPath) {
    size_t pos = fullPath.find_last_of(L"\\/");
    std::wstring name = (pos == std::wstring::npos) ? fullPath : fullPath.substr(pos + 1);
    while (!name.empty() && (name.back() == L' ' || name.back() == L'\t' || name.back() == L'\r' || name.back() == L'\n')) {
        name.pop_back();
    }
    return toLowerW(name);
}

static std::wstring configPath() {
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &p)) && p) {
        dir = p;
        CoTaskMemFree(p);
    } else {
        wchar_t buf[MAX_PATH]{};
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) dir = buf;
    }
    if (dir.empty()) return L"";
    dir += L"\\freegeneration";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\config.ini";
}

static std::wstring trimW(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) b--;
    return s.substr(a, b - a);
}

// Enumera los adaptadores DXGI reales cargando dxgi.dll dinámicamente (sin requerir -ldxgi).
static void enumerateDxgiAdapters() {
    g_gpuOptions.clear();
    g_gpuOptions.push_back({ L"auto", L"Auto (monitor del juego)" });

    HMODULE dxgiMod = LoadLibraryW(L"dxgi.dll");
    if (!dxgiMod) return;

    using FnCreateDXGIFactory1 = HRESULT (WINAPI*)(REFIID, void**);
    FnCreateDXGIFactory1 pCreate = nullptr;
    FARPROC sym = GetProcAddress(dxgiMod, "CreateDXGIFactory1");
    if (sym) {
        static_assert(sizeof(sym) == sizeof(pCreate));
        std::memcpy(&pCreate, &sym, sizeof(pCreate));
    }
    if (!pCreate) {
        FreeLibrary(dxgiMod);
        return;
    }

    static const IID kIID_IDXGIFactory1 = { 0x770aae78, 0xf26f, 0x4dba, { 0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87 } };
    IDXGIFactory1* fac = nullptr;
    if (SUCCEEDED(pCreate(kIID_IDXGIFactory1, reinterpret_cast<void**>(&fac))) && fac) {
        UINT hwIdx = 0;
        for (UINT ai = 0; ; ++ai) {
            IDXGIAdapter1* ad = nullptr;
            if (fac->EnumAdapters1(ai, &ad) == DXGI_ERROR_NOT_FOUND) break;
            if (!ad) continue;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                std::wstring name = trimW(desc.Description);
                std::wstring val = name.empty() ? std::to_wstring(hwIdx) : name;
                std::wstring lbl = std::to_wstring(hwIdx) + L": " + (name.empty() ? L"GPU" : name);
                g_gpuOptions.push_back({ std::move(val), std::move(lbl) });
                ++hwIdx;
            }
            ad->Release();
        }
        fac->Release();
    }
    FreeLibrary(dxgiMod);
}

static ProfileSettings readProfileSettings(const std::wstring& path, const wchar_t* section, const ProfileSettings& def) {
    ProfileSettings s = def;
    s.mult = std::clamp((int)GetPrivateProfileIntW(section, L"FG_MULTIPLIER", def.mult, path.c_str()), 1, 6);
    s.adaptive = std::clamp((int)GetPrivateProfileIntW(section, L"FG_ADAPTIVE", def.adaptive, path.c_str()), 0, 2);
    s.targetFps = std::clamp((int)GetPrivateProfileIntW(section, L"FG_TARGET_FPS", def.targetFps, path.c_str()), 0, 1000);
    s.perf = GetPrivateProfileIntW(section, L"FG_PERFORMANCE", def.perf, path.c_str()) ? 1 : 0;
    s.balance = std::clamp((int)GetPrivateProfileIntW(section, L"FG_BALANCE", def.balance, path.c_str()), 0, 2);
    s.smooth = GetPrivateProfileIntW(section, L"FG_SMOOTH", def.smooth, path.c_str()) ? 1 : 0;
    s.scale = std::clamp((int)GetPrivateProfileIntW(section, L"FG_SCALE", def.scale, path.c_str()), 0, 5);
    s.aspect = std::clamp((int)GetPrivateProfileIntW(section, L"FG_ASPECT", def.aspect, path.c_str()), 0, 2);
    s.video = GetPrivateProfileIntW(section, L"FG_VIDEO", def.video, path.c_str()) ? 1 : 0;
    s.lowLatency = GetPrivateProfileIntW(section, L"FG_LOW_LATENCY", def.lowLatency, path.c_str()) ? 1 : 0;
    s.extrapolate = GetPrivateProfileIntW(section, L"FG_EXTRAPOLATE", def.extrapolate, path.c_str()) ? 1 : 0;

    wchar_t buf[128]{};
    wchar_t fdef[32]{};
    swprintf_s(fdef, L"%.2f", def.flow);
    GetPrivateProfileStringW(section, L"FG_FLOW_SCALE", fdef, buf, 64, path.c_str());
    float f = (float)_wtof(buf);
    if (f >= 0.25f && f <= 1.0f) s.flow = f;

    swprintf_s(fdef, L"%.2f", def.ui);
    GetPrivateProfileStringW(section, L"FG_UI_THRESHOLD", fdef, buf, 64, path.c_str());
    float u = (float)_wtof(buf);
    if (u >= 0.0f && u <= 1.0f) s.ui = u;

    swprintf_s(fdef, L"%.2f", def.sharpen);
    GetPrivateProfileStringW(section, L"FG_SHARPEN", fdef, buf, 64, path.c_str());
    float sh = (float)_wtof(buf);
    if (sh >= 0.0f && sh <= 1.0f) s.sharpen = sh;

    const std::wstring gpuDef = def.gpu.empty() ? L"auto" : def.gpu;
    GetPrivateProfileStringW(section, L"FG_GPU", gpuDef.c_str(), buf, 128, path.c_str());
    std::wstring g = trimW(buf);
    s.gpu = g.empty() ? L"auto" : g;

    if (s.extrapolate) s.smooth = 0;
    return s;
}

static void writeProfileSettings(const std::wstring& path, const wchar_t* section, const ProfileSettings& s) {
    auto writeInt = [&](const wchar_t* k, int v) {
        wchar_t b[32];
        swprintf_s(b, L"%d", v);
        WritePrivateProfileStringW(section, k, b, path.c_str());
    };
    auto writeFloat = [&](const wchar_t* k, float v) {
        wchar_t b[32];
        swprintf_s(b, L"%.2f", v);
        WritePrivateProfileStringW(section, k, b, path.c_str());
    };
    writeInt(L"FG_MULTIPLIER", s.mult);
    writeInt(L"FG_ADAPTIVE", s.adaptive);
    writeInt(L"FG_TARGET_FPS", s.targetFps);
    writeFloat(L"FG_FLOW_SCALE", s.flow);
    writeFloat(L"FG_UI_THRESHOLD", s.ui);
    writeFloat(L"FG_SHARPEN", s.sharpen);
    writeInt(L"FG_PERFORMANCE", s.perf);
    writeInt(L"FG_BALANCE", s.balance);
    writeInt(L"FG_SMOOTH", s.smooth);
    writeInt(L"FG_SCALE", std::clamp(s.scale, 0, 5));
    writeInt(L"FG_ASPECT", std::clamp(s.aspect, 0, 2));
    writeInt(L"FG_VIDEO", s.video ? 1 : 0);
    writeInt(L"FG_LOW_LATENCY", s.lowLatency);
    writeInt(L"FG_EXTRAPOLATE", s.extrapolate);
    WritePrivateProfileStringW(section, L"FG_GPU", s.gpu.empty() ? L"auto" : s.gpu.c_str(), path.c_str());
}

static bool isIgnoredSystemExe(const std::wstring& exe) {
    if (exe.empty()) return true;
    if (!g_selfExe.empty() && exe == g_selfExe) return true;
    static const wchar_t* const kIgnored[] = {
        L"freegeneration-gui.exe",
        L"host.exe",
        L"explorer.exe",
        L"dwm.exe",
        L"shellhost.exe",
        L"shellexperiencehost.exe",
        L"startmenuexperiencehost.exe",
        L"searchhost.exe",
        L"searchapp.exe",
        L"applicationframehost.exe",
        L"taskmgr.exe",
        L"lockapp.exe",
        L"logonui.exe",
        L"sihost.exe",
        L"ctfmon.exe",
        L"textinputhost.exe",
        L"csrss.exe",
        L"winlogon.exe",
        L"services.exe",
        L"lsass.exe",
        L"svchost.exe",
        L"systemsettings.exe",
        L"cmd.exe",
        L"powershell.exe",
        L"pwsh.exe",
        L"conhost.exe"
    };
    for (const wchar_t* name : kIgnored) {
        if (exe == name) return true;
    }
    return false;
}

static bool isSelfOrHelperExe(const std::wstring& exe) {
    if (exe.empty()) return true;
    if (!g_selfExe.empty() && exe == g_selfExe) return true;
    return exe == L"freegeneration-gui.exe" || exe == L"host.exe";
}

static int findProfileIndex(const std::wstring& exeLower) {
    for (size_t i = 0; i < g_profiles.size(); ++i) {
        if (g_profiles[i].exe == exeLower) return static_cast<int>(i);
    }
    return -1;
}

static void saveGlobalConfig(const std::wstring& p) {
    if (p.empty()) return;
    writeProfileSettings(p, L"freegeneration", g_globalCfg);
    wchar_t b[32];
    swprintf_s(b, L"%d", g_autoEnable ? 1 : 0);
    WritePrivateProfileStringW(L"freegeneration", L"AutoEnable", b, p.c_str());
    swprintf_s(b, L"%d", g_hideOnClose ? 1 : 0);
    WritePrivateProfileStringW(L"freegeneration", L"HideOnClose", b, p.c_str());
}

static void saveProfileList(const std::wstring& p) {
    if (p.empty()) return;
    WritePrivateProfileStringW(L"profiles", nullptr, nullptr, p.c_str());
    if (g_profiles.empty()) return;
    wchar_t b[32];
    swprintf_s(b, L"%u", static_cast<unsigned>(g_profiles.size()));
    WritePrivateProfileStringW(L"profiles", L"Count", b, p.c_str());
    for (size_t i = 0; i < g_profiles.size(); ++i) {
        wchar_t key[32];
        swprintf_s(key, L"%u", static_cast<unsigned>(i));
        WritePrivateProfileStringW(L"profiles", key, g_profiles[i].exe.c_str(), p.c_str());
    }
}

static void saveOneProfile(const std::wstring& p, const GameProfile& prof) {
    if (p.empty() || prof.exe.empty()) return;
    std::wstring sec = L"profile:" + prof.exe;
    writeProfileSettings(p, sec.c_str(), prof.s);
    wchar_t b[32];
    swprintf_s(b, L"%d", prof.autoActivate ? 1 : 0);
    WritePrivateProfileStringW(sec.c_str(), L"AutoActivate", b, p.c_str());
}

static void saveCurrentSelection() {
    std::wstring p = configPath();
    if (p.empty()) return;
    saveGlobalConfig(p);
    if (g_selectedProfileIdx > 0 && static_cast<size_t>(g_selectedProfileIdx - 1) < g_profiles.size()) {
        saveOneProfile(p, g_profiles[static_cast<size_t>(g_selectedProfileIdx - 1)]);
    }
}

static void loadConfig() {
    std::wstring p = configPath();
    if (p.empty()) return;

    // Un .ini nuevo nace en UTF-16: sin esa marca Windows lo guarda en ANSI y pierde los .exe con otros alfabetos.
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        WriteFile(f, L"\xFEFF", sizeof(wchar_t), &n, nullptr);
        CloseHandle(f);
    }

    ProfileSettings def;
    g_globalCfg = readProfileSettings(p, L"freegeneration", def);
    g_autoEnable = GetPrivateProfileIntW(L"freegeneration", L"AutoEnable", 1, p.c_str()) ? 1 : 0;
    g_hideOnClose = GetPrivateProfileIntW(L"freegeneration", L"HideOnClose", 1, p.c_str()) ? 1 : 0;

    g_profiles.clear();
    auto addLoadedExe = [&](const std::wstring& raw) {
        std::wstring exe = baseNameLower(raw);
        if (isSelfOrHelperExe(exe) || findProfileIndex(exe) >= 0) return;
        std::wstring sec = L"profile:" + exe;
        GameProfile gp;
        gp.exe = exe;
        gp.s = readProfileSettings(p, sec.c_str(), g_globalCfg);
        gp.autoActivate = GetPrivateProfileIntW(sec.c_str(), L"AutoActivate", 1, p.c_str()) ? 1 : 0;
        g_profiles.push_back(std::move(gp));
    };

    // 1. Leer lista ordenada desde [profiles]
    int count = std::clamp((int)GetPrivateProfileIntW(L"profiles", L"Count", 0, p.c_str()), 0, 512);
    for (int i = 0; i < count; ++i) {
        wchar_t key[32];
        swprintf_s(key, L"%d", i);
        wchar_t val[MAX_PATH]{};
        DWORD n = GetPrivateProfileStringW(L"profiles", key, L"", val, MAX_PATH, p.c_str());
        if (n > 0) addLoadedExe(std::wstring(val, n));
    }

    // 2. Descubrir también cualquier sección [profile:<exe>] escrita manualmente
    size_t cap = 4096;
    std::vector<wchar_t> names;
    for (;;) {
        names.assign(cap, L'\0');
        DWORD n = GetPrivateProfileSectionNamesW(names.data(), static_cast<DWORD>(cap), p.c_str());
        if (n < cap - 2 || cap >= 65536) break;
        cap *= 2;
    }
    const std::wstring prefix = L"profile:";
    for (const wchar_t* cur = names.data(); *cur; cur += std::wcslen(cur) + 1) {
        std::wstring sec(cur);
        std::wstring low = toLowerW(sec);
        if (low.size() > prefix.size() && low.compare(0, prefix.size(), prefix) == 0) {
            addLoadedExe(sec.substr(prefix.size()));
        }
    }

    if (g_selectedProfileIdx > static_cast<int>(g_profiles.size())) {
        g_selectedProfileIdx = 0;
    }
}

static ProfileSettings& currentSettingsRef() {
    if (g_selectedProfileIdx > 0 && static_cast<size_t>(g_selectedProfileIdx - 1) < g_profiles.size()) {
        return g_profiles[static_cast<size_t>(g_selectedProfileIdx - 1)].s;
    }
    return g_globalCfg;
}

static void applySettingsToDll(const ProfileSettings& s) {
    const std::wstring gpu = s.gpu.empty() ? L"auto" : s.gpu;
    const int scale = std::clamp(s.scale, 0, 5);
    const int aspect = std::clamp(s.aspect, 0, 2);
    const int video = s.video ? 1 : 0;
    wchar_t aspectBuf[16]{};
    swprintf_s(aspectBuf, L"%d", aspect);
    SetEnvironmentVariableW(L"FG_GPU", gpu.c_str());
    SetEnvironmentVariableW(L"FG_ASPECT", aspectBuf);
    SetEnvironmentVariableW(L"FG_VIDEO", video ? L"1" : L"0");
    if (!g_dll.mod) return;
    if (g_dll.SetMultiplier)  g_dll.SetMultiplier(s.mult);
    if (g_dll.SetAdaptive)    g_dll.SetAdaptive(s.adaptive);
    if (g_dll.SetTargetFps)   g_dll.SetTargetFps(s.targetFps);
    if (g_dll.SetFlowScale)   g_dll.SetFlowScale(s.flow);
    if (g_dll.SetUiThreshold) g_dll.SetUiThreshold(s.ui);
    if (g_dll.SetPerformance)   g_dll.SetPerformance(s.perf);
    if (g_dll.SetBalance)       g_dll.SetBalance(s.balance);
    if (g_dll.SetSmooth)        g_dll.SetSmooth(s.extrapolate ? 0 : s.smooth);
    if (g_dll.SetScale)         g_dll.SetScale(scale);
    if (g_dll.SetAspect)        g_dll.SetAspect(aspect);
    if (g_dll.SetVideo)         g_dll.SetVideo(video);
    if (g_dll.SetGpu)           g_dll.SetGpu(gpu.c_str());
    if (g_dll.fgSetLowLatency)  g_dll.fgSetLowLatency(s.lowLatency);
    if (g_dll.fgSetExtrapolate) g_dll.fgSetExtrapolate(s.extrapolate);
    if (g_dll.fgSetSharpen)     g_dll.fgSetSharpen(s.sharpen);
}

static std::wstring getWindowExeName(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return L"";
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid || pid == GetCurrentProcessId()) return L"";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t buf[1024]{};
    DWORD sz = static_cast<DWORD>(sizeof(buf) / sizeof(buf[0]));
    BOOL ok = QueryFullProcessImageNameW(h, 0, buf, &sz);
    CloseHandle(h);
    if (!ok || sz == 0) return L"";
    return baseNameLower(std::wstring(buf, sz));
}

static std::wstring findTopNonSystemExe() {
    for (HWND w = GetWindow(g_hwnd, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (!IsWindowVisible(w) || IsIconic(w)) continue;
        std::wstring exe = getWindowExeName(w);
        if (!exe.empty() && !isIgnoredSystemExe(exe)) return exe;
    }
    return L"";
}

static void updateTrayTip(const wchar_t* text) {
    if (!g_trayAdded) return;
    wcsncpy_s(g_nid.szTip, text, _TRUNCATE);
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

// Aviso en la ventana y en la bandeja (con un juego delante no se puede abrir un diálogo).
static void notify(const std::wstring& title, const std::wstring& text) {
    g_notice = title;
    g_noticeText = text;
    if (!g_trayAdded) return;
    wcsncpy_s(g_nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(g_nid.szInfo, text.c_str(), _TRUNCATE);
    g_nid.dwInfoFlags = NIIF_INFO;
    g_nid.uFlags = NIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static std::wstring engineErrorText(HRESULT hr) {
    wchar_t code[32];
    swprintf_s(code, L"\nCódigo: 0x%08lx", (unsigned long)hr);
    if (hr == REGDB_E_CLASSNOTREG || hr == E_NOINTERFACE)
        return std::wstring(L"Este Windows no permite capturar ventanas: hace falta Windows 10 versión 1903 o más nuevo.") + code;
    if (hr == E_INVALIDARG || hr == E_ACCESSDENIED)
        return std::wstring(L"Windows no deja capturar esa ventana. En las opciones de vídeo del juego ponga «ventana sin bordes» en lugar de pantalla completa y actívela otra vez.") + code;
    return std::wstring(L"No se pudo empezar. Actualice el controlador de la tarjeta gráfica y ponga el juego en ventana sin bordes.") + code;
}

static std::wstring hotkeyHint() {
    return g_hotkey.empty() ? L"" : L"  (" + g_hotkey + L")";
}

static bool activeCanHaveProfile() {
    return g_running && !g_activeIsProfile && !isIgnoredSystemExe(g_activeExe);
}

// ---------------------------------------------------------------- dibujo
// Mismo aspecto que la ventana de Linux (linux/ventana.qml). Los controles siguen siendo los de Windows
// (teclado, lectores de pantalla y mensajes de siempre); aquí solo se cambia cómo se pintan.
namespace gp = Gdiplus;
static constexpr int WIN_W = 880, WIN_H = 604, HEADER_H = 250;
static constexpr float SLANT = 0.21f;
static constexpr COLORREF BASE = RGB(13, 17, 25), RAISED = RGB(29, 35, 47), LINE = RGB(84, 98, 120),
                          ACCENT = RGB(99, 155, 245), INK = RGB(240, 242, 245), SOFT = RGB(172, 180, 194), WARN = RGB(245, 176, 76);
enum Kind { K_BUTTON, K_MAIN, K_CHECK, K_PLATE, K_COMBO, K_SLIDER, K_PLAIN };
struct Item { HWND h; int x, y, w, hh, page; bool bold; Kind kind; };
static std::vector<Item> g_items;
static int g_shownPage = 1;               // de Item::page: 0 = siempre visible, 1 = ajustes corrientes, 2 = «Más ajustes»
static HWND g_tips = nullptr, g_hover = nullptr;
static HFONT g_fontHead = nullptr, g_fontSub = nullptr, g_fontSmall = nullptr;
static HDC g_bgDc = nullptr;              // la ventana ya pintada; cada control copia de aquí su fondo
static HBITMAP g_bgBmp = nullptr;
static HBRUSH g_raisedBrush = nullptr;
static std::wstring g_head, g_sub, g_subAccent, g_body; // cabecera: titular, segunda línea, cifra en azul y motivo del aviso
static int g_headMult = 2;
static WNDPROC g_oldProc[3] = {};         // botón, lista, deslizador

static gp::Color col(COLORREF c, int a = 255) { return gp::Color((BYTE)a, GetRValue(c), GetGValue(c), GetBValue(c)); }

static void slanted(gp::Graphics& g, const gp::Brush& b, float x, float y, float w, float h) { // w incluye la inclinación
    const float k = h * SLANT;
    const gp::PointF p[] = { {x + k, y}, {x + w, y}, {x + w - k, y + h}, {x, y + h} };
    g.FillPolygon(&b, p, 4);
}

static void roundPath(gp::GraphicsPath& p, float x, float y, float w, float h, float r) {
    const float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
static void roundBox(gp::Graphics& g, float x, float y, float w, float h, float r, const gp::Brush* fill, const gp::Pen* pen) {
    gp::GraphicsPath p; roundPath(p, x, y, w, h, r);
    if (fill) g.FillPath(fill, &p);
    if (pen) g.DrawPath(pen, &p);
}

static void ink(HDC dc, const std::wstring& t, RECT rc, HFONT f, COLORREF c, UINT flags) {
    SelectObject(dc, f); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), -1, &rc, flags | DT_NOPREFIX);
}

static RECT sr(int x, int y, int w, int h) { return { S(x), S(y), S(x + w), S(y + h) }; }

static void renderBackground() {
    HDC wnd = GetDC(g_hwnd);
    if (!g_bgDc) g_bgDc = CreateCompatibleDC(wnd);
    HBITMAP bmp = CreateCompatibleBitmap(wnd, S(WIN_W), S(WIN_H));
    ReleaseDC(g_hwnd, wnd);
    SelectObject(g_bgDc, bmp);
    if (g_bgBmp) DeleteObject(g_bgBmp);
    g_bgBmp = bmp;
    {
        gp::Graphics g(g_bgDc);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.Clear(col(BASE));
        g.ScaleTransform(g_dpi / 96.0f, g_dpi / 96.0f);
        // Tiras inclinadas: cada una es un cuadro; el borde dice si es del juego (blanco) o generado (azul).
        for (int i = 0; i < 9; ++i) {
            const float x = i * 104.0f - 48.0f, w = 52.0f + HEADER_H * SLANT;
            gp::LinearGradientBrush fade(gp::PointF(0, -1), gp::PointF(0, (float)HEADER_H + 1),
                                         gp::Color((BYTE)(110 + i * 14), (BYTE)(26 + i * 5), (BYTE)(62 + i * 8), (BYTE)(124 + i * 11)), gp::Color(0, 13, 17, 25));
            slanted(g, fade, x, 0, w, (float)HEADER_H);
            gp::SolidBrush head(col(i % g_headMult == 0 ? INK : ACCENT));
            slanted(g, head, x + (HEADER_H - 5) * SLANT, 0, 52.0f + 5 * SLANT, 5);
        }
        gp::SolidBrush raised(col(RAISED)), white(col(INK)), blue(col(ACCENT)), warn(col(WARN));
        roundBox(g, 646, 18, 202, 32, 4, &raised, nullptr);
        slanted(g, white, 658, 27, 11, 14);
        slanted(g, blue, 748, 27, 11, 14);
        if (!g_body.empty()) {
            roundBox(g, 456, 66, 392, 128, 4, &raised, nullptr);
            slanted(g, warn, 470, 80, 9, 18);
        }
        roundBox(g, 176, 314, 72, 32, 4, &raised, nullptr); // marco de «Fps que busca Auto»
    }
    ink(g_bgDc, L"Del juego", sr(675, 18, 70, 32), g_fontSmall, INK, DT_SINGLELINE | DT_VCENTER);
    ink(g_bgDc, L"Generados", sr(765, 18, 80, 32), g_fontSmall, INK, DT_SINGLELINE | DT_VCENTER);
    if (!g_body.empty()) {
        ink(g_bgDc, g_head, sr(32, 86, 400, 108), g_fontSub, INK, DT_WORDBREAK | DT_END_ELLIPSIS);
    } else {
        ink(g_bgDc, g_head, sr(32, 66, 816, 58), g_fontHead, INK, DT_SINGLELINE | DT_NOCLIP | DT_VCENTER | DT_END_ELLIPSIS);
        RECT line = sr(32, 124, 816, 42), used = line;
        ink(g_bgDc, g_sub, line, g_fontSub, INK, DT_SINGLELINE | DT_NOCLIP | DT_VCENTER | DT_END_ELLIPSIS);
        DrawTextW(g_bgDc, g_sub.c_str(), -1, &used, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
        line.left = used.right + S(8);
        ink(g_bgDc, g_subAccent, line, g_fontSub, ACCENT, DT_SINGLELINE | DT_NOCLIP | DT_VCENTER);
    }
    GdiFlush();
    SelectObject(g_bgDc, GetStockObject(OEM_FIXED_FONT));
}

static void setText(HWND h, const std::wstring& t) { // sin repintar si no cambia
    wchar_t now[512]{};
    GetWindowTextW(h, now, 512);
    if (t != now) SetWindowTextW(h, t.c_str());
}

static void setHeader(const std::wstring& head, const std::wstring& sub, const std::wstring& accent, const std::wstring& body, int mult) {
    mult = std::max(mult, 1);
    if (g_bgBmp && head == g_head && sub == g_sub && accent == g_subAccent && body == g_body && mult == g_headMult) return;
    g_head = head; g_sub = sub; g_subAccent = accent; g_body = body; g_headMult = mult;
    renderBackground();
    setText(g_lblNotice, body);
    ShowWindow(g_lblNotice, body.empty() ? SW_HIDE : SW_SHOWNA);
    RECT rc = sr(0, 0, WIN_W, HEADER_H);
    RedrawWindow(g_hwnd, &rc, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

static void paintControl(HWND h, Kind kind) {
    PAINTSTRUCT ps;
    HDC out = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    POINT at{}; MapWindowPoints(h, g_hwnd, &at, 1);
    HDC dc = CreateCompatibleDC(out);
    HBITMAP bmp = CreateCompatibleBitmap(out, std::max(rc.right, 1L), std::max(rc.bottom, 1L));
    HGDIOBJ oldBmp = SelectObject(dc, bmp), oldFont = GetCurrentObject(dc, OBJ_FONT);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, g_bgDc, at.x, at.y, SRCCOPY);

    const bool on = IsWindowEnabled(h), focus = GetFocus() == h, hover = on && g_hover == h;
    const bool checked = (kind == K_CHECK || kind == K_PLATE) && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool down = kind != K_COMBO && kind != K_SLIDER && (SendMessageW(h, BM_GETSTATE, 0, 0) & BST_PUSHED);
    const float u = g_dpi / 96.0f, W = (float)rc.right, H = (float)rc.bottom;
    const COLORREF text = on ? INK : LINE;
    wchar_t label[256]{};
    GetWindowTextW(h, label, 256);
    RECT tr = rc;
    COLORREF tc = text;
    HFONT font = g_font;
    UINT flags = DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS;
    {
        gp::Graphics g(dc);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        gp::SolidBrush raised(col(hover ? RGB(41, 49, 65) : RAISED)), line(col(LINE)), accent(col(on ? ACCENT : LINE)), white(col(text)), base(col(BASE));
        gp::Pen edge(col(hover ? INK : LINE), u), ring(col(INK), 2 * u);
        switch (kind) {
        case K_MAIN:
        case K_BUTTON: {
            gp::SolidBrush strong(col(down ? RGB(74, 128, 214) : hover ? RGB(130, 176, 250) : ACCENT));
            gp::SolidBrush quiet(col(down ? LINE : hover ? RGB(41, 49, 65) : BASE));
            const bool filled = on && (kind == K_MAIN || h == g_btnUpdate);
            roundBox(g, u, u, W - 2 * u, H - 2 * u, 4 * u, filled ? &strong : &quiet, focus ? &ring : filled ? nullptr : &edge);
            if (filled) tc = BASE;
            font = g_fontBold;
            break;
        }
        case K_CHECK: {
            const float y = (H - 22 * u) / 2, r = 11 * u;
            roundBox(g, 2 * u, y, 42 * u, 22 * u, r, checked ? &accent : &raised, focus ? &ring : checked ? nullptr : &edge);
            gp::SolidBrush ball(col(checked ? BASE : on ? SOFT : LINE));
            g.FillEllipse(&ball, checked ? 25 * u : 5 * u, y + 3 * u, 16 * u, 16 * u);
            tr.left = S(56);
            flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
            break;
        }
        case K_PLATE: {
            slanted(g, checked ? accent : raised, 0, 0, W, H);
            if (focus) {
                const float k = H * SLANT, i = 3 * u;
                const gp::PointF p[] = { {k + i, i}, {W - i, i}, {W - k - i, H - i}, {i, H - i} };
                gp::Pen inner(col(checked ? BASE : INK), 2 * u);
                g.DrawPolygon(&inner, p, 4);
            }
            const int n = GetDlgCtrlID(h) - IDC_PLATE_FIRST + 1; // 7 = Auto
            for (int i = 0; i < 6; ++i) { // la cadencia: un cuadro del juego y los que se generan detrás
                const int a = n == 7 ? (i ? 230 - i * 34 : 255) : i < n ? 255 : 46;
                gp::SolidBrush dash(col(checked ? BASE : i ? ACCENT : INK, a));
                slanted(g, dash, W / 2 - 30 * u + i * 9 * u - 1 * u, H - 28 * u, 9 * u, 12 * u);
            }
            tr.bottom = rc.bottom - S(26);
            tr.left += S(6);
            font = g_fontSub;
            if (checked) tc = BASE;
            break;
        }
        case K_COMBO: {
            roundBox(g, u, u, W - 2 * u, H - 2 * u, 4 * u, &raised, focus ? &ring : hover ? &edge : nullptr);
            gp::Pen arrow(col(on ? SOFT : LINE), 1.6f * u);
            const gp::PointF p[] = { {W - 22 * u, H / 2 - 2 * u}, {W - 17 * u, H / 2 + 3 * u}, {W - 12 * u, H / 2 - 2 * u} };
            g.DrawLines(&arrow, p, 3);
            const int sel = (int)SendMessageW(h, CB_GETCURSEL, 0, 0);
            label[0] = 0;
            if (sel >= 0 && SendMessageW(h, CB_GETLBTEXTLEN, sel, 0) < 255) SendMessageW(h, CB_GETLBTEXT, sel, (LPARAM)label);
            tr.left = S(12); tr.right -= S(30);
            flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
            break;
        }
        case K_SLIDER: {
            RECT thumb{}; SendMessageW(h, TBM_GETTHUMBRECT, 0, (LPARAM)&thumb);
            const float x = (thumb.left + thumb.right) / 2.0f, y = H / 2;
            g.FillRectangle(&line, 6 * u, y - 2 * u, W - 12 * u, 4 * u);
            g.FillRectangle(&accent, 6 * u, y - 2 * u, std::max(x - 6 * u, 0.0f), 4 * u);
            if (focus) roundBox(g, x - 10 * u, y - 13 * u, 20 * u, 26 * u, 4 * u, &base, &ring);
            slanted(g, white, x - 7 * u, y - 10 * u, 14 * u, 20 * u);
            label[0] = 0;
            break;
        }
        case K_PLAIN: break;
        }
    }
    ink(dc, label, tr, font, tc, flags);
    BitBlt(out, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont); SelectObject(dc, oldBmp);
    DeleteObject(bmp); DeleteDC(dc);
    EndPaint(h, &ps);
}

static LRESULT CALLBACK controlProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const Kind kind = (Kind)GetWindowLongPtrW(h, GWLP_USERDATA);
    const WNDPROC old = g_oldProc[kind == K_COMBO ? 1 : kind == K_SLIDER ? 2 : 0];
    switch (msg) {
    case WM_PAINT: paintControl(h, kind); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE:
        if (g_hover != h) {
            g_hover = h;
            TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t);
            InvalidateRect(h, nullptr, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        if (g_hover == h) g_hover = nullptr;
        InvalidateRect(h, nullptr, FALSE);
        break;
    // Con estos, Windows pinta encima sin pasar por WM_PAINT: se calla el dibujo y se repinta el nuestro.
    case BM_SETCHECK: case BM_SETSTATE: case CB_SETCURSEL: case WM_SETTEXT: case WM_ENABLE: case WM_SETFOCUS: case WM_KILLFOCUS: {
        const bool shown = (GetWindowLongPtrW(h, GWL_STYLE) & WS_VISIBLE) != 0; // WM_SETREDRAW volvería visible uno oculto
        if (shown) DefWindowProcW(h, WM_SETREDRAW, FALSE, 0);
        const LRESULT r = CallWindowProcW(old, h, msg, wp, lp);
        if (shown) { DefWindowProcW(h, WM_SETREDRAW, TRUE, 0); InvalidateRect(h, nullptr, FALSE); }
        return r;
    }
    }
    const LRESULT r = CallWindowProcW(old, h, msg, wp, lp);
    if ((kind == K_COMBO && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_COMMAND || msg == WM_KEYDOWN || msg == WM_CAPTURECHANGED)) ||
        (kind == K_SLIDER && (msg == TBM_SETPOS || msg == WM_LBUTTONDOWN || msg == WM_KEYDOWN || msg == WM_MOUSEWHEEL || (msg == WM_MOUSEMOVE && (wp & MK_LBUTTON)))))
        InvalidateRect(h, nullptr, FALSE);
    return r;
}

static void drawListItem(const DRAWITEMSTRUCT& d) {
    if (d.itemState & ODS_COMBOBOXEDIT) { InvalidateRect(d.hwndItem, nullptr, FALSE); return; } // la parte cerrada es de paintControl
    if (d.itemID == (UINT)-1) return;
    const bool sel = (d.itemState & ODS_SELECTED) != 0;
    HBRUSH b = CreateSolidBrush(sel ? ACCENT : RAISED);
    FillRect(d.hDC, &d.rcItem, b); DeleteObject(b);
    wchar_t t[256]{};
    if (SendMessageW(d.hwndItem, CB_GETLBTEXTLEN, d.itemID, 0) < 255) SendMessageW(d.hwndItem, CB_GETLBTEXT, d.itemID, (LPARAM)t);
    RECT r = d.rcItem; r.left += S(12); r.right -= S(6);
    ink(d.hDC, t, r, g_font, sel ? BASE : INK, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
}

static HICON makeIcon(int px) {
    gp::Bitmap b(px, px, PixelFormat32bppARGB);
    {
        gp::Graphics g(&b);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        const float u = px / 32.0f;
        gp::SolidBrush base(col(BASE)), white(col(INK)), blue(col(ACCENT));
        roundBox(g, 0, 0, 32 * u, 32 * u, 6 * u, &base, nullptr);
        slanted(g, white, 4 * u, 7 * u, 11 * u, 18 * u);
        slanted(g, blue, 13 * u, 7 * u, 11 * u, 18 * u);
        slanted(g, blue, 22 * u, 7 * u, 8 * u, 18 * u);
    }
    HICON icon = nullptr;
    return b.GetHICON(&icon) == gp::Ok ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

static void refreshStatusUi() {
    if (!g_lblStatus || !g_btnToggle) return;
    int active = 0, mult = g_globalCfg.mult;
    float realFps = 0.0f, outFps = 0.0f;
    if (g_running && g_dll.GetStats) g_dll.GetStats(&active, &realFps, &outFps, &mult);

    wchar_t status[200]{};
    wchar_t tip[128]{};
    if (!g_dll.mod) {
        wcsncpy_s(status, L"Error: no se encontró freegeneration.dll", _TRUNCATE);
        wcsncpy_s(tip, L"freegeneration — Error DLL", _TRUNCATE);
    } else if (!g_running) {
        if (g_autoEnable && g_focusTicks > 0 && !g_focusCandidateExe.empty()) {
            std::wstring s = L"Auto-activando " + g_focusCandidateExe + L"…";
            std::wstring t = L"freegeneration — Auto-activando " + g_focusCandidateExe;
            wcsncpy_s(status, s.c_str(), _TRUNCATE);
            wcsncpy_s(tip, t.c_str(), _TRUNCATE);
        } else if (!g_notice.empty()) {
            wcsncpy_s(status, g_notice.c_str(), _TRUNCATE);
            wcsncpy_s(tip, L"freegeneration — En espera", _TRUNCATE);
        } else if (g_autoEnable && !g_profiles.empty()) {
            wcsncpy_s(status, L"En espera  ·  Se activa solo en juegos con perfil", _TRUNCATE);
            wcsncpy_s(tip, L"freegeneration — En espera (auto)", _TRUNCATE);
        } else {
            std::wstring s = g_hotkey.empty() ? L"En espera" : L"En espera  ·  Pulse " + g_hotkey + L" sobre el juego";
            wcsncpy_s(status, s.c_str(), _TRUNCATE);
            wcsncpy_s(tip, L"freegeneration — En espera", _TRUNCATE);
        }
    } else if (g_enginePaused) {
        if (!g_activeExe.empty()) {
            std::wstring s = L"Pausado · " + g_activeExe + L"  (Insert para reanudar)";
            std::wstring t = L"freegeneration — Pausado (" + g_activeExe + L")";
            wcsncpy_s(status, s.c_str(), _TRUNCATE);
            wcsncpy_s(tip, t.c_str(), _TRUNCATE);
        } else {
            wcsncpy_s(status, L"Pausado  ·  Pulse Insert en el juego para reanudar", _TRUNCATE);
            wcsncpy_s(tip, L"freegeneration — Pausado", _TRUNCATE);
        }
    } else if (active && realFps > 0.5f) {
        if (!g_activeExe.empty()) {
            wchar_t tail[64]{};
            swprintf_s(tail, L" (%dx)", mult);
            std::wstring s = g_activeExe + tail + (g_activeIsProfile ? L"  ·  Su perfil" : L"  ·  Global");
            wchar_t tipTail[32]{};
            swprintf_s(tipTail, L" (%dx)", mult);
            std::wstring t = L"freegeneration — " + g_activeExe + tipTail;
            wcsncpy_s(status, s.c_str(), _TRUNCATE);
            wcsncpy_s(tip, t.c_str(), _TRUNCATE);
        } else {
            swprintf_s(status, L"Activo (%dx)  ·  %.0f real → %.0f FPS", mult, realFps, outFps);
            wcsncpy_s(tip, L"freegeneration — Activo", _TRUNCATE);
        }
    } else {
        if (!g_activeExe.empty()) {
            std::wstring s = std::wstring(g_autoStarted ? L"Capturando (auto) · " : L"Capturando · ") + g_activeExe;
            std::wstring t = L"freegeneration — Capturando " + g_activeExe;
            wcsncpy_s(status, s.c_str(), _TRUNCATE);
            wcsncpy_s(tip, t.c_str(), _TRUNCATE);
        } else {
            wcsncpy_s(status, L"Capturando  ·  Enfoque el juego", _TRUNCATE);
            wcsncpy_s(tip, L"freegeneration — Capturando", _TRUNCATE);
        }
    }
    setText(g_lblStatus, status);
    setText(g_btnToggle, (g_running ? L"Detener" : L"Activar") + hotkeyHint());
    setText(g_btnAddProf, activeCanHaveProfile() ? L"+ Este juego" : L"+ Añadir…");
    if (g_running != (IsWindowVisible(g_lblStatus) != FALSE)) ShowWindow(g_lblStatus, g_running ? SW_SHOWNA : SW_HIDE);

    const ProfileSettings& shown = currentSettingsRef();
    const int cadence = shown.adaptive ? 2 : shown.mult;
    if (!g_dll.mod) {
        setHeader(L"Falta freegeneration.dll", L"", L"", L"El programa no la encuentra en su carpeta. Vuelva a instalar freegeneration; si el antivirus la borró, permítala antes.", cadence);
    } else if (g_running) {
        std::wstring name = g_activeExe.empty() ? L"Juego activo" : g_activeExe;
        if (name.size() > 4 && name.compare(name.size() - 4, 4, L".exe") == 0) name.resize(name.size() - 4);
        if (g_enginePaused) setHeader(name, L"En pausa: pulse Insert para seguir", L"", L"", 1);
        else if (active && realFps > 0.5f) setHeader(name, L"El juego dibuja " + std::to_wstring(std::lround(realFps)) + L", usted ve", std::to_wstring(std::lround(outFps)), L"", mult);
        else setHeader(name, L"Esperando cuadros del juego…", L"", L"", mult);
    } else if (g_autoEnable && g_focusTicks > 0 && !g_focusCandidateExe.empty()) {
        setHeader(L"Activando…", g_focusCandidateExe, L"", L"", cadence);
    } else if (!g_notice.empty()) {
        setHeader(g_notice, L"", L"", g_noticeText, cadence);
    } else {
        setHeader(L"En espera", g_hotkey.empty() ? L"Abra un juego que tenga perfil" : L"Abra su juego y pulse " + g_hotkey, L"", L"", cadence);
    }
    updateTrayTip(tip);
}

static void syncControlsFromConfig();
static void rebuildProfileCombo();

// Tras arrancar o cambiar de perfil: el menú del juego y la ventana enseñan el que manda ahora.
static void showActiveProfile() {
    if (g_dll.fgSetProfileLabel)
        g_dll.fgSetProfileLabel(g_activeIsProfile ? (L"Perfil: " + g_activeExe).c_str() : L"Ajustes globales");
    g_selectedProfileIdx = g_activeIsProfile ? findProfileIndex(g_activeExe) + 1 : 0;
    syncControlsFromConfig();
}

static void addProfile(const std::wstring& exe, const ProfileSettings& s) {
    GameProfile gp;
    gp.exe = exe;
    gp.s = s;
    g_profiles.push_back(gp);
    std::wstring p = configPath();
    saveProfileList(p);
    saveOneProfile(p, gp);
    g_selectedProfileIdx = static_cast<int>(g_profiles.size());
    rebuildProfileCombo();
    if (g_running && g_activeExe == exe) { // el juego en marcha pasa a usarlo ya
        g_activeIsProfile = true;
        applySettingsToDll(s);
        showActiveProfile();
    }
}

static void stopEngine(bool markManualPause) {
    if (markManualPause && !g_activeExe.empty()) {
        g_manualPausedExe = g_activeExe;
        g_manualPausedHwnd = g_activeHwnd;
    }
    if (g_dll.mod && g_dll.Shutdown) g_dll.Shutdown();
    g_running = false;
    g_enginePaused = false;
    g_autoStarted = false;
    g_activeHwnd = nullptr;
    g_activeExe.clear();
    g_activeIsProfile = false;
    g_focusCandidateHwnd = nullptr;
    g_focusCandidateExe.clear();
    g_focusTicks = 0;
}

static HRESULT startEngineForForeground(HWND expectedFg, const std::wstring& exeLower, bool fromAuto) {
    if (!g_dll.load()) return E_FAIL;
    int pIdx = findProfileIndex(exeLower);
    bool useProfile = (pIdx >= 0);
    const ProfileSettings& targetCfg = useProfile ? g_profiles[static_cast<size_t>(pIdx)].s : g_globalCfg;
    applySettingsToDll(targetCfg);
    if (g_dll.SetPaused) g_dll.SetPaused(0);

    if (expectedFg && GetForegroundWindow() != expectedFg) {
        return S_FALSE;
    }

    HRESULT hr = g_dll.Init();
    if (SUCCEEDED(hr)) {
        g_running = true;
        g_enginePaused = false;
        g_autoStarted = fromAuto;
        g_activeHwnd = expectedFg;
        g_activeExe = exeLower;
        g_activeIsProfile = useProfile;
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        g_startedAt = GetTickCount64();
        g_notice.clear();
        showActiveProfile();
        if (g_dll.fgHudKeyOk && !g_dll.fgHudKeyOk())
            notify(L"La tecla Insert está ocupada", L"Otro programa la usa. Abra el menú del juego desde el icono de freegeneration junto al reloj.");
    }
    return hr;
}

// El motor se paró solo con el juego abierto (controlador reiniciado, suspensión...). Reintenta una vez
// si llevaba un rato bien; si murió enseguida, avisa y no insiste.
static void onEngineDied() {
    const HWND game = g_activeHwnd;
    const std::wstring exe = g_activeExe;
    const bool wasAuto = g_autoStarted;
    const bool early = GetTickCount64() - g_startedAt < 10000;
    stopEngine(early);
    if (!early && GetForegroundWindow() == game && startEngineForForeground(game, exe, wasAuto) == S_OK) return;
    notify(L"La generación se detuvo sola",
           g_hotkey.empty() ? L"Vuelva al juego y actívela de nuevo." : L"Vuelva al juego y pulse " + g_hotkey + L" para activarla de nuevo.");
}

static void toggleEngine(bool fromHotkey) {
    if (!g_dll.load()) {
        refreshStatusUi();
        if (!fromHotkey) {
            MessageBoxW(g_hwnd, L"No se pudo cargar freegeneration.dll.\nCompruebe que esté en la misma carpeta.", L"freegeneration", MB_ICONERROR);
        }
        return;
    }
    if (g_running) {
        stopEngine(true);
    } else {
        HWND fg = GetForegroundWindow();
        // Inicio manual: limpia cualquier pausa previa y aplica el perfil si coincide el .exe.
        g_manualPausedHwnd = nullptr;
        g_manualPausedExe.clear();
        std::wstring fgExe = getWindowExeName(fg);
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        // Los juegos UWP viven dentro de applicationframehost.exe: esos sí se pueden activar a mano.
        if (!fg || pid == GetCurrentProcessId() ||
            (!fgExe.empty() && isIgnoredSystemExe(fgExe) && fgExe != L"applicationframehost.exe")) {
            notify(L"Primero vaya a la ventana del juego", g_hotkey.empty()
                ? std::wstring(L"Otro programa usa los atajos de freegeneration. Añada un perfil para el juego y se activará solo al abrirlo.")
                : L"Con el juego delante, pulse " + g_hotkey + L". Si el juego está en pantalla completa, póngalo antes en ventana sin bordes.");
            refreshStatusUi();
            return;
        }
        HRESULT hr = startEngineForForeground(fg, fgExe, false);
        if (FAILED(hr)) notify(L"No se pudo activar en " + (fgExe.empty() ? std::wstring(L"esa ventana") : fgExe), engineErrorText(hr));
    }
    refreshStatusUi();
}

// Si el usuario cambió ajustes desde el menú HUD in-game (tecla Insert), los guarda en el perfil del juego;
// si aún no tenía, se crea en ese momento para no cambiar los demás juegos.
static void syncConfigFromDll() {
    if (!g_running || !g_dll.GetSettings) return;

    int mult = 2, perf = 0, adaptive = 0, targetFps = 0, smooth = 0, scale = 0, paused = 0;
    float flow = 0.50f, ui = 0.50f;
    g_dll.GetSettings(&mult, &flow, &perf, &ui, &adaptive, &targetFps, &smooth, &scale, &paused);
    g_enginePaused = (paused != 0);

    int activeIdx = -1;
    if (g_activeIsProfile && !g_activeExe.empty()) {
        activeIdx = findProfileIndex(g_activeExe);
    }
    ProfileSettings& cur = (activeIdx >= 0) ? g_profiles[static_cast<size_t>(activeIdx)].s : g_globalCfg;

    ProfileSettings next{};
    next.mult = std::clamp(mult, 1, 6);
    next.adaptive = std::clamp(adaptive, 0, 2);
    next.targetFps = std::clamp(targetFps, 0, 1000);
    next.flow = std::clamp(flow, 0.25f, 1.0f);
    next.ui = std::clamp(ui, 0.0f, 1.0f);
    next.perf = perf ? 1 : 0;
    next.smooth = smooth ? 1 : 0;
    next.scale = std::clamp(scale, 0, 5);
    next.aspect = g_dll.fgGetAspect ? std::clamp(g_dll.fgGetAspect(), 0, 2) : cur.aspect;
    next.video = g_dll.fgGetVideo ? (g_dll.fgGetVideo() ? 1 : 0) : cur.video;
    next.lowLatency = g_dll.fgGetLowLatency ? (g_dll.fgGetLowLatency() ? 1 : 0) : cur.lowLatency;
    next.extrapolate = g_dll.fgGetExtrapolate ? (g_dll.fgGetExtrapolate() ? 1 : 0) : cur.extrapolate;
    next.sharpen = g_dll.fgGetSharpen ? std::clamp(g_dll.fgGetSharpen(), 0.0f, 1.0f) : cur.sharpen;
    next.gpu = cur.gpu;
    next.balance = cur.balance;
    if (next.extrapolate) next.smooth = 0;

    const bool changed =
        cur.mult != next.mult ||
        cur.adaptive != next.adaptive ||
        cur.targetFps != next.targetFps ||
        std::fabs(cur.flow - next.flow) > 0.005f ||
        std::fabs(cur.ui - next.ui) > 0.005f ||
        std::fabs(cur.sharpen - next.sharpen) > 0.005f ||
        cur.perf != next.perf ||
        (cur.extrapolate ? 0 : cur.smooth) != next.smooth ||
        cur.scale != next.scale ||
        cur.aspect != next.aspect ||
        cur.video != next.video ||
        cur.lowLatency != next.lowLatency ||
        cur.extrapolate != next.extrapolate;

    if (!changed) return;

    if (activeCanHaveProfile()) {
        addProfile(g_activeExe, next);
        return;
    }

    cur = next;
    std::wstring p = configPath();
    if (!p.empty()) {
        if (activeIdx >= 0) saveOneProfile(p, g_profiles[static_cast<size_t>(activeIdx)]);
        else saveGlobalConfig(p);
    }

    const bool viewingActive = (activeIdx >= 0)
        ? (g_selectedProfileIdx == activeIdx + 1)
        : (g_selectedProfileIdx == 0);
    if (viewingActive) {
        syncControlsFromConfig();
    }
}

static void onAutoTimerTick() {
    // 1. Si el motor estaba corriendo y la ventana del juego se cerró, detener limpiamente.
    if (g_running) {
        if (g_activeHwnd && !IsWindow(g_activeHwnd)) {
            stopEngine(false);
        } else if (g_dll.fgIsRunning && !g_dll.fgIsRunning()) {
            onEngineDied();
        } else {
            syncConfigFromDll();
        }
        refreshStatusUi();
        return;
    }

    HWND fg = GetForegroundWindow();

    // 2. Si el usuario pausó manualmente un juego, mantener pausa hasta que cierre o cambie a otra app/juego.
    if (!g_manualPausedExe.empty()) {
        if (g_manualPausedHwnd && !IsWindow(g_manualPausedHwnd)) {
            g_manualPausedHwnd = nullptr;
            g_manualPausedExe.clear();
        } else if (fg && fg != g_hwnd && fg != g_manualPausedHwnd) {
            std::wstring fgExe = getWindowExeName(fg);
            if (!fgExe.empty() && !isIgnoredSystemExe(fgExe) && fgExe != g_manualPausedExe) {
                g_manualPausedHwnd = nullptr;
                g_manualPausedExe.clear();
            }
        }
    }

    // 3. Auto-activación si está habilitada globalmente.
    if (!g_autoEnable || g_profiles.empty()) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    // Transición transitoria de foco (NULL): esperar sin reiniciar.
    if (!fg) {
        refreshStatusUi();
        return;
    }
    // Si el usuario enfoca nuestra propia ventana, reiniciar el contador consecutivo.
    if (fg == g_hwnd) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    if (!IsWindowVisible(fg) || IsIconic(fg)) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    std::wstring exe = getWindowExeName(fg);
    if (exe.empty() || isIgnoredSystemExe(exe)) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    if (!g_manualPausedExe.empty() && exe == g_manualPausedExe) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    int pIdx = findProfileIndex(exe);
    if (pIdx < 0 || !g_profiles[static_cast<size_t>(pIdx)].autoActivate) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
        refreshStatusUi();
        return;
    }

    if (fg == g_focusCandidateHwnd && exe == g_focusCandidateExe) {
        g_focusTicks++;
    } else {
        g_focusCandidateHwnd = fg;
        g_focusCandidateExe = exe;
        g_focusTicks = 1;
    }

    if (g_focusTicks >= AUTO_ACTIVATE_TICKS) {
        HRESULT hr = startEngineForForeground(fg, exe, true);
        if (FAILED(hr)) {
            notify(L"No se pudo activar en " + exe, engineErrorText(hr));
            // Evita reintentar en bucle sobre una ventana que falló al capturar hasta que cambie el foco.
            g_manualPausedHwnd = fg;
            g_manualPausedExe = exe;
            g_focusCandidateHwnd = nullptr;
            g_focusCandidateExe.clear();
            g_focusTicks = 0;
        }
    }

    refreshStatusUi();
}

static void rebuildProfileCombo() {
    if (!g_cbProfile) return;
    g_updatingUi = true;
    SendMessageW(g_cbProfile, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_cbProfile, CB_ADDSTRING, 0, (LPARAM)L"Global (por defecto)");
    for (const auto& prof : g_profiles) {
        SendMessageW(g_cbProfile, CB_ADDSTRING, 0, (LPARAM)prof.exe.c_str());
    }
    if (g_selectedProfileIdx < 0 || g_selectedProfileIdx > static_cast<int>(g_profiles.size())) {
        g_selectedProfileIdx = 0;
    }
    SendMessageW(g_cbProfile, CB_SETCURSEL, g_selectedProfileIdx, 0);
    g_updatingUi = false;
}

static void rebuildGpuComboForValue(const std::wstring& gpuVal) {
    if (!g_cbGpu) return;
    SendMessageW(g_cbGpu, CB_RESETCONTENT, 0, 0);
    g_gpuComboValues.clear();
    const std::wstring want = toLowerW(trimW(gpuVal));
    int selIdx = -1;
    for (size_t i = 0; i < g_gpuOptions.size(); ++i) {
        SendMessageW(g_cbGpu, CB_ADDSTRING, 0, (LPARAM)g_gpuOptions[i].label.c_str());
        g_gpuComboValues.push_back(g_gpuOptions[i].value);
        if (selIdx < 0 && toLowerW(g_gpuOptions[i].value) == want) selIdx = static_cast<int>(i);
    }
    if (selIdx < 0) {
        if (want.empty() || want == L"auto") {
            selIdx = 0;
        } else {
            // Si el INI especifica un índice numérico que existe en g_gpuOptions (1..N), seleccionarlo.
            bool allDigits = true;
            for (wchar_t ch : want) if (ch < L'0' || ch > L'9') { allDigits = false; break; }
            if (allDigits) {
                wchar_t* end = nullptr;
                unsigned long idx = wcstoul(want.c_str(), &end, 10);
                if (end != want.c_str() && *end == L'\0' && idx + 1 < g_gpuOptions.size()) {
                    selIdx = static_cast<int>(idx + 1);
                }
            }
            if (selIdx < 0) {
                std::wstring clean = trimW(gpuVal);
                std::wstring lbl = L"Personalizada (" + clean + L")";
                SendMessageW(g_cbGpu, CB_ADDSTRING, 0, (LPARAM)lbl.c_str());
                g_gpuComboValues.push_back(clean);
                selIdx = static_cast<int>(g_gpuComboValues.size() - 1);
            }
        }
    }
    SendMessageW(g_cbGpu, CB_SETCURSEL, selIdx, 0);
}

// Las placas son la cara visible de g_cbMult y g_cbAdapt, que guardan el valor. El objetivo solo vale en Auto.
static void syncPlates(const ProfileSettings& s) {
    CheckRadioButton(g_hwnd, IDC_PLATE_FIRST, IDC_PLATE_FIRST + 6, IDC_PLATE_FIRST + (s.adaptive ? 6 : s.mult - 1));
    SendMessageW(g_chkFill, BM_SETCHECK, s.adaptive == 2 ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(g_chkFill, s.adaptive != 0);
    EnableWindow(g_edTarget, s.adaptive != 0);
}

static void syncControlsFromConfig() {
    g_updatingUi = true;
    const bool isProfile = (g_selectedProfileIdx > 0 && static_cast<size_t>(g_selectedProfileIdx - 1) < g_profiles.size());
    const ProfileSettings& s = currentSettingsRef();

    SendMessageW(g_cbProfile, CB_SETCURSEL, g_selectedProfileIdx, 0);
    EnableWindow(g_btnDelProf, isProfile ? TRUE : FALSE);

    SendMessageW(g_cbMult, CB_SETCURSEL, s.mult - 1, 0);
    SendMessageW(g_cbAdapt, CB_SETCURSEL, s.adaptive, 0);
    if (GetFocus() != g_edTarget) {
        if (s.targetFps > 0) {
            wchar_t b[16];
            swprintf_s(b, L"%d", s.targetFps);
            SetWindowTextW(g_edTarget, b);
        } else {
            SetWindowTextW(g_edTarget, L"auto");
        }
    }
    int fPos = (int)std::lround(s.flow * 100.0f);
    int uPos = (int)std::lround(s.ui * 100.0f);
    int shStep = std::clamp((int)std::lround(s.sharpen * 10.0f), 0, 10);
    SendMessageW(g_slFlow, TBM_SETPOS, TRUE, std::clamp(fPos, 25, 100));
    SendMessageW(g_slUi, TBM_SETPOS, TRUE, std::clamp(uPos, 0, 100));
    SendMessageW(g_slSharp, TBM_SETPOS, TRUE, shStep);
    wchar_t vb[16];
    swprintf_s(vb, L"%.0f%%", s.flow * 100); SetWindowTextW(g_lblFlow, vb);
    swprintf_s(vb, L"%.0f%%", s.ui * 100);   SetWindowTextW(g_lblUi, vb);
    swprintf_s(vb, L"%d%%", shStep * 10); SetWindowTextW(g_lblSharp, vb);
    const bool extrapOn = (s.extrapolate != 0);
    SendMessageW(g_chkPerf, BM_SETCHECK, s.perf ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_cbBalance, CB_SETCURSEL, s.balance, 0);
    SendMessageW(g_chkSmooth, BM_SETCHECK, (!extrapOn && s.smooth) ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(g_chkSmooth, extrapOn ? FALSE : TRUE);
    SetWindowTextW(g_chkSmooth, extrapOn
        ? L"Suavizar: lo anula Extrapolar"
        : L"Suavizar (más retraso)");
    SendMessageW(g_chkLowLat, BM_SETCHECK, s.lowLatency ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkExtrap, BM_SETCHECK, extrapOn ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkVideo, BM_SETCHECK, s.video ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_cbScale, CB_SETCURSEL, std::clamp(s.scale, 0, 5), 0);
    SendMessageW(g_cbAspect, CB_SETCURSEL, std::clamp(s.aspect, 0, 2), 0);
    EnableWindow(g_cbAspect, s.scale > 0 ? TRUE : FALSE);
    rebuildGpuComboForValue(s.gpu);

    if (isProfile) {
        const auto& prof = g_profiles[static_cast<size_t>(g_selectedProfileIdx - 1)];
        SendMessageW(g_chkAutoProf, BM_SETCHECK, prof.autoActivate ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(g_chkAutoProf, TRUE);
    } else {
        SendMessageW(g_chkAutoProf, BM_SETCHECK, BST_UNCHECKED, 0);
        EnableWindow(g_chkAutoProf, FALSE);
    }
    SendMessageW(g_chkAutoGlob, BM_SETCHECK, g_autoEnable ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkHide, BM_SETCHECK, g_hideOnClose ? BST_CHECKED : BST_UNCHECKED, 0);

    syncPlates(s);
    g_updatingUi = false;
}

static void readControlsToConfig() {
    if (g_updatingUi) return;
    const bool isProfile = (g_selectedProfileIdx > 0 && static_cast<size_t>(g_selectedProfileIdx - 1) < g_profiles.size());
    ProfileSettings& s = currentSettingsRef();

    int mIdx = (int)SendMessageW(g_cbMult, CB_GETCURSEL, 0, 0);
    if (mIdx >= 0 && mIdx <= 5) s.mult = mIdx + 1;

    int aIdx = (int)SendMessageW(g_cbAdapt, CB_GETCURSEL, 0, 0);
    if (aIdx >= 0 && aIdx <= 2) s.adaptive = aIdx;

    wchar_t tbuf[32]{};
    GetWindowTextW(g_edTarget, tbuf, 32);
    if (_wcsicmp(tbuf, L"auto") == 0 || tbuf[0] == 0) {
        s.targetFps = 0;
    } else {
        int val = _wtoi(tbuf);
        s.targetFps = std::clamp(val, 0, 1000);
    }

    int flowPos = (int)SendMessageW(g_slFlow, TBM_GETPOS, 0, 0); // 25..100
    s.flow = std::clamp(flowPos / 100.0f, 0.25f, 1.0f);

    int uiPos = (int)SendMessageW(g_slUi, TBM_GETPOS, 0, 0); // 0..100
    s.ui = std::clamp(uiPos / 100.0f, 0.0f, 1.0f);

    int shStep = std::clamp((int)SendMessageW(g_slSharp, TBM_GETPOS, 0, 0), 0, 10); // 0..10 (pasos de 10%)
    s.sharpen = shStep / 10.0f;

    s.perf = (SendMessageW(g_chkPerf, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    int balanceIdx = (int)SendMessageW(g_cbBalance, CB_GETCURSEL, 0, 0);
    if (balanceIdx >= 0 && balanceIdx <= 2) s.balance = balanceIdx;
    s.lowLatency = (SendMessageW(g_chkLowLat, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    s.extrapolate = (SendMessageW(g_chkExtrap, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    s.video = (SendMessageW(g_chkVideo, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    if (s.extrapolate) {
        s.smooth = 0;
        g_updatingUi = true;
        SendMessageW(g_chkSmooth, BM_SETCHECK, BST_UNCHECKED, 0);
        EnableWindow(g_chkSmooth, FALSE);
        SetWindowTextW(g_chkSmooth, L"Suavizar: lo anula Extrapolar");
        g_updatingUi = false;
    } else {
        s.smooth = (SendMessageW(g_chkSmooth, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
        EnableWindow(g_chkSmooth, TRUE);
        SetWindowTextW(g_chkSmooth, L"Suavizar (más retraso)");
    }
    s.scale = std::clamp((int)SendMessageW(g_cbScale, CB_GETCURSEL, 0, 0), 0, 5);
    s.aspect = std::clamp((int)SendMessageW(g_cbAspect, CB_GETCURSEL, 0, 0), 0, 2);
    EnableWindow(g_cbAspect, s.scale > 0 ? TRUE : FALSE);
    int gIdx = (int)SendMessageW(g_cbGpu, CB_GETCURSEL, 0, 0);
    if (gIdx >= 0 && static_cast<size_t>(gIdx) < g_gpuComboValues.size()) {
        s.gpu = g_gpuComboValues[static_cast<size_t>(gIdx)];
    } else {
        s.gpu = L"auto";
    }

    if (isProfile) {
        g_profiles[static_cast<size_t>(g_selectedProfileIdx - 1)].autoActivate =
            (SendMessageW(g_chkAutoProf, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    }
    g_autoEnable = (SendMessageW(g_chkAutoGlob, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    g_hideOnClose = (SendMessageW(g_chkHide, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;

    if (!g_autoEnable) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
    }

    wchar_t vb[16];
    swprintf_s(vb, L"%.0f%%", s.flow * 100);
    SetWindowTextW(g_lblFlow, vb);
    swprintf_s(vb, L"%.0f%%", s.ui * 100);
    SetWindowTextW(g_lblUi, vb);
    swprintf_s(vb, L"%d%%", shStep * 10);
    SetWindowTextW(g_lblSharp, vb);

    syncPlates(s);

    // Aplicar en vivo solo si no está corriendo o si el perfil editado es el que está activo.
    bool affectsLive = !g_running;
    if (g_running) {
        if (isProfile) {
            affectsLive = (g_activeIsProfile && g_activeExe == g_profiles[static_cast<size_t>(g_selectedProfileIdx - 1)].exe);
        } else {
            affectsLive = !g_activeIsProfile;
        }
    }
    if (affectsLive) applySettingsToDll(s);

    saveCurrentSelection();
    refreshStatusUi();
}

static bool pickExeWithDialog(std::wstring& outExe, bool& outDialogAvailable) {
    outExe.clear();
    outDialogAvailable = false;

    HMODULE comdlg = LoadLibraryW(L"comdlg32.dll");
    if (!comdlg) return false;

    FnGetOpenFileNameW pGetOpenFileNameW = nullptr;
    FARPROC sym = GetProcAddress(comdlg, "GetOpenFileNameW");
    if (!sym) {
        FreeLibrary(comdlg);
        return false;
    }
    static_assert(sizeof(sym) == sizeof(pGetOpenFileNameW));
    std::memcpy(&pGetOpenFileNameW, &sym, sizeof(pGetOpenFileNameW));
    outDialogAvailable = true;

    wchar_t fileBuf[MAX_PATH * 4]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Ejecutables (*.exe)\0*.exe\0Todos los archivos (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(sizeof(fileBuf) / sizeof(fileBuf[0]));
    ofn.lpstrTitle = L"Seleccionar ejecutable del juego";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;

    BOOL ok = pGetOpenFileNameW(&ofn);
    FreeLibrary(comdlg);
    if (!ok) return false;
    outExe = baseNameLower(fileBuf);
    return !outExe.empty();
}

static void onAddProfile() {
    if (activeCanHaveProfile()) {
        addProfile(g_activeExe, g_globalCfg);
        refreshStatusUi();
        return;
    }
    std::wstring exe;
    bool dialogAvailable = false;
    bool picked = pickExeWithDialog(exe, dialogAvailable);
    if (!picked) {
        if (dialogAvailable) return; // el usuario canceló
        exe = findTopNonSystemExe();
        if (exe.empty()) {
            MessageBoxW(g_hwnd, L"No se pudo abrir el selector de archivos.", L"freegeneration", MB_ICONERROR);
            return;
        }
    }

    if (isSelfOrHelperExe(exe)) {
        MessageBoxW(g_hwnd, L"No se puede crear un perfil para freegeneration-gui.exe ni host.exe.", L"freegeneration", MB_ICONWARNING);
        return;
    }

    int existing = findProfileIndex(exe);
    if (existing >= 0) {
        g_selectedProfileIdx = existing + 1;
        syncControlsFromConfig();
        refreshStatusUi();
        return;
    }

    addProfile(exe, ProfileSettings(currentSettingsRef())); // copia los ajustes actuales mostrados
    syncControlsFromConfig();
    refreshStatusUi();
}

static void onRemoveProfile() {
    if (g_selectedProfileIdx <= 0 || static_cast<size_t>(g_selectedProfileIdx - 1) >= g_profiles.size()) return;
    const size_t idx = static_cast<size_t>(g_selectedProfileIdx - 1);
    const std::wstring exe = g_profiles[idx].exe;

    std::wstring p = configPath();
    if (!p.empty()) {
        std::wstring sec = L"profile:" + exe;
        WritePrivateProfileStringW(sec.c_str(), nullptr, nullptr, p.c_str());
    }

    g_profiles.erase(g_profiles.begin() + static_cast<std::ptrdiff_t>(idx));
    saveProfileList(p);

    if (g_focusCandidateExe == exe) {
        g_focusCandidateHwnd = nullptr;
        g_focusCandidateExe.clear();
        g_focusTicks = 0;
    }
    if (g_manualPausedExe == exe) {
        g_manualPausedHwnd = nullptr;
        g_manualPausedExe.clear();
    }
    if (g_activeIsProfile && g_activeExe == exe) {
        g_activeIsProfile = false;
        applySettingsToDll(g_globalCfg); // si no, el motor seguiría con los ajustes borrados y volverían a guardarse
        if (g_dll.fgSetProfileLabel) g_dll.fgSetProfileLabel(L"Ajustes globales");
    }

    g_selectedProfileIdx = 0;
    rebuildProfileCombo();
    syncControlsFromConfig();
    refreshStatusUi();
}

// --- Versiones nuevas: se consulta GitHub al abrir y solo se descarga si el usuario pulsa el botón ---
enum { UPD_FOUND, UPD_FAILED, UPD_LAUNCHED };

static bool parseVersion(const wchar_t* s, int (&v)[3]) {
    return swscanf(*s == L'v' ? s + 1 : s, L"%d.%d.%d", &v[0], &v[1], &v[2]) == 3;
}

static bool httpGet(const std::wstring& url, std::string& out) {
    out.clear();
    bool ok = false;
    HINTERNET net = InternetOpenW(L"freegeneration", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
    if (net) {
        DWORD to = 20000;
        InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &to, sizeof(to));
        InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &to, sizeof(to));
        InternetSetOptionW(net, INTERNET_OPTION_SEND_TIMEOUT, &to, sizeof(to));
    }
    HINTERNET h = net ? InternetOpenUrlW(net, url.c_str(), nullptr, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_UI, 0) : nullptr;
    DWORD status = 0, size = sizeof(status);
    if (h && HttpQueryInfoW(h, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &size, nullptr) && status == 200) {
        char buf[16384];
        DWORD n = 0;
        while ((ok = InternetReadFile(h, buf, sizeof(buf), &n) != FALSE) && n) {
            out.append(buf, n);
            if (out.size() > (64u << 20)) { ok = false; break; }
        }
    }
    if (h) InternetCloseHandle(h);
    if (net) InternetCloseHandle(net);
    return ok;
}

static std::string sha256Hex(std::string& data) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    UCHAR d[32]{};
    std::string hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return hex;
    if (BCryptHash(alg, nullptr, 0, (PUCHAR)&data[0], (ULONG)data.size(), d, sizeof(d)) == 0)
        for (UCHAR b : d) { char t[3]; snprintf(t, sizeof(t), "%02x", b); hex += t; }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

static std::wstring updateExePath() {
    std::wstring p = configPath();
    return p.empty() ? p : p.substr(0, p.find_last_of(L'\\')) + L"\\actualizacion.exe";
}

static void postUpdate(WPARAM what, const std::wstring& text) {
    auto* s = new std::wstring(text);
    if (!PostMessageW(g_hwnd, WM_UPDATE, what, (LPARAM)s)) delete s;
}

static DWORD WINAPI checkThread(void*) {
    // El instalador de la actualización anterior puede seguir cerrándose: es él quien abre esta ventana.
    const std::wstring old = updateExePath();
    for (int i = 0; i < 20 && !DeleteFileW(old.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND; i++) Sleep(250);
    int mine[3], theirs[3];
    std::string json;
    if (!parseVersion(FG_VERSION, mine) || !httpGet(FG_UPDATE_API, json)) return 0;
    size_t p = json.find("\"tag_name\"");
    if (p == std::string::npos || (p = json.find('"', p + 10)) == std::string::npos) return 0;
    const size_t q = json.find('"', p + 1);
    if (q == std::string::npos || q <= p + 1) return 0;
    const std::string tag = json.substr(p + 1, q - p - 1);
    // La etiqueta acaba en una dirección: solo se acepta «v» y números con puntos.
    if (tag.empty() || tag.size() > 20 || tag[0] != 'v' || tag.find_first_not_of("0123456789.", 1) != std::string::npos) return 0;
    const std::wstring wtag(tag.begin(), tag.end());
    if (parseVersion(wtag.c_str(), theirs) && std::lexicographical_compare(mine, mine + 3, theirs, theirs + 3)) postUpdate(UPD_FOUND, wtag);
    return 0;
}

static DWORD WINAPI updateThread(void* arg) {
    std::wstring* tag = (std::wstring*)arg;
    const std::wstring base = FG_UPDATE_FILES + *tag + L"/";
    delete tag;
    const char* name = "freegeneration-setup-x64.exe";
    std::string sums, exe;
    if (!httpGet(base + L"SHA256SUMS.txt", sums) || !httpGet(base + L"freegeneration-setup-x64.exe", exe) || exe.empty()) {
        postUpdate(UPD_FAILED, L"No se pudo descargar. Compruebe la conexión y pruebe otra vez.");
        return 0;
    }
    const size_t at = sums.find(name);
    const size_t line = at == std::string::npos ? at : sums.rfind('\n', at);
    const std::string want = at == std::string::npos ? "" : sums.substr(line == std::string::npos ? 0 : line + 1, 64);
    if (want.size() != 64 || want != sha256Hex(exe)) {
        postUpdate(UPD_FAILED, L"La descarga llegó dañada y no se instaló. Pruebe otra vez.");
        return 0;
    }
    const std::wstring path = updateExePath();
    HANDLE f = path.empty() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD n = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, exe.data(), (DWORD)exe.size(), &n, nullptr) && n == exe.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    std::wstring cmd = L"\"" + path + L"\" /S /R"; // callado y reabre este programa al terminar
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    ok = ok && CreateProcessW(path.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    if (ok) { CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    postUpdate(ok ? UPD_LAUNCHED : UPD_FAILED, ok ? L"" : L"No se pudo abrir el instalador. Descárguelo desde la página de freegeneration en GitHub.");
    return 0;
}

static void startThread(LPTHREAD_START_ROUTINE fn, void* arg) {
    if (HANDLE t = CreateThread(nullptr, 0, fn, arg, 0, nullptr)) CloseHandle(t);
}

static void onUpdateClicked() {
    if (g_newTag.empty() || g_updating) return;
    wchar_t me[MAX_PATH * 2]{};
    GetModuleFileNameW(nullptr, me, MAX_PATH * 2 - 1);
    std::wstring dir(me);
    dir.resize(dir.find_last_of(L"\\/") + 1);
    if (GetFileAttributesW((dir + L"desinstalar.exe").c_str()) == INVALID_FILE_ATTRIBUTES) { // copia portátil: no hay nada instalado que actualizar
        ShellExecuteW(g_hwnd, L"open", FG_UPDATE_PAGE, nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (g_running && MessageBoxW(g_hwnd, L"La generación de cuadros se detendrá mientras se actualiza. ¿Actualizar ahora?",
                                 L"Actualizar freegeneration", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
    g_updating = true;
    EnableWindow(g_btnUpdate, FALSE);
    SetWindowTextW(g_btnUpdate, L"Descargando…");
    startThread(updateThread, new std::wstring(g_newTag));
}

static void onUpdateMessage(WPARAM what, const std::wstring& text) {
    if (what == UPD_LAUNCHED) { SetWindowTextW(g_btnUpdate, L"Instalando…"); return; }
    if (what == UPD_FOUND) {
        g_newTag = text;
        const std::wstring before = g_notice, beforeText = g_noticeText; // el botón ya lo dice: no tapar un aviso anterior
        notify(L"Hay una versión nueva: " + text, L"Pulse «Actualizar» en la ventana de freegeneration.");
        g_notice = before;
        g_noticeText = beforeText;
    } else {
        g_updating = false;
        notify(L"No se pudo actualizar", text);
        MessageBoxW(g_hwnd, text.c_str(), L"No se pudo actualizar", MB_ICONWARNING);
    }
    SetWindowTextW(g_btnUpdate, (L"Actualizar a " + g_newTag).c_str());
    EnableWindow(g_btnUpdate, TRUE);
    ShowWindow(g_btnUpdate, SW_SHOWNA);
}

static HFONT makeFont(int px, int weight, bool italic, const wchar_t* face) {
    return CreateFontW(-S(px), 0, 0, 0, weight, italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
}

static void deleteFonts() {
    for (HFONT* f : { &g_font, &g_fontBold, &g_fontSmall, &g_fontHead, &g_fontSub })
        if (*f) { DeleteObject(*f); *f = nullptr; }
}

static void createFonts() {
    deleteFonts();
    g_font = makeFont(14, FW_NORMAL, false, L"Segoe UI");
    g_fontBold = makeFont(14, FW_SEMIBOLD, false, L"Segoe UI");
    g_fontSmall = makeFont(13, FW_NORMAL, false, L"Segoe UI");
    g_fontHead = makeFont(50, FW_BOLD, true, L"Bahnschrift SemiBold Condensed");
    g_fontSub = makeFont(29, FW_BOLD, true, L"Bahnschrift SemiBold Condensed");
}

// Coloca un control según los ppp de la pantalla (al crearlo y al cambiar de monitor).
static void placeItem(const Item& i) {
    SendMessageW(i.h, WM_SETFONT, (WPARAM)(i.bold ? g_fontBold : g_font), FALSE);
    if (i.kind == K_COMBO) {
        SendMessageW(i.h, CB_SETITEMHEIGHT, (WPARAM)-1, S(26));
        SendMessageW(i.h, CB_SETITEMHEIGHT, 0, S(28));
    }
    SetWindowPos(i.h, nullptr, S(i.x), S(i.y), S(i.w), S(i.hh), SWP_NOZORDER | SWP_NOACTIVATE);
}

static HWND addCtrl(const wchar_t* cls, const wchar_t* text, DWORD style, Kind kind, int x, int y, int w, int h, int id,
                    const wchar_t* tip = nullptr, int page = 0, bool bold = false) {
    HWND cw = CreateWindowExW(0, cls, text, WS_CHILD | style | (page == 2 ? 0 : WS_VISIBLE),
                              S(x), S(y), S(w), S(h), g_hwnd, (HMENU)(INT_PTR)id, g_inst, nullptr);
    if (!cw) return nullptr;
    if (kind != K_PLAIN) {
        SetWindowLongPtrW(cw, GWLP_USERDATA, kind);
        g_oldProc[kind == K_COMBO ? 1 : kind == K_SLIDER ? 2 : 0] = (WNDPROC)SetWindowLongPtrW(cw, GWLP_WNDPROC, (LONG_PTR)controlProc);
    }
    g_items.push_back({ cw, x, y, w, h, page, bold, kind });
    placeItem(g_items.back());
    if (tip) {
        TOOLINFOW ti{};
        ti.cbSize = TTTOOLINFOW_V1_SIZE; // sin manifiesto, comctl32 5.82 rechaza el tamaño nuevo
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = g_hwnd;
        ti.uId = (UINT_PTR)cw;
        ti.lpszText = const_cast<wchar_t*>(tip);
        SendMessageW(g_tips, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
    return cw;
}

static HWND addLabel(const wchar_t* text, int x, int y, int w, int page = 0) {
    return addCtrl(L"STATIC", text, SS_LEFT | SS_ENDELLIPSIS, K_PLAIN, x, y, w, 20, 0, nullptr, page);
}
static HWND addSwitch(const wchar_t* text, int x, int y, int id, const wchar_t* tip, int page = 0) {
    return addCtrl(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, K_CHECK, x, y, 270, 30, id, tip, page);
}
static HWND addCombo(const wchar_t* label, int x, int y, int id, const wchar_t* tip, int page, std::initializer_list<const wchar_t*> options) {
    addLabel(label, x, y, 256, page);
    HWND h = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP,
                     K_COMBO, x, y + 22, 256, 240, id, tip, page);
    for (auto o : options) SendMessageW(h, CB_ADDSTRING, 0, (LPARAM)o);
    return h;
}
static HWND addSlider(const wchar_t* label, int x, int y, int id, int lo, int hi, HWND* value, int valueId, const wchar_t* tip, int page) {
    addLabel(label, x, y, 200, page);
    *value = addCtrl(L"STATIC", L"", SS_RIGHT, K_PLAIN, x + 200, y, 50, 20, valueId, nullptr, page);
    HWND h = addCtrl(TRACKBAR_CLASSW, label, TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, K_SLIDER, x - 6, y + 24, 262, 28, id, tip, page);
    SendMessageW(h, TBM_SETRANGE, TRUE, MAKELPARAM(lo, hi));
    return h;
}

static void showPage(int page) {
    g_shownPage = page;
    for (const Item& i : g_items)
        if (i.page) ShowWindow(i.h, i.page == page ? SW_SHOWNA : SW_HIDE);
    setText(g_btnMore, page == 2 ? L"Volver" : L"Más ajustes");
}

static void createControls() {
    g_tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                             CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, g_hwnd, nullptr, g_inst, nullptr);
    SendMessageW(g_tips, TTM_SETMAXTIPWIDTH, 0, S(340));
    SendMessageW(g_tips, TTM_SETDELAYTIME, TTDT_AUTOPOP, 20000);

    addCtrl(L"STATIC", *FG_VERSION ? L"freegeneration " FG_VERSION : L"freegeneration", SS_LEFT | SS_ENDELLIPSIS, K_PLAIN, 32, 18, 560, 20, 0, nullptr, 0, true);
    g_lblStatus = addCtrl(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, K_PLAIN, 32, 40, 560, 20, IDC_STATUS_BADGE);
    g_lblNotice = addCtrl(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, K_PLAIN, 490, 78, 346, 110, IDC_NOTICE);

    g_btnToggle = addCtrl(L"BUTTON", L"Activar", BS_PUSHBUTTON | WS_TABSTOP, K_MAIN, 32, 174, 230, 36, IDC_BTN_TOGGLE,
        L"Empieza o detiene la generación de cuadros. El atajo funciona con el juego delante.");
    g_btnUpdate = addCtrl(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, K_BUTTON, 272, 174, 176, 36, IDM_UPDATE,
        L"Descarga la versión nueva, comprueba que llegó bien, la instala y vuelve a abrir el programa.");
    ShowWindow(g_btnUpdate, SW_HIDE);

    static const wchar_t* const plates[7][2] = {
        { L"1x", L"No genera nada: se ven solo los cuadros del juego." },
        { L"2x", L"Genera 1 cuadro por cada uno del juego: a 60 fps se ven 120. Es el que menos GPU gasta al generar." },
        { L"3x", L"Genera 2 cuadros por cada uno del juego: a 60 fps se ven 180. Gasta más GPU que 2x y se notan más los fallos." },
        { L"4x", L"Genera 3 cuadros por cada uno del juego: a 45 fps se ven 180. Se notan más los fallos." },
        { L"5x", L"Genera 4 cuadros por cada uno del juego. Para pantallas de 240 a 300 Hz." },
        { L"6x", L"Genera 5 cuadros por cada uno del juego. Para pantallas de 240 a 360 Hz." },
        { L"Auto", L"Decide solo cuántos cuadros generar para acercarse a los fps que se buscan." } };
    for (int i = 0; i < 7; ++i)
        addCtrl(L"BUTTON", plates[i][0], BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i ? 0 : WS_GROUP | WS_TABSTOP), K_PLATE,
                32 + i * 70, 226, i == 6 ? 100 : 80, 76, IDC_PLATE_FIRST + i, plates[i][1]);
    // Guardan el valor que muestran las placas; no se ven.
    g_cbMult = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)IDC_MULT_COMBO, g_inst, nullptr);
    for (auto t : { L"1x", L"2x", L"3x", L"4x", L"5x", L"6x" }) SendMessageW(g_cbMult, CB_ADDSTRING, 0, (LPARAM)t);
    g_cbAdapt = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 10, 10, g_hwnd, (HMENU)(INT_PTR)IDC_ADAPT_COMBO, g_inst, nullptr);
    for (auto t : { L"Fijo", L"Adaptativo", L"Rellenar" }) SendMessageW(g_cbAdapt, CB_ADDSTRING, 0, (LPARAM)t);

    HWND target = addLabel(L"Fps que busca Auto", 32, 320, 140);
    SetWindowLongPtrW(target, GWL_STYLE, GetWindowLongPtrW(target, GWL_STYLE) | WS_GROUP); // fin del grupo de placas
    g_edTarget = addCtrl(L"EDIT", L"auto", ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, K_PLAIN, 182, 320, 60, 20, IDC_TARGET_EDIT,
        L"Los fps que se quieren ver en pantalla con Auto. Con «auto», los Hz de la pantalla.");
    g_chkFill = addSwitch(L"Generar solo los que falten", 272, 315, IDC_FILL_CHK,
        L"El juego va a todo lo que pueda y solo se generan los cuadros que falten para llegar a los fps que se buscan.");

    g_cbProfile = addCombo(L"Ajustes de", 592, 226, IDC_PROFILE_COMBO,
        L"Global vale para los juegos sin perfil. Cada perfil guarda los ajustes de un juego.", 0, {});
    g_btnAddProf = addCtrl(L"BUTTON", L"+ Añadir…", BS_PUSHBUTTON | WS_TABSTOP, K_BUTTON, 592, 288, 150, 32, IDC_BTN_ADD_PROF,
        L"Crea un perfil para el juego que está activo o para el .exe que elija.");
    g_btnDelProf = addCtrl(L"BUTTON", L"Quitar", BS_PUSHBUTTON | WS_TABSTOP, K_BUTTON, 750, 288, 98, 32, IDC_BTN_DEL_PROF,
        L"Borra este perfil. El juego pasa a usar los ajustes de Global.");
    g_chkAutoProf = addSwitch(L"Activar al abrir este juego", 592, 326, IDC_AUTO_PROF_CHK,
        L"Al poner este juego delante, la generación empieza sin pulsar el atajo.");

    // Ajustes corrientes
    g_chkPerf = addSwitch(L"Gastar menos GPU", 32, 376, IDC_PERF_CHK,
        L"Generar cuesta cerca de una quinta parte menos de GPU, con algo menos de calidad.", 1);
    g_chkSmooth = addSwitch(L"Suavizar (más retraso)", 32, 412, IDC_SMOOTH_CHK,
        L"Guarda medio cuadro más para repartirlos a un paso parejo. Extrapolar la anula.", 1);
    g_chkLowLat = addSwitch(L"Baja latencia (VRR)", 32, 448, IDC_LOWLAT_CHK,
        L"Enseña cada cuadro en cuanto está listo. Conviene en pantallas FreeSync o G-Sync.", 1);
    g_slUi = addSlider(L"Dejar quieto el HUD", 312, 376, IDC_UI_SLIDER, 0, 100, &g_lblUi, IDC_UI_VAL,
        L"Deja quietos los marcadores, el mapa y los textos del juego. Súbala si tiemblan o se deforman; en 0 % no los protege.", 1);
    g_slSharp = addSlider(L"Nitidez", 312, 442, IDC_SHARP_SLIDER, 0, 10, &g_lblSharp, IDC_SHARP_VAL,
        L"Marca más los bordes de la imagen. En 0 % la deja como sale del juego.", 1);
    SendMessageW(g_slSharp, TBM_SETPAGESIZE, 0, 1);
    g_cbScale = addCombo(L"Agrandar hasta llenar la pantalla", 592, 376, IDC_SCALE_COMBO,
        L"Baje la resolución del juego y agrándelo aquí para ganar fps.", 1,
        { L"No (tamaño nativo)", L"Rápido (Lanczos3 + RCAS)", L"Calidad (FGNet v2)", L"Híbrido (FGNet v2 + temporal)", L"Entero (pixel art)", L"Anime (2D / cel-shading)" });
    g_cbAspect = addCombo(L"Relación de aspecto", 592, 442, IDC_ASPECT_COMBO,
        L"Qué hacer si el juego y la pantalla no tienen la misma forma.", 1, { L"Mantener (barras)", L"Llenar (recortar)", L"Estirar" });

    // Más ajustes
    g_chkExtrap = addSwitch(L"Extrapolar (experimental)", 32, 376, IDC_EXTRAP_CHK,
        L"Adivina el cuadro siguiente en vez de esperarlo: menos retraso y más fallos en la imagen.", 2);
    g_chkVideo = addSwitch(L"Modo vídeo o anime 24 fps", 32, 412, IDC_VIDEO_CHK,
        L"Para películas y anime: tiene en cuenta los cuadros repetidos.", 2);
    g_chkAutoGlob = addSwitch(L"Activar al abrir juegos", 32, 448, IDC_AUTO_GLOB_CHK,
        L"Permite que los perfiles empiecen solos. Apagado, siempre hay que usar el atajo.", 2);
    g_chkHide = addSwitch(L"Seguir junto al reloj al cerrar", 32, 484, IDC_HIDE_CHK,
        L"Al cerrar o minimizar, el programa sigue en la bandeja y el atajo funciona.", 2);
    g_slFlow = addSlider(L"Detalle del movimiento", 312, 376, IDC_FLOW_SLIDER, 25, 100, &g_lblFlow, IDC_FLOW_VAL,
        L"Con cuánto detalle se mira el movimiento. Más alto gasta más GPU.", 2);
    g_cbBalance = addCombo(L"Uso de GPU", 312, 442, IDC_BALANCE_COMBO,
        L"Quién decide cuánta GPU se gasta: usted, la carga del momento o siempre el mínimo.", 2, { L"Perfil manual", L"Carga automática", L"Ahorro de GPU" });
    g_cbGpu = addCombo(L"GPU para interpolar (Dual-GPU)", 592, 376, IDC_GPU_COMBO,
        L"Con dos tarjetas, la que genera los cuadros. En automático, la misma del juego.", 2, {});

    addLabel(L"Menú dentro del juego: tecla Insert.", 32, 559, 560);
    g_btnMore = addCtrl(L"BUTTON", L"Más ajustes", BS_PUSHBUTTON | WS_TABSTOP, K_BUTTON, 708, 550, 140, 36, IDC_BTN_MORE,
        L"Extrapolar, modo vídeo, detalle del movimiento, segunda GPU y arranque.");
}

static void showTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_SHOW, IsWindowVisible(g_hwnd) ? L"Ocultar ventana" : L"Mostrar ventana");
    AppendMenuW(m, MF_STRING, IDM_TOGGLE, ((g_running ? L"Desactivar" : L"Activar") + hotkeyHint()).c_str());
    if (g_running) AppendMenuW(m, MF_STRING, IDM_HUD, L"Menú dentro del juego (Insert)");
    if (!g_newTag.empty() && !g_updating) AppendMenuW(m, MF_STRING, IDM_UPDATE, (L"Actualizar a " + g_newTag).c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Salir");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(m, TPM_BOTTOMALIGN | TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    DestroyMenu(m);
}

static void addTrayIcon() {
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = ID_TRAY_ICON;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = makeIcon(GetSystemMetrics(SM_CXSMICON));
    wcsncpy_s(g_nid.szTip, L"freegeneration — En espera", _TRUNCATE);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

static void removeTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hwnd = hwnd;
        UINT dpi = GetDpiForWindow(hwnd);
        g_dpi = dpi ? dpi : 96;
        createFonts();
        createControls();
        enumerateDxgiAdapters();
        loadConfig();
        rebuildProfileCombo();
        syncControlsFromConfig();
        g_dll.load();
        applySettingsToDll(g_globalCfg);
        addTrayIcon();
        if (!RegisterHotKey(hwnd, ID_HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S')) {
            const bool alt = RegisterHotKey(hwnd, ID_HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'G') != FALSE;
            g_hotkey = alt ? L"Ctrl+Alt+G" : L"";
            notify(alt ? L"Ctrl+Alt+S está ocupado: use Ctrl+Alt+G" : L"Atajos ocupados: añada un perfil al juego",
                   alt ? L"Otro programa ya usa Ctrl+Alt+S." : L"Otro programa usa Ctrl+Alt+S y Ctrl+Alt+G. Con un perfil, el juego se activa solo al abrirlo.");
        }
        refreshStatusUi();
        if (!g_bgBmp) renderBackground();
        SetTimer(hwnd, ID_TIMER_STATS, 500, nullptr);
        return 0;
    }

    case WM_ERASEBKGND:
        BitBlt((HDC)wp, 0, 0, S(WIN_W), S(WIN_H), g_bgDc, 0, 0, SRCCOPY);
        return 1;

    case WM_CTLCOLORSTATIC: // también el cuadro de fps cuando está desactivado
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        if (ctl == g_edTarget) {
            SetTextColor(dc, IsWindowEnabled(ctl) ? INK : LINE);
            SetBkColor(dc, RAISED);
            return (LRESULT)g_raisedBrush;
        }
        RECT rc; GetClientRect(ctl, &rc);
        POINT at{}; MapWindowPoints(ctl, hwnd, &at, 1);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, g_bgDc, at.x, at.y, SRCCOPY);
        SetTextColor(dc, ctl == g_lblNotice ? INK : SOFT);
        SetBkMode(dc, TRANSPARENT);
        return (LRESULT)GetStockObject(NULL_BRUSH);
    }

    case WM_CTLCOLORLISTBOX:
        SetBkColor((HDC)wp, RAISED);
        return (LRESULT)g_raisedBrush;

    case WM_DRAWITEM:
        drawListItem(*(const DRAWITEMSTRUCT*)lp);
        return TRUE;

    case WM_DPICHANGED: {
        const RECT& to = *(const RECT*)lp;
        g_dpi = HIWORD(wp);
        createFonts();
        SetWindowPos(hwnd, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_NOZORDER | SWP_NOACTIVATE);
        renderBackground();
        for (const Item& i : g_items) placeItem(i);
        SendMessageW(g_tips, TTM_SETMAXTIPWIDTH, 0, S(340));
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        return 0;
    }

    case WM_HOTKEY:
        if (wp == ID_HOTKEY_TOGGLE) toggleEngine(true);
        return 0;

    case WM_TIMER:
        if (wp == ID_TIMER_STATS) onAutoTimerTick();
        return 0;

    case WM_HSCROLL:
        if ((HWND)lp == g_slFlow || (HWND)lp == g_slUi || (HWND)lp == g_slSharp) readControlsToConfig();
        return 0;

    case WM_COMMAND: {
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        if (id >= IDC_PLATE_FIRST && id <= IDC_PLATE_FIRST + 6) {
            if (code != BN_CLICKED || g_updatingUi) return 0;
            const int n = id - IDC_PLATE_FIRST;
            const int mode = (int)SendMessageW(g_cbAdapt, CB_GETCURSEL, 0, 0);
            if (n < 6) SendMessageW(g_cbMult, CB_SETCURSEL, n, 0);
            SendMessageW(g_cbAdapt, CB_SETCURSEL, n < 6 ? 0 : std::max(mode, 1), 0);
            readControlsToConfig();
            return 0;
        }
        switch (id) {
        case IDC_FILL_CHK:
            if (code != BN_CLICKED) return 0;
            SendMessageW(g_cbAdapt, CB_SETCURSEL, SendMessageW(g_chkFill, BM_GETCHECK, 0, 0) == BST_CHECKED ? 2 : 1, 0);
            readControlsToConfig();
            return 0;
        case IDC_BTN_MORE:
            if (code == BN_CLICKED) showPage(g_shownPage == 2 ? 1 : 2);
            return 0;
        case IDC_BTN_TOGGLE:
        case IDM_TOGGLE:
            toggleEngine(id == IDM_TOGGLE);
            return 0;
        case IDC_PROFILE_COMBO:
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW(g_cbProfile, CB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel <= static_cast<int>(g_profiles.size())) {
                    g_selectedProfileIdx = sel;
                    syncControlsFromConfig();
                }
            }
            return 0;
        case IDC_BTN_ADD_PROF:
            if (code == BN_CLICKED) onAddProfile();
            return 0;
        case IDC_BTN_DEL_PROF:
            if (code == BN_CLICKED) onRemoveProfile();
            return 0;
        case IDM_SHOW:
            if (IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
            else { ShowWindow(hwnd, SW_RESTORE); SetForegroundWindow(hwnd); }
            return 0;
        case IDM_HUD:
            if (g_dll.ToggleHud) g_dll.ToggleHud();
            return 0;
        case IDM_UPDATE:
            onUpdateClicked();
            return 0;
        case IDM_EXIT:
            g_quitting = true;
            DestroyWindow(hwnd);
            return 0;
        case IDC_SCALE_COMBO:
        case IDC_ASPECT_COMBO:
        case IDC_BALANCE_COMBO:
        case IDC_GPU_COMBO:
            if (code == CBN_SELCHANGE) readControlsToConfig();
            return 0;
        case IDC_TARGET_EDIT:
            if (code == EN_CHANGE) readControlsToConfig();
            return 0;
        case IDC_PERF_CHK:
        case IDC_SMOOTH_CHK:
        case IDC_LOWLAT_CHK:
        case IDC_EXTRAP_CHK:
        case IDC_VIDEO_CHK:
        case IDC_AUTO_PROF_CHK:
        case IDC_AUTO_GLOB_CHK:
        case IDC_HIDE_CHK:
            if (code == BN_CLICKED) readControlsToConfig();
            return 0;
        }
        break;
    }

    case WM_UPDATE: {
        std::wstring* text = (std::wstring*)lp;
        onUpdateMessage(wp, *text);
        delete text;
        return 0;
    }

    case WM_TRAY:
        if (lp == WM_LBUTTONDBLCLK || lp == WM_LBUTTONUP) {
            ShowWindow(hwnd, SW_RESTORE);
            SetForegroundWindow(hwnd);
        } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
            showTrayMenu();
        }
        return 0;

    case WM_SIZE:
        if (wp == SIZE_MINIMIZED && g_hideOnClose && g_trayAdded) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;

    case WM_CLOSE:
        if (!g_quitting && g_hideOnClose && g_trayAdded) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, ID_TIMER_STATS);
        UnregisterHotKey(hwnd, ID_HOTKEY_TOGGLE);
        removeTrayIcon();
        saveCurrentSelection();
        g_dll.unload();
        deleteFonts();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_inst = hInst;

    wchar_t selfPath[MAX_PATH * 2]{};
    DWORD sn = GetModuleFileNameW(nullptr, selfPath, (DWORD)(sizeof(selfPath) / sizeof(selfPath[0]) - 1));
    if (sn > 0) g_selfExe = baseNameLower(std::wstring(selfPath, sn));

    // Instancia única para no registrar Ctrl+Alt+S dos veces
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FreegenerationGuiSingleton");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"FreegenerationGuiWindow", nullptr);
        if (existing) { ShowWindow(existing, SW_RESTORE); SetForegroundWindow(existing); }
        CloseHandle(mutex);
        if (SUCCEEDED(co)) CoUninitialize();
        return 0;
    }

    ULONG_PTR gdiplus = 0;
    gp::GdiplusStartupInput gdiplusIn;
    gp::GdiplusStartup(&gdiplus, &gdiplusIn, nullptr);
    g_raisedBrush = CreateSolidBrush(RAISED);

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = makeIcon(GetSystemMetrics(SM_CXICON));
    wc.hIconSm = makeIcon(GetSystemMetrics(SM_CXSMICON));
    wc.lpszClassName = L"FreegenerationGuiWindow";
    RegisterClassExW(&wc);

    HDC hdc = GetDC(nullptr);
    g_dpi = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT rc{ 0, 0, S(WIN_W), S(WIN_H) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"freegeneration", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) {
        if (mutex) CloseHandle(mutex);
        if (SUCCEEDED(co)) CoUninitialize();
        return 1;
    }

    const BOOL dark = TRUE; // barra de título oscura (Windows 10 2004) y del color de la ventana (Windows 11)
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    DwmSetWindowAttribute(hwnd, 35, &BASE, sizeof(BASE));

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);
    startThread(checkThread, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (mutex) CloseHandle(mutex);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}
