// Interfaz gráfica nativa Win32 para freegeneration (Windows 10 1903+ / 11 x64).
// 0 dependencias externas, DPI-aware, bandeja del sistema, atajo global Ctrl+Alt+S y ajustes en vivo.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <shlobj.h>
#include <objbase.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

static constexpr UINT WM_TRAY = WM_APP + 1;
static constexpr UINT ID_TRAY_ICON = 1;
static constexpr UINT ID_TIMER_STATS = 1;
static constexpr int  ID_HOTKEY_TOGGLE = 1;

// IDs de menú de bandeja
static constexpr UINT IDM_SHOW   = 1001;
static constexpr UINT IDM_TOGGLE = 1002;
static constexpr UINT IDM_EXIT   = 1003;

// IDs de controles
enum CtrlId {
    IDC_STATUS_BADGE = 2001,
    IDC_BTN_TOGGLE   = 2002,
    IDC_MULT_COMBO   = 2003,
    IDC_ADAPT_COMBO  = 2004,
    IDC_TARGET_EDIT  = 2005,
    IDC_FLOW_SLIDER  = 2006,
    IDC_FLOW_VAL     = 2007,
    IDC_UI_SLIDER    = 2008,
    IDC_UI_VAL       = 2009,
    IDC_PERF_CHK     = 2010,
    IDC_SMOOTH_CHK   = 2011,
    IDC_SCALE_COMBO  = 2012,
    IDC_HIDE_CHK     = 2013
};

// Firmas de freegeneration.dll cargada dinámicamente
using FnInit          = HRESULT (WINAPI*)();
using FnShutdown      = void    (WINAPI*)();
using FnSetInt        = void    (WINAPI*)(int);
using FnSetFloat      = void    (WINAPI*)(float);
using FnGetStats      = void    (WINAPI*)(int*, float*, float*, int*);

struct DllApi {
    HMODULE mod = nullptr;
    FnInit     Init = nullptr;
    FnShutdown Shutdown = nullptr;
    FnSetInt   SetMultiplier = nullptr;
    FnSetFloat SetFlowScale = nullptr;
    FnSetInt   SetPerformance = nullptr;
    FnSetFloat SetUiThreshold = nullptr;
    FnSetInt   SetAdaptive = nullptr;
    FnSetInt   SetTargetFps = nullptr;
    FnSetInt   SetSmooth = nullptr;
    FnSetInt   SetScale = nullptr;
    FnGetStats GetStats = nullptr;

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
            memcpy(&out, &p, sizeof(out));
        };
        bind("Init", Init);
        bind("Shutdown", Shutdown);
        bind("SetMultiplier", SetMultiplier);
        bind("SetFlowScale", SetFlowScale);
        bind("SetPerformance", SetPerformance);
        bind("SetUiThreshold", SetUiThreshold);
        bind("SetAdaptive", SetAdaptive);
        bind("SetTargetFps", SetTargetFps);
        bind("SetSmooth", SetSmooth);
        bind("SetScale", SetScale);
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

struct Config {
    int mult = 2;       // 1..4
    int adaptive = 0;   // 0=Fijo, 1=Adaptativo, 2=Rellenar
    int targetFps = 0;  // 0=auto
    float flow = 0.50f; // 0.25..1.0
    float ui = 0.50f;   // 0.0..1.0
    int perf = 0;       // 0/1
    int smooth = 0;     // 0/1
    int scale = 0;      // 0=no, 1=rapido
    int hideOnClose = 1;
};

static HINSTANCE g_inst = nullptr;
static HWND g_hwnd = nullptr;
static HFONT g_font = nullptr;
static HFONT g_fontBold = nullptr;
static NOTIFYICONDATAW g_nid{};
static bool g_trayAdded = false;
static bool g_running = false;
static bool g_quitting = false;
static bool g_updatingUi = false;
static UINT g_dpi = 96;
static DllApi g_dll;
static Config g_cfg;

// Handles de controles
static HWND g_lblStatus = nullptr;
static HWND g_btnToggle = nullptr;
static HWND g_cbMult = nullptr;
static HWND g_cbAdapt = nullptr;
static HWND g_edTarget = nullptr;
static HWND g_slFlow = nullptr;
static HWND g_lblFlow = nullptr;
static HWND g_slUi = nullptr;
static HWND g_lblUi = nullptr;
static HWND g_chkPerf = nullptr;
static HWND g_chkSmooth = nullptr;
static HWND g_cbScale = nullptr;
static HWND g_chkHide = nullptr;

static int S(int px) { return MulDiv(px, (int)g_dpi, 96); }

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

static void loadConfig() {
    std::wstring p = configPath();
    if (p.empty()) return;
    g_cfg.mult = std::clamp((int)GetPrivateProfileIntW(L"freegeneration", L"FG_MULTIPLIER", 2, p.c_str()), 1, 4);
    g_cfg.adaptive = std::clamp((int)GetPrivateProfileIntW(L"freegeneration", L"FG_ADAPTIVE", 0, p.c_str()), 0, 2);
    g_cfg.targetFps = std::clamp((int)GetPrivateProfileIntW(L"freegeneration", L"FG_TARGET_FPS", 0, p.c_str()), 0, 1000);
    g_cfg.perf = GetPrivateProfileIntW(L"freegeneration", L"FG_PERFORMANCE", 0, p.c_str()) ? 1 : 0;
    g_cfg.smooth = GetPrivateProfileIntW(L"freegeneration", L"FG_SMOOTH", 0, p.c_str()) ? 1 : 0;
    g_cfg.scale = std::clamp((int)GetPrivateProfileIntW(L"freegeneration", L"FG_SCALE", 0, p.c_str()), 0, 2);
    g_cfg.hideOnClose = GetPrivateProfileIntW(L"freegeneration", L"HideOnClose", 1, p.c_str()) ? 1 : 0;

    wchar_t buf[64]{};
    GetPrivateProfileStringW(L"freegeneration", L"FG_FLOW_SCALE", L"0.50", buf, 64, p.c_str());
    float f = (float)_wtof(buf);
    if (f >= 0.25f && f <= 1.0f) g_cfg.flow = f;

    GetPrivateProfileStringW(L"freegeneration", L"FG_UI_THRESHOLD", L"0.50", buf, 64, p.c_str());
    float u = (float)_wtof(buf);
    if (u >= 0.0f && u <= 1.0f) g_cfg.ui = u;
}

static void saveConfig() {
    std::wstring p = configPath();
    if (p.empty()) return;
    auto writeInt = [&](const wchar_t* k, int v) {
        wchar_t b[32]; swprintf_s(b, L"%d", v);
        WritePrivateProfileStringW(L"freegeneration", k, b, p.c_str());
    };
    auto writeFloat = [&](const wchar_t* k, float v) {
        wchar_t b[32]; swprintf_s(b, L"%.2f", v);
        WritePrivateProfileStringW(L"freegeneration", k, b, p.c_str());
    };
    writeInt(L"FG_MULTIPLIER", g_cfg.mult);
    writeInt(L"FG_ADAPTIVE", g_cfg.adaptive);
    writeInt(L"FG_TARGET_FPS", g_cfg.targetFps);
    writeFloat(L"FG_FLOW_SCALE", g_cfg.flow);
    writeFloat(L"FG_UI_THRESHOLD", g_cfg.ui);
    writeInt(L"FG_PERFORMANCE", g_cfg.perf);
    writeInt(L"FG_SMOOTH", g_cfg.smooth);
    writeInt(L"FG_SCALE", g_cfg.scale);
    writeInt(L"HideOnClose", g_cfg.hideOnClose);
}

static void applyConfigToDll() {
    if (!g_dll.mod) return;
    if (g_dll.SetMultiplier)  g_dll.SetMultiplier(g_cfg.mult);
    if (g_dll.SetAdaptive)    g_dll.SetAdaptive(g_cfg.adaptive);
    if (g_dll.SetTargetFps)   g_dll.SetTargetFps(g_cfg.targetFps);
    if (g_dll.SetFlowScale)   g_dll.SetFlowScale(g_cfg.flow);
    if (g_dll.SetUiThreshold) g_dll.SetUiThreshold(g_cfg.ui);
    if (g_dll.SetPerformance) g_dll.SetPerformance(g_cfg.perf);
    if (g_dll.SetSmooth)      g_dll.SetSmooth(g_cfg.smooth);
    if (g_dll.SetScale)       g_dll.SetScale(g_cfg.scale);
}

static void updateTrayTip(const wchar_t* text) {
    if (!g_trayAdded) return;
    wcsncpy_s(g_nid.szTip, text, _TRUNCATE);
    g_nid.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void refreshStatusUi() {
    if (!g_lblStatus || !g_btnToggle) return;
    int active = 0, mult = g_cfg.mult;
    float realFps = 0.0f, outFps = 0.0f;
    if (g_running && g_dll.GetStats) g_dll.GetStats(&active, &realFps, &outFps, &mult);

    wchar_t status[160]{};
    if (!g_dll.mod) {
        swprintf_s(status, L"Error: no se encontró freegeneration.dll");
    } else if (!g_running) {
        swprintf_s(status, L"En espera  ·  Pulse Ctrl+Alt+S sobre el juego");
    } else if (active && realFps > 0.5f) {
        swprintf_s(status, L"Activo (%dx)  ·  %.0f real → %.0f FPS", mult, realFps, outFps);
    } else {
        swprintf_s(status, L"Capturando  ·  Enfoque el juego");
    }
    SetWindowTextW(g_lblStatus, status);
    SetWindowTextW(g_btnToggle, g_running ? L"Detener  (Ctrl+Alt+S)" : L"Activar  (Ctrl+Alt+S)");
    updateTrayTip(g_running ? L"freegeneration — Activo" : L"freegeneration — En espera");
}

static void toggleEngine(bool fromHotkey) {
    if (!g_dll.load()) {
        refreshStatusUi();
        if (!fromHotkey) {
            MessageBoxW(g_hwnd, L"No se pudo cargar freegeneration.dll.\nCompruebe que esté en la misma carpeta.", L"freegeneration", MB_ICONERROR);
        }
        return;
    }
    applyConfigToDll();
    if (g_running) {
        g_dll.Shutdown();
        g_running = false;
    } else {
        // Si se pulsa el botón desde nuestra propia ventana, dar un breve margen o avisar si no hay otra ventana delante.
        if (!fromHotkey && GetForegroundWindow() == g_hwnd) {
            ShowWindow(g_hwnd, SW_HIDE);
            MessageBoxW(nullptr, L"Enfoque la ventana del juego y pulse Ctrl+Alt+S para activar freegeneration sobre ella.", L"freegeneration", MB_ICONINFORMATION);
            ShowWindow(g_hwnd, SW_SHOW);
            refreshStatusUi();
            return;
        }
        HRESULT hr = g_dll.Init();
        if (SUCCEEDED(hr)) {
            g_running = true;
        } else {
            g_running = false;
            if (!fromHotkey) {
                wchar_t msg[128];
                swprintf_s(msg, L"No se pudo iniciar la captura (0x%08lx).", (unsigned long)hr);
                MessageBoxW(g_hwnd, msg, L"freegeneration", MB_ICONERROR);
            }
        }
    }
    refreshStatusUi();
}

static void readControlsToConfig() {
    if (g_updatingUi) return;
    int mIdx = (int)SendMessageW(g_cbMult, CB_GETCURSEL, 0, 0);
    if (mIdx >= 0 && mIdx <= 3) g_cfg.mult = mIdx + 1;

    int aIdx = (int)SendMessageW(g_cbAdapt, CB_GETCURSEL, 0, 0);
    if (aIdx >= 0 && aIdx <= 2) g_cfg.adaptive = aIdx;

    wchar_t tbuf[32]{};
    GetWindowTextW(g_edTarget, tbuf, 32);
    if (_wcsicmp(tbuf, L"auto") == 0 || tbuf[0] == 0) {
        g_cfg.targetFps = 0;
    } else {
        int val = _wtoi(tbuf);
        g_cfg.targetFps = std::clamp(val, 0, 1000);
    }

    int flowPos = (int)SendMessageW(g_slFlow, TBM_GETPOS, 0, 0); // 25..100
    g_cfg.flow = std::clamp(flowPos / 100.0f, 0.25f, 1.0f);

    int uiPos = (int)SendMessageW(g_slUi, TBM_GETPOS, 0, 0); // 0..100
    g_cfg.ui = std::clamp(uiPos / 100.0f, 0.0f, 1.0f);

    g_cfg.perf = (SendMessageW(g_chkPerf, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    g_cfg.smooth = (SendMessageW(g_chkSmooth, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
    g_cfg.scale = std::clamp((int)SendMessageW(g_cbScale, CB_GETCURSEL, 0, 0), 0, 2);
    g_cfg.hideOnClose = (SendMessageW(g_chkHide, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;

    wchar_t vb[16];
    swprintf_s(vb, L"%.2f", g_cfg.flow);
    SetWindowTextW(g_lblFlow, vb);
    swprintf_s(vb, L"%.2f", g_cfg.ui);
    SetWindowTextW(g_lblUi, vb);

    // El multiplicador solo aplica en modo Fijo; objetivo FPS en modos Adaptativo / Rellenar.
    EnableWindow(g_cbMult, g_cfg.adaptive == 0);
    EnableWindow(g_edTarget, g_cfg.adaptive != 0);

    applyConfigToDll();
    saveConfig();
}

static void syncControlsFromConfig() {
    g_updatingUi = true;
    SendMessageW(g_cbMult, CB_SETCURSEL, g_cfg.mult - 1, 0);
    SendMessageW(g_cbAdapt, CB_SETCURSEL, g_cfg.adaptive, 0);
    if (g_cfg.targetFps > 0) {
        wchar_t b[16]; swprintf_s(b, L"%d", g_cfg.targetFps);
        SetWindowTextW(g_edTarget, b);
    } else {
        SetWindowTextW(g_edTarget, L"auto");
    }
    int fPos = (int)std::lround(g_cfg.flow * 100.0f);
    int uPos = (int)std::lround(g_cfg.ui * 100.0f);
    SendMessageW(g_slFlow, TBM_SETPOS, TRUE, std::clamp(fPos, 25, 100));
    SendMessageW(g_slUi, TBM_SETPOS, TRUE, std::clamp(uPos, 0, 100));
    wchar_t vb[16];
    swprintf_s(vb, L"%.2f", g_cfg.flow); SetWindowTextW(g_lblFlow, vb);
    swprintf_s(vb, L"%.2f", g_cfg.ui);   SetWindowTextW(g_lblUi, vb);
    SendMessageW(g_chkPerf, BM_SETCHECK, g_cfg.perf ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkSmooth, BM_SETCHECK, g_cfg.smooth ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_cbScale, CB_SETCURSEL, std::clamp(g_cfg.scale, 0, 2), 0);
    SendMessageW(g_chkHide, BM_SETCHECK, g_cfg.hideOnClose ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(g_cbMult, g_cfg.adaptive == 0);
    EnableWindow(g_edTarget, g_cfg.adaptive != 0);
    g_updatingUi = false;
}

static void createFonts() {
    if (g_font) DeleteObject(g_font);
    if (g_fontBold) DeleteObject(g_fontBold);
    int h = -MulDiv(9, (int)g_dpi, 72);
    g_font = CreateFontW(h, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_fontBold = CreateFontW(h, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
}

static HWND addCtrl(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int x, int y, int w, int h, int id, bool bold = false) {
    HWND cw = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                              S(x), S(y), S(w), S(h), g_hwnd, (HMENU)(INT_PTR)id, g_inst, nullptr);
    if (cw) SendMessageW(cw, WM_SETFONT, (WPARAM)(bold ? g_fontBold : g_font), TRUE);
    return cw;
}

static void showTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_SHOW, IsWindowVisible(g_hwnd) ? L"Ocultar ventana" : L"Mostrar ventana");
    AppendMenuW(m, MF_STRING, IDM_TOGGLE, g_running ? L"Desactivar (Ctrl+Alt+S)" : L"Activar (Ctrl+Alt+S)");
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
    g_nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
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

        addCtrl(L"STATIC", L"freegeneration", SS_LEFT, 0, 16, 12, 240, 20, 0, true);
        g_lblStatus = addCtrl(L"STATIC", L"En espera  ·  Pulse Ctrl+Alt+S sobre el juego", SS_LEFT, 0, 16, 32, 330, 18, IDC_STATUS_BADGE);

        g_btnToggle = addCtrl(L"BUTTON", L"Activar  (Ctrl+Alt+S)", BS_PUSHBUTTON, 0, 16, 56, 328, 30, IDC_BTN_TOGGLE, true);

        // Separador visual
        addCtrl(L"STATIC", L"", SS_ETCHEDHORZ, 0, 16, 96, 328, 2, 0);

        int y = 108;
        addCtrl(L"STATIC", L"Modo:", SS_LEFT, 0, 16, y + 3, 120, 18, 0);
        g_cbAdapt = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 146, y, 198, 120, IDC_ADAPT_COMBO);
        SendMessageW(g_cbAdapt, CB_ADDSTRING, 0, (LPARAM)L"Fijo (multiplicador)");
        SendMessageW(g_cbAdapt, CB_ADDSTRING, 0, (LPARAM)L"Adaptativo (entero)");
        SendMessageW(g_cbAdapt, CB_ADDSTRING, 0, (LPARAM)L"Rellenar hasta Hz objetivo");

        y += 30;
        addCtrl(L"STATIC", L"Multiplicador:", SS_LEFT, 0, 16, y + 3, 120, 18, 0);
        g_cbMult = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 146, y, 198, 120, IDC_MULT_COMBO);
        SendMessageW(g_cbMult, CB_ADDSTRING, 0, (LPARAM)L"1x (solo pasar)");
        SendMessageW(g_cbMult, CB_ADDSTRING, 0, (LPARAM)L"2x");
        SendMessageW(g_cbMult, CB_ADDSTRING, 0, (LPARAM)L"3x");
        SendMessageW(g_cbMult, CB_ADDSTRING, 0, (LPARAM)L"4x");

        y += 30;
        addCtrl(L"STATIC", L"Objetivo FPS (auto):", SS_LEFT, 0, 16, y + 3, 124, 18, 0);
        g_edTarget = addCtrl(L"EDIT", L"auto", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 146, y, 198, 22, IDC_TARGET_EDIT);

        y += 32;
        addCtrl(L"STATIC", L"Flow Scale:", SS_LEFT, 0, 16, y + 2, 120, 18, 0);
        g_slFlow = addCtrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 0, 142, y, 162, 22, IDC_FLOW_SLIDER);
        SendMessageW(g_slFlow, TBM_SETRANGE, TRUE, MAKELPARAM(25, 100));
        g_lblFlow = addCtrl(L"STATIC", L"0.50", SS_RIGHT, 0, 306, y + 2, 38, 18, IDC_FLOW_VAL);

        y += 28;
        addCtrl(L"STATIC", L"Protección HUD:", SS_LEFT, 0, 16, y + 2, 120, 18, 0);
        g_slUi = addCtrl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 0, 142, y, 162, 22, IDC_UI_SLIDER);
        SendMessageW(g_slUi, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
        g_lblUi = addCtrl(L"STATIC", L"0.50", SS_RIGHT, 0, 306, y + 2, 38, 18, IDC_UI_VAL);

        y += 30;
        addCtrl(L"STATIC", L"Escalado:", SS_LEFT, 0, 16, y + 3, 120, 18, 0);
        g_cbScale = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, 146, y, 198, 100, IDC_SCALE_COMBO);
        SendMessageW(g_cbScale, CB_ADDSTRING, 0, (LPARAM)L"No (tamaño nativo)");
        SendMessageW(g_cbScale, CB_ADDSTRING, 0, (LPARAM)L"Rápido (Lanczos3 + RCAS)");
        SendMessageW(g_cbScale, CB_ADDSTRING, 0, (LPARAM)L"Calidad (CuNNy 3x12 DS)");

        y += 32;
        g_chkPerf = addCtrl(L"BUTTON", L"Modo rendimiento (más rápido, algo menos preciso)", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 16, y, 328, 20, IDC_PERF_CHK);
        y += 24;
        g_chkSmooth = addCtrl(L"BUTTON", L"Suavizar ritmo de salida (FG_Smooth)", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 16, y, 328, 20, IDC_SMOOTH_CHK);
        y += 24;
        g_chkHide = addCtrl(L"BUTTON", L"Ocultar a la bandeja al cerrar/minimizar", BS_AUTOCHECKBOX | WS_TABSTOP, 0, 16, y, 328, 20, IDC_HIDE_CHK);

        loadConfig();
        syncControlsFromConfig();
        g_dll.load();
        applyConfigToDll();
        refreshStatusUi();
        addTrayIcon();
        RegisterHotKey(hwnd, ID_HOTKEY_TOGGLE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S');
        SetTimer(hwnd, ID_TIMER_STATS, 500, nullptr);
        return 0;
    }

    case WM_HOTKEY:
        if (wp == ID_HOTKEY_TOGGLE) toggleEngine(true);
        return 0;

    case WM_TIMER:
        if (wp == ID_TIMER_STATS) refreshStatusUi();
        return 0;

    case WM_HSCROLL:
        if ((HWND)lp == g_slFlow || (HWND)lp == g_slUi) readControlsToConfig();
        return 0;

    case WM_COMMAND: {
        const WORD id = LOWORD(wp);
        const WORD code = HIWORD(wp);
        switch (id) {
        case IDC_BTN_TOGGLE:
        case IDM_TOGGLE:
            toggleEngine(id == IDM_TOGGLE);
            return 0;
        case IDM_SHOW:
            if (IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
            else { ShowWindow(hwnd, SW_RESTORE); SetForegroundWindow(hwnd); }
            return 0;
        case IDM_EXIT:
            g_quitting = true;
            DestroyWindow(hwnd);
            return 0;
        case IDC_MULT_COMBO:
        case IDC_ADAPT_COMBO:
        case IDC_SCALE_COMBO:
            if (code == CBN_SELCHANGE) readControlsToConfig();
            return 0;
        case IDC_TARGET_EDIT:
            if (code == EN_CHANGE) readControlsToConfig();
            return 0;
        case IDC_PERF_CHK:
        case IDC_SMOOTH_CHK:
        case IDC_HIDE_CHK:
            if (code == BN_CLICKED) readControlsToConfig();
            return 0;
        }
        break;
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
        if (wp == SIZE_MINIMIZED && g_cfg.hideOnClose && g_trayAdded) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        break;

    case WM_CLOSE:
        if (!g_quitting && g_cfg.hideOnClose && g_trayAdded) {
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, ID_TIMER_STATS);
        UnregisterHotKey(hwnd, ID_HOTKEY_TOGGLE);
        removeTrayIcon();
        saveConfig();
        g_dll.unload();
        if (g_font) { DeleteObject(g_font); g_font = nullptr; }
        if (g_fontBold) { DeleteObject(g_fontBold); g_fontBold = nullptr; }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_inst = hInst;

    // Instancia única para no registrar Ctrl+Alt+S dos veces
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FreegenerationGuiSingleton");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"FreegenerationGuiWindow", nullptr);
        if (existing) { ShowWindow(existing, SW_RESTORE); SetForegroundWindow(existing); }
        CloseHandle(mutex);
        if (SUCCEEDED(co)) CoUninitialize();
        return 0;
    }

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"FreegenerationGuiWindow";
    RegisterClassExW(&wc);

    HDC hdc = GetDC(nullptr);
    g_dpi = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc{ 0, 0, S(360), S(380) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"freegeneration", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) {
        if (mutex) CloseHandle(mutex);
        if (SUCCEEDED(co)) CoUninitialize();
        return 1;
    }

    ShowWindow(hwnd, nShow);
    UpdateWindow(hwnd);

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
