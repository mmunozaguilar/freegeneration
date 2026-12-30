// Prueba de freegeneration-gui.exe con motor y juego de mentira (Wine no tiene captura de ventanas).
// Se compila tres veces desde prueba.sh: -DMOTOR (freegeneration.dll), -DJUEGO (una ventana) y sin nada (la prueba).
#include <windows.h>
#include <cstdio>
#include <string>

struct Estado { // compartido entre el motor de mentira y la prueba
    HRESULT initHr; int vivo, arranques, teclaOk, mult, smooth, extrap, perf, adaptive, target, scale, lowlat, pausa;
    float flow, ui, sharp; wchar_t rotulo[96]; wchar_t gpu[128];
};
[[maybe_unused]] static Estado* estado() {
    static Estado* e = nullptr;
    if (!e) {
        HANDLE h = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Estado), L"Local\\fgprueba");
        e = static_cast<Estado*>(MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Estado)));
    }
    return e;
}

#if defined(MOTOR)
#define X extern "C" __declspec(dllexport)
X HRESULT Init() { auto e = estado(); e->arranques++; if (SUCCEEDED(e->initHr)) e->vivo = 1; return e->initHr; }
X void Shutdown() { estado()->vivo = 0; }
X int  fgIsRunning() { return estado()->vivo; }
X int  fgHudKeyOk() { return estado()->teclaOk; }
X void fgSetProfileLabel(const wchar_t* s) { lstrcpynW(estado()->rotulo, s, 96); }
X void SetMultiplier(int v) { estado()->mult = v; }
X void SetFlowScale(float v) { estado()->flow = v; }
X void SetPerformance(int v) { estado()->perf = v; }
X void SetUiThreshold(float v) { estado()->ui = v; }
X void SetAdaptive(int v) { estado()->adaptive = v; }
X void SetTargetFps(int v) { estado()->target = v; }
X void SetSmooth(int v) { estado()->smooth = v && !estado()->extrap; }
X void SetScale(int v) { estado()->scale = v; }
X void SetGpu(const wchar_t* s) { lstrcpynW(estado()->gpu, s ? s : L"auto", 128); }
X void SetPaused(int v) { estado()->pausa = v; }
X void fgSetLowLatency(int v) { estado()->lowlat = v; }
X int  fgGetLowLatency() { return estado()->lowlat; }
X void fgSetExtrapolate(int v) { estado()->extrap = v; if (v) estado()->smooth = 0; }
X int  fgGetExtrapolate() { return estado()->extrap; }
X void fgSetSharpen(float v) { estado()->sharp = v; }
X float fgGetSharpen() { return estado()->sharp; }
X void ToggleHud() {}
X void GetSettings(int* m, float* f, int* p, float* u, int* a, int* t, int* s, int* sc, int* pa) {
    auto e = estado(); *m = e->mult; *f = e->flow; *p = e->perf; *u = e->ui; *a = e->adaptive; *t = e->target; *s = e->smooth; *sc = e->scale; *pa = e->pausa;
}
X void GetStats(int* a, float* r, float* o, int* m) { *a = 1; *r = 60; *o = 120; *m = estado()->mult; }

#elif defined(JUEGO)
int WINAPI wWinMain(HINSTANCE i, HINSTANCE, PWSTR, int) {
    WNDCLASSW c{}; c.hInstance = i; c.lpszClassName = L"JuegoDeMentira";
    c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT { if (m == WM_DESTROY) PostQuitMessage(0); return DefWindowProcW(h, m, w, l); };
    RegisterClassW(&c);
    SetForegroundWindow(CreateWindowW(c.lpszClassName, L"Juego", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 500, 50, 400, 300, nullptr, nullptr, i, nullptr));
    MSG m; while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
    return 0;
}

#else
static int g_mal = 0;
static HWND g_gui;
static void es(const char* que, bool ok) { printf("%s %s\n", ok ? "bien" : "MAL ", que); fflush(stdout); if (!ok) g_mal++; }
static std::wstring texto(int id) { wchar_t b[256]{}; SendMessageW(GetDlgItem(g_gui, id), WM_GETTEXT, 256, (LPARAM)b); return b; }
static bool tiene(const std::wstring& t, const wchar_t* s) {
    if (t.find(s) != std::wstring::npos) return true;
    char b[600]; WideCharToMultiByte(CP_UTF8, 0, t.c_str(), -1, b, 600, nullptr, nullptr); printf("     se leyó «%s»\n", b); return false;
}
template <class F> static bool espera(F f, int ms = 6000) { for (; ms > 0; ms -= 50) { if (f()) return true; Sleep(50); } return f(); }
static PROCESS_INFORMATION lanza(std::wstring exe) {
    STARTUPINFOW s{}; s.cb = sizeof(s); PROCESS_INFORMATION p{};
    CreateProcessW(nullptr, exe.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &s, &p); return p;
}
static HWND ventana(const wchar_t* clase) { HWND h = nullptr; espera([&] { return (h = FindWindowW(clase, nullptr)) != nullptr; }); return h; }
static HWND juego() { lanza(L"juegoя.exe"); HWND h = ventana(L"JuegoDeMentira"); espera([&] { SetForegroundWindow(h); return GetForegroundWindow() == h; }); return h; }
static void cierra(HWND h) { PostMessageW(h, WM_CLOSE, 0, 0); espera([&] { return !IsWindow(h); }); }
static void atajo() { PostMessageW(g_gui, WM_HOTKEY, 1, 0); Sleep(300); }
static void boton(int id) { SendMessageW(g_gui, WM_COMMAND, id, 0); }
static int ini(const wchar_t* sec, const wchar_t* k) {
    wchar_t p[MAX_PATH]; ExpandEnvironmentStringsW(L"%LOCALAPPDATA%\\freegeneration\\config.ini", p, MAX_PATH);
    return GetPrivateProfileIntW(sec, k, -1, p);
}
enum { ESTADO = 2001, COMBO = 2003, ANADIR = 2004, QUITAR = 2005, MOTIVO = 2027 };

// La GUI abierta dice ser la 0.0.1 y su «GitHub» es el servidor de prueba.sh, que da mal la primera suma.
static int actualiza() {
    const int BOTON = 1005;
    g_gui = ventana(L"FreegenerationGuiWindow");
    es("ofrece la versión nueva", espera([] { return IsWindowVisible(GetDlgItem(g_gui, 1005)) != 0; }, 15000) && tiene(texto(BOTON), L"Actualizar a v9.9.9"));
    PostMessageW(g_gui, WM_COMMAND, BOTON, 0);
    HWND aviso = nullptr;
    es("descarga dañada: avisa", espera([&] { return (aviso = FindWindowW(L"#32770", L"No se pudo actualizar")) != nullptr; }, 15000));
    PostMessageW(aviso, WM_COMMAND, IDOK, 0); espera([&] { return !IsWindow(aviso); });
    es("y no la instala", IsWindow(g_gui) && IsWindowEnabled(GetDlgItem(g_gui, BOTON)));
    HWND vieja = g_gui; PostMessageW(g_gui, WM_COMMAND, BOTON, 0);
    es("actualiza y se vuelve a abrir", espera([&] { g_gui = FindWindowW(L"FreegenerationGuiWindow", nullptr); return g_gui && g_gui != vieja; }, 30000));
    Sleep(3000);
    es("ya no ofrece actualizar", !IsWindowVisible(GetDlgItem(g_gui, BOTON)));
    PostMessageW(g_gui, WM_COMMAND, 1003, 0); espera([] { return !IsWindow(g_gui); });
    return g_mal;
}

int main(int argc, char**) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1) return actualiza();
    auto e = estado(); e->teclaOk = 1;
    const wchar_t* PERFIL = L"profile:juegoя.exe";

    RegisterHotKey(nullptr, 9, MOD_CONTROL | MOD_ALT, 'S'); // otro programa ya tiene el atajo
    lanza(L"freegeneration-gui.exe"); g_gui = ventana(L"FreegenerationGuiWindow"); Sleep(500);
    es("atajo ocupado: avisa y usa Ctrl+Alt+G", tiene(texto(ESTADO), L"use Ctrl+Alt+G") && tiene(texto(2002), L"(Ctrl+Alt+G)"));

    SetForegroundWindow(g_gui); Sleep(200); atajo();
    es("atajo sobre nuestra ventana: no captura y explica", e->arranques == 0 && tiene(texto(ESTADO), L"vaya a la ventana del juego"));

    HWND j = juego(); atajo();
    es("juego sin perfil: usa los globales y lo dice", e->vivo && tiene(texto(ESTADO), L"juegoя.exe") && tiene(texto(ESTADO), L"Global") && tiene(e->rotulo, L"Ajustes globales"));
    es("el boton ofrece «Este juego»", tiene(texto(ANADIR), L"Este juego"));

    e->mult = 6; // como si lo cambiara en el menú del juego
    es("cambiar en el menú crea el perfil", espera([&] { return ini(PERFIL, L"FG_MULTIPLIER") == 6; }));
    es("no cambia los globales", ini(L"freegeneration", L"FG_MULTIPLIER") != 6);
    es("estado y menú enseñan el perfil", tiene(texto(ESTADO), L"Su perfil") && tiene(e->rotulo, L"Perfil: juegoя.exe") && SendMessageW(GetDlgItem(g_gui, COMBO), CB_GETCURSEL, 0, 0) == 1);

    int n = e->arranques; e->vivo = 0; Sleep(4000);
    es("motor muerto enseguida: avisa y no insiste", e->arranques == n && tiene(texto(ESTADO), L"se detuvo sola"));

    cierra(j); Sleep(1200); e->mult = 1; j = juego();
    es("al reabrir se activa solo con su perfil", espera([&] { return e->vivo == 1; }) && e->arranques == n + 1 && e->mult == 6);

    Sleep(10500); n = e->arranques; e->vivo = 0;
    es("motor muerto tras un rato: se recupera solo", espera([&] { return e->vivo == 1; }) && e->arranques == n + 1);

    boton(QUITAR); Sleep(1200);
    es("quitar el perfil vuelve a los globales y no lo recrea", ini(PERFIL, L"FG_MULTIPLIER") == -1 && e->mult == 2 && tiene(texto(ESTADO), L"Global"));
    boton(ANADIR);
    es("«Este juego» crea el perfil sin buscar el .exe", ini(PERFIL, L"FG_MULTIPLIER") == 2 && tiene(texto(ESTADO), L"Su perfil"));
    e->mult = 3; espera([&] { return ini(PERFIL, L"FG_MULTIPLIER") == 3; });
    SendMessageW(g_gui, WM_COMMAND, 1003, 0); espera([&] { return !IsWindow(g_gui); }); e->mult = 1;
    lanza(L"freegeneration-gui.exe"); g_gui = ventana(L"FreegenerationGuiWindow"); Sleep(500); cierra(j); j = juego();
    es("tras cerrar y abrir el programa, el perfil sigue y se activa al abrir el juego", espera([&] { return e->vivo == 1; }) && e->mult == 3);
    boton(QUITAR);

    atajo(); es("el atajo apaga", !e->vivo);
    e->initHr = E_INVALIDARG; atajo();
    es("fallo de captura: se explica en la ventana", tiene(texto(ESTADO), L"No se pudo activar en juegoя.exe"));
    es("y dice el motivo, qué hacer y el código", tiene(texto(MOTIVO), L"ventana sin bordes") && tiene(texto(MOTIVO), L"0x80070057") && IsWindowVisible(GetDlgItem(g_gui, MOTIVO)));
    e->initHr = S_OK; e->teclaOk = 0; atajo();
    es("con Insert ocupada tambien arranca", e->vivo == 1);

    cierra(j); es("cerrar el juego apaga el motor", espera([&] { return !e->vivo; }));
    printf(g_mal ? "%d MAL\n" : "todo bien\n", g_mal);
    return g_mal ? 1 : 0;
}
#endif
