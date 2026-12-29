// Menú HUD in-game nativo Win32 oscuro (estilo OptiScaler) para freegeneration.dll.
// Autocontenido, DPI-aware, 0 dependencias de enlace extra (user32 estándar + gdi32 cargado dinámicamente).
// Compatible con MSVC 2022 y mingw-w64 (-std=c++17 -Wall -Wextra -Werror -pedantic-errors).
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

namespace fg_hud {

// Enlace dinámico a gdi32.dll para no exigir -lgdi32 en DLLs compiladas sin -mwindows.
struct GdiApi {
    HMODULE mod = nullptr;

    HBRUSH   (WINAPI* CreateSolidBrush)(COLORREF) = nullptr;
    HPEN     (WINAPI* CreatePen)(int, int, COLORREF) = nullptr;
    HFONT    (WINAPI* CreateFontW)(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, LPCWSTR) = nullptr;
    HDC      (WINAPI* CreateCompatibleDC)(HDC) = nullptr;
    HBITMAP  (WINAPI* CreateCompatibleBitmap)(HDC, int, int) = nullptr;
    BOOL     (WINAPI* DeleteDC)(HDC) = nullptr;
    BOOL     (WINAPI* DeleteObject)(HGDIOBJ) = nullptr;
    HGDIOBJ  (WINAPI* SelectObject)(HDC, HGDIOBJ) = nullptr;
    BOOL     (WINAPI* BitBlt)(HDC, int, int, int, int, HDC, int, int, DWORD) = nullptr;
    BOOL     (WINAPI* RoundRect)(HDC, int, int, int, int, int, int) = nullptr;
    BOOL     (WINAPI* Rectangle)(HDC, int, int, int, int) = nullptr;
    BOOL     (WINAPI* Ellipse)(HDC, int, int, int, int) = nullptr;
    BOOL     (WINAPI* MoveToEx)(HDC, int, int, LPPOINT) = nullptr;
    BOOL     (WINAPI* LineTo)(HDC, int, int) = nullptr;
    int      (WINAPI* SetBkMode)(HDC, int) = nullptr;
    COLORREF (WINAPI* SetBkColor)(HDC, COLORREF) = nullptr;
    COLORREF (WINAPI* SetTextColor)(HDC, COLORREF) = nullptr;
    int      (WINAPI* GetDeviceCaps)(HDC, int) = nullptr;

    template <typename Fn>
    void bind(const char* name, Fn& out) {
        FARPROC p = GetProcAddress(mod, name);
        static_assert(sizeof(p) == sizeof(out), "Tamaño incompatible de puntero de función");
        std::memcpy(&out, &p, sizeof(out));
    }

    bool load() {
        if (mod) return true;
        mod = LoadLibraryW(L"gdi32.dll");
        if (!mod) return false;
        bind("CreateSolidBrush", CreateSolidBrush);
        bind("CreatePen", CreatePen);
        bind("CreateFontW", CreateFontW);
        bind("CreateCompatibleDC", CreateCompatibleDC);
        bind("CreateCompatibleBitmap", CreateCompatibleBitmap);
        bind("DeleteDC", DeleteDC);
        bind("DeleteObject", DeleteObject);
        bind("SelectObject", SelectObject);
        bind("BitBlt", BitBlt);
        bind("RoundRect", RoundRect);
        bind("Rectangle", Rectangle);
        bind("Ellipse", Ellipse);
        bind("MoveToEx", MoveToEx);
        bind("LineTo", LineTo);
        bind("SetBkMode", SetBkMode);
        bind("SetBkColor", SetBkColor);
        bind("SetTextColor", SetTextColor);
        bind("GetDeviceCaps", GetDeviceCaps);
        return CreateSolidBrush && CreatePen && CreateFontW && CreateCompatibleDC &&
               CreateCompatibleBitmap && DeleteDC && DeleteObject && SelectObject &&
               BitBlt && RoundRect && Rectangle && Ellipse && MoveToEx && LineTo &&
               SetBkMode && SetBkColor && SetTextColor && GetDeviceCaps;
    }

    void unload() {
        if (mod) {
            FreeLibrary(mod);
            mod = nullptr;
        }
        *this = GdiApi{};
    }
};

// Paleta oscura estilo OptiScaler
static constexpr COLORREF kColBg        = RGB(22, 26, 34);    // #161A22
static constexpr COLORREF kColPanel     = RGB(30, 36, 48);    // #1E2430
static constexpr COLORREF kColSep       = RGB(42, 50, 66);    // #2A3242
static constexpr COLORREF kColBorder    = RGB(54, 64, 84);    // #364054
static constexpr COLORREF kColText      = RGB(232, 238, 247); // #E8EEF7
static constexpr COLORREF kColMuted     = RGB(148, 163, 184); // #94A3B8
static constexpr COLORREF kColAccent    = RGB(78, 154, 241);  // #4E9AF1
static constexpr COLORREF kColAccentHov = RGB(108, 176, 255); // #6CB0FF
static constexpr COLORREF kColAccentBg  = RGB(31, 58, 92);    // #1F3A5C
static constexpr COLORREF kColBtnBg     = RGB(37, 44, 59);    // #252C3B
static constexpr COLORREF kColBtnHov    = RGB(48, 57, 76);    // #30394C
static constexpr COLORREF kColBtnDis    = RGB(26, 30, 40);    // #1A1E28
static constexpr COLORREF kColTextDis   = RGB(100, 112, 130); // #647082
static constexpr COLORREF kColOk        = RGB(59, 209, 111);  // #3BD16F
static constexpr COLORREF kColPaused    = RGB(245, 166, 35);  // #F5A623
static constexpr COLORREF kColPauseBg   = RGB(66, 44, 18);    // #422C12
static constexpr COLORREF kColPauseBd   = RGB(217, 139, 38);  // #D98B26
static constexpr COLORREF kColTrack     = RGB(45, 54, 70);    // #2D3646

static constexpr const wchar_t* kWndClass    = L"FreegenerationInGameHud";
static constexpr const wchar_t* kSliderClass = L"FreegenerationHudSlider";
static constexpr UINT_PTR kTimerId           = 1;
static constexpr UINT kTimerMs               = 500;
static constexpr BYTE kHudAlpha              = 236;

// IDs de controles internos
enum CtrlId : int {
    ID_BTN_PAUSE  = 3001,
    ID_MODE_0     = 3010,
    ID_MODE_1     = 3011,
    ID_MODE_2     = 3012,
    ID_MULT_1     = 3021,
    ID_MULT_2     = 3022,
    ID_MULT_3     = 3023,
    ID_MULT_4     = 3024,
    ID_MULT_5     = 3025,
    ID_MULT_6     = 3026,
    ID_TGT_MINUS  = 3030,
    ID_TGT_EDIT   = 3031,
    ID_TGT_PLUS   = 3032,
    ID_TGT_AUTO   = 3033,
    ID_SL_FLOW    = 3040,
    ID_LBL_FLOW   = 3041,
    ID_SL_UI      = 3042,
    ID_LBL_UI     = 3043,
    ID_SL_SHARP   = 3044,
    ID_LBL_SHARP  = 3045,
    ID_SCALE_0    = 3050,
    ID_SCALE_1    = 3051,
    ID_SCALE_2    = 3052,
    ID_SCALE_3    = 3053,
    ID_SCALE_4    = 3054,
    ID_SCALE_5    = 3055,
    ID_ASPECT_0   = 3056,
    ID_ASPECT_1   = 3057,
    ID_ASPECT_2   = 3058,
    ID_CHK_PERF   = 3060,
    ID_CHK_SMOOTH = 3061,
    ID_CHK_LOWLAT = 3062,
    ID_CHK_EXTRAP = 3063,
    ID_CHK_VIDEO  = 3064,
    ID_BTN_CLOSE  = 3070
};

// Mensajes internos del slider custom
static constexpr UINT WM_HUD_SLIDER_SET_RANGE = WM_USER + 1;
static constexpr UINT WM_HUD_SLIDER_SET_POS   = WM_USER + 2;
static constexpr UINT WM_HUD_SLIDER_GET_POS   = WM_USER + 3;
static constexpr UINT WM_HUD_SLIDER_CHANGED   = WM_USER + 4;

struct SliderState {
    const GdiApi* gdi = nullptr;
    int minVal = 0;
    int maxVal = 100;
    int pos = 50;
    bool dragging = false;
    bool hovering = false;
    bool focused = false;
    UINT dpi = 96;
};

inline int scaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi ? dpi : 96), 96);
}

inline int sliderPosFromX(const SliderState* st, int x, int width) {
    const int pad = scaleDpi(7, st->dpi);
    const int span = std::max(1, width - pad * 2);
    const double t = std::clamp(static_cast<double>(x - pad) / static_cast<double>(span), 0.0, 1.0);
    return st->minVal + static_cast<int>(std::lround(t * (st->maxVal - st->minVal)));
}

inline void notifySliderChanged(HWND hwnd, int newPos) {
    HWND parent = GetParent(hwnd);
    if (parent) {
        SendMessageW(parent, WM_HUD_SLIDER_CHANGED, static_cast<WPARAM>(GetDlgCtrlID(hwnd)), static_cast<LPARAM>(newPos));
    }
}

inline void paintSlider(HWND hwnd, SliderState* st) {
    PAINTSTRUCT ps{};
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (!st || !st->gdi || !st->gdi->mod || w <= 0 || h <= 0) {
        EndPaint(hwnd, &ps);
        return;
    }
    const GdiApi& g = *st->gdi;

    HDC mem = g.CreateCompatibleDC(hdc);
    HBITMAP bmp = g.CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = g.SelectObject(mem, bmp);

    HBRUSH bgBrush = g.CreateSolidBrush(kColBg);
    FillRect(mem, &rc, bgBrush);
    g.DeleteObject(bgBrush);

    const int pad = scaleDpi(7, st->dpi);
    const int trackH = std::max(4, scaleDpi(4, st->dpi));
    const int cy = h / 2;
    const int left = pad;
    const int right = std::max(left + 1, w - pad);
    const double norm = (st->maxVal > st->minVal)
        ? std::clamp(static_cast<double>(st->pos - st->minVal) / static_cast<double>(st->maxVal - st->minVal), 0.0, 1.0)
        : 0.0;
    const int thumbX = left + static_cast<int>(std::lround(norm * (right - left)));

    // Riel base
    RECT rTrack{ left, cy - trackH / 2, right, cy + (trackH - trackH / 2) };
    HBRUSH brTrack = g.CreateSolidBrush(kColTrack);
    HPEN penNone = g.CreatePen(PS_NULL, 0, 0);
    HGDIOBJ oldPen = g.SelectObject(mem, penNone);
    HGDIOBJ oldBr = g.SelectObject(mem, brTrack);
    g.RoundRect(mem, rTrack.left, rTrack.top, rTrack.right, rTrack.bottom, trackH, trackH);

    // Progreso acento
    if (thumbX > left) {
        HBRUSH brFill = g.CreateSolidBrush(st->hovering || st->dragging || st->focused ? kColAccentHov : kColAccent);
        g.SelectObject(mem, brFill);
        g.RoundRect(mem, left, rTrack.top, std::min(right, thumbX + 1), rTrack.bottom, trackH, trackH);
        g.SelectObject(mem, brTrack);
        g.DeleteObject(brFill);
    }

    // Tirador
    const int r = std::max(5, scaleDpi(6, st->dpi));
    HBRUSH brThumb = g.CreateSolidBrush(st->dragging ? kColAccentHov : kColText);
    HPEN penThumb = g.CreatePen(PS_SOLID, 1, st->focused || st->dragging || st->hovering ? kColAccent : kColBorder);
    g.SelectObject(mem, brThumb);
    g.SelectObject(mem, penThumb);
    g.Ellipse(mem, thumbX - r, cy - r, thumbX + r, cy + r);

    g.SelectObject(mem, oldBr);
    g.SelectObject(mem, oldPen);
    g.DeleteObject(brThumb);
    g.DeleteObject(penThumb);
    g.DeleteObject(brTrack);
    g.DeleteObject(penNone);

    g.BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    g.SelectObject(mem, oldBmp);
    g.DeleteObject(bmp);
    g.DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

inline LRESULT CALLBACK sliderWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SliderState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* ns = new SliderState();
        ns->gdi = static_cast<const GdiApi*>(cs->lpCreateParams);
        UINT dpi = GetDpiForWindow(hwnd);
        ns->dpi = dpi ? dpi : 96;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ns));
        return TRUE;
    }
    case WM_NCDESTROY:
        delete st;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return 0;
    case WM_HUD_SLIDER_SET_RANGE:
        if (st) {
            st->minVal = static_cast<int>(wp);
            st->maxVal = std::max(st->minVal, static_cast<int>(lp));
            st->pos = std::clamp(st->pos, st->minVal, st->maxVal);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_HUD_SLIDER_SET_POS:
        if (st) {
            const int np = std::clamp(static_cast<int>(wp), st->minVal, st->maxVal);
            if (np != st->pos) {
                st->pos = np;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_HUD_SLIDER_GET_POS:
        return st ? static_cast<LRESULT>(st->pos) : 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        if (st) paintSlider(hwnd, st);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS:
        if (st) { st->focused = true; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_KILLFOCUS:
        if (st) { st->focused = false; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDOWN:
        if (st) {
            SetFocus(hwnd);
            SetCapture(hwnd);
            st->dragging = true;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int x = static_cast<short>(LOWORD(lp));
            const int np = sliderPosFromX(st, x, rc.right - rc.left);
            if (np != st->pos) {
                st->pos = np;
                notifySliderChanged(hwnd, np);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (st) {
            if (!st->hovering) {
                st->hovering = true;
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (st->dragging) {
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int x = static_cast<short>(LOWORD(lp));
                const int np = sliderPosFromX(st, x, rc.right - rc.left);
                if (np != st->pos) {
                    st->pos = np;
                    notifySliderChanged(hwnd, np);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (st) {
            st->hovering = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (st && st->dragging) {
            st->dragging = false;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st && st->dragging) {
            st->dragging = false;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (st) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            const int unit = (st->maxVal - st->minVal <= 20) ? 1 : 5;
            const int step = (delta > 0) ? unit : -unit;
            const int np = std::clamp(st->pos + step, st->minVal, st->maxVal);
            if (np != st->pos) {
                st->pos = np;
                notifySliderChanged(hwnd, np);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    case WM_KEYDOWN:
        if (st) {
            const bool fine = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const int step = (fine || (st->maxVal - st->minVal <= 20)) ? 1 : 5;
            int np = st->pos;
            switch (wp) {
            case VK_LEFT:
            case VK_DOWN:  np = std::clamp(st->pos - step, st->minVal, st->maxVal); break;
            case VK_RIGHT:
            case VK_UP:    np = std::clamp(st->pos + step, st->minVal, st->maxVal); break;
            case VK_HOME:  np = st->minVal; break;
            case VK_END:   np = st->maxVal; break;
            default: return DefWindowProcW(hwnd, msg, wp, lp);
            }
            if (np != st->pos) {
                st->pos = np;
                notifySliderChanged(hwnd, np);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace fg_hud

// Punteros directos a los atómicos en vivo de dllmain.cpp.
struct HudCallbacks {
    std::atomic<int>*   mult      = nullptr; // 1..6
    std::atomic<float>* flowScale = nullptr; // 0.25..1.00
    std::atomic<int>*   perf      = nullptr; // 0/1
    std::atomic<float>* ui        = nullptr; // 0.00..1.00
    std::atomic<int>*   adaptive  = nullptr; // 0=Fijo, 1=Adaptativo, 2=Rellenar
    std::atomic<int>*   targetFps = nullptr; // 0=auto, 1..1000
    std::atomic<int>*   smooth      = nullptr; // 0/1
    std::atomic<int>*   scaleMode   = nullptr; // 0=No, 1=Rápido (Lanczos3), 2=Calidad (FGNet v2), 3=Híbrido (FGNet v2 + FGTemp), 4=Entero (pixel art), 5=Anime (2D/cel)
    std::atomic<int>*   aspectMode  = nullptr; // 0=Mantener, 1=Llenar, 2=Estirar (FG_ASPECT, opcional)
    std::atomic<int>*   videoMode   = nullptr; // 0/1 (FG_VIDEO, opcional)
    std::atomic<int>*   lowLatency  = nullptr; // 0/1 (FG_LOW_LATENCY)
    std::atomic<int>*   extrapolate = nullptr; // 0/1 (FG_EXTRAPOLATE)
    std::atomic<float>* sharpen     = nullptr; // 0.00..1.00 (FG_SHARPEN)
    std::atomic<int>*   paused      = nullptr; // 0/1

    // Telemetría de solo lectura para la cabecera en vivo.
    std::atomic<int>*   statActive  = nullptr;
    std::atomic<float>* statRealFps = nullptr;
    std::atomic<float>* statOutFps  = nullptr;
    std::atomic<int>*   statMult    = nullptr;
    std::atomic<float>* statGpuMs   = nullptr;
    std::atomic<int>*   statTearing = nullptr;
    std::atomic<int>*   hdrActive   = nullptr; // 0=SDR, 1=HDR
    void (*profileLabel)(wchar_t* out, int n) = nullptr; // qué perfil manda («» = título normal)
};

class InGameHud {
public:
    InGameHud() = default;
    ~InGameHud() { destroy(); }

    InGameHud(const InGameHud&) = delete;
    InGameHud& operator=(const InGameHud&) = delete;

    bool create(HINSTANCE inst, const HudCallbacks& cb) {
        if (hwnd_) return true;
        inst_ = inst;
        cb_ = cb;
        if (!gdi_.load()) return false;

        WNDCLASSEXW sc{};
        sc.cbSize = sizeof(sc);
        sc.lpfnWndProc = fg_hud::sliderWndProc;
        sc.hInstance = inst_;
        sc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        sc.lpszClassName = fg_hud::kSliderClass;
        if (RegisterClassExW(&sc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            sliderClassReg_ = true;
        }

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = InGameHud::wndProc;
        wc.hInstance = inst_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = fg_hud::kWndClass;
        if (RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            wndClassReg_ = true;
        }

        HDC screenDc = GetDC(nullptr);
        dpi_ = screenDc ? static_cast<UINT>(gdi_.GetDeviceCaps(screenDc, LOGPIXELSX)) : 96;
        if (screenDc) ReleaseDC(nullptr, screenDc);
        if (!dpi_) dpi_ = 96;

        width_ = S(340);
        height_ = S(578);

        hwnd_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW,
            fg_hud::kWndClass,
            L"freegeneration HUD",
            WS_POPUP | WS_BORDER | WS_CLIPCHILDREN,
            0, 0, width_, height_,
            nullptr, nullptr, inst_, this
        );
        if (!hwnd_) return false;

        SetLayeredWindowAttributes(hwnd_, 0, fg_hud::kHudAlpha, LWA_ALPHA);
        return true;
    }

    void destroy() {
        if (hwnd_) {
            KillTimer(hwnd_, fg_hud::kTimerId);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        visible_ = false;
        if (gdi_.mod) {
            if (brBg_)      { gdi_.DeleteObject(brBg_);      brBg_ = nullptr; }
            if (brEdit_)    { gdi_.DeleteObject(brEdit_);    brEdit_ = nullptr; }
            if (font_)      { gdi_.DeleteObject(font_);      font_ = nullptr; }
            if (fontBold_)  { gdi_.DeleteObject(fontBold_);  fontBold_ = nullptr; }
            if (fontSmall_) { gdi_.DeleteObject(fontSmall_); fontSmall_ = nullptr; }
        }
        if (wndClassReg_ && inst_) {
            UnregisterClassW(fg_hud::kWndClass, inst_);
            wndClassReg_ = false;
        }
        if (sliderClassReg_ && inst_) {
            UnregisterClassW(fg_hud::kSliderClass, inst_);
            sliderClassReg_ = false;
        }
        gdi_.unload();
    }

    HWND hwnd() const { return hwnd_; }
    bool isVisible() const { return visible_ && hwnd_ && IsWindowVisible(hwnd_); }

    bool ownsWindow(HWND h) const {
        return h && hwnd_ && (h == hwnd_ || IsChild(hwnd_, h));
    }

    void ensureTopmost() {
        if (isVisible()) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
    }

    void show(HWND target) {
        if (!hwnd_) return;
        target_ = target;
        syncFromState();
        positionForTarget(target);
        visible_ = true;
        SetWindowPos(hwnd_, HWND_TOPMOST, posX_, posY_, width_, height_, SWP_SHOWWINDOW);
        SetForegroundWindow(hwnd_);
        if (btnPause_) SetFocus(btnPause_);
        SetTimer(hwnd_, fg_hud::kTimerId, fg_hud::kTimerMs, nullptr);
        InvalidateRect(hwnd_, nullptr, TRUE);
    }

    void hide(bool restoreFocus) {
        if (!hwnd_) return;
        KillTimer(hwnd_, fg_hud::kTimerId);
        visible_ = false;
        ShowWindow(hwnd_, SW_HIDE);
        if (restoreFocus && target_ && IsWindow(target_)) {
            SetForegroundWindow(target_);
        }
    }

    void toggle(HWND target) {
        if (isVisible()) {
            hide(true);
        } else {
            show(target);
        }
    }

    // Procesa teclas del HUD (Esc / Insert / Enter / Tab). Devuelve true si consumió el mensaje.
    bool translateMessage(MSG* msg) {
        if (!isVisible() || !msg) return false;
        if (msg->message == WM_KEYDOWN && ownsWindow(msg->hwnd)) {
            if (msg->wParam == VK_ESCAPE || msg->wParam == VK_INSERT) {
                hide(true);
                return true;
            }
            if (msg->wParam == VK_RETURN && msg->hwnd == edTarget_) {
                commitTargetEdit(true);
                return true;
            }
        }
        return IsDialogMessageW(hwnd_, msg) != FALSE;
    }

private:
    HINSTANCE inst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND target_ = nullptr;
    HudCallbacks cb_{};
    fg_hud::GdiApi gdi_{};
    UINT dpi_ = 96;
    int width_ = 340;
    int height_ = 578;
    int posX_ = 24;
    int posY_ = 24;
    bool visible_ = false;
    bool updatingUi_ = false;
    bool wndClassReg_ = false;
    bool sliderClassReg_ = false;
    int hotCtrl_ = 0;

    // Recursos GDI
    HBRUSH brBg_ = nullptr;
    HBRUSH brEdit_ = nullptr;
    HFONT font_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontSmall_ = nullptr;

    // Controles
    HWND btnPause_ = nullptr;
    HWND btnMode_[3]{};
    HWND btnMult_[6]{};
    HWND btnTgtMinus_ = nullptr;
    HWND edTarget_ = nullptr;
    HWND btnTgtPlus_ = nullptr;
    HWND btnTgtAuto_ = nullptr;
    HWND slFlow_ = nullptr;
    HWND lblFlow_ = nullptr;
    HWND slUi_ = nullptr;
    HWND lblUi_ = nullptr;
    HWND slSharp_ = nullptr;
    HWND lblSharp_ = nullptr;
    HWND btnScale_[6]{};
    HWND btnAspect_[3]{};
    HWND chkPerf_ = nullptr;
    HWND chkSmooth_ = nullptr;
    HWND chkLowLatency_ = nullptr;
    HWND chkExtrapolate_ = nullptr;
    HWND chkVideo_ = nullptr;
    HWND btnClose_ = nullptr;

    int S(int px) const { return fg_hud::scaleDpi(px, dpi_); }

    int loadInt(std::atomic<int>* a, int def) const {
        return a ? a->load(std::memory_order_relaxed) : def;
    }
    float loadFloat(std::atomic<float>* a, float def) const {
        return a ? a->load(std::memory_order_relaxed) : def;
    }
    void storeInt(std::atomic<int>* a, int v) const {
        if (a) a->store(v, std::memory_order_relaxed);
    }
    void storeFloat(std::atomic<float>* a, float v) const {
        if (a) a->store(v, std::memory_order_relaxed);
    }

    RECT headerRect() const {
        return RECT{ S(14), S(10), width_ - S(14), S(72) };
    }

    void positionForTarget(HWND target) {
        HMONITOR mon = MonitorFromWindow(target && IsWindow(target) ? target : hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        RECT bounds{ 0, 0, 1280, 720 };
        if (GetMonitorInfoW(mon, &mi)) bounds = mi.rcMonitor;

        const int margin = S(16);
        int x = bounds.left + margin;
        int y = bounds.top + margin;

        if (target && IsWindow(target)) {
            RECT tr{};
            if (GetClientRect(target, &tr)) {
                POINT p0{ tr.left, tr.top };
                if (ClientToScreen(target, &p0)) {
                    x = p0.x + margin;
                    y = p0.y + margin;
                }
            }
        }

        const int maxX = std::max(static_cast<int>(bounds.left), static_cast<int>(bounds.right) - width_ - margin);
        const int maxY = std::max(static_cast<int>(bounds.top), static_cast<int>(bounds.bottom) - height_ - margin);
        posX_ = std::clamp(x, static_cast<int>(bounds.left), maxX);
        posY_ = std::clamp(y, static_cast<int>(bounds.top), maxY);
    }

    void initGdi() {
        brBg_ = gdi_.CreateSolidBrush(fg_hud::kColBg);
        brEdit_ = gdi_.CreateSolidBrush(fg_hud::kColPanel);

        const int hMain = -MulDiv(9, static_cast<int>(dpi_), 72);
        const int hSmall = -MulDiv(8, static_cast<int>(dpi_), 72);
        font_ = gdi_.CreateFontW(hMain, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                 OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        fontBold_ = gdi_.CreateFontW(hMain, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                     OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        fontSmall_ = gdi_.CreateFontW(hSmall, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    }

    HWND addCtrl(const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle,
                 int x, int y, int w, int h, int id, HFONT fontUse = nullptr, void* param = nullptr) {
        HWND cw = CreateWindowExW(
            exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
            S(x), S(y), S(w), S(h),
            hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst_, param
        );
        if (cw) {
            SendMessageW(cw, WM_SETFONT, reinterpret_cast<WPARAM>(fontUse ? fontUse : font_), TRUE);
        }
        return cw;
    }

    void buildControls() {
        // Botón principal Pausar / Reanudar
        btnPause_ = addCtrl(L"BUTTON", L"Pausar interpolación", BS_OWNERDRAW | WS_TABSTOP, 0,
                            14, 82, 312, 28, fg_hud::ID_BTN_PAUSE, fontBold_);

        // Modo: Fijo | Adaptativo | Rellenar
        int y = 128;
        addCtrl(L"STATIC", L"Modo", SS_LEFT, 0, 14, y + 4, 96, 18, 0);
        btnMode_[0] = addCtrl(L"BUTTON", L"Fijo",       BS_OWNERDRAW | WS_TABSTOP, 0, 114, y, 68, 24, fg_hud::ID_MODE_0);
        btnMode_[1] = addCtrl(L"BUTTON", L"Adaptativo", BS_OWNERDRAW | WS_TABSTOP, 0, 186, y, 70, 24, fg_hud::ID_MODE_1);
        btnMode_[2] = addCtrl(L"BUTTON", L"Rellenar",   BS_OWNERDRAW | WS_TABSTOP, 0, 260, y, 66, 24, fg_hud::ID_MODE_2);

        // Multiplicador: 1x a 6x
        y += 32;
        addCtrl(L"STATIC", L"Multiplicador", SS_LEFT, 0, 14, y + 4, 96, 18, 0);
        const wchar_t* multLabels[6] = { L"1x", L"2x", L"3x", L"4x", L"5x", L"6x" };
        for (int i = 0; i < 6; ++i) {
            btnMult_[i] = addCtrl(L"BUTTON", multLabels[i], BS_OWNERDRAW | WS_TABSTOP, 0,
                                  114 + i * 36, y, 32, 24, fg_hud::ID_MULT_1 + i);
        }

        // Objetivo FPS
        y += 32;
        addCtrl(L"STATIC", L"Objetivo FPS", SS_LEFT, 0, 14, y + 4, 96, 18, 0);
        btnTgtMinus_ = addCtrl(L"BUTTON", L"-", BS_OWNERDRAW | WS_TABSTOP, 0, 114, y, 26, 24, fg_hud::ID_TGT_MINUS);
        edTarget_ = addCtrl(L"EDIT", L"auto", ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, 0,
                            144, y, 96, 24, fg_hud::ID_TGT_EDIT);
        btnTgtPlus_ = addCtrl(L"BUTTON", L"+", BS_OWNERDRAW | WS_TABSTOP, 0, 244, y, 26, 24, fg_hud::ID_TGT_PLUS);
        btnTgtAuto_ = addCtrl(L"BUTTON", L"Auto", BS_OWNERDRAW | WS_TABSTOP, 0, 274, y, 52, 24, fg_hud::ID_TGT_AUTO);

        // Flow Scale slider
        y += 34;
        addCtrl(L"STATIC", L"Flow Scale", SS_LEFT, 0, 14, y + 2, 96, 18, 0);
        slFlow_ = addCtrl(fg_hud::kSliderClass, L"", WS_TABSTOP, 0, 114, y, 166, 22, fg_hud::ID_SL_FLOW, nullptr, &gdi_);
        SendMessageW(slFlow_, fg_hud::WM_HUD_SLIDER_SET_RANGE, 25, 100);
        lblFlow_ = addCtrl(L"STATIC", L"0.50", SS_RIGHT, 0, 286, y + 2, 40, 18, fg_hud::ID_LBL_FLOW);

        // Protección HUD slider
        y += 30;
        addCtrl(L"STATIC", L"Protección HUD", SS_LEFT, 0, 14, y + 2, 96, 18, 0);
        slUi_ = addCtrl(fg_hud::kSliderClass, L"", WS_TABSTOP, 0, 114, y, 166, 22, fg_hud::ID_SL_UI, nullptr, &gdi_);
        SendMessageW(slUi_, fg_hud::WM_HUD_SLIDER_SET_RANGE, 0, 100);
        lblUi_ = addCtrl(L"STATIC", L"0.50", SS_RIGHT, 0, 286, y + 2, 40, 18, fg_hud::ID_LBL_UI);

        // Nitidez RCAS slider (0%..100% en pasos de 10%)
        y += 30;
        addCtrl(L"STATIC", L"Nitidez RCAS", SS_LEFT, 0, 14, y + 2, 96, 18, 0);
        slSharp_ = addCtrl(fg_hud::kSliderClass, L"", WS_TABSTOP, 0, 114, y, 166, 22, fg_hud::ID_SL_SHARP, nullptr, &gdi_);
        SendMessageW(slSharp_, fg_hud::WM_HUD_SLIDER_SET_RANGE, 0, 10);
        lblSharp_ = addCtrl(L"STATIC", L"0%", SS_RIGHT, 0, 286, y + 2, 40, 18, fg_hud::ID_LBL_SHARP);

        // Escalado: 2 filas de 3 botones (No | Lanczos | FGNet / Híbrido | Entero | Anime)
        y += 32;
        addCtrl(L"STATIC", L"Escalado", SS_LEFT, 0, 14, y + 4, 58, 18, 0);
        btnScale_[0] = addCtrl(L"BUTTON", L"No",      BS_OWNERDRAW | WS_TABSTOP, 0, 76,  y, 80, 24, fg_hud::ID_SCALE_0);
        btnScale_[1] = addCtrl(L"BUTTON", L"Lanczos", BS_OWNERDRAW | WS_TABSTOP, 0, 161, y, 80, 24, fg_hud::ID_SCALE_1);
        btnScale_[2] = addCtrl(L"BUTTON", L"FGNet",   BS_OWNERDRAW | WS_TABSTOP, 0, 246, y, 80, 24, fg_hud::ID_SCALE_2);
        y += 28;
        btnScale_[3] = addCtrl(L"BUTTON", L"Híbrido", BS_OWNERDRAW | WS_TABSTOP, 0, 76,  y, 80, 24, fg_hud::ID_SCALE_3);
        btnScale_[4] = addCtrl(L"BUTTON", L"Entero",  BS_OWNERDRAW | WS_TABSTOP, 0, 161, y, 80, 24, fg_hud::ID_SCALE_4);
        btnScale_[5] = addCtrl(L"BUTTON", L"Anime",   BS_OWNERDRAW | WS_TABSTOP, 0, 246, y, 80, 24, fg_hud::ID_SCALE_5);

        // Relación de aspecto: Mantener | Llenar | Estirar
        y += 30;
        addCtrl(L"STATIC", L"Aspecto", SS_LEFT, 0, 14, y + 4, 58, 18, 0);
        btnAspect_[0] = addCtrl(L"BUTTON", L"Mantener", BS_OWNERDRAW | WS_TABSTOP, 0, 76,  y, 80, 24, fg_hud::ID_ASPECT_0);
        btnAspect_[1] = addCtrl(L"BUTTON", L"Llenar",   BS_OWNERDRAW | WS_TABSTOP, 0, 161, y, 80, 24, fg_hud::ID_ASPECT_1);
        btnAspect_[2] = addCtrl(L"BUTTON", L"Estirar",  BS_OWNERDRAW | WS_TABSTOP, 0, 246, y, 80, 24, fg_hud::ID_ASPECT_2);

        // Checkboxes oscuros
        y += 32;
        chkPerf_ = addCtrl(L"BUTTON", L"Modo rendimiento (más rápido, algo menos preciso)",
                           BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 20, fg_hud::ID_CHK_PERF);
        y += 24;
        chkSmooth_ = addCtrl(L"BUTTON", L"Suavizar ritmo de salida (FG_SMOOTH)",
                             BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 20, fg_hud::ID_CHK_SMOOTH);
        y += 24;
        chkLowLatency_ = addCtrl(L"BUTTON", L"Baja latencia (VRR)",
                                 BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 20, fg_hud::ID_CHK_LOWLAT);
        y += 24;
        chkExtrapolate_ = addCtrl(L"BUTTON", L"Extrapolar (exp.)",
                                  BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 20, fg_hud::ID_CHK_EXTRAP);
        y += 24;
        chkVideo_ = addCtrl(L"BUTTON", L"Modo vídeo 24 fps (FG_VIDEO)",
                            BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 20, fg_hud::ID_CHK_VIDEO);

        // Botón Cerrar
        y += 36;
        btnClose_ = addCtrl(L"BUTTON", L"Cerrar  (Insert / Esc)",
                            BS_OWNERDRAW | WS_TABSTOP, 0, 14, y, 312, 26, fg_hud::ID_BTN_CLOSE);
    }

    void updateTargetEditText(int tgt) {
        if (!edTarget_) return;
        updatingUi_ = true;
        if (tgt > 0) {
            wchar_t b[24]{};
            swprintf_s(b, L"%d", tgt);
            SetWindowTextW(edTarget_, b);
        } else {
            SetWindowTextW(edTarget_, L"auto");
        }
        updatingUi_ = false;
    }

    void commitTargetEdit(bool normalizeText) {
        if (!edTarget_) return;
        wchar_t buf[32]{};
        GetWindowTextW(edTarget_, buf, 32);
        int val = 0;
        if (buf[0] != 0 && _wcsicmp(buf, L"auto") != 0) {
            val = std::clamp(_wtoi(buf), 0, 1000);
        }
        storeInt(cb_.targetFps, val);
        if (normalizeText) updateTargetEditText(val);
    }

    void syncFromState() {
        const int adapt = std::clamp(loadInt(cb_.adaptive, 0), 0, 2);
        const int flowPos = std::clamp(static_cast<int>(std::lround(loadFloat(cb_.flowScale, 0.50f) * 100.0f)), 25, 100);
        const int uiPos = std::clamp(static_cast<int>(std::lround(loadFloat(cb_.ui, 0.50f) * 100.0f)), 0, 100);
        const int sharpStep = std::clamp(static_cast<int>(std::lround(loadFloat(cb_.sharpen, 0.0f) * 10.0f)), 0, 10);
        const int tgt = std::clamp(loadInt(cb_.targetFps, 0), 0, 1000);
        const bool extrapOn = loadInt(cb_.extrapolate, 0) != 0;
        if (extrapOn && loadInt(cb_.smooth, 0) != 0) storeInt(cb_.smooth, 0);

        SendMessageW(slFlow_, fg_hud::WM_HUD_SLIDER_SET_POS, static_cast<WPARAM>(flowPos), 0);
        SendMessageW(slUi_, fg_hud::WM_HUD_SLIDER_SET_POS, static_cast<WPARAM>(uiPos), 0);
        SendMessageW(slSharp_, fg_hud::WM_HUD_SLIDER_SET_POS, static_cast<WPARAM>(sharpStep), 0);

        wchar_t vb[16]{};
        swprintf_s(vb, L"%.2f", flowPos / 100.0f);
        SetWindowTextW(lblFlow_, vb);
        swprintf_s(vb, L"%.2f", uiPos / 100.0f);
        SetWindowTextW(lblUi_, vb);
        swprintf_s(vb, L"%d%%", sharpStep * 10);
        SetWindowTextW(lblSharp_, vb);

        if (GetFocus() != edTarget_) {
            updateTargetEditText(tgt);
        }

        const BOOL multEn = (adapt == 0) ? TRUE : FALSE;
        for (int i = 0; i < 6; ++i) EnableWindow(btnMult_[i], multEn);
        const BOOL tgtEn = (adapt != 0) ? TRUE : FALSE;
        EnableWindow(btnTgtMinus_, tgtEn);
        EnableWindow(edTarget_, tgtEn);
        EnableWindow(btnTgtPlus_, tgtEn);
        EnableWindow(btnTgtAuto_, tgtEn);
        const int scaleMode = std::clamp(loadInt(cb_.scaleMode, 0), 0, 5);
        const BOOL aspectEn = (cb_.aspectMode != nullptr && scaleMode > 0) ? TRUE : FALSE;
        for (int i = 0; i < 3; ++i) if (btnAspect_[i]) EnableWindow(btnAspect_[i], aspectEn);
        if (chkVideo_) EnableWindow(chkVideo_, cb_.videoMode != nullptr ? TRUE : FALSE);
        if (chkSmooth_) {
            EnableWindow(chkSmooth_, extrapOn ? FALSE : TRUE);
            SetWindowTextW(chkSmooth_, extrapOn
                ? L"Suavizar ritmo (anulado por Extrapolar)"
                : L"Suavizar ritmo de salida (FG_SMOOTH)");
        }

        InvalidateRect(hwnd_, nullptr, FALSE);
        if (btnPause_) InvalidateRect(btnPause_, nullptr, FALSE);
        for (int i = 0; i < 3; ++i) InvalidateRect(btnMode_[i], nullptr, FALSE);
        for (int i = 0; i < 6; ++i) InvalidateRect(btnMult_[i], nullptr, FALSE);
        for (int i = 0; i < 6; ++i) InvalidateRect(btnScale_[i], nullptr, FALSE);
        for (int i = 0; i < 3; ++i) if (btnAspect_[i]) InvalidateRect(btnAspect_[i], nullptr, FALSE);
        if (btnTgtMinus_) InvalidateRect(btnTgtMinus_, nullptr, FALSE);
        if (btnTgtPlus_) InvalidateRect(btnTgtPlus_, nullptr, FALSE);
        if (btnTgtAuto_) InvalidateRect(btnTgtAuto_, nullptr, FALSE);
        if (chkPerf_) InvalidateRect(chkPerf_, nullptr, FALSE);
        if (chkSmooth_) InvalidateRect(chkSmooth_, nullptr, FALSE);
        if (chkLowLatency_) InvalidateRect(chkLowLatency_, nullptr, FALSE);
        if (chkExtrapolate_) InvalidateRect(chkExtrapolate_, nullptr, FALSE);
        if (chkVideo_) InvalidateRect(chkVideo_, nullptr, FALSE);
    }

    void paintBackgroundAndHeader() {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd_, &ps);
        RECT rc{};
        GetClientRect(hwnd_, &rc);

        FillRect(hdc, &rc, brBg_);

        // Separadores sutiles
        HBRUSH brSep = gdi_.CreateSolidBrush(fg_hud::kColSep);
        RECT sep1{ S(14), S(119), width_ - S(14), S(120) };
        RECT sep2{ S(14), S(532), width_ - S(14), S(533) };
        FillRect(hdc, &sep1, brSep);
        FillRect(hdc, &sep2, brSep);
        gdi_.DeleteObject(brSep);

        // Tarjeta de cabecera con double-buffering
        const RECT hr = headerRect();
        const int hw = hr.right - hr.left;
        const int hh = hr.bottom - hr.top;
        if (hw > 0 && hh > 0) {
            HDC mem = gdi_.CreateCompatibleDC(hdc);
            HBITMAP bmp = gdi_.CreateCompatibleBitmap(hdc, hw, hh);
            HGDIOBJ oldBmp = gdi_.SelectObject(mem, bmp);

            RECT local{ 0, 0, hw, hh };
            HBRUSH brPanel = gdi_.CreateSolidBrush(fg_hud::kColPanel);
            HPEN penBd = gdi_.CreatePen(PS_SOLID, 1, fg_hud::kColBorder);
            HGDIOBJ oldBr = gdi_.SelectObject(mem, brPanel);
            HGDIOBJ oldPen = gdi_.SelectObject(mem, penBd);
            gdi_.Rectangle(mem, local.left, local.top, local.right, local.bottom);

            // Línea superior de acento OptiScaler (2 px)
            const int paused = loadInt(cb_.paused, 0);
            const int active = loadInt(cb_.statActive, 0);
            HBRUSH brTop = gdi_.CreateSolidBrush(paused ? fg_hud::kColPaused : fg_hud::kColAccent);
            RECT rTop{ 0, 0, hw, std::max(2, S(2)) };
            FillRect(mem, &rTop, brTop);
            gdi_.DeleteObject(brTop);

            gdi_.SetBkMode(mem, TRANSPARENT);

            // Fila 1: Título + estado
            HGDIOBJ oldFont = gdi_.SelectObject(mem, fontBold_);
            gdi_.SetTextColor(mem, fg_hud::kColText);
            RECT rTitle{ S(10), S(7), hw - S(96), S(25) };
            wchar_t title[96] = L"";
            if (cb_.profileLabel) cb_.profileLabel(title, 96);
            DrawTextW(mem, title[0] ? title : L"freegeneration HUD", -1, &rTitle,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

            const COLORREF dotCol = paused ? fg_hud::kColPaused : (active ? fg_hud::kColOk : fg_hud::kColMuted);
            const wchar_t* stTxt = paused ? L"Pausado" : (active ? L"Activo" : L"En espera");
            const int dotSz = S(7);
            const int dotX = hw - S(76);
            const int dotY = S(13);
            HBRUSH brDot = gdi_.CreateSolidBrush(dotCol);
            HPEN penDot = gdi_.CreatePen(PS_NULL, 0, 0);
            gdi_.SelectObject(mem, brDot);
            gdi_.SelectObject(mem, penDot);
            gdi_.Ellipse(mem, dotX, dotY, dotX + dotSz, dotY + dotSz);
            gdi_.SelectObject(mem, brPanel);
            gdi_.SelectObject(mem, penBd);
            gdi_.DeleteObject(brDot);
            gdi_.DeleteObject(penDot);

            gdi_.SelectObject(mem, fontSmall_);
            gdi_.SetTextColor(mem, dotCol);
            RECT rSt{ dotX + dotSz + S(5), S(7), hw - S(8), S(25) };
            DrawTextW(mem, stTxt, -1, &rSt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Fila 2: FPS y multiplicador
            const float realFps = loadFloat(cb_.statRealFps, 0.0f);
            const float outFps = loadFloat(cb_.statOutFps, 0.0f);
            const int statMult = std::max(1, loadInt(cb_.statMult, loadInt(cb_.mult, 2)));
            const float gpuMs = loadFloat(cb_.statGpuMs, 0.0f);
            const bool tearing = loadInt(cb_.statTearing, 0) != 0;
            const bool isHdr = loadInt(cb_.hdrActive, 0) != 0;
            wchar_t line2[128]{};
            if (paused) {
                if (realFps > 0.5f) {
                    swprintf_s(line2, L"%.0f FPS reales · interpolación en pausa", realFps);
                } else {
                    swprintf_s(line2, L"Interpolación en pausa");
                }
            } else if (realFps > 0.5f) {
                swprintf_s(line2, L"%.0f → %.0f FPS (%dx)", realFps, outFps, statMult);
            } else {
                swprintf_s(line2, L"Esperando cuadros del juego");
            }
            gdi_.SetTextColor(mem, fg_hud::kColMuted);
            RECT rSub{ S(10), S(24), hw - S(10), S(40) };
            DrawTextW(mem, line2, -1, &rSub, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            // Fila 3: Latencia captura+GPU · Tearing/Cola · HDR/SDR
            wchar_t line3[128]{};
            const wchar_t* tearTxt = tearing ? L"Tearing" : L"Cola";
            const wchar_t* hdrTxt = isHdr ? L"HDR" : L"SDR";
            if (gpuMs > 0.005f) {
                swprintf_s(line3, L"GPU %.1fms · %s · %s", gpuMs, tearTxt, hdrTxt);
            } else {
                swprintf_s(line3, L"GPU — ms · %s · %s", tearTxt, hdrTxt);
            }
            RECT rSub2{ S(10), S(40), hw - S(10), S(56) };
            DrawTextW(mem, line3, -1, &rSub2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

            gdi_.SelectObject(mem, oldFont);
            gdi_.SelectObject(mem, oldBr);
            gdi_.SelectObject(mem, oldPen);
            gdi_.DeleteObject(brPanel);
            gdi_.DeleteObject(penBd);

            gdi_.BitBlt(hdc, hr.left, hr.top, hw, hh, mem, 0, 0, SRCCOPY);
            gdi_.SelectObject(mem, oldBmp);
            gdi_.DeleteObject(bmp);
            gdi_.DeleteDC(mem);
        }

        EndPaint(hwnd_, &ps);
    }

    void drawOwnerItem(const DRAWITEMSTRUCT* dis) {
        if (!dis || dis->CtlType != ODT_BUTTON) return;
        const int id = static_cast<int>(dis->CtlID);
        HDC hdc = dis->hDC;
        RECT rc = dis->rcItem;
        const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
        const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
        const bool focused = (dis->itemState & ODS_FOCUS) != 0;
        const bool hot = (hotCtrl_ == id);

        // Checkbox custom oscuro
        if (id == fg_hud::ID_CHK_PERF || id == fg_hud::ID_CHK_SMOOTH ||
            id == fg_hud::ID_CHK_LOWLAT || id == fg_hud::ID_CHK_EXTRAP ||
            id == fg_hud::ID_CHK_VIDEO) {
            bool checked = false;
            const bool showStateBadge = (id == fg_hud::ID_CHK_LOWLAT || id == fg_hud::ID_CHK_EXTRAP || id == fg_hud::ID_CHK_VIDEO);
            if (id == fg_hud::ID_CHK_PERF)        checked = (loadInt(cb_.perf, 0) != 0);
            else if (id == fg_hud::ID_CHK_SMOOTH) checked = !disabled && (loadInt(cb_.smooth, 0) != 0);
            else if (id == fg_hud::ID_CHK_LOWLAT) checked = (loadInt(cb_.lowLatency, 0) != 0);
            else if (id == fg_hud::ID_CHK_EXTRAP) checked = (loadInt(cb_.extrapolate, 0) != 0);
            else if (id == fg_hud::ID_CHK_VIDEO)  checked = !disabled && (loadInt(cb_.videoMode, 0) != 0);

            FillRect(hdc, &rc, brBg_);
            const int boxSz = S(14);
            const int bx = rc.left;
            const int by = rc.top + ((rc.bottom - rc.top) - boxSz) / 2;
            RECT rBox{ bx, by, bx + boxSz, by + boxSz };

            const COLORREF boxFill = disabled ? fg_hud::kColBtnDis : (checked ? fg_hud::kColAccent : fg_hud::kColPanel);
            const COLORREF boxBd = disabled ? fg_hud::kColSep
                : (focused ? fg_hud::kColAccentHov : (checked ? fg_hud::kColAccent : (hot ? fg_hud::kColAccentHov : fg_hud::kColBorder)));
            HBRUSH brBox = gdi_.CreateSolidBrush(boxFill);
            HPEN penBox = gdi_.CreatePen(PS_SOLID, 1, boxBd);
            HGDIOBJ oldBr = gdi_.SelectObject(hdc, brBox);
            HGDIOBJ oldPen = gdi_.SelectObject(hdc, penBox);
            gdi_.RoundRect(hdc, rBox.left, rBox.top, rBox.right, rBox.bottom, S(3), S(3));
            gdi_.SelectObject(hdc, oldBr);
            gdi_.SelectObject(hdc, oldPen);
            gdi_.DeleteObject(brBox);
            gdi_.DeleteObject(penBox);

            if (checked) {
                HPEN penTick = gdi_.CreatePen(PS_SOLID, std::max(2, S(2)), fg_hud::kColBg);
                HGDIOBJ oldP2 = gdi_.SelectObject(hdc, penTick);
                gdi_.MoveToEx(hdc, bx + S(3), by + boxSz / 2, nullptr);
                gdi_.LineTo(hdc, bx + S(6), by + boxSz - S(4));
                gdi_.LineTo(hdc, bx + boxSz - S(3), by + S(4));
                gdi_.SelectObject(hdc, oldP2);
                gdi_.DeleteObject(penTick);
            }

            wchar_t txt[128]{};
            GetWindowTextW(dis->hwndItem, txt, 128);
            gdi_.SetBkMode(hdc, TRANSPARENT);
            gdi_.SetTextColor(hdc, disabled ? fg_hud::kColTextDis : fg_hud::kColText);
            HGDIOBJ oldFont = gdi_.SelectObject(hdc, font_);
            const int badgeW = showStateBadge ? S(36) : 0;
            RECT rTxt{ bx + boxSz + S(8), rc.top, rc.right - badgeW, rc.bottom };
            DrawTextW(hdc, txt, -1, &rTxt, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            if (showStateBadge) {
                gdi_.SelectObject(hdc, fontBold_);
                gdi_.SetTextColor(hdc, checked ? fg_hud::kColOk : fg_hud::kColMuted);
                RECT rBadge{ rc.right - badgeW, rc.top, rc.right, rc.bottom };
                DrawTextW(hdc, checked ? L"ON" : L"OFF", -1, &rBadge, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            }
            gdi_.SelectObject(hdc, oldFont);
            return;
        }

        // Botones oscuros y segmentados
        const int paused = loadInt(cb_.paused, 0);
        const int adapt = std::clamp(loadInt(cb_.adaptive, 0), 0, 2);
        const int mult = std::clamp(loadInt(cb_.mult, 2), 1, 6);
        const int scaleMode = std::clamp(loadInt(cb_.scaleMode, 0), 0, 5);
        const int aspectMode = std::clamp(loadInt(cb_.aspectMode, 0), 0, 2);

        bool selected = false;
        COLORREF bg = fg_hud::kColBtnBg;
        COLORREF bd = fg_hud::kColBorder;
        COLORREF fg = fg_hud::kColText;
        wchar_t label[64]{};

        if (id == fg_hud::ID_BTN_PAUSE) {
            if (paused) {
                bg = pressed ? RGB(86, 58, 22) : (hot ? RGB(78, 52, 20) : fg_hud::kColPauseBg);
                bd = fg_hud::kColPauseBd;
                fg = fg_hud::kColText;
                wcscpy_s(label, L"Reanudar interpolación");
            } else {
                bg = pressed ? RGB(26, 48, 76) : (hot ? RGB(38, 70, 110) : fg_hud::kColAccentBg);
                bd = fg_hud::kColAccent;
                fg = fg_hud::kColText;
                wcscpy_s(label, L"Pausar interpolación");
            }
        } else {
            GetWindowTextW(dis->hwndItem, label, 64);
            if (id >= fg_hud::ID_MODE_0 && id <= fg_hud::ID_MODE_2) {
                selected = (adapt == (id - fg_hud::ID_MODE_0));
            } else if (id >= fg_hud::ID_MULT_1 && id <= fg_hud::ID_MULT_6) {
                selected = (mult == (id - fg_hud::ID_MULT_1 + 1));
            } else if (id >= fg_hud::ID_SCALE_0 && id <= fg_hud::ID_SCALE_5) {
                selected = (scaleMode == (id - fg_hud::ID_SCALE_0));
            } else if (id >= fg_hud::ID_ASPECT_0 && id <= fg_hud::ID_ASPECT_2) {
                selected = (aspectMode == (id - fg_hud::ID_ASPECT_0));
            }

            if (disabled) {
                bg = fg_hud::kColBtnDis;
                bd = fg_hud::kColSep;
                fg = fg_hud::kColTextDis;
            } else if (selected) {
                bg = pressed ? RGB(24, 46, 74) : fg_hud::kColAccentBg;
                bd = fg_hud::kColAccent;
                fg = fg_hud::kColText;
            } else {
                bg = pressed ? fg_hud::kColPanel : (hot ? fg_hud::kColBtnHov : fg_hud::kColBtnBg);
                bd = focused ? fg_hud::kColAccentHov : fg_hud::kColBorder;
                fg = fg_hud::kColText;
            }
        }

        if (focused && !disabled && id != fg_hud::ID_BTN_PAUSE) {
            bd = fg_hud::kColAccentHov;
        } else if (focused && id == fg_hud::ID_BTN_PAUSE) {
            bd = paused ? RGB(255, 190, 80) : fg_hud::kColAccentHov;
        }

        FillRect(hdc, &rc, brBg_);
        HBRUSH brBtn = gdi_.CreateSolidBrush(bg);
        HPEN penBtn = gdi_.CreatePen(PS_SOLID, 1, bd);
        HGDIOBJ oldBr = gdi_.SelectObject(hdc, brBtn);
        HGDIOBJ oldPen = gdi_.SelectObject(hdc, penBtn);
        gdi_.RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, S(4), S(4));
        gdi_.SelectObject(hdc, oldBr);
        gdi_.SelectObject(hdc, oldPen);
        gdi_.DeleteObject(brBtn);
        gdi_.DeleteObject(penBtn);

        gdi_.SetBkMode(hdc, TRANSPARENT);
        gdi_.SetTextColor(hdc, fg);
        HGDIOBJ oldFont = gdi_.SelectObject(hdc, (id == fg_hud::ID_BTN_PAUSE || selected) ? fontBold_ : font_);
        DrawTextW(hdc, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        gdi_.SelectObject(hdc, oldFont);
    }

    void handleCommand(WORD id, WORD code) {
        switch (id) {
        case fg_hud::ID_BTN_PAUSE:
            if (code == BN_CLICKED) {
                storeInt(cb_.paused, loadInt(cb_.paused, 0) ? 0 : 1);
                syncFromState();
            }
            break;
        case fg_hud::ID_MODE_0:
        case fg_hud::ID_MODE_1:
        case fg_hud::ID_MODE_2:
            if (code == BN_CLICKED) {
                storeInt(cb_.adaptive, id - fg_hud::ID_MODE_0);
                syncFromState();
            }
            break;
        case fg_hud::ID_MULT_1:
        case fg_hud::ID_MULT_2:
        case fg_hud::ID_MULT_3:
        case fg_hud::ID_MULT_4:
        case fg_hud::ID_MULT_5:
        case fg_hud::ID_MULT_6:
            if (code == BN_CLICKED) {
                storeInt(cb_.mult, id - fg_hud::ID_MULT_1 + 1);
                syncFromState();
            }
            break;
        case fg_hud::ID_TGT_MINUS:
            if (code == BN_CLICKED) {
                int cur = loadInt(cb_.targetFps, 0);
                cur = (cur <= 10) ? 0 : (cur - 10);
                storeInt(cb_.targetFps, cur);
                updateTargetEditText(cur);
            }
            break;
        case fg_hud::ID_TGT_PLUS:
            if (code == BN_CLICKED) {
                int cur = loadInt(cb_.targetFps, 0);
                cur = (cur == 0) ? 60 : std::clamp(cur + 10, 0, 1000);
                storeInt(cb_.targetFps, cur);
                updateTargetEditText(cur);
            }
            break;
        case fg_hud::ID_TGT_AUTO:
            if (code == BN_CLICKED) {
                storeInt(cb_.targetFps, 0);
                updateTargetEditText(0);
            }
            break;
        case fg_hud::ID_TGT_EDIT:
            if (code == EN_CHANGE && !updatingUi_) {
                commitTargetEdit(false);
            } else if (code == EN_KILLFOCUS && !updatingUi_) {
                commitTargetEdit(true);
            }
            break;
        case fg_hud::ID_SCALE_0:
        case fg_hud::ID_SCALE_1:
        case fg_hud::ID_SCALE_2:
        case fg_hud::ID_SCALE_3:
        case fg_hud::ID_SCALE_4:
        case fg_hud::ID_SCALE_5:
            if (code == BN_CLICKED) {
                storeInt(cb_.scaleMode, id - fg_hud::ID_SCALE_0);
                syncFromState();
            }
            break;
        case fg_hud::ID_ASPECT_0:
        case fg_hud::ID_ASPECT_1:
        case fg_hud::ID_ASPECT_2:
            if (code == BN_CLICKED && cb_.aspectMode != nullptr) {
                storeInt(cb_.aspectMode, id - fg_hud::ID_ASPECT_0);
                syncFromState();
            }
            break;
        case fg_hud::ID_CHK_PERF:
            if (code == BN_CLICKED) {
                storeInt(cb_.perf, loadInt(cb_.perf, 0) ? 0 : 1);
                InvalidateRect(chkPerf_, nullptr, FALSE);
            }
            break;
        case fg_hud::ID_CHK_SMOOTH:
            if (code == BN_CLICKED && loadInt(cb_.extrapolate, 0) == 0) {
                storeInt(cb_.smooth, loadInt(cb_.smooth, 0) ? 0 : 1);
                InvalidateRect(chkSmooth_, nullptr, FALSE);
            }
            break;
        case fg_hud::ID_CHK_LOWLAT:
            if (code == BN_CLICKED) {
                storeInt(cb_.lowLatency, loadInt(cb_.lowLatency, 0) ? 0 : 1);
                InvalidateRect(chkLowLatency_, nullptr, FALSE);
            }
            break;
        case fg_hud::ID_CHK_EXTRAP:
            if (code == BN_CLICKED) {
                const int next = loadInt(cb_.extrapolate, 0) ? 0 : 1;
                storeInt(cb_.extrapolate, next);
                if (next) storeInt(cb_.smooth, 0);
                syncFromState();
            }
            break;
        case fg_hud::ID_CHK_VIDEO:
            if (code == BN_CLICKED && cb_.videoMode != nullptr) {
                storeInt(cb_.videoMode, loadInt(cb_.videoMode, 0) ? 0 : 1);
                InvalidateRect(chkVideo_, nullptr, FALSE);
            }
            break;
        case fg_hud::ID_BTN_CLOSE:
            if (code == BN_CLICKED) {
                hide(true);
            }
            break;
        default:
            break;
        }
    }

    void handleSlider(int id, int pos) {
        wchar_t vb[16]{};
        if (id == fg_hud::ID_SL_FLOW) {
            const float v = std::clamp(pos / 100.0f, 0.25f, 1.0f);
            storeFloat(cb_.flowScale, v);
            swprintf_s(vb, L"%.2f", v);
            SetWindowTextW(lblFlow_, vb);
        } else if (id == fg_hud::ID_SL_UI) {
            const float v = std::clamp(pos / 100.0f, 0.0f, 1.0f);
            storeFloat(cb_.ui, v);
            swprintf_s(vb, L"%.2f", v);
            SetWindowTextW(lblUi_, vb);
        } else if (id == fg_hud::ID_SL_SHARP) {
            const int step = std::clamp(pos, 0, 10);
            const float v = step / 10.0f;
            storeFloat(cb_.sharpen, v);
            swprintf_s(vb, L"%d%%", step * 10);
            SetWindowTextW(lblSharp_, vb);
        }
    }

    void updateHotControl() {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd_, &pt);
        HWND child = ChildWindowFromPointEx(hwnd_, pt, CWP_SKIPINVISIBLE | CWP_SKIPDISABLED);
        const int newHot = (child && child != hwnd_) ? GetDlgCtrlID(child) : 0;
        if (newHot != hotCtrl_) {
            const int prev = hotCtrl_;
            hotCtrl_ = newHot;
            if (prev) if (HWND h = GetDlgItem(hwnd_, prev)) InvalidateRect(h, nullptr, FALSE);
            if (newHot) if (HWND h = GetDlgItem(hwnd_, newHot)) InvalidateRect(h, nullptr, FALSE);
        }
    }

    LRESULT onMsg(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE:
            initGdi();
            buildControls();
            syncFromState();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            paintBackgroundAndHeader();
            return 0;
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            gdi_.SetTextColor(hdc, fg_hud::kColText);
            gdi_.SetBkColor(hdc, fg_hud::kColBg);
            return reinterpret_cast<LRESULT>(brBg_);
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            const bool en = IsWindowEnabled(reinterpret_cast<HWND>(lp)) != FALSE;
            gdi_.SetTextColor(hdc, en ? fg_hud::kColText : fg_hud::kColTextDis);
            gdi_.SetBkColor(hdc, fg_hud::kColPanel);
            return reinterpret_cast<LRESULT>(brEdit_);
        }
        case WM_CTLCOLORBTN:
            return reinterpret_cast<LRESULT>(brBg_);
        case WM_DRAWITEM:
            drawOwnerItem(reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
            return TRUE;
        case WM_COMMAND:
            handleCommand(LOWORD(wp), HIWORD(wp));
            return 0;
        case fg_hud::WM_HUD_SLIDER_CHANGED:
            handleSlider(static_cast<int>(wp), static_cast<int>(lp));
            return 0;
        case WM_MOUSEMOVE:
            updateHotControl();
            return 0;
        case WM_SETCURSOR:
            updateHotControl();
            return DefWindowProcW(hwnd_, msg, wp, lp);
        case WM_TIMER:
            if (wp == fg_hud::kTimerId) {
                syncFromState();
                const RECT hr = headerRect();
                InvalidateRect(hwnd_, &hr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE || wp == VK_INSERT) {
                hide(true);
                return 0;
            }
            break;
        case WM_CLOSE:
            hide(true);
            return 0;
        default:
            break;
        }
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            auto* self = static_cast<InGameHud*>(cs->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<InGameHud*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) return self->onMsg(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};
