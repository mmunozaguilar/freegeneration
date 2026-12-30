// Interpola desde fuera, como Lossless Scaling: captura la ventana activa por PipeWire y dibuja en una capa encima de ella.
// No entra en el proceso del juego ni toca sus archivos. En KDE Plasma usa el protocolo nativo de KWin; en otros escritorios
// Wayland (GNOME, Hyprland, Sway, Cosmic) usa XDG Desktop Portal (ScreenCast) con wlr-layer-shell o xdg-shell.
#include "escala_vk.h"
#include "rcas_vk.h"
#include "pacing.h"
#include "../ajustes.h"
#include "../bench.h"
#include "contador_vk.h"
#include <sys/socket.h>
#include "zkde-screencast.h"
#include "plasma-window.h"
#define namespace namespace_ // el protocolo usa una palabra reservada de C++
#include "layer-shell.h"
#include "plasma-shell.h"
#undef namespace
#include "xdg-shell.h"
#include "xdg-output.h"
#include "viewporter.h"
#include "presentation-time.h"
#include "color-management.h"
#include "tearing-control.h"
#include <vulkan/vulkan_wayland.h>
#include <pipewire/pipewire.h>
#include <spa/debug/types.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/video/type-info.h>
#include <dbus/dbus.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <deque>
#include <map>
#include <memory>

static int64_t now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); } // CLOCK_MONOTONIC, como PipeWire y KWin
#define LOG(...) (fprintf(stderr, "freegeneration: " __VA_ARGS__), fputc('\n', stderr))
static void tell(const char* file, const char* why) { if (FILE* f = fopen(cache(file).c_str(), "w")) { fprintf(f, "%s\n", why); fclose(f); } } // lo enseña la ventana
[[noreturn]] static void die(const char* fmt, ...) {
    char why[512]; va_list a; va_start(a, fmt); vsnprintf(why, sizeof why, fmt, a); va_end(a);
    LOG("%s", why); tell("fallo", why);
    exit(1); // el compositor retira la capa y el juego sigue
}
#define VK(x) do { VkResult r_ = (x); if (r_ < 0) die("Vulkan %d en %s", r_, #x); } while (0)

// ---------------------------------------------------------------- escritorio

static wl_display* dpy;
static wl_compositor* comp;
static zkde_screencast_unstable_v1* caster;
static org_kde_plasma_window_management* wm;
static zwlr_layer_shell_v1* shell;
static xdg_wm_base* xdgBase;
static org_kde_plasma_shell* plasma;
static zxdg_output_manager_v1* outMgr;
static wp_viewporter* porter;
static wp_presentation* presentation;
static wp_color_manager_v1* colorMgr;
static wp_tearing_control_manager_v1* tearingMgr;
static bool portalMode;
static constexpr int STOPPED = 75; // este proceso solo vino a parar al otro o salió limpio en modo portal
static volatile sig_atomic_t stopReq;
static int gamePid;
static void freesyncRestore();
static void portalCloseSession();
[[noreturn]] static void portalQuit(int code = STOPPED) {
    unlink(cache("fps").c_str());
    portalCloseSession();
    freesyncRestore();
    exit(code);
}

struct Output { wl_output* h; int x = 0, y = 0, w = 0, hh = 0, physW = 0, physH = 0, rot = 0; std::string name; };
static std::deque<Output> outputs;
struct Window {
    std::string uuid, title;
    org_kde_plasma_window* h;
    uint32_t state = 0, pid = 0;
    int x = 0, y = 0, w = 0, hh = 0;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    bool hasClient = false;
    bool ready = false, gone = false;
    std::string app;
};
static std::deque<Window> windows;
static Window* target;
static void targetChanged();

static bool active(const Window& w) { return (w.state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE) && !(w.state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MINIMIZED); }

// El menú flotante le quita el foco al juego, pero se ajusta mirando el resultado: con él abierto y ninguna otra ventana delante, se sigue.
static bool hudOpen() { // ventana.py --hud bloquea este archivo mientras vive
    int fd = open((std::string(getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp") + "/freegeneration-hud.pid").c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool held = flock(fd, LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd); return held;
}
static bool inFront(const Window& w) {
    if (active(w)) return true;
    if (w.state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MINIMIZED) return false;
    for (auto& o : windows) if (active(o)) return false;
    return hudOpen();
}

static const org_kde_plasma_window_listener winL = [] {
    org_kde_plasma_window_listener l{};
#define SKIP(name, ...) l.name = [](void*, org_kde_plasma_window*, ##__VA_ARGS__) {}
    SKIP(virtual_desktop_changed, int32_t); SKIP(themed_icon_name_changed, const char*);
    SKIP(parent_window, org_kde_plasma_window*); SKIP(icon_changed);
    SKIP(virtual_desktop_entered, const char*); SKIP(virtual_desktop_left, const char*); SKIP(application_menu, const char*, const char*);
    SKIP(activity_entered, const char*); SKIP(activity_left, const char*); SKIP(resource_name_changed, const char*);
#undef SKIP
    l.state_changed = [](void* d, org_kde_plasma_window*, uint32_t s) { auto w = (Window*)d; w->state = s; if (w == target || active(*w)) targetChanged(); };
    l.pid_changed = [](void* d, org_kde_plasma_window*, uint32_t p) { ((Window*)d)->pid = p; };
    l.app_id_changed = [](void* d, org_kde_plasma_window*, const char* a) { ((Window*)d)->app = a; };
    l.title_changed = [](void* d, org_kde_plasma_window*, const char* t) { ((Window*)d)->title = t; };
    l.initial_state = [](void* d, org_kde_plasma_window*) { ((Window*)d)->ready = true; };
    l.geometry = [](void* d, org_kde_plasma_window*, int32_t x, int32_t y, uint32_t w, uint32_t h) {
        auto o = (Window*)d; o->x = x; o->y = y; o->w = w; o->hh = h; if (o == target) targetChanged();
    };
    l.client_geometry = [](void* d, org_kde_plasma_window*, int32_t x, int32_t y, uint32_t w, uint32_t h) {
        auto o = (Window*)d; o->cx = x; o->cy = y; o->cw = (int)w; o->ch = (int)h; o->hasClient = (w > 0 && h > 0);
        if (o == target) targetChanged();
    };
    l.unmapped = [](void* d, org_kde_plasma_window*) { auto w = (Window*)d; w->gone = true; w->state = 0; if (w == target) exit(0); };
    return l;
}();

static const org_kde_plasma_window_management_listener wmL = [] {
    org_kde_plasma_window_management_listener l{};
    l.show_desktop_changed = [](auto...) {}; l.window = [](auto...) {}; l.stacking_order_changed = [](auto...) {};
    l.stacking_order_uuid_changed = [](auto...) {}; l.stacking_order_changed_2 = [](auto...) {};
    l.window_with_uuid = [](void*, org_kde_plasma_window_management* m, uint32_t, const char* uuid) {
        windows.push_back({ uuid, {}, org_kde_plasma_window_management_get_window_by_uuid(m, uuid) });
        org_kde_plasma_window_add_listener(windows.back().h, &winL, &windows.back());
    };
    return l;
}();

static const wl_output_listener wlOutL = {
    [](void* d, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t tr) { ((Output*)d)->rot = tr; },
    [](void* d, wl_output*, uint32_t flags, int32_t w, int32_t h, int32_t) {
        if (flags & WL_OUTPUT_MODE_CURRENT) { auto* o = (Output*)d; o->physW = w; o->physH = h; if (!o->w) { o->w = w; o->hh = h; } }
    },
    [](auto...) {}, [](auto...) {} };

static const xdg_wm_base_listener xdgBaseL = {
    [](void*, xdg_wm_base* b, uint32_t serial) { xdg_wm_base_pong(b, serial); } };

static const zxdg_output_v1_listener outL = {
    [](void* d, zxdg_output_v1*, int32_t x, int32_t y) { ((Output*)d)->x = x; ((Output*)d)->y = y; },
    [](void* d, zxdg_output_v1*, int32_t w, int32_t h) { ((Output*)d)->w = w; ((Output*)d)->hh = h; },
    [](auto...) {}, [](void* d, zxdg_output_v1*, const char* n) { ((Output*)d)->name = n; }, [](auto...) {} };

static bool hasFifo; // el compositor guarda en cola los cuadros en vez de pisarlos
static const wl_registry_listener regL = {
    [](void*, wl_registry* r, uint32_t id, const char* name, uint32_t v) {
        auto is = [&](const wl_interface& i) { return !strcmp(name, i.name); };
        auto bind = [&](auto*& p, const wl_interface& i, uint32_t max) { p = (std::remove_reference_t<decltype(p)>)wl_registry_bind(r, id, &i, std::min(v, max)); };
        if (is(wl_compositor_interface)) bind(comp, wl_compositor_interface, 4);
        else if (is(zkde_screencast_unstable_v1_interface)) bind(caster, zkde_screencast_unstable_v1_interface, 4);
        else if (is(org_kde_plasma_window_management_interface) && v >= 18) bind(wm, org_kde_plasma_window_management_interface, 18);
        else if (is(zwlr_layer_shell_v1_interface)) bind(shell, zwlr_layer_shell_v1_interface, 4);
        else if (is(org_kde_plasma_shell_interface) && v >= 6) bind(plasma, org_kde_plasma_shell_interface, 6);
        else if (is(xdg_wm_base_interface)) { bind(xdgBase, xdg_wm_base_interface, 2); xdg_wm_base_add_listener(xdgBase, &xdgBaseL, nullptr); }
        else if (is(zxdg_output_manager_v1_interface)) bind(outMgr, zxdg_output_manager_v1_interface, 3);
        else if (is(wp_viewporter_interface)) bind(porter, wp_viewporter_interface, 1);
        else if (is(wp_presentation_interface)) bind(presentation, wp_presentation_interface, 1);
        else if (is(wp_color_manager_v1_interface)) bind(colorMgr, wp_color_manager_v1_interface, 1);
        else if (is(wp_tearing_control_manager_v1_interface)) bind(tearingMgr, wp_tearing_control_manager_v1_interface, 1);
        else if (!strcmp(name, "wp_fifo_manager_v1")) hasFifo = true; // lo usa Mesa por su cuenta
        else if (is(wl_output_interface)) { wl_output* o; bind(o, wl_output_interface, 2); outputs.push_back({ o }); wl_output_add_listener(o, &wlOutL, &outputs.back()); }
    },
    [](auto...) {} };

static Output* outputOf(const Window& w) {
    int cx = w.x + w.w / 2, cy = w.y + w.hh / 2;
    for (auto& o : outputs) if (cx >= o.x && cx < o.x + o.w && cy >= o.y && cy < o.y + o.hh) return &o;
    return nullptr;
}

// ---------------------------------------------------------------- capa encima del juego

static pw_main_loop* mainLoop;
static spa_source *showTimer, *restartTimer;
static wl_surface* surf;
static zwlr_layer_surface_v1* layer;
static xdg_surface* xdgSurf;
static xdg_toplevel* xdgTop;
static org_kde_plasma_surface* plasmaSurf;
static wp_viewport* view;
static wp_tearing_control_v1* tearingCtrl;
static Output* home;
static int homeW, homeH, homeCW, homeCH;
static bool clientPlaced;
static int cropOffLogX, cropOffLogY;
static int layerW, layerH; // la ventana (o su área cliente) o, si se agranda, toda la pantalla
static int scaleUsed;      // FG_Scale con el que se hizo la capa
static int aspectUsed;     // FG_Aspect con el que se hizo la capa
static int cropTopUsed;    // FG_CROP_TOP con el que se hizo la capa / ip
static bool cursorScaleUsed; // si la captura activa incluye cursor embebido escalado (FG_Scale > 0 && FG_CURSOR_SCALE)
static bool cursorChangeNoted; // evita repetir el aviso en modo portal si cambia FG_CURSOR_SCALE en caliente
static bool scaled;

static bool shouldScaleToScreen(int scaleMode, int aspectMode, double inW, double inH, double tgtW, double tgtH) {
    if (!scaleMode || inW <= 0.0 || inH <= 0.0 || tgtW <= 0.0 || tgtH <= 0.0) return false;
    if (aspectMode == 0) {
        if (scaleMode == 4) return std::min(int(tgtW / inW), int(tgtH / inH)) >= 2;
        return std::min(tgtW / inW, tgtH / inH) > 1.01;
    }
    return std::max(tgtW / inW, tgtH / inH) > 1.01;
}
static bool configured;
static uint32_t capW, capH; // dimensiones completas del búfer DMA-BUF capturado
static CropRect crop;       // región cliente dentro del DMA-BUF (W = crop.w, H = crop.h)
static uint32_t W, H;
static float flowScale; // con la que se creó ip
static uint32_t pendingW, pendingH; // dimensiones crudas pendientes en modo portal
static bool restarting;
static int xdgCfgW, xdgCfgH;
static VkSurfaceKHR vkSurf;

static double outputScale(const Output* o) {
    if (!o || o->w <= 0) return 1.0;
    const int outW = (o->rot & 1) ? o->physH : o->physW;
    return outW > 0 ? double(outW) / double(o->w) : 1.0;
}

static void arm(spa_source* t, int64_t inNs) {
    inNs = std::max<int64_t>(inNs, 1);
    timespec v{ inNs / 1000000000, inNs % 1000000000 };
    pw_loop_update_timer(pw_main_loop_get_loop(mainLoop), t, &v, nullptr, false);
}

static void place() {
    if (!target || !home) return; // no hay ventana KDE
    const int px = scaled ? home->x : (clientPlaced ? target->cx : target->x + cropOffLogX);
    const int py = scaled ? home->y : (clientPlaced ? target->cy : target->y + cropOffLogY);
    if (plasmaSurf) org_kde_plasma_surface_set_position(plasmaSurf, px, py);
    else if (layer && !scaled) zwlr_layer_surface_v1_set_margin(layer, py - home->y, 0, 0, px - home->x);
}

static void applyTearing(bool asyncHint) {
    if (!surf) return;
    if (asyncHint) {
        if (!tearingCtrl && tearingMgr) tearingCtrl = wp_tearing_control_manager_v1_get_tearing_control(tearingMgr, surf);
        if (tearingCtrl) {
            wp_tearing_control_v1_set_presentation_hint(tearingCtrl, WP_TEARING_CONTROL_V1_PRESENTATION_HINT_ASYNC);
            wl_surface_commit(surf);
        }
    } else if (tearingCtrl) {
        wp_tearing_control_v1_set_presentation_hint(tearingCtrl, WP_TEARING_CONTROL_V1_PRESENTATION_HINT_VSYNC);
        wp_tearing_control_v1_destroy(tearingCtrl);
        tearingCtrl = nullptr;
        wl_surface_commit(surf);
    }
}

// Con un cuadro del juego (opaco de punta a punta) se declara la región opaca de toda la superficie: en pantalla completa o sin bordes, KWin
// puede sacar el búfer directo al plano de la pantalla (direct scanout / ZERO_COPY) sin componerlo, ahorrando un ciclo completo de compositor;
// en ventana evita mezclar alfa con lo de detrás. Al ocultar la capa (cuadro transparente) hay que retirarla para que vuelva a verse el escritorio.
// Cuando el swapchain es OPACO, Mesa ya la declara sola.
static bool swapAlpha;   // el swapchain lleva alfa (PRE_MULTIPLIED): la región opaca la declaramos nosotros
static bool opaqueSet;
static void setOpaque(bool on) {
    on = on && swapAlpha && surf && comp && layerW > 0 && layerH > 0;
    if (on == opaqueSet) return;
    opaqueSet = on;
    if (on) {
        wl_region* all = wl_compositor_create_region(comp);
        wl_region_add(all, 0, 0, layerW, layerH);
        wl_surface_set_opaque_region(surf, all); // se aplica atómicamente con el commit del próximo present
        wl_region_destroy(all);
    } else wl_surface_set_opaque_region(surf, nullptr);
}

static void destroyOverlay() {
    opaqueSet = false;
    if (tearingCtrl) { wp_tearing_control_v1_destroy(tearingCtrl); tearingCtrl = nullptr; }
    if (view) { wp_viewport_destroy(view); view = nullptr; }
    if (layer) { zwlr_layer_surface_v1_destroy(layer); layer = nullptr; }
    if (plasmaSurf) { org_kde_plasma_surface_destroy(plasmaSurf); plasmaSurf = nullptr; }
    if (xdgTop) { xdg_toplevel_destroy(xdgTop); xdgTop = nullptr; }
    if (xdgSurf) { xdg_surface_destroy(xdgSurf); xdgSurf = nullptr; }
    if (surf) { wl_surface_destroy(surf); surf = nullptr; }
    configured = false;
    xdgCfgW = xdgCfgH = 0;
}

static void makePortalOverlay() {
    if (!home && !outputs.empty()) home = &outputs.front();
    homeW = W; homeH = H;
    scaleUsed = settings().scale;
    aspectUsed = settings().aspect;
    cropTopUsed = settings().cropTop;
    if (scaleUsed && home && home->w > 0 && home->hh > 0) {
        const int outW = (home->rot & 1) ? home->physH : home->physW;
        const int outH = (home->rot & 1) ? home->physW : home->physH;
        const int monW = outW > 0 ? outW : home->w;
        const int monH = outH > 0 ? outH : home->hh;
        scaled = shouldScaleToScreen(scaleUsed, aspectUsed, double(W), double(H), double(monW), double(monH));
    } else scaled = false;
    layerW = scaled ? home->w : (home && home->w > 0 && home->w < (int)W ? home->w : (int)W);
    layerH = scaled ? home->hh : (home && home->hh > 0 && home->hh < (int)H ? home->hh : (int)H);
    surf = wl_compositor_create_surface(comp);
    if (!surf) die("no se pudo crear la superficie Wayland");
    if (shell) {
        layer = zwlr_layer_shell_v1_get_layer_surface(shell, surf, home ? home->h : nullptr, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "freegeneration");
        static const zwlr_layer_surface_v1_listener l = {
            [](void*, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t, uint32_t) { zwlr_layer_surface_v1_ack_configure(s, serial); configured = true; },
            [](void*, zwlr_layer_surface_v1*) { portalQuit(STOPPED); } };
        zwlr_layer_surface_v1_add_listener(layer, &l, nullptr);
        zwlr_layer_surface_v1_set_size(layer, layerW, layerH);
        zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        zwlr_layer_surface_v1_set_exclusive_zone(layer, -1);
    } else if (xdgBase) {
        xdgSurf = xdg_wm_base_get_xdg_surface(xdgBase, surf);
        xdgTop = xdg_surface_get_toplevel(xdgSurf);
        static const xdg_surface_listener sl = {
            [](void*, xdg_surface* s, uint32_t serial) { xdg_surface_ack_configure(s, serial); configured = true; } };
        static const xdg_toplevel_listener tl = {
            [](void*, xdg_toplevel*, int32_t w, int32_t h, wl_array*) { if (w > 0 && h > 0) { xdgCfgW = w; xdgCfgH = h; } },
            [](void*, xdg_toplevel*) { portalQuit(STOPPED); } };
        xdg_surface_add_listener(xdgSurf, &sl, nullptr);
        xdg_toplevel_add_listener(xdgTop, &tl, nullptr);
        xdg_toplevel_set_title(xdgTop, "freegeneration");
        xdg_toplevel_set_app_id(xdgTop, "freegeneration");
        if (scaled || (home && home->w > 0 && home->hh > 0 && (int)W >= home->w && (int)H >= home->hh))
            xdg_toplevel_set_fullscreen(xdgTop, home ? home->h : nullptr);
    } else {
        die("el compositor Wayland no ofrece ni wlr-layer-shell ni xdg-shell");
    }
    wl_region* none = wl_compositor_create_region(comp); // ratón y teclado siguen yendo al juego
    wl_surface_set_input_region(surf, none);
    wl_region_destroy(none);
    if (porter) {
        view = wp_viewporter_get_viewport(porter, surf);
        wp_viewport_set_destination(view, layerW, layerH);
    }
    wl_surface_commit(surf);
    while (!configured) if (wl_display_roundtrip(dpy) < 0) die("el compositor rechazó la ventana de superposición");
    if (xdgTop && xdgCfgW > 0 && xdgCfgH > 0) {
        layerW = xdgCfgW; layerH = xdgCfgH;
        if (view) wp_viewport_set_destination(view, layerW, layerH);
    }
}

static void makeLayer() {
    home = outputOf(*target);
    if (!home) die("la ventana no está en ninguna pantalla");
    homeW = target->w; homeH = target->hh;
    homeCW = target->cw; homeCH = target->ch;
    scaleUsed = settings().scale;
    aspectUsed = settings().aspect;
    cropTopUsed = settings().cropTop;
    cropOffLogX = cropOffLogY = 0;
    const bool hasClientRect = target->hasClient && target->cw >= 64 && target->ch >= 64 &&
        target->cx >= target->x && target->cy >= target->y &&
        (target->cx - target->x) + target->cw <= target->w &&
        (target->cy - target->y) + target->ch <= target->hh;
    const bool useClientGeo = hasClientRect && cropTopUsed < 0 && (target->cw < target->w || target->ch < target->hh);
    int effW = useClientGeo ? target->cw : target->w;
    int effH = useClientGeo ? target->ch : target->hh;
    if (!useClientGeo && cropTopUsed > 0) {
        const double sc = std::max(0.5, outputScale(home));
        const int estTop = std::max(0, int(std::lround(cropTopUsed / sc)));
        if (target->hh > estTop + 64) { effH = target->hh - estTop; cropOffLogY = estTop; }
    }
    scaled = shouldScaleToScreen(scaleUsed, aspectUsed, double(effW), double(effH), double(home->w), double(home->hh));
    clientPlaced = !scaled && useClientGeo;
    if (scaled) { cropOffLogX = cropOffLogY = 0; }
    layerW = scaled ? home->w : effW; layerH = scaled ? home->hh : effH;
    surf = wl_compositor_create_surface(comp);
    if (plasma && xdgBase) {
        // Aviso crítico: KWin lo pone sobre el juego a pantalla completa y bajo los indicadores del sistema (volumen, brillo). La capa OVERLAY los tapa.
        xdgSurf = xdg_wm_base_get_xdg_surface(xdgBase, surf);
        xdgTop = xdg_surface_get_toplevel(xdgSurf);
        static const xdg_surface_listener sl = {
            [](void*, xdg_surface* s, uint32_t serial) { xdg_surface_ack_configure(s, serial); configured = true; } };
        static const xdg_toplevel_listener tl = { [](auto...) {}, [](void*, xdg_toplevel*) { exit(0); } };
        xdg_surface_add_listener(xdgSurf, &sl, nullptr);
        xdg_toplevel_add_listener(xdgTop, &tl, nullptr);
        xdg_toplevel_set_title(xdgTop, "freegeneration");
        xdg_toplevel_set_app_id(xdgTop, "freegeneration");
        plasmaSurf = org_kde_plasma_shell_get_surface(plasma, surf);
        org_kde_plasma_surface_set_role(plasmaSurf, ORG_KDE_PLASMA_SURFACE_ROLE_CRITICALNOTIFICATION); // tampoco recibe el foco
        org_kde_plasma_surface_set_skip_taskbar(plasmaSurf, 1);
        org_kde_plasma_surface_set_skip_switcher(plasmaSurf, 1);
    } else {
        layer = zwlr_layer_shell_v1_get_layer_surface(shell, surf, home->h, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "freegeneration");
        static const zwlr_layer_surface_v1_listener l = {
            [](void*, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t, uint32_t) { zwlr_layer_surface_v1_ack_configure(s, serial); configured = true; },
            [](void*, zwlr_layer_surface_v1*) { exit(0); } };
        zwlr_layer_surface_v1_add_listener(layer, &l, nullptr);
        zwlr_layer_surface_v1_set_size(layer, layerW, layerH);
        zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
        zwlr_layer_surface_v1_set_exclusive_zone(layer, -1);
    }
    place();
    wl_region* none = wl_compositor_create_region(comp); // ratón y teclado siguen yendo al juego
    wl_surface_set_input_region(surf, none);
    wl_region_destroy(none);
    view = wp_viewporter_get_viewport(porter, surf);
    wp_viewport_set_destination(view, layerW, layerH);
    wl_surface_commit(surf);
    while (!configured) if (wl_display_roundtrip(dpy) < 0) die("KWin rechazó la capa");
}

// Ajusta el tamaño/posición lógica de la capa en KWin tras conocer el recorte real (SPA_META_VideoCrop / client_geometry / FG_CROP_TOP).
static void syncOverlayForCrop() {
    if (portalMode || !surf || !target || !home || !capW || !capH) return;
    const int outW = (home->rot & 1) ? home->physH : home->physW;
    const int outH = (home->rot & 1) ? home->physW : home->physH;
    const int monW = outW > 0 ? outW : home->w;
    const int monH = outH > 0 ? outH : home->hh;
    bool changed = false;
    if (!scaled && scaleUsed && monW > 0 && monH > 0) {
        const bool nowScaled = shouldScaleToScreen(scaleUsed, aspectUsed, double(W), double(H), double(monW), double(monH));
        if (nowScaled) {
            scaled = true; clientPlaced = false; cropOffLogX = cropOffLogY = 0;
            layerW = home->w; layerH = home->hh;
            changed = true;
        }
    }
    if (!scaled) {
        const bool cropped = (crop.x != 0 || crop.y != 0 || crop.w != capW || crop.h != capH);
        int newW = layerW, newH = layerH, newOffX = cropOffLogX, newOffY = cropOffLogY;
        bool newClientPlaced = clientPlaced;
        if (cropped && !clientPlaced) {
            newOffX = int(std::lround(crop.x * (double(target->w) / double(capW))));
            newOffY = int(std::lround(crop.y * (double(target->hh) / double(capH))));
            newW = std::max(1, int(std::lround(crop.w * (double(target->w) / double(capW)))));
            newH = std::max(1, int(std::lround(crop.h * (double(target->hh) / double(capH)))));
        } else if (!cropped && clientPlaced && cropTopUsed == 0) {
            newClientPlaced = false; newOffX = newOffY = 0;
            newW = target->w; newH = target->hh;
        }
        if (newW != layerW || newH != layerH || newOffX != cropOffLogX || newOffY != cropOffLogY || newClientPlaced != clientPlaced) {
            clientPlaced = newClientPlaced;
            cropOffLogX = newOffX; cropOffLogY = newOffY;
            layerW = newW; layerH = newH;
            changed = true;
        }
    }
    if (changed) {
        if (layer) zwlr_layer_surface_v1_set_size(layer, layerW, layerH);
        if (view) wp_viewport_set_destination(view, layerW, layerH);
        place();
        wl_surface_commit(surf);
    }
}

// ---------------------------------------------------------------- Vulkan

static bool float16; // lo piden FGNet v2 y FGHíbrido
static bool famHasGraphics; // la cola soporta VK_QUEUE_GRAPHICS_BIT (requerido por vkCmdBlitImage para FG_Scale=4)
static uint32_t gpuVendor, gpuDevice;
static bool mesaFifo; // Mesa 25 o posterior: su FIFO usa wp_fifo_v1 y no bloquea al presentar
static VkInstance inst; static VkPhysicalDevice pd; static VkDevice dev; static VkQueue queue; static uint32_t fam;
static DevFns f; static VkPhysicalDeviceMemoryProperties mp;
static PFN_vkGetMemoryFdPropertiesKHR getFdProps;
static VkCommandPool cmdPool;
static constexpr VkFormat FMT = VK_FORMAT_B8G8R8A8_UNORM;
static VkFormat curFmt = FMT;
static VkColorSpaceKHR curColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
static uint32_t curHdr = 0; // 0 = SDR, 1 = HDR10, 2 = scRGB
static bool hasColorSpace = false;
static std::vector<uint64_t> modifiers, modifiers10, modifiers16;

static VkSemaphore newSem() { VkSemaphoreCreateInfo i{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO }; VkSemaphore s; VK(f.CreateSemaphore(dev, &i, nullptr, &s)); return s; }
static VkFence newFence() { VkFenceCreateInfo i{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT }; VkFence x; VK(f.CreateFence(dev, &i, nullptr, &x)); return x; }
static VkCommandBuffer newCmd() {
    VkCommandBufferAllocateInfo i{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cmdPool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer c; VK(f.AllocateCommandBuffers(dev, &i, &c)); return c;
}
static void begin(VkCommandBuffer c) {
    VkCommandBufferBeginInfo b{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
    VK(f.BeginCommandBuffer(c, &b));
}
static void submit(VkCommandBuffer c, VkSemaphore before, VkSemaphore after, VkFence done) {
    VK(f.EndCommandBuffer(c));
    VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, before ? 1u : 0u, &before, &st, 1, &c, after ? 1u : 0u, &after };
    VK(f.ResetFences(dev, 1, &done));
    VK(f.QueueSubmit(queue, 1, &si, done));
}
static void wait(VkFence x) { // con tope: si la GPU se atasca, este proceso se va y el juego sigue
    const VkResult r = f.WaitForFences(dev, 1, &x, VK_TRUE, 5'000'000'000); VK(r);
    if (r == VK_TIMEOUT) die("la tarjeta tardó más de 5 segundos en responder; reinicia el juego para volver a intentarlo");
}

static std::string readGpuSetting() {
    if (const char* e = getenv("FG_GPU"); e && *e) return e;
    if (FILE* fp = fopen(cache("ajustes").c_str(), "r")) {
        char k[64], v[128];
        std::string found;
        while (fscanf(fp, " %63[^=\n]=%127[^\n]", k, v) == 2) {
            if (!strcmp(k, "FG_GPU")) found = v;
        }
        fclose(fp);
        if (!found.empty()) return found;
    }
    return {};
}

static std::string lowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

static const char* gpuTypeLabel(VkPhysicalDeviceType t) {
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "dGPU";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "iGPU";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "vGPU";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
    default: return "GPU";
    }
}

static VkPhysicalDevice pickPhysicalDevice(const std::vector<VkPhysicalDevice>& pds, const std::string& reqRaw, bool& isSecondary) {
    VkPhysicalDevice def = pds[0];
    for (auto p : pds) {
        VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
        if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { def = p; break; }
    }
    std::string req = lowerAscii(reqRaw);
    while (!req.empty() && (req.front() == ' ' || req.front() == '\t')) req.erase(req.begin());
    while (!req.empty() && (req.back() == ' ' || req.back() == '\t' || req.back() == '\r')) req.pop_back();
    VkPhysicalDevice chosen = def;
    if (!req.empty() && req != "auto") {
        bool allDigits = true;
        for (char c : req) if (c < '0' || c > '9') allDigits = false;
        if (allDigits) {
            const size_t idx = (size_t)strtoul(req.c_str(), nullptr, 10);
            if (idx < pds.size()) chosen = pds[idx];
            else LOG("FG_GPU=%s fuera de rango (%zu GPUs); se usa la predeterminada", reqRaw.c_str(), pds.size());
        } else if (req == "igpu" || req == "integrada") {
            bool found = false;
            for (auto p : pds) {
                VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
                if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) { chosen = p; found = true; break; }
            }
            if (!found) LOG("FG_GPU=%s: no se encontró iGPU; se usa la predeterminada", reqRaw.c_str());
        } else if (req == "secundaria" || req == "secondary" || req == "offload") {
            bool found = false;
            for (auto p : pds) {
                if (p == def) continue;
                VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
                if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { chosen = p; found = true; break; }
            }
            if (!found) for (auto p : pds) {
                if (p == def) continue;
                VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
                if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) { chosen = p; found = true; break; }
            }
            if (!found) LOG("FG_GPU=%s: no hay GPU secundaria; se usa la predeterminada", reqRaw.c_str());
        } else {
            bool found = false;
            for (auto p : pds) {
                VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
                if (lowerAscii(pr.deviceName).find(req) != std::string::npos) { chosen = p; found = true; break; }
            }
            if (!found) LOG("FG_GPU=%s no coincide con ninguna GPU; se usa la predeterminada", reqRaw.c_str());
        }
    }
    isSecondary = (chosen != def);
    return chosen;
}

static int listGpus() {
    VkApplicationInfo ai{ VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "freegeneration", 0, nullptr, 0, VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ii{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &ai };
    VkInstance ins = VK_NULL_HANDLE;
    if (vkCreateInstance(&ii, nullptr, &ins) != VK_SUCCESS) { fprintf(stderr, "freegeneration: no se pudo inicializar Vulkan\n"); return 1; }
    uint32_t n = 0; vkEnumeratePhysicalDevices(ins, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n);
    if (n) vkEnumeratePhysicalDevices(ins, &n, pds.data());
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(pds[i], &pr);
        printf("%u: [%s] %s\n", i, gpuTypeLabel(pr.deviceType), pr.deviceName);
    }
    vkDestroyInstance(ins, nullptr);
    return 0;
}

static void initVulkan() {
    uint32_t exN = 0; vkEnumerateInstanceExtensionProperties(nullptr, &exN, nullptr);
    std::vector<VkExtensionProperties> exs(exN); vkEnumerateInstanceExtensionProperties(nullptr, &exN, exs.data());
    for (auto& e : exs) if (!strcmp(e.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) hasColorSpace = true;
    std::vector<const char*> ie = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME };
    if (hasColorSpace) ie.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
    VkApplicationInfo ai{ VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "freegeneration", 0, nullptr, 0, VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ii{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &ai, 0, nullptr, (uint32_t)ie.size(), ie.data() };
    VK(vkCreateInstance(&ii, nullptr, &inst));
    uint32_t n = 0; vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n); vkEnumeratePhysicalDevices(inst, &n, pds.data());
    if (!n) die("no hay GPU con Vulkan");
    bool isSecondary = false;
    pd = pickPhysicalDevice(pds, readGpuSetting(), isSecondary);
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> q(n); vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, q.data());
    const bool wantGraphics = (settings().scale == 4);
    fam = ~0u; // mejor una cola solo de cómputo: no espera a lo que dibuja el juego (salvo FG_Scale=4 que usa vkCmdBlitImage)
    if (wantGraphics) {
        for (uint32_t i = 0; i < n && fam == ~0u; i++)
            if ((q[i].queueFlags & (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT)) == (VK_QUEUE_COMPUTE_BIT | VK_QUEUE_GRAPHICS_BIT) &&
                vkGetPhysicalDeviceWaylandPresentationSupportKHR(pd, i, dpy)) fam = i;
    }
    for (VkQueueFlags avoid : { (VkQueueFlags)VK_QUEUE_GRAPHICS_BIT, (VkQueueFlags)0 })
        for (uint32_t i = 0; i < n && fam == ~0u; i++)
            if ((q[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && !(q[i].queueFlags & avoid) && vkGetPhysicalDeviceWaylandPresentationSupportKHR(pd, i, dpy)) fam = i;
    if (fam == ~0u) die("la GPU no puede calcular y mostrar en la misma cola");
    famHasGraphics = (q[fam].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    float one = 1; VkDeviceQueueCreateInfo qi{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, fam, 1, &one };
    const char* de[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
                         VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME };
    VkPhysicalDeviceFeatures feat{}; feat.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 have{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12, {} };
    VkPhysicalDeviceProperties prop; vkGetPhysicalDeviceProperties(pd, &prop);
    if (prop.apiVersion >= VK_API_VERSION_1_2) {
        VkPhysicalDeviceDriverProperties drv{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
        VkPhysicalDeviceProperties2 p2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &drv, {} };
        vkGetPhysicalDeviceProperties2(pd, &p2);
        mesaFifo = strstr(drv.driverInfo, "Mesa") && prop.driverVersion >= VK_MAKE_API_VERSION(0, 25, 0, 0);
    }
    gpuVendor = prop.vendorID; gpuDevice = prop.deviceID;
    if (prop.apiVersion >= VK_API_VERSION_1_2) vkGetPhysicalDeviceFeatures2(pd, &have);
    float16 = v12.shaderFloat16; v12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES }; v12.shaderFloat16 = VK_TRUE;
    LOG("GPU: %s (%s, FP16 %s%s)", prop.deviceName, gpuTypeLabel(prop.deviceType), float16 ? "sí" : "no", isSecondary ? ", Dual-GPU offload" : "");
    VkDeviceCreateInfo di{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, float16 ? &v12 : nullptr, 0, 1, &qi, 0, nullptr, 5, de, &feat };
    VK(vkCreateDevice(pd, &di, nullptr, &dev));
    f.load(dev, vkGetDeviceProcAddr);
    getFdProps = (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdPropertiesKHR");
    f.GetDeviceQueue(dev, fam, 0, &queue);
    VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam };
    VK(f.CreateCommandPool(dev, &pi, nullptr, &cmdPool));

    auto queryMods = [&](VkFormat fmt) {
        std::vector<uint64_t> out;
        VkDrmFormatModifierPropertiesListEXT ml{ VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT };
        VkFormatProperties2 fp{ VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &ml, {} };
        vkGetPhysicalDeviceFormatProperties2(pd, fmt, &fp);
        if (!ml.drmFormatModifierCount) return out;
        std::vector<VkDrmFormatModifierPropertiesEXT> ms(ml.drmFormatModifierCount); ml.pDrmFormatModifierProperties = ms.data();
        vkGetPhysicalDeviceFormatProperties2(pd, fmt, &fp);
        for (auto& m : ms) if (m.drmFormatModifierPlaneCount == 1 && (m.drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT)) out.push_back(m.drmFormatModifier);
        if (isSecondary) {
            // En Dual-GPU offload priorizar DRM_FORMAT_MOD_LINEAR (0) para evitar tiling propietario incompatible entre GPUs.
            auto it = std::find(out.begin(), out.end(), uint64_t(0));
            if (it != out.end() && it != out.begin()) { out.erase(it); out.insert(out.begin(), uint64_t(0)); }
        }
        return out;
    };
    modifiers = queryMods(FMT);
    if (modifiers.empty()) die("la GPU no puede importar capturas");
    if (hasColorSpace && colorMgr) {
        modifiers10 = queryMods(VK_FORMAT_A2B10G10R10_UNORM_PACK32);
        modifiers16 = queryMods(VK_FORMAT_R16G16B16A16_SFLOAT);
    }
}

// ---------------------------------------------------------------- generar y mostrar

static uint64_t modifier;
static std::unique_ptr<Interpolator> ip;
static std::unique_ptr<RcasPass> rcas;
static int outputsFor(const Settings& cfg) {
    return cfg.adaptive || cfg.smooth || cfg.video ? Interpolator::MAXM - 1 : cfg.mult - 1;
}
static std::unique_ptr<Escala> up; static uint32_t screenW, screenH, upW, upH; // píxeles de la capa y de la imagen agrandada
static AspectScaleLayout scaleLayout; // rectángulos calculados para FG_Scale + FG_Aspect
static bool integerScale; // FG_Scale=4 (entero, VK_FILTER_NEAREST sin shader extra)
static bool centerOnly;   // FG_Scale=4 con k < 2 en capa a pantalla completa: centrado 1x sobre negro sin emborronar
struct Slot { VkCommandBuffer c; VkFence done; };
static Slot slot[Interpolator::SLOTS];
struct Blit { VkCommandBuffer c; VkSemaphore acquired; VkFence done; uint64_t fps = 0; }; // fps: los que tiene pintados su trozo de «label»
static constexpr int RING = 8;
static Blit ring[RING]; static uint32_t turn;
static VkSwapchainKHR swap; static std::vector<VkImage> screen; static std::vector<VkSemaphore> ready;
struct Item { VkImage img; int64_t at, pts; bool real; float t = 1.0f; int mult = 1; double realGap = 0.0; double gpuMs = 0.0; };
static std::deque<Item> plan; // cuadros por mostrar, en orden
static fg_bench::Recorder bench;
static int64_t benchPollAt = 0;
static uint64_t frame; static int64_t lastPts, base; static PaceDt paceDt; static VideoCadenceDedup videoDedup;
static bool visible;

static int64_t vblank, period, lastAt; // último refresco conocido y su duración
static DeliveryCut delivery;
static DeliveryTrend trend;
static bool fifoOn; static QueueGuard queueGuard; // swap en cola, y quién la vacía
static LeadClock leads; // Extrapolación y Baja latencia
static int64_t lostAt; static bool lostReal;

// FG_SHOW_FPS: los fps que salen por la pantalla, arriba a la derecha. Un trozo del búfer por elemento de ring: así no se pinta sobre lo que la GPU está leyendo.
static FpsPanel panel;
static std::unique_ptr<contador::Overlay> counter;
static bool readSwap;
static int fpsKey = -1;
static int fpsNow; // 0: aún no se sabe
static struct { VkBuffer buf; VkDeviceMemory mem; uint8_t* map; VkDeviceSize each; uint32_t s, w, h; } label; // s: píxeles por punto de la letra


static void buildLabel() {
    for (auto& b : ring) b.fps = 0;
    label.s = std::clamp(screenH / 288, 1u, 8u); label.w = FpsPanel::Width * label.s; label.h = FpsPanel::Height * label.s;
    label.each = VkDeviceSize(label.w) * label.h * (curFmt == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4);
    VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, label.each * RING, VK_BUFFER_USAGE_TRANSFER_SRC_BIT };
    VK(vkCreateBuffer(dev, &bi, nullptr, &label.buf));
    VkMemoryRequirements r; vkGetBufferMemoryRequirements(dev, label.buf, &r);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memoryType(mp, r.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VK(vkAllocateMemory(dev, &ai, nullptr, &label.mem));
    VK(vkBindBufferMemory(dev, label.buf, label.mem, 0));
    VK(vkMapMemory(dev, label.mem, 0, VK_WHOLE_SIZE, 0, (void**)&label.map));
}
static void dropLabel() { vkDestroyBuffer(dev, label.buf, nullptr); vkFreeMemory(dev, label.mem, nullptr); label = {}; }

static void drawLabel(Blit& b, VkImage to) {
    const bool rec = bench.active();
    const uint64_t tag = panel.revision * 2 + rec;
    static uint64_t layoutTag;
    if (layoutTag != tag) { panel.layout(rec); layoutTag = tag; }
    const uint32_t edge = 2 * label.s;
    uint32_t scale = label.s;
    while (scale > 1 && panel.w * scale + edge > screenW) --scale;
    const uint32_t w = panel.w * scale, h = panel.h * scale;
    if (w + edge > screenW || h + edge > screenH || w > label.w || h > label.h) return;
    const VkDeviceSize at = (&b - ring) * label.each;
    if (b.fps != tag) {
        b.fps = tag;
        panel.paint(label.map + at, scale, curFmt == FMT ? FpsPanel::BGRA :
                    curFmt == VK_FORMAT_R16G16B16A16_SFLOAT ? FpsPanel::RGBA16 : FpsPanel::RGB10, curHdr);
    }
    barrier(f, b.c);
    VkBufferImageCopy c{ at, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { int32_t(screenW - w - edge), int32_t(edge), 0 }, { w, h, 1 } };
    vkCmdCopyBufferToImage(b.c, label.buf, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
}

static struct {
    int us[512], count;
    int gaps, omitted, replaced, timeouts; // intervalos largos, omisiones propias, imágenes reutilizadas, falta de imagen Vulkan
    int in, shown, lost; double sum, sum2, worst, lat, latMax, late, gpu, buf, comp; int nlat; int64_t t0, prev; uint32_t flags; } st;

static void updateCounter(double seconds) {
    panel.update(st.in / seconds,fpsNow);
    if (!counter) return;
    auto& a=counter->info;
    double n=std::max(1,st.in), m=std::max(1,st.nlat);
    a.processing=st.gpu/n; a.arrival=st.late/n; a.queue=st.buf/n;
    a.latency=st.lat/m; a.latencyMax=st.latMax; a.composer=st.comp/m;
    a.lost=st.lost; a.omitted=st.omitted; a.repeated=st.replaced;
    a.holes=st.gaps; a.timeouts=st.timeouts;
    a.hz=period ? 1e9/period : 0;
    a.direct=st.flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY;
    a.cfg=settings();
}

static void report(int64_t t) {
    if (!st.t0) st.t0 = t;
    if (t - st.t0 < 1000000000) return;
    double s = (t - st.t0) / 1e9, n = std::max(st.shown, 1), mean = st.sum / n;
    fpsNow = std::lround(st.shown / s);
    updateCounter(s);
    if (FILE* f = fopen(cache("fps.tmp").c_str(), "w")) { fprintf(f, "%d FPS\n", fpsNow); fclose(f); rename(cache("fps.tmp").c_str(), cache("fps").c_str()); } // lo enseña el menú
    // Una instantánea por segundo, ligada al proceso. Los tiempos son de
    // wp_presentation, no de la cola de envío. Enteros para cualquier locale.
    if (st.shown && period && s < 1.5) {
        const auto cfg = settings();
        if (FILE* f = fopen(cache("ritmo.tmp").c_str(), "w")) {
            fprintf(f, "{\"pid\":%d,\"stamp\":%lld,\"vendor\":%u,\"device\":%u,"
                       "\"hz\":%ld,\"input\":%ld,\"output\":%ld,\"latency\":%ld,\"mean\":%ld,"
                       "\"gaps\":%d,\"lost\":%d,\"omitted\":%d,\"timeouts\":%d,"
                       "\"mode\":[%u,%u,%d,%d,%d,%d,%d,%d,%d,%d],\"profile\":[%d,%ld,%ld,%ld],\"us\":[",
                    gamePid, (long long)now(), gpuVendor, gpuDevice, std::lround(1e9 / period),
                    std::lround(100 * st.in / s), std::lround(100 * st.shown / s),
                    st.nlat ? std::lround(1000 * st.lat / st.nlat) : -1L, std::lround(1000 * mean),
                    st.gaps, st.lost, st.omitted, st.timeouts,
                    W, H, curHdr, cfg.mult, cfg.adaptive, cfg.target, cfg.extrapolate, cfg.lowLatency, cfg.smooth, cfg.scale,
                    cfg.perf, std::lround(100 * flowScale), std::lround(100 * cfg.ui), std::lround(100 * cfg.sharpen));
            for (int i = 0; i < st.count; ++i) fprintf(f, "%s%d", i ? "," : "", st.us[i]);
            fputs("]}\n", f);
            if (fclose(f) == 0) rename(cache("ritmo.tmp").c_str(), cache("ritmo").c_str());
        }
    }
    if (const auto cfgLog = settings(); cfgLog.log) {
        const bool lead = !cfgLog.video && (cfgLog.extrapolate || (cfgLog.lowLatency && !cfgLog.smooth));
        LOG("%.1f -> %.1f fps en pantalla (%d descartados), intervalo %.2f +- %.2f ms, peor %.2f; captura -> pantalla %.1f ms, peor %.1f (llega %.1f, GPU %.1f, cola %.1f, KWin %.1f, entrega %.2f, %s %.2f)%s; huecos %d, omitidos %d, reemplazados %d, timeouts %d", st.in / s, st.shown / s, st.lost, mean,
        std::sqrt(std::max(0.0, st.sum2 / n - mean * mean)), st.worst, st.lat / std::max(st.nlat, 1), st.latMax,
        st.late / std::max(st.in, 1), st.gpu / std::max(st.in, 1), st.buf / std::max(st.in, 1), st.comp / std::max(st.nlat, 1), delivery.lane(), lead ? "corte" : "listo", lead ? 1 - leads.mid() : delivery.phase, st.flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY ? ", directo" : "",
        st.gaps, st.omitted, st.replaced, st.timeouts);
    }
    int64_t p = st.prev; st = {}; st.t0 = t; st.prev = p;
}
static void finishBench() {
    if (!bench.active()) return;
    const auto res = bench.stop();
    if (res.ok) {
        LOG("benchmark guardado: %s (%.1f -> %.1f fps, 1%% low %.1f, p99 %.2f ms, jitter %.2f ms)",
            res.txtPath.c_str(), res.summary.realFps, res.summary.outFps,
            res.summary.low1Fps, res.summary.p99Ms, res.summary.pacingJitterMs);
    } else {
        LOG("benchmark detenido sin muestras válidas o sin permiso de escritura");
    }
}

static void pollBenchTrigger(const Settings& cfg) {
    const int64_t tNow = now();
    if (tNow < benchPollAt) return;
    benchPollAt = tNow + 200'000'000;
    if (unlink(cache("fps-toggle").c_str()) == 0) panel.next();
    if (unlink(cache("bench-toggle").c_str()) != 0) return;
    if (bench.active()) {
        finishBench();
        return;
    }
    fg_bench::Meta meta{};
    meta.mode = portalMode ? "fuera_portal" : "fuera";
    meta.game = target ? target->title : "portal";
    meta.width = W;
    meta.height = H;
    meta.hz = period > 0 ? (1e9 / period) : 0.0;
    meta.mult = cfg.mult;
    meta.adaptive = cfg.adaptive;
    meta.targetFps = cfg.target;
    meta.smooth = cfg.smooth || cfg.video;
    meta.lowLatency = cfg.lowLatency && !cfg.video;
    meta.extrapolate = cfg.extrapolate && !cfg.video;
    meta.perf = cfg.perf;
    meta.flow = cfg.flow;
    meta.fp16 = float16;
    meta.hdr = curHdr > 0;
    bench.start(meta, tNow / 1e6);
    LOG("benchmark CSV iniciado («freegeneration bench» para detener)");
}

struct Sent { int64_t pts, at; bool isReal; float t; int mult; double realGap; double gpuMs; };
static void measure(const Item& it) { // KWin dice cuándo salió de verdad por la pantalla el próximo commit
    if (!presentation) return;
    static const wp_presentation_feedback_listener l = {
        [](auto...) {},
        [](void* d, struct wp_presentation_feedback* p, uint32_t hi, uint32_t lo, uint32_t ns, uint32_t refresh, uint32_t, uint32_t, uint32_t flags) {
            const Sent s = *(Sent*)d; delete (Sent*)d;
            const int64_t t = (int64_t(hi) << 32 | lo) * 1000000000 + ns, pts = s.pts;
            if (!period || std::abs(period - int64_t(refresh)) > period / 100) { trend = {}; queueGuard = {}; }
            vblank = t; period = refresh;
            double e = period ? double(t - s.at) / period : 0;
            if (fifoOn) e = queueGuard.shown(e, t);
            if (lostAt && period) leads.learn(double(t - lostAt) / period, lostReal); // el que KWin tiró habría salido con este: también dice dónde está el corte
            lostAt = 0; leads.learn(e, s.isReal); trend.observe(e);
            delivery.shown(t);
            double gMs = -1.0;
            if (counter && st.prev && t > st.prev) counter->info.present((t-st.prev)/1e6);
            if (st.prev && t > st.prev && t - st.prev < 200'000'000) {
                const double g = (t - st.prev) / 1e6;
                gMs = g;
                if (st.count < 512) st.us[st.count++] = int(std::lround(g * 1000));
                st.shown++; st.sum += g; st.sum2 += g * g; st.worst = std::max(st.worst, g);
                if (period && t - st.prev > period * 3 / 2) st.gaps++;
            }
            const double e2eMs = pts ? (t - pts) / 1e6 : 0.0;
            if (pts) { st.lat += e2eMs; st.comp += (t - s.at) / 1e6; st.latMax = std::max(st.latMax, e2eMs); st.nlat++; }
            if (bench.active()) bench.record(t / 1e6, gMs, s.isReal ? s.realGap : 0.0, s.gpuMs, s.isReal, s.t, s.mult, false, e2eMs);
            st.prev = t; st.flags = flags;
            wp_presentation_feedback_destroy(p); report(t);
        },
        [](void* d, struct wp_presentation_feedback* p) {
            const Sent s = *(Sent*)d; delete (Sent*)d;
            if (!lostAt) { lostAt = s.at; lostReal = s.isReal; }
            delivery.lost(s.at, now());
            st.lost++;
            if (bench.active()) bench.record(now() / 1e6, 0.0, s.isReal ? s.realGap : 0.0, s.gpuMs, s.isReal, s.t, s.mult, true, 0.0);
            wp_presentation_feedback_destroy(p);
        } };
    wp_presentation_feedback_add_listener(wp_presentation_feedback(presentation, surf), &l, new Sent{ it.real ? it.pts : 0, now(), it.real, it.t, it.mult, it.realGap, it.gpuMs });
}

// Todos los cuadros se entregan en el mismo punto del refresco: en cuanto suelen estar listos, pero lejos del corte de KWin.
static void aim(int64_t t) {
    if (!period) return;
    delivery.ready(double(t - vblank) / period);
}
// El punto de entrega más cercano.
static int64_t grid(int64_t at) {
    if (!period) return at;
    const double p = delivery.lane();
    return vblank + std::llround(double(at - vblank) / period - p) * period + int64_t(period * p);
}
static SlotClock slots;
static int64_t slotFor(int64_t ready, double dt) {
    return slots.next(ready, dt, vblank, period, leads.mid() + trend.reserve(), lastAt, leads.narrow());
}
// Un solo cuadro por refresco. Devuelve 0 si no cabe.
// El cuadro real (last) aguanta hasta 2 refrescos de espera antes de tirarse: un generado perdido apenas se nota, el real sí.
static int64_t snap(int64_t at, bool last = false) {
    if (!period) return at;
    int64_t a = grid(at);
    const int64_t minAt = lastAt + period * 3 / 4;
    if (a < minAt) a += int64_t(std::ceil(double(minAt - a) / period)) * period; // ceil evita que un cambio de fase deje a < minAt por redondeo a 0
    if (a - at > period * (last ? 2 : 3) / (last ? 1 : 2)) return 0;
    return lastAt = a;
}

// img nula: cuadro transparente, se ve el juego tal cual.
static void show(const Item& it) {
    Blit& b = ring[turn++ % RING];
    wait(b.done);
    uint32_t i; VkResult r = vkAcquireNextImageKHR(dev, swap, 100'000'000, b.acquired, VK_NULL_HANDLE, &i);
    if (r == VK_TIMEOUT) { turn--; st.timeouts++; return; }
    VK(r);
    begin(b.c);
    transition(f, b.c, screen[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (it.img) {
        VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        VkImageCopy c{ l, {}, l, {}, { W, H, 1 } };
        VkImage img = it.img;
        const auto display = settings();
        const float sharp = display.sharpen;
        if (up) {
            VK(up->record(b.c, it.img, it.real, ip->flowFwd(), ip->flowBwd(), ip->hudMask(), &img, sharp));
            if (scaleLayout.needsClear) {
                VkClearColorValue black{ { 0, 0, 0, 1 } }; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
                barrier(f, b.c);
            }
            c.srcOffset = { scaleLayout.srcX, scaleLayout.srcY, 0 };
            c.dstOffset = { scaleLayout.dstX, scaleLayout.dstY, 0 };
            c.extent = { scaleLayout.copyW, scaleLayout.copyH, 1 };
            f.CmdCopyImage(b.c, img, VK_IMAGE_LAYOUT_GENERAL, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        } else if (integerScale) {
            if (rcas && sharp > 0.01f) VK(rcas->record(b.c, img, sharp, &img));
            if (scaleLayout.needsClear) {
                VkClearColorValue black{ { 0, 0, 0, 1 } }; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
                barrier(f, b.c);
            }
            VkImageBlit bl{};
            bl.srcSubresource = l;
            bl.srcOffsets[0] = { scaleLayout.srcX, scaleLayout.srcY, 0 };
            bl.srcOffsets[1] = { scaleLayout.srcX + int32_t(scaleLayout.srcW), scaleLayout.srcY + int32_t(scaleLayout.srcH), 1 };
            bl.dstSubresource = l;
            bl.dstOffsets[0] = { scaleLayout.dstX, scaleLayout.dstY, 0 };
            bl.dstOffsets[1] = { scaleLayout.dstX + int32_t(scaleLayout.copyW), scaleLayout.dstY + int32_t(scaleLayout.copyH), 1 };
            vkCmdBlitImage(b.c, img, VK_IMAGE_LAYOUT_GENERAL, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_NEAREST);
        } else {
            if (rcas && sharp > 0.01f) VK(rcas->record(b.c, img, sharp, &img));
            if (centerOnly) {
                VkClearColorValue black{ { 0, 0, 0, 1 } }; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
                barrier(f, b.c);
                c.dstOffset = { int32_t(screenW - W) / 2, int32_t(screenH - H) / 2, 0 };
            }
            f.CmdCopyImage(b.c, img, VK_IMAGE_LAYOUT_GENERAL, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
        if ((fpsNow && panel.mode) || bench.active()) {
            // El escalado requiere la imagen ya compuesta, incluidas las bandas.
            VkImage source=readSwap ? screen[i] : img;
            if (!counter || (!readSwap && (up || integerScale || centerOnly)) ||
                !counter->record(b.c,mp,source,screen[i],panel,bench.active())) drawLabel(b,screen[i]);
        }
    } else {
        VkClearColorValue zero{}; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
    }
    transition(f, b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    submit(b.c, b.acquired, ready[i], b.done);
    setOpaque(it.img != VK_NULL_HANDLE);
    measure(it);
    if (!presentation && it.img && bench.active()) {
        bench.record(now() / 1e6, -1.0, it.real ? it.realGap : 0.0, it.gpuMs, it.real, it.t, it.mult, false, 0.0);
    }
    VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &ready[i], 1, &swap, &i, nullptr };
    VK(vkQueuePresentKHR(queue, &pi));
    if (!presentation && it.img) {
        // Sin wp_presentation solo conocemos envíos, nunca atribuirlos a KWin.
        const auto t = now();
        if (!st.t0) st.t0 = t;
        if (counter && st.prev) counter->info.present((t-st.prev)/1e6);
        st.prev=t;
        ++st.shown;
        if (t - st.t0 >= 1000000000) {
            const double secs = (t - st.t0) / 1e9;
            fpsNow=std::lround(st.shown/secs);
            updateCounter(secs);
            st = {};
            st.t0 = t;
        }
    }
    if (fpsKey >= 0 && visible != bool(it.img)) {
        char flag = it.img ? 1 : 0;
        send(fpsKey, &flag, 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    }
    visible = it.img;
}

static void hide() {
    unlink(cache("ritmo").c_str());
    st = {}; trend = {}; queueGuard = {}; lostAt = 0;
    plan.clear(); frame = 0; paceDt.reset(); videoDedup.reset(); lastAt = 0; fpsNow = 0;
    if (up) up->resetHistory();
    panel.clear();
    if (counter) counter->info.cursor=0;
    if (visible) { show({}); unlink(cache("fps").c_str()); }
}

static void tick() { // muestra lo que ya toca y programa lo siguiente
    while (!plan.empty()) {
        int64_t w = plan.front().at - now();
        if (w > 50000) { arm(showTimer, w); return; }
        Item it = plan.front(); plan.pop_front();
        if (fifoOn && queueGuard.skip(now(), it.real)) { st.omitted++; continue; }
        show(it);
    }
}

// Los blits y el cálculo comparten cola. Si ya toca mostrar un cuadro,
// encolarlo primero. Atender las siguientes entregas mientras trabaja la GPU.
static void submitShowing(VkCommandBuffer c, VkFence done) {
    if (!plan.empty() && plan.front().at <= now()) tick();
    submit(c, VK_NULL_HANDLE, VK_NULL_HANDLE, done);
    while (!plan.empty()) {
        const int64_t w = plan.front().at - now();
        if (w > 0) {
            const VkResult r = f.WaitForFences(dev, 1, &done, VK_TRUE, uint64_t(w));
            VK(r);
            if (r == VK_SUCCESS) return;
        }
        tick();
    }
    wait(done);
}

static void resetPortalView(bool dropOverlay) {
    if (dev) VK(f.DeviceWaitIdle(dev));
    plan.clear(); frame = 0; paceDt.reset(); videoDedup.reset(); lastAt = 0; visible = false; turn = 0;
    setOpaque(false); swapAlpha = false;
    for (auto s : ready) f.DestroySemaphore(dev, s, nullptr);
    ready.clear(); screen.clear();
    if (swap) { vkDestroySwapchainKHR(dev, swap, nullptr); swap = VK_NULL_HANDLE; }
    if (vkSurf) { vkDestroySurfaceKHR(inst, vkSurf, nullptr); vkSurf = VK_NULL_HANDLE; }
    for (auto& s : slot) {
        if (s.c) vkFreeCommandBuffers(dev, cmdPool, 1, &s.c);
        if (s.done) f.DestroyFence(dev, s.done, nullptr);
        s = {};
    }
    for (auto& b : ring) {
        if (b.c) vkFreeCommandBuffers(dev, cmdPool, 1, &b.c);
        if (b.acquired) f.DestroySemaphore(dev, b.acquired, nullptr);
        if (b.done) f.DestroyFence(dev, b.done, nullptr);
        b = {};
    }
    counter.reset();
    if (label.buf) dropLabel();
    rcas.reset(); up.reset(); ip.reset();
    scaleLayout = {};
    integerScale = false; centerOnly = false;
    applyTearing(false);
    if (dropOverlay) destroyOverlay();
    restarting = false;
}

static bool lowLatUsed; // FG_LOW_LATENCY con el que se creó swap
static void build() {
    if (portalMode && !surf) makePortalOverlay();
    VkWaylandSurfaceCreateInfoKHR wi{ VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR, nullptr, 0, dpy, surf };
    VK(vkCreateWaylandSurfaceKHR(inst, &wi, nullptr, &vkSurf));
    VkBool32 ok; vkGetPhysicalDeviceSurfaceSupportKHR(pd, fam, vkSurf, &ok);
    VkSurfaceCapabilitiesKHR caps; VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, vkSurf, &caps));
    if (curHdr) {
        uint32_t sfN = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(pd, vkSurf, &sfN, nullptr);
        std::vector<VkSurfaceFormatKHR> sfs(sfN); vkGetPhysicalDeviceSurfaceFormatsKHR(pd, vkSurf, &sfN, sfs.data());
        bool matched = false;
        for (auto& sf : sfs) if (sf.format == curFmt && sf.colorSpace == curColorSpace) { matched = true; break; }
        if (!matched) { curColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; curHdr = 0; }
    }
    const Settings cfg = settings();
    lowLatUsed = cfg.lowLatency && !cfg.video;
    ip.reset(new Interpolator);
    VK(ip->init(f, dev, mp, curFmt, W, H, flowScale = cfg.flow, {}, curHdr, float16, outputsFor(cfg)));
    for (auto& s : slot) s = { newCmd(), newFence() };
    for (auto& b : ring) b = { newCmd(), newSem(), newFence() };
    screenW = W; screenH = H; upW = W; upH = H;
    scaleLayout = {};
    integerScale = false; centerOnly = false;
    if (scaleUsed && home) {
        // Resolución física real del monitor (rotada si procede); si falta, se estima desde el tamaño lógico de la ventana.
        const int outW = (home->rot & 1) ? home->physH : home->physW, outH = (home->rot & 1) ? home->physW : home->physH;
        const double fbSx = homeW > 0 ? double(capW ? capW : W) / double(homeW) : 1.0;
        const double fbSy = homeH > 0 ? double(capH ? capH : H) / double(homeH) : 1.0;
        const uint32_t tgtW = outW > 0 && home->w > 0 ? uint32_t(std::lround(outW * (layerW / (double)home->w))) : uint32_t(std::lround(layerW * fbSx));
        const uint32_t tgtH = outH > 0 && home->hh > 0 ? uint32_t(std::lround(outH * (layerH / (double)home->hh))) : uint32_t(std::lround(layerH * fbSy));
        const char* aspectName = aspectUsed == 1 ? ", llenar" : aspectUsed == 2 ? ", estirar" : "";
        if (scaleUsed == 4) {
            const uint32_t scW = std::max(W, tgtW), scH = std::max(H, tgtH);
            const auto lay = computeAspectScale(W, H, scW, scH, aspectUsed, true);
            const bool canScaleInt = (aspectUsed == 0)
                ? (lay.k >= 2)
                : (std::max(scW / double(W), scH / double(H)) > 1.01);
            if (canScaleInt) {
                VkFormatProperties fmtProps{};
                vkGetPhysicalDeviceFormatProperties(pd, curFmt, &fmtProps);
                const bool canBlit = famHasGraphics &&
                    (fmtProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) &&
                    (fmtProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
                screenW = scW; screenH = scH;
                if (canBlit) {
                    scaleLayout = lay;
                    upW = lay.upW; upH = lay.upH;
                    integerScale = true;
                    if (aspectUsed == 0)
                        LOG("agranda %ux%u a %ux%u (%dx entero, centrado en %ux%u)%s", W, H, upW, upH, lay.k, screenW, screenH,
                            curHdr == 1 ? ", HDR10" : curHdr == 2 ? ", scRGB" : "");
                    else
                        LOG("agranda %ux%u a %ux%u (entero nearest%s, pantalla %ux%u)%s", W, H, upW, upH, aspectName, screenW, screenH,
                            curHdr == 1 ? ", HDR10" : curHdr == 2 ? ", scRGB" : "");
                } else {
                    LOG("FG_Scale=entero: la cola/formato actual no admite blit nearest; se usa «rapido» (FSR 1)");
                    scaleLayout = computeAspectScale(W, H, scW, scH, aspectUsed, false);
                    upW = scaleLayout.upW; upH = scaleLayout.upH;
                    up.reset(new Escala);
                    VK(up->init(f, dev, mp, curFmt, 1, W, H, upW, upH, ip->lumaW(), ip->lumaH(), curHdr, float16));
                }
            } else {
                if (scaled && (tgtW > W || tgtH > H)) {
                    screenW = scW; screenH = scH;
                    upW = W; upH = H;
                    centerOnly = true;
                }
                LOG("FG_Scale=entero: %ux%u en %ux%u no llega a 2x entero; queda a 1x sin emborronar", W, H, tgtW, tgtH);
            }
        } else {
            const double fit = aspectUsed == 0
                ? std::min(tgtW / (double)W, tgtH / (double)H)
                : std::max(tgtW / (double)W, tgtH / (double)H);
            if (fit > 1.01) {
                screenW = std::max(W, tgtW); screenH = std::max(H, tgtH);
                scaleLayout = computeAspectScale(W, H, screenW, screenH, aspectUsed, false);
                upW = scaleLayout.upW; upH = scaleLayout.upH;
                int upMode = scaleUsed;
                const double scaleGain = std::max(upW / (double)W, upH / (double)H);
                if ((upMode == 2 || upMode == 3) && (!float16 || scaleGain <= 1.2)) {
                    LOG("FG_Scale: va con «rapido», %s", float16 ? "agranda menos de 1,2 veces" : "la GPU no admite FP16");
                    upMode = 1;
                }
                up.reset(new Escala);
                VK(up->init(f, dev, mp, curFmt, upMode, W, H, upW, upH, ip->lumaW(), ip->lumaH(), curHdr, float16));
                const char* modeName = upMode == 5 ? "anime (2D/cel)"
                    : upMode == 3 ? "híbrido (FGNet+FGTemp)"
                    : upMode == 2 ? "calidad (FGNet)"
                    : "rápido (FSR 1)";
                LOG("agranda %ux%u a %ux%u, %s%s%s", W, H, upW, upH, modeName, aspectName, curHdr == 1 ? ", HDR10" : curHdr == 2 ? ", scRGB" : "");
            } else LOG("FG_Scale: el juego ya llena la pantalla, no hay nada que agrandar. Póngalo en una ventana sin bordes y más pequeña");
        }
    }
    buildLabel();
    if (!up || !up->includesRcas()) {
        rcas.reset(new RcasPass);
        rcas->configure(f, dev, mp, curFmt, up ? upW : W, up ? upH : H, curHdr);
    }
    begin(slot[0].c); ip->prepare(slot[0].c); if (up) up->prepare(slot[0].c); submit(slot[0].c, VK_NULL_HANDLE, VK_NULL_HANDLE, slot[0].done); wait(slot[0].done);

    uint32_t pmN = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(pd, vkSurf, &pmN, nullptr);
    std::vector<VkPresentModeKHR> pms(pmN); vkGetPhysicalDeviceSurfacePresentModesKHR(pd, vkSurf, &pmN, pms.data());
    const bool hasImmediate = std::find(pms.begin(), pms.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != pms.end();
    const bool hasMailbox = std::find(pms.begin(), pms.end(), VK_PRESENT_MODE_MAILBOX_KHR) != pms.end();
    VkSwapchainCreateInfoKHR ci{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    ci.surface = vkSurf;
    // En cola, KWin enseña todos los cuadros, uno por refresco; con MAILBOX o IMMEDIATE, dos que caen en la misma composición se pisan y se pierde uno.
    // En KWin, IMMEDIATE no rasga aquí (solo deja a la ventana activa, que es el juego), así que no se pierde nada. Por portal la ventana es nuestra y sí puede.
    fifoOn = hasFifo && mesaFifo && presentation && !(portalMode && lowLatUsed && hasImmediate);
    ci.presentMode = fifoOn ? VK_PRESENT_MODE_FIFO_KHR : (lowLatUsed && hasImmediate) ? VK_PRESENT_MODE_IMMEDIATE_KHR : (hasMailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR);
    // En baja latencia pedimos doble búfer si el driver/compositor lo admite (caps.minImageCount <= 2) para evitar imágenes extra en cola.
    ci.minImageCount = std::max(caps.minImageCount, fifoOn ? 6u : lowLatUsed ? 2u : ((cfg.mult >= 4 || cfg.adaptive) ? 6u : 4u));
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = curFmt; ci.imageColorSpace = curColorSpace;
    ci.imageExtent = { screenW, screenH }; ci.imageArrayLayers = 1; ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT; ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    readSwap = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && (up || integerScale || centerOnly);
    if (readSwap) ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    counter=std::make_unique<contador::Overlay>();
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(pd,&props);
    counter->configure(f,dev,mp,props,curFmt,screenW,screenH,curHdr,float16);
    auto& metrics=counter->info;
    metrics.width=W; metrics.height=H; metrics.feedback=presentation!=nullptr;
    metrics.memory=ip->bytes()/1048576.; metrics.scaler=integerScale ? 4 : up ? up->mode() : 0;
    const bool preMul = caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    swapAlpha = preMul; opaqueSet = false;
    ci.compositeAlpha = preMul ? VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; // mantiene alfa para hide(); setOpaque() declara opacidad al pintar
    ci.clipped = VK_TRUE;
    // Si Vulkan usa IMMEDIATE, Mesa WSI ya gestiona wp_tearing_control_v1 sobre esta wl_surface (duplicarlo daría tearing_control_exists).
    // Si no hay IMMEDIATE pero el compositor expone wp_tearing_control_manager_v1, aplicamos el hint ASYNC manualmente.
    applyTearing(lowLatUsed && !fifoOn && ci.presentMode != VK_PRESENT_MODE_IMMEDIATE_KHR);
    VK(vkCreateSwapchainKHR(dev, &ci, nullptr, &swap));
    uint32_t n = 0; vkGetSwapchainImagesKHR(dev, swap, &n, nullptr);
    screen.resize(n); vkGetSwapchainImagesKHR(dev, swap, &n, screen.data());
    for (uint32_t i = 0; i < n; i++) ready.push_back(newSem());
    LOG("activo en «%s», %ux%u, x%d%s%s%s%s%s (%u imgs)", target ? target->title.c_str() : "portal", W, H, cfg.mult,
        curHdr == 1 ? ", HDR10" : curHdr == 2 ? ", scRGB" : "",
        cfg.video ? ", video" : "",
        cursorScaleUsed ? ", cursor escalado" : "",
        lowLatUsed ? (ci.presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR ? ", baja latencia (IMMEDIATE)" : ", baja latencia") : "",
        fifoOn ? ", en cola (FIFO)" : "", n);
}

// Cambió de tamaño o de pantalla: empezar de cero cuando se quede quieta.
static void restart() { hide(); arm(restartTimer, 300'000'000); }

static void targetChanged() {
    if (!surf || !target) return;
    if (target->w != homeW || target->hh != homeH || target->cw != homeCW || target->ch != homeCH || outputOf(*target) != home) { restart(); return; }
    place(); wl_surface_commit(surf);
    if (!inFront(*target) && swap) hide();
}

// ---------------------------------------------------------------- captura

static pw_stream* stream;
struct Import { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; };

static VkImage import(pw_buffer* b) { // la primera vez que llega cada búfer
    auto im = (Import*)b->user_data;
    if (im->img) return im->img;
    const spa_data& d = b->buffer->datas[0];
    VkSubresourceLayout pl{ d.chunk->offset, 0, (VkDeviceSize)d.chunk->stride, 0, 0 };
    VkImageDrmFormatModifierExplicitCreateInfoEXT mi{ VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_EXPLICIT_CREATE_INFO_EXT, nullptr, modifier, 1, &pl };
    VkExternalMemoryImageCreateInfo ei{ VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, &mi, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT };
    VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ei };
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = curFmt; ci.extent = { capW, capH, 1 }; ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT; ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VK(f.CreateImage(dev, &ci, nullptr, &im->img));
    int fd = fcntl(d.fd, F_DUPFD_CLOEXEC, 0); // Vulkan se queda con esta copia
    VkMemoryFdPropertiesKHR fp{ VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR };
    VK(getFdProps(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd, &fp));
    VkMemoryRequirements r; f.GetImageMemoryRequirements(dev, im->img, &r);
    VkMemoryDedicatedAllocateInfo de{ VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, im->img, VK_NULL_HANDLE };
    VkImportMemoryFdInfoKHR ii{ VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, &de, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, fd };
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &ii, r.size, memoryType(mp, r.memoryTypeBits & fp.memoryTypeBits, 0) };
    VK(f.AllocateMemory(dev, &ai, nullptr, &im->mem));
    VK(f.BindImageMemory(dev, im->img, im->mem, 0));
    return im->img;
}

static void onFrame(pw_buffer* b) {
    Settings cfg = settings();
    panel.sync(cfg.showFps);
    pollBenchTrigger(cfg);
    if (restarting || capW < 64 || capH < 64) return;
    auto cm = (spa_meta_region*)spa_buffer_find_meta_data(b->buffer, SPA_META_VideoCrop, sizeof(spa_meta_region));
    const bool hasMeta = cm && spa_meta_region_is_valid(cm);
    const bool hasWinCli = !portalMode && target && target->hasClient;
    const double monScale = home ? outputScale(home) : 0.0;
    const CropRect nextCrop = computeClientCrop(
        capW, capH,
        hasMeta, hasMeta ? cm->region.position.x : 0, hasMeta ? cm->region.position.y : 0,
        hasMeta ? cm->region.size.width : 0u, hasMeta ? cm->region.size.height : 0u,
        hasWinCli, hasWinCli ? target->x : 0, hasWinCli ? target->y : 0, hasWinCli ? target->w : 0, hasWinCli ? target->hh : 0,
        hasWinCli ? target->cx : 0, hasWinCli ? target->cy : 0, hasWinCli ? target->cw : 0, hasWinCli ? target->ch : 0,
        cfg.cropTop, monScale);
    if (!ip) {
        crop = nextCrop;
        W = crop.w; H = crop.h;
        cropTopUsed = cfg.cropTop;
        if (W < 64 || H < 64) die("ventana demasiado pequeña");
        if (!portalMode) syncOverlayForCrop();
        if (crop.x != 0 || crop.y != 0 || crop.w != capW || crop.h != capH) {
            const bool metaCropped = hasMeta && (cm->region.position.x > 0 || cm->region.position.y > 0 ||
                cm->region.size.width < capW || cm->region.size.height < capH);
            const char* src = cfg.cropTop > 0 ? "FG_CROP_TOP"
                : (metaCropped ? ((nextCrop.w < cm->region.size.width || nextCrop.h < cm->region.size.height) ? "VideoCrop+client_geometry" : "VideoCrop") : "client_geometry");
            LOG("recorte cliente: %ux%u -> %ux%u (+%d,+%d, %s)", capW, capH, W, H, crop.x, crop.y, src);
        }
        build();
    } else {
        const bool wantLowLat = cfg.lowLatency && !cfg.video;
        const bool wantCursor = (cfg.scale > 0 && cfg.cursorScale);
        // En KWin, cambiar el modo de cursor embebido requiere reiniciar la captura vía execl (seguro, sin bucle).
        // En XDG Desktop Portal, cursor_mode se fija al crear la sesión SelectSources: no disparamos restart() para no
        // entrar en bucle ni reabrir el diálogo del portal; solo avisamos una vez en el log.
        if (portalMode && wantCursor != cursorScaleUsed && !cursorChangeNoted) {
            cursorChangeNoted = true;
            LOG("FG_CURSOR_SCALE: en XDG Desktop Portal cambiar el cursor embebido requiere reiniciar la sesión de captura");
        }
        if (outputsFor(cfg) > ip->outputs() || cfg.flow != flowScale || cfg.scale != scaleUsed ||
            cfg.aspect != aspectUsed || wantLowLat != lowLatUsed || cfg.cropTop != cropTopUsed ||
            (!portalMode && wantCursor != cursorScaleUsed) ||
            nextCrop.w != W || nextCrop.h != H) {
            restarting = true; restart(); return;
        }
        crop = nextCrop;
    }
    auto h = (spa_meta_header*)spa_buffer_find_meta_data(b->buffer, SPA_META_Header, sizeof(spa_meta_header));
    const int64_t pts = h && h->pts > 0 ? h->pts : now();
    const double gap = double(pts - lastPts);
    const double maxGap = cfg.video ? 2.5e8 : 1e8; // en vídeo/anime aguanta pausas cortas y cadencias de 12 fps (hasta 250 ms)
    const bool steady = frame && gap > 0 && gap < maxGap; // tras un parón real no se interpola
    lastPts = pts;
    static bool wasVideo = false;
    if (!cfg.video && wasVideo) videoDedup.reset();
    wasVideo = cfg.video;
    if (!steady) videoDedup.reset();
    static FrameMean mean; static int chosen = 1;
    const double goal = cfg.target ? 1e9 / cfg.target : period; // ns por cuadro; aún sin saber los Hz, manda FG_Multiplier
    const bool fill = cfg.adaptive == 2 && goal > 0;
    if (!cfg.video || !steady) {
        if (steady) mean.add(gap); else mean = {};
        if (steady) chosen = fill ? 1 + fillGaps(mean.value / goal, chosen > 1) : cfg.adaptive && goal > 0 ? adaptiveMultiplier(mean.value / goal, chosen) : cfg.mult;
    }
    cfg.perf = cfg.perf || mean.performance(cfg.balance, double(W) * H, mean.value / 1e6, chosen);
    const int s = frame++ % Interpolator::SLOTS;
    st.in++;
    if (frame > 1) panel.sample(gap / 1e6);
    // Si el juego pasa de lento a rápido aún puede quedar en cola algo de este hueco, que se va a reescribir.
    auto mine = [&](const Item& i) { bool m = i.img == ip->real(s); for (int k = 1; k <= ip->outputs(); k++) m |= i.img == ip->generated(s, k); return m; };
    const size_t beforePlan = plan.size();
    plan.erase(std::remove_if(plan.begin(), plan.end(), mine), plan.end());

    const int64_t t0 = now(); st.late += (t0 - pts) / 1e6;
    // Si se borraron cuadros futuros de este hueco, lastAt no puede quedar apuntando a un cuadro que ya no existe en plan.
    if (plan.size() != beforePlan) {
        st.replaced += int(beforePlan - plan.size());
        lastAt = plan.empty() ? std::min(lastAt, t0) : plan.back().at;
    }
    pollfd p{ (int)b->buffer->datas[0].fd, POLLIN, 0 }; poll(&p, 1, 100); // KWin puede no haber terminado de dibujarlo
    VkImage src = import(b);
    VkCommandBuffer c = slot[s].c;
    begin(c);
    VkImageMemoryBarrier in{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                             VK_QUEUE_FAMILY_FOREIGN_EXT, fam, src, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);
    VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    VkImageCopy r{ l, { crop.x, crop.y, 0 }, l, {}, { W, H, 1 } };
    f.CmdCopyImage(c, src, VK_IMAGE_LAYOUT_GENERAL, ip->real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    std::swap(in.srcQueueFamilyIndex, in.dstQueueFamilyIndex); in.srcAccessMask = in.dstAccessMask = 0; // y se le devuelve a KWin
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);

    static const int64_t birth = pts; static Smoother flow; static FractionalPacer fracFlow; static FillClock fillClock; static double lat; Smoother::Out o[Smoother::MAX]; int n = 0;
    static int64_t previousPeriod;
    static bool wasExtrap;
    static int previousM;

    // Deduplicación automática de cuadros repetidos: se activa SOLO con FG_VIDEO=1 (anime 12->24 fps 2:2, pulldown 3:2).
    // Con FG_VIDEO=0 el camino de juegos permanece 100 % idéntico.
    if (cfg.video && steady) {
        ip->recordFlow(c, s, true, cfg.perf, 2 * cfg.ui);
        submitShowing(c, slot[s].done);
        const int cutSig = ip->cutSignal(s); // slot[s].done ya señalado: cero stalls
        if (cutSig == 1) videoDedup.reset(); // corte real de escena
        const auto dedup = videoDedup.feed(cutSig == 3, gap);
        if (dedup.skip) {
            // Cuadro duplicado exacto: evita resetear Smoother y evita emitir un cuadro congelado; acumula el intervalo real A -> B.
            st.gpu += (now() - t0) / 1e6;
            tick();
            return;
        }
        const double effGap = dedup.effectiveDt;
        mean.add(effGap);
        chosen = fill ? 1 + fillGaps(mean.value / goal, chosen > 1)
                      : cfg.adaptive && goal > 0 ? adaptiveMultiplier(mean.value / goal, chosen)
                      : cfg.mult;
        const int Mv = chosen;
        if (Mv == 1) paceDt.reset();
        else paceDt.add(effGap, 0.30, 2.25, 0.08);
        const double realGapMs = effGap / 1e6;
        slots = {}; trend = {};
        previousPeriod = period; wasExtrap = false; previousM = Mv;
        fracFlow.reset();
        if (Mv > 1) {
            if (flow.live && flow.next) flow.next = (grid(birth + int64_t(flow.next * 1e6)) - birth) / 1e6;
            n = flow.plan((pts - birth) / 1e6, lat, Mv, period / 1e6, o, fill ? std::max(goal, double(period)) / 1e6 : 0);
            float tArr[Smoother::MAX]; int made = 0;
            for (int k = 0; k < n; k++) if (o[k].t < 1) tArr[made++] = o[k].t;
            if (made > 0) {
                begin(c);
                ip->recordGen(c, s, 0, made, tArr, cfg.perf);
                submitShowing(c, slot[s].done);
            }
            const int64_t t = now(); const double frameGpuMs = (t - t0) / 1e6; st.gpu += frameGpuMs;
            aim(t);
            lat += ((t - pts) / 1e6 - lat) * (lat == 0 ? 1 : (t - pts) / 1e6 > lat ? 0.3 : 0.05);
            for (int k = 0, genIdx = 0; k < n; k++) {
                const bool real = o[k].t == 1;
                plan.push_back({ real ? ip->real(s) : ip->generated(s, ++genIdx), lastAt = birth + int64_t(o[k].at * 1e6), pts, real, o[k].t, n, real ? realGapMs : 0.0, frameGpuMs });
            }
            base = t;
            st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
            tick();
            return;
        }
        if (frame <= 1 || effGap > 2.5e8) flow.live = false;
        const int64_t t = now(); const double frameGpuMs = (t - t0) / 1e6; st.gpu += frameGpuMs;
        aim(t);
        lat += ((t - pts) / 1e6 - lat) * (lat == 0 ? 1 : (t - pts) / 1e6 > lat ? 0.3 : 0.05);
        base = t;
        plan.push_back({ ip->real(s), base, pts, true, 1.0f, 1, realGapMs, frameGpuMs });
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }

    const int M = steady ? chosen : 1;
    // Las capturas llegan a saltos (KWin las hace al ritmo de la pantalla): el reparto sigue la duración media y solo se atrasa si no hay otra.
    // En modo vídeo/anime (FG_VIDEO=1) toleramos más variación (pulldown 3:2, cadencias 12->24 fps de navegador/mpv).
    if (M == 1) paceDt.reset();
    const double dt = M == 1 ? 0
        : (cfg.video ? paceDt.add(gap, 0.30, 2.25, 0.08) : paceDt.add(gap, 0.4, 1.75, 0.1));
    // Entre dos imágenes van refrescos enteros, y cada generado se calcula para el instante en que se verá: a 60 fps x2 en 180 Hz son 1 y 2 refrescos, y toca a 2/3 del camino.
    const double step = M == 1 ? 0 : period ? std::max(1.0, std::floor(dt / M / period + 0.05)) * period : dt / M;
    const bool extrap = !cfg.video && cfg.extrapolate && !fill && M > 1;
    const bool fracLowLat = !cfg.video && !extrap && fill && cfg.lowLatency && !cfg.smooth && M > 1 && dt > 0;
    const bool fillLow = fracLowLat && period && goal < period * 1.02 && fillClock.fits(mean.value / period);
    int64_t fillAt[Smoother::MAX]; float fillT[Smoother::MAX];
    const bool smooth = !extrap && !fracLowLat && (cfg.video || cfg.smooth || fill) && M > 1;
    const bool lowLat = !cfg.video && !extrap && !smooth && !fracLowLat && cfg.lowLatency && M > 1 && dt > 0;
    const double llStep = !lowLat ? step : period ? std::max(1.0, std::round(step * 0.65 / period)) * period : step * 0.65; // separación entre cuadros en pantalla
    const double realGapMs = steady ? (gap / 1e6) : 0.0;
    // No arrastrar la fase al recuperar el foco o al cambiar de modo/pantalla.
    if (!steady || !period || std::abs(period - previousPeriod) > period / 100 ||
        (M != previousM && (!cfg.adaptive || previousM <= 1 || M <= 1)) ||
        extrap != wasExtrap || (!extrap && !lowLat && !fracLowLat)) { slots = {}; trend = {}; }
    previousPeriod = period; wasExtrap = extrap; previousM = M;
    if (!fracLowLat || fillLow) fracFlow.reset();
    if (extrap) {
        // Extrapolación: termina la copia primero, muestra el cuadro real cuanto antes (k = 0, t = 1.0f) y programa M-1 extrapolados (t > 1) después.
        // Cada cuadro tiene su refresco (slotFor): sin eso, el que cae junto al corte de KWin unas veces entra y otras no, y KWin tira uno de cada par.
        flow.live = false;
        submitShowing(c, slot[s].done);
        const int64_t tCopy = now();
        aim(tCopy);
        const int64_t safe = period ? slotFor(tCopy, dt) : tCopy, shown = std::max(tCopy, safe);
        const bool direct = shown <= tCopy;
        // El real puede llegar antes del refresco del último generado: ese aún sale; los que pisarían su refresco, no.
        while (!plan.empty() && (direct || plan.back().at > shown - period / 2)) { plan.pop_back(); st.omitted++; }
        if (direct) show({ ip->real(s), shown, pts, true, 1.0f, M, realGapMs, 0.0 });
        else plan.push_back({ ip->real(s), shown, pts, true, 1.0f, M, realGapMs, 0.0 });
        float tEx[Smoother::MAX];
        for (int k = 1; k < M; k++) tEx[k - 1] = 1.0f + float(k) / M;
        begin(c);
        ip->record(c, s, M - 1, tEx, cfg.perf, 2 * cfg.ui);
        submitShowing(c, slot[s].done);
        const int64_t t = now(); const double frameGpuMs = (t - t0) / 1e6; st.gpu += frameGpuMs;
        lat += ((t - pts) / 1e6 - lat) * (lat == 0 ? 1 : (t - pts) / 1e6 > lat ? 0.3 : 0.05);
        // Refrescos enteros desde el punto seguro de su real, no desde el real: si este salió pegado al corte, el generado también caería ahí.
        for (int k = 1; k < M; k++) plan.push_back({ ip->generated(s, k), safe + int64_t(step * k), pts, false, tEx[k - 1], M, 0.0, frameGpuMs });
        base = safe; lastAt = plan.back().at;
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }
    const double genStepRatio = M > 1 ? std::min(llStep / dt, 1.0 / M) : 0.0;
    if (fillLow) {
        flow.live = false;
        // El reparto se decide antes de calcular, con lo que suele tardar en estar lista la imagen.
        n = fillClock.plan(std::max(t0, pts + int64_t(lat * 1e6)), vblank, period, leads.mid() + trend.reserve(), lastAt, 2, fillAt, fillT);
        ip->record(c, s, std::max(n - 1, 0), fillT, cfg.perf, 2 * cfg.ui);
    } else if (fracLowLat) {
        flow.live = false;
        n = fracFlow.plan(dt / 1e6, std::max(goal, double(period)) / 1e6, period / 1e6, o, ip->outputs());
        float t[Smoother::MAX]; int made = 0; for (int k = 0; k < n; k++) if (o[k].t < 1) t[made++] = o[k].t;
        ip->record(c, s, made, t, cfg.perf, 2 * cfg.ui);
    } else if (smooth) {
        if (flow.live && flow.next) flow.next = (grid(birth + int64_t(flow.next * 1e6)) - birth) / 1e6;
        n = flow.plan((pts - birth) / 1e6, lat, M, period / 1e6, o, fill ? std::max(goal, double(period)) / 1e6 : 0);
        float t[Smoother::MAX]; int made = 0; for (int k = 0; k < n; k++) if (o[k].t < 1) t[made++] = o[k].t;
        ip->record(c, s, made, t, cfg.perf, 2 * cfg.ui);
    } else {
        // En vídeo/anime evitar resetear flow.live por cuadros repetidos cortos o cadencia 12->24 fps mientras no haya pausa real (> 250 ms).
        if (!cfg.video || frame <= 1 || gap > 2.5e8) flow.live = false;
        // En baja latencia llStep acerca los generados al real (0,65 del reparto, a refrescos enteros) y calcula cada t para su instante real en pantalla.
        ip->record(c, s, M, cfg.perf, 2 * cfg.ui, genStepRatio);
    }
    submitShowing(c, slot[s].done);
    const int64_t t = now(); const double frameGpuMs = (t - t0) / 1e6; st.gpu += frameGpuMs;
    aim(t);
    // Rellenando, solo cuenta lo que tardan los que generan: una copia suelta es más rápida y haría llegar tarde al generado siguiente.
    if (!fillLow || n > 1 || lat == 0) lat += ((t - pts) / 1e6 - lat) * (lat == 0 ? 1 : (t - pts) / 1e6 > lat ? 0.3 : 0.05);
    if (fillLow) {
        if (!n) st.omitted++;
        for (int k = 0; k < n; k++) {
            const bool real = k + 1 == n;
            if (!real && fillAt[k] + period / 2 < t) { st.omitted++; continue; } // su refresco ya pasó
            plan.push_back({ real ? ip->real(s) : ip->generated(s, k + 1), lastAt = fillAt[k], pts, real, fillT[k], n, real ? realGapMs : 0.0, frameGpuMs });
        }
        base = t;
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }
    if (fracLowLat) {
        // Rellenar + Baja latencia: acumulador de fase fraccional sin la reserva +0,3*dt de Smoother, alineado al punto seguro de KWin.
        const int64_t safe = period ? slotFor(t, dt) : t;
        const int64_t gapMin = period ? period : std::max<int64_t>(1, int64_t(std::max(goal, double(period))));
        for (int k = 0, made = 0; k < n; k++) {
            const bool real = o[k].t == 1.0f;
            const int curG = real ? 0 : ++made;
            int64_t at = safe + int64_t(o[k].at * 1e6);
            if (at < lastAt + gapMin / 2) {
                if (!real) { st.omitted++; continue; }
                at = lastAt + gapMin;
            }
            if (at > t + int64_t(o[k].at * 1e6) + 2 * gapMin) { st.omitted++; continue; }
            plan.push_back({ real ? ip->real(s) : ip->generated(s, curG), lastAt = at, pts, real, o[k].t, n, real ? realGapMs : 0.0, frameGpuMs });
        }
        base = t;
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }
    if (smooth) {
        for (int k = 0, made = 0; k < n; k++) {
            const bool real = o[k].t == 1;
            plan.push_back({ real ? ip->real(s) : ip->generated(s, ++made), lastAt = birth + int64_t(o[k].at * 1e6), pts, real, o[k].t, n, real ? realGapMs : 0.0, frameGpuMs });
        }
        base = t;
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }
    if (lowLat) {
        // Baja latencia: el primero en cuanto está listo, en el punto seguro de su refresco (slotFor, como en Extrapolación), y el resto a refrescos enteros.
        // Entregar en el instante crudo caía a veces junto al corte de KWin, que tiraba uno de cada par.
        const int64_t safe = period ? slotFor(t, dt) : t, gapMin = period ? period : int64_t(llStep);
        for (int k = 1; k <= M; k++) {
            int64_t at = safe + int64_t(llStep * (k - 1));
            if (at < lastAt + gapMin / 2) {
                if (k < M) { st.omitted++; continue; } // más cuadros que refrescos
                at = lastAt + gapMin;
            }
            if (at > t + int64_t(llStep * (k - 1)) + 2 * gapMin) { st.omitted++; continue; } // nunca acumular cola
            const float tk = k == M ? 1.0f : float(1.0 - (M - k) * genStepRatio);
            plan.push_back({ k < M ? ip->generated(s, k) : ip->real(s), lastAt = at, pts, k == M, tk, M, k == M ? realGapMs : 0.0, frameGpuMs });
        }
        base = t;
        st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
        tick();
        return;
    }
    const int64_t next = base + int64_t(dt * 0.99); // el 1 % recupera poco a poco el retraso
    base = M > 1 && next > t && next < t + int64_t(dt) ? next : t;
    // Con todos los refrescos ocupados, un atasco suelto dejaría la cola atrasada para siempre: si sobra uno en 60 cuadros seguidos, se salta un generado.
    static int spare;
    const bool hurry = spare >= 60;
    if (hurry) { spare = 0; base = std::max(t, base - period); }
    int64_t first = 0;
    for (int k = 1; k <= M; k++) {
        const int64_t at = base + int64_t(step * (k - 1));
        if (hurry && k < M && at < lastAt + period * 3 / 4) { st.omitted++; continue; }
        const int64_t a = M > 1 ? snap(at, k == M) : at;
        if (!first) first = a;
        const float tk = k == M ? 1.0f : float(1.0 - (M - k) * (M > 1 ? (1.0 / M) : 0.0));
        if (a) plan.push_back({ k < M ? ip->generated(s, k) : ip->real(s), a, pts, k == M, tk, M, k == M ? realGapMs : 0.0, frameGpuMs });
        else st.omitted++;
    }
    spare = M > 1 && period && first - t > period * (0.95 + delivery.wait()) ? spare + 1 : 0;
    st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
    tick();
}

static const spa_pod* enumFormat(spa_pod_builder& b, const std::vector<uint32_t>& fmts, const std::vector<uint64_t>& mods) {
    spa_pod_frame fo, cf, ch;
    spa_pod_builder_push_object(&b, &fo, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&b, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), 0);
    spa_pod_builder_prop(&b, SPA_FORMAT_VIDEO_format, 0);
    spa_pod_builder_push_choice(&b, &cf, SPA_CHOICE_Enum, 0);
    spa_pod_builder_id(&b, fmts[0]);
    for (auto fm : fmts) spa_pod_builder_id(&b, fm);
    spa_pod_builder_pop(&b, &cf);
    spa_pod_builder_prop(&b, SPA_FORMAT_VIDEO_modifier, SPA_POD_PROP_FLAG_MANDATORY | SPA_POD_PROP_FLAG_DONT_FIXATE);
    spa_pod_builder_push_choice(&b, &ch, SPA_CHOICE_Enum, 0);
    spa_pod_builder_long(&b, mods[0]);
    for (auto m : mods) spa_pod_builder_long(&b, m);
    spa_pod_builder_pop(&b, &ch);
    spa_rectangle s0{ 1920, 1080 }, s1{ 1, 1 }, s2{ 16384, 16384 };
    spa_fraction any{ 0, 1 }, top{ 1000, 1 };
    spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&s0, &s1, &s2), SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&any),
                        SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&top, &any, &top), 0);
    return (spa_pod*)spa_pod_builder_pop(&b, &fo);
}

static bool portalStreaming, portalPaused;
static const pw_stream_events streamL = [] {
    pw_stream_events e{}; e.version = PW_VERSION_STREAM_EVENTS;
    e.state_changed = [](void*, pw_stream_state, pw_stream_state s, const char* err) {
        if (s == PW_STREAM_STATE_STREAMING) { portalStreaming = true; return; }
        if (portalMode && s == PW_STREAM_STATE_UNCONNECTED && portalStreaming) portalQuit(STOPPED);
        if (s != PW_STREAM_STATE_ERROR) return;
        const std::string why = err ? err : "error";
        if (portalMode) { LOG("captura finalizada: %s", why.c_str()); portalQuit(STOPPED); }
        wl_display_roundtrip(dpy); // si es que se cerró la ventana, KWin lo cuenta ahora y se sale por «unmapped»
        die("captura: %s", why.c_str());
    };
    e.param_changed = [](void*, uint32_t id, const spa_pod* p) {
        if (!p || id != SPA_PARAM_Format) return;
        spa_video_info_raw i{}; if (spa_format_video_raw_parse(p, &i) < 0) die("formato de captura desconocido");
        if (settings().log) LOG("captura %ux%u %s, modificador %llx, tope %u/%u fps%s", i.size.width, i.size.height, spa_debug_type_find_name(spa_type_video_format, i.format),
                       (unsigned long long)i.modifier, i.max_framerate.num, i.max_framerate.denom, i.flags & SPA_VIDEO_FLAG_MODIFIER_FIXATION_REQUIRED ? ", por fijar" : "");
        VkFormat nf = FMT; VkColorSpaceKHR ncs = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; uint32_t nh = 0;
        if (i.format == SPA_VIDEO_FORMAT_RGBA_F16) {
            nf = VK_FORMAT_R16G16B16A16_SFLOAT; ncs = VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT; nh = 2;
        } else if (i.format == SPA_VIDEO_FORMAT_ABGR_210LE || i.format == SPA_VIDEO_FORMAT_xBGR_210LE) {
            nf = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
            if (i.transfer_function == SPA_VIDEO_TRANSFER_SMPTE2084) { ncs = VK_COLOR_SPACE_HDR10_ST2084_EXT; nh = 1; }
        }
        if (ip && (i.size.width != capW || i.size.height != capH || nf != curFmt || nh != curHdr)) {
            if (portalMode) { pendingW = i.size.width; pendingH = i.size.height; modifier = i.modifier; curFmt = nf; curColorSpace = ncs; curHdr = nh; restarting = true; }
            restart(); return;
        }
        modifier = i.modifier; curFmt = nf; curColorSpace = ncs; curHdr = nh;
        if (!ip) {
            capW = i.size.width; capH = i.size.height;
            if (capW < 64 || capH < 64) die("ventana demasiado pequeña");
        }
        uint8_t buf[1024]; spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
        const spa_pod* ps[] = {
            (spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 3, 8),
                                                 SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_DmaBuf)),
            (spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
                                                 SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))),
            (spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_VideoCrop),
                                                 SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_region))) };
        pw_stream_update_params(stream, ps, 3);
    };
    e.add_buffer = [](void*, pw_buffer* b) { b->user_data = new Import; };
    e.remove_buffer = [](void*, pw_buffer* b) {
        auto i = (Import*)b->user_data; // onFrame espera a la GPU antes de volver: ya nadie lo lee
        if (!i) return;
        if (i->img) f.DestroyImage(dev, i->img, nullptr);
        if (i->mem) f.FreeMemory(dev, i->mem, nullptr);
        delete i;
    };
    e.process = [](void*) {
        pw_buffer *b, *last = nullptr;
        while ((b = pw_stream_dequeue_buffer(stream))) {
            if (!b->buffer->n_datas) { pw_stream_queue_buffer(stream, b); continue; }
            const spa_data& d = b->buffer->datas[0];
            if (d.type != SPA_DATA_DmaBuf || (d.chunk->flags & SPA_CHUNK_FLAG_CORRUPTED) || !d.chunk->size) { pw_stream_queue_buffer(stream, b); continue; } // solo se movió el cursor
            if (last) pw_stream_queue_buffer(stream, last);
            last = b;
        }
        if (!last) return;
        const bool ok = portalMode ? (!restarting && !portalPaused && capW >= 64 && capH >= 64)
                                   : (target && inFront(*target) && target->w == homeW && target->hh == homeH && target->cw == homeCW && target->ch == homeCH && capW >= 64 && capH >= 64);
        if (ok) onFrame(last);
        pw_stream_queue_buffer(stream, last);
    };
    return e;
}();

static bool wantHdrCapture() {
    if (const char* e = getenv("FG_HDR")) return !strcmp(e, "1") || !strcasecmp(e, "true");
    if (!home || home->name.empty()) return false;
    std::string j; char b[4096]; size_t n;
    FILE* p = popen("kscreen-doctor -j 2>/dev/null", "r"); if (!p) return false;
    while ((n = fread(b, 1, sizeof b, p))) j.append(b, n);
    pclose(p);
    size_t i = j.find("\"name\": \"" + home->name + "\"");
    if (i == j.npos) return false;
    size_t next = j.find("\"name\": \"", i + 10);
    size_t h = j.find("\"hdr\": true", i);
    return h != j.npos && (next == j.npos || h < next);
}

static void capture(uint32_t node, int pwFd = -1) {
    auto ctx = pw_context_new(pw_main_loop_get_loop(mainLoop), nullptr, 0);
    if (!ctx) die("PipeWire no responde");
    auto core = pwFd >= 0 ? pw_context_connect_fd(ctx, pwFd, nullptr, 0) : pw_context_connect(ctx, nullptr, 0);
    if (!core) die("PipeWire no responde");
    stream = pw_stream_new(core, "freegeneration", pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Screen", nullptr));
    static spa_hook hook; pw_stream_add_listener(stream, &hook, &streamL, nullptr);
    uint8_t buf[12288]; spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
    const spa_pod* ps[3]; uint32_t np = 0;
    const bool hdrFirst = hasColorSpace && colorMgr && wantHdrCapture();
    if (!hdrFirst) ps[np++] = enumFormat(b, { SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRx }, modifiers);
    if (hasColorSpace && colorMgr && !modifiers16.empty())
        ps[np++] = enumFormat(b, { SPA_VIDEO_FORMAT_RGBA_F16 }, modifiers16);
    if (hasColorSpace && colorMgr && !modifiers10.empty())
        ps[np++] = enumFormat(b, { SPA_VIDEO_FORMAT_ABGR_210LE, SPA_VIDEO_FORMAT_xBGR_210LE }, modifiers10);
    if (hdrFirst) ps[np++] = enumFormat(b, { SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRx }, modifiers);
    if (pw_stream_connect(stream, PW_DIRECTION_INPUT, node, pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_DONT_RECONNECT), ps, np) < 0) die("no se pudo abrir la captura");
}

// ---------------------------------------------------------------- XDG Desktop Portal (GNOME, Hyprland, Sway, Cosmic)

static DBusConnection* portalConn;
static std::string portalSession;
static std::string portalShortcutsSession;
static bool portalShortcutsMatch;
static int portalPwFd = -1;
static uint32_t portalSeq;
static constexpr const char* PORTAL_GS_MATCH = "type='signal',interface='org.freedesktop.portal.GlobalShortcuts',member='Activated',path='/org/freedesktop/portal/desktop'";

static void portalAddDictStr(DBusMessageIter* dict, const char* key, const char* val) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &val);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}
static void portalAddDictU32(DBusMessageIter* dict, const char* key, dbus_uint32_t val) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "u", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_UINT32, &val);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}
static void portalAddDictBool(DBusMessageIter* dict, const char* key, dbus_bool_t val) {
    DBusMessageIter entry, var;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &val);
    dbus_message_iter_close_container(&entry, &var);
    dbus_message_iter_close_container(dict, &entry);
}

static std::string portalSenderToken(DBusConnection* c) {
    const char* name = dbus_bus_get_unique_name(c);
    std::string s = name ? name : "";
    if (!s.empty() && s[0] == ':') s.erase(0, 1);
    for (char& ch : s) if (ch == '.') ch = '_';
    return s;
}

static uint32_t portalPropU32(const char* prop, uint32_t fallback) {
    DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.DBus.Properties", "Get");
    if (!msg) return fallback;
    const char* iface = "org.freedesktop.portal.ScreenCast";
    dbus_message_append_args(msg, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusError err; dbus_error_init(&err);
    DBusMessage* rep = dbus_connection_send_with_reply_and_block(portalConn, msg, 3000, &err);
    dbus_message_unref(msg);
    if (!rep) { dbus_error_free(&err); return fallback; }
    uint32_t out = fallback;
    DBusMessageIter it, var;
    if (dbus_message_iter_init(rep, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
        dbus_message_iter_recurse(&it, &var);
        if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_UINT32) {
            dbus_uint32_t v = 0; dbus_message_iter_get_basic(&var, &v); out = v;
        }
    }
    dbus_message_unref(rep);
    dbus_error_free(&err);
    return out;
}

static bool portalWaitResponse(const std::string& reqPath, const std::string& altPath, int timeoutMs, dbus_uint32_t& code, std::string* outSession, uint32_t* outNode, bool fatal = true) {
    const int64_t deadline = timeoutMs > 0 ? now() + int64_t(timeoutMs) * 1'000'000 : 0;
    for (;;) {
        if (stopReq) return false;
        if (gamePid > 0 && kill(gamePid, 0) && errno == ESRCH) return false;
        if (deadline && now() > deadline) {
            if (fatal) die("el portal de escritorio no respondió a tiempo");
            return false;
        }
        while (DBusMessage* m = dbus_connection_pop_message(portalConn)) {
            if (dbus_message_is_signal(m, "org.freedesktop.portal.Request", "Response")) {
                const char* p = dbus_message_get_path(m);
                if (p && (reqPath == p || (!altPath.empty() && altPath == p))) {
                    DBusMessageIter it, dict;
                    if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_UINT32) {
                        dbus_message_unref(m);
                        if (fatal) die("respuesta inválida del portal ScreenCast");
                        return false;
                    }
                    dbus_message_iter_get_basic(&it, &code);
                    if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
                        dbus_message_iter_recurse(&it, &dict);
                        while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
                            DBusMessageIter entry, var;
                            dbus_message_iter_recurse(&dict, &entry);
                            const char* k = nullptr;
                            if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
                                dbus_message_iter_get_basic(&entry, &k);
                                if (k && dbus_message_iter_next(&entry) && dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
                                    dbus_message_iter_recurse(&entry, &var);
                                    const int vt = dbus_message_iter_get_arg_type(&var);
                                    if (outSession && !strcmp(k, "session_handle") && (vt == DBUS_TYPE_STRING || vt == DBUS_TYPE_OBJECT_PATH)) {
                                        const char* s = nullptr; dbus_message_iter_get_basic(&var, &s); if (s) *outSession = s;
                                    } else if (outNode && !strcmp(k, "streams") && vt == DBUS_TYPE_ARRAY) {
                                        DBusMessageIter arr, st;
                                        dbus_message_iter_recurse(&var, &arr);
                                        if (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRUCT) {
                                            dbus_message_iter_recurse(&arr, &st);
                                            if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_UINT32) {
                                                dbus_uint32_t nid = 0; dbus_message_iter_get_basic(&st, &nid); *outNode = nid;
                                            }
                                        }
                                    }
                                }
                            }
                            dbus_message_iter_next(&dict);
                        }
                    }
                    dbus_message_unref(m);
                    return true;
                }
            }
            dbus_message_unref(m);
        }
        if (!dbus_connection_read_write(portalConn, 100)) return false;
    }
}

static bool portalCall(DBusMessage* msg, const std::string& token, int timeoutMs, dbus_uint32_t& code, std::string* outSession, uint32_t* outNode, bool fatal = true) {
    const std::string expected = "/org/freedesktop/portal/desktop/request/" + portalSenderToken(portalConn) + "/" + token;
    std::string match = "type='signal',interface='org.freedesktop.portal.Request',path='" + expected + "'";
    DBusError err; dbus_error_init(&err);
    dbus_bus_add_match(portalConn, match.c_str(), &err);
    if (dbus_error_is_set(&err)) {
        std::string e = err.message ? err.message : "dbus add_match";
        dbus_error_free(&err);
        dbus_message_unref(msg);
        if (fatal) die("portal D-Bus: %s", e.c_str());
        return false;
    }
    dbus_connection_flush(portalConn);
    DBusMessage* rep = dbus_connection_send_with_reply_and_block(portalConn, msg, 10000, &err);
    dbus_message_unref(msg);
    if (!rep) {
        std::string e = err.message ? err.message : "sin respuesta";
        dbus_error_free(&err);
        dbus_bus_remove_match(portalConn, match.c_str(), nullptr);
        if (fatal) die("portal ScreenCast: %s", e.c_str());
        return false;
    }
    const char* realPath = nullptr;
    std::string altPath, altMatch;
    if (dbus_message_get_args(rep, &err, DBUS_TYPE_OBJECT_PATH, &realPath, DBUS_TYPE_INVALID) && realPath && expected != realPath) {
        altPath = realPath;
        altMatch = "type='signal',interface='org.freedesktop.portal.Request',path='" + altPath + "'";
        dbus_bus_add_match(portalConn, altMatch.c_str(), nullptr);
        dbus_connection_flush(portalConn);
    }
    dbus_error_free(&err);
    dbus_message_unref(rep);
    const bool got = portalWaitResponse(expected, altPath, timeoutMs, code, outSession, outNode, fatal);
    dbus_bus_remove_match(portalConn, match.c_str(), nullptr);
    if (!altMatch.empty()) dbus_bus_remove_match(portalConn, altMatch.c_str(), nullptr);
    dbus_connection_flush(portalConn);
    return got;
}

static void portalCloseHandle(std::string& handle) {
    if (!portalConn || handle.empty()) return;
    if (DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", handle.c_str(), "org.freedesktop.portal.Session", "Close")) {
        dbus_connection_send(portalConn, msg, nullptr);
        dbus_message_unref(msg);
        dbus_connection_flush(portalConn);
    }
    handle.clear();
}

static void portalCloseSession() {
    if (portalPwFd >= 0) { close(portalPwFd); portalPwFd = -1; }
    if (!portalConn) return;
    if (portalShortcutsMatch) {
        dbus_bus_remove_match(portalConn, PORTAL_GS_MATCH, nullptr);
        portalShortcutsMatch = false;
    }
    portalCloseHandle(portalShortcutsSession);
    portalCloseHandle(portalSession);
}

static void portalSetupShortcuts() {
    if (!portalConn) return;
    auto nextTok = [] { return "fg_gs_" + std::to_string(getpid()) + "_" + std::to_string(++portalSeq); };
    dbus_uint32_t code = 2;

    // 1. CreateSession en org.freedesktop.portal.GlobalShortcuts (opcional, no fatal)
    std::string tok = nextTok(), sessTok = nextTok();
    DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.GlobalShortcuts", "CreateSession");
    if (!msg) return;
    DBusMessageIter it, dict;
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    portalAddDictStr(&dict, "handle_token", tok.c_str());
    portalAddDictStr(&dict, "session_handle_token", sessTok.c_str());
    dbus_message_iter_close_container(&it, &dict);
    if (!portalCall(msg, tok, 5000, code, &portalShortcutsSession, nullptr, false) || code != 0 || portalShortcutsSession.empty()) {
        LOG("atajo global Ctrl+Alt+S no disponible en este escritorio; continuando sin él");
        portalShortcutsSession.clear();
        return;
    }

    // 2. BindShortcuts con toggle, fps y hud.
    tok = nextTok();
    msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.GlobalShortcuts", "BindShortcuts");
    if (!msg) { portalCloseHandle(portalShortcutsSession); return; }
    const char* sess = portalShortcutsSession.c_str();
    const char* parent = "";
    DBusMessageIter scArr, scStruct, scDict;
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &sess);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "(sa{sv})", &scArr);
    auto addShortcut = [&](const char* scId, const char* desc, const char* trigger) {
        dbus_message_iter_open_container(&scArr, DBUS_TYPE_STRUCT, nullptr, &scStruct);
        dbus_message_iter_append_basic(&scStruct, DBUS_TYPE_STRING, &scId);
        dbus_message_iter_open_container(&scStruct, DBUS_TYPE_ARRAY, "{sv}", &scDict);
        portalAddDictStr(&scDict, "description", desc);
        portalAddDictStr(&scDict, "preferred_trigger", trigger);
        dbus_message_iter_close_container(&scStruct, &scDict);
        dbus_message_iter_close_container(&scArr, &scStruct);
    };
    addShortcut("toggle", "Encender o apagar freegeneration", "CTRL+ALT+s");
    addShortcut("fps", "Cambiar contador FPS de freegeneration", "SHIFT+F3");
    addShortcut("hud", "Abrir menú HUD de freegeneration", "CTRL+ALT+o");
    dbus_message_iter_close_container(&it, &scArr);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &parent);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    portalAddDictStr(&dict, "handle_token", tok.c_str());
    dbus_message_iter_close_container(&it, &dict);
    code = 2;
    if (!portalCall(msg, tok, 30000, code, nullptr, nullptr, false) || code != 0) {
        LOG("atajos globales no vinculados (%s); continuando sin ellos", code == 1 ? "cancelado" : "rechazado");
        portalCloseHandle(portalShortcutsSession);
        return;
    }

    DBusError err; dbus_error_init(&err);
    dbus_bus_add_match(portalConn, PORTAL_GS_MATCH, &err);
    if (dbus_error_is_set(&err)) {
        LOG("atajos globales: no se pudo suscribir a Activated (%s); continuando sin ellos", err.message ? err.message : "dbus");
        dbus_error_free(&err);
        portalCloseHandle(portalShortcutsSession);
        return;
    }
    portalShortcutsMatch = true;
    dbus_connection_flush(portalConn);
    LOG("atajos globales registrados vía portal (Ctrl+Alt+S pausar/reanudar, Ctrl+Alt+O HUD, Shift+F3 contador)");
}

static void portalLaunchHud() {
    pid_t pid = fork();
    if (pid < 0) { LOG("atajo global HUD: no se pudo crear proceso"); return; }
    if (pid == 0) {
        pid_t grand = fork();
        if (grand == 0) {
            setsid();
            int devnull = open("/dev/null", O_RDWR | O_CLOEXEC);
            if (devnull >= 0) { dup2(devnull, 0); dup2(devnull, 1); dup2(devnull, 2); if (devnull > 2) close(devnull); }
            const char* home = getenv("HOME");
            if (home && home[0]) {
                std::string localBin = std::string(home) + "/.local/bin/freegeneration";
                if (!access(localBin.c_str(), X_OK)) execl(localBin.c_str(), localBin.c_str(), "hud", nullptr);
            }
            execlp("freegeneration", "freegeneration", "hud", nullptr);
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
}

static void portalShortcutsDispatch() {
    if (!portalConn || portalShortcutsSession.empty()) return;
    dbus_connection_read_write(portalConn, 0);
    while (DBusMessage* m = dbus_connection_pop_message(portalConn)) {
        if (dbus_message_is_signal(m, "org.freedesktop.portal.GlobalShortcuts", "Activated")) {
            const char* sess = nullptr; const char* id = nullptr;
            DBusMessageIter it;
            if (dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_OBJECT_PATH) {
                dbus_message_iter_get_basic(&it, &sess);
                if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
                    dbus_message_iter_get_basic(&it, &id);
            }
            if (sess && id && portalShortcutsSession == sess) {
                if (!strcmp(id, "toggle")) {
                    portalPaused = !portalPaused;
                    if (portalPaused) { hide(); LOG("interpolación pausada (Ctrl+Alt+S)"); }
                    else LOG("interpolación reanudada (Ctrl+Alt+S)");
                } else if (!strcmp(id, "fps")) {
                    panel.next();
                } else if (!strcmp(id, "hud")) {
                    portalLaunchHud();
                }
            }
        }
        dbus_message_unref(m);
    }
}

static bool portalSetup(uint32_t& outNode, int& outFd) {
    DBusError err; dbus_error_init(&err);
    portalConn = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!portalConn) {
        std::string e = err.message ? err.message : "sin bus de sesión";
        dbus_error_free(&err);
        die("D-Bus: %s", e.c_str());
    }
    dbus_connection_set_exit_on_disconnect(portalConn, FALSE);
    const uint32_t ver = portalPropU32("version", 1);
    const uint32_t availTypes = portalPropU32("AvailableSourceTypes", 3);
    const uint32_t wantTypes = (availTypes & 3u) ? (availTypes & 3u) : 3u; // MONITOR (1) | WINDOW (2)

    auto nextTok = [] { return "fg_" + std::to_string(getpid()) + "_" + std::to_string(++portalSeq); };
    dbus_uint32_t code = 2;

    // 1. CreateSession
    std::string tok = nextTok(), sessTok = nextTok();
    DBusMessage* msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.ScreenCast", "CreateSession");
    if (!msg) die("sin memoria para D-Bus");
    DBusMessageIter it, dict;
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    portalAddDictStr(&dict, "handle_token", tok.c_str());
    portalAddDictStr(&dict, "session_handle_token", sessTok.c_str());
    dbus_message_iter_close_container(&it, &dict);
    if (!portalCall(msg, tok, 15000, code, &portalSession, nullptr)) return false;
    if (code != 0 || portalSession.empty()) {
        if (code == 1) return false;
        die("el portal rechazó CreateSession (código %u)", code);
    }

    // 2. SelectSources
    tok = nextTok();
    msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.ScreenCast", "SelectSources");
    if (!msg) die("sin memoria para D-Bus");
    const char* sess = portalSession.c_str();
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &sess);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    portalAddDictStr(&dict, "handle_token", tok.c_str());
    portalAddDictU32(&dict, "types", wantTypes);
    portalAddDictBool(&dict, "multiple", FALSE);
    const uint32_t availCursor = portalPropU32("AvailableCursorModes", 3);
    const bool wantEmbeddedCursor = (settings().scale > 0 && settings().cursorScale) && ((availCursor & 2u) != 0);
    cursorScaleUsed = wantEmbeddedCursor;
    portalAddDictU32(&dict, "cursor_mode", wantEmbeddedCursor ? 2u : 1u); // 2 = EMBEDDED, 1 = HIDDEN
    if (wantEmbeddedCursor) LOG("captura portal con cursor embebido escalado (FG_CURSOR_SCALE=1)");
    if (ver >= 4) portalAddDictU32(&dict, "persist_mode", 1); // mientras viva la app
    dbus_message_iter_close_container(&it, &dict);
    if (!portalCall(msg, tok, 15000, code, nullptr, nullptr)) return false;
    if (code != 0) {
        if (code == 1) return false;
        die("el portal rechazó SelectSources (código %u)", code);
    }

    // 3. Start (sin timeout: la persona elige ventana o monitor)
    tok = nextTok();
    msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.ScreenCast", "Start");
    if (!msg) die("sin memoria para D-Bus");
    const char* parent = "";
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &sess);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &parent);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    portalAddDictStr(&dict, "handle_token", tok.c_str());
    dbus_message_iter_close_container(&it, &dict);
    outNode = 0;
    if (!portalCall(msg, tok, 0, code, nullptr, &outNode)) return false;
    if (code == 1) return false; // cancelado por la persona
    if (code != 0 || !outNode) die("el portal rechazó Start o no devolvió vídeo (código %u)", code);

    // 4. OpenPipeWireRemote
    msg = dbus_message_new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.ScreenCast", "OpenPipeWireRemote");
    if (!msg) die("sin memoria para D-Bus");
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &sess);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    dbus_message_iter_close_container(&it, &dict);
    dbus_error_init(&err);
    DBusMessage* rep = dbus_connection_send_with_reply_and_block(portalConn, msg, 10000, &err);
    dbus_message_unref(msg);
    if (!rep) {
        std::string e = err.message ? err.message : "sin respuesta";
        dbus_error_free(&err);
        die("portal OpenPipeWireRemote: %s", e.c_str());
    }
    int fd = -1;
    if (!dbus_message_get_args(rep, &err, DBUS_TYPE_UNIX_FD, &fd, DBUS_TYPE_INVALID) || fd < 0) {
        std::string e = err.message ? err.message : "descriptor PipeWire inválido";
        dbus_error_free(&err);
        dbus_message_unref(rep);
        die("portal OpenPipeWireRemote: %s", e.c_str());
    }
    dbus_error_free(&err);
    dbus_message_unref(rep);
    outFd = fd;
    portalPwFd = fd;
    return true;
}

// ---------------------------------------------------------------- FreeSync (opcional: «freegeneration freesync» o FG_FreeSync=0)

// Con FreeSync a pantalla completa KWin solo muestra los cuadros del juego. Lo que había se apunta antes de tocarlo.
static const char* const POLICY[] = { "never", "always", "automatic" };

static int policy(const std::string& output) { // -1 si no se sabe
    std::string j; char b[4096]; size_t n;
    FILE* p = popen("kscreen-doctor -j 2>/dev/null", "r"); if (!p) return -1;
    while ((n = fread(b, 1, sizeof b, p))) j.append(b, n);
    pclose(p);
    size_t i = j.find("\"name\": \"" + output + "\""); // las claves van en orden alfabético: su vrrPolicy es la siguiente
    if (i != j.npos) i = j.find("\"vrrPolicy\": ", i);
    int v = i == j.npos ? -1 : atoi(j.c_str() + i + 13);
    return v >= 0 && v <= 2 ? v : -1;
}
static bool setPolicy(const std::string& output, int v) {
    const std::string arg = "output." + output + ".vrrpolicy." + POLICY[v];
    pid_t pid = fork();
    if (pid < 0) return false;
    if (!pid) { int n = open("/dev/null", O_WRONLY); if (n >= 0) { dup2(n, 1); dup2(n, 2); close(n); } execlp("kscreen-doctor", "kscreen-doctor", arg.c_str(), (char*)nullptr); _exit(127); }
    int st = 0; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) && !WEXITSTATUS(st) && policy(output) == v;
}
static void freesyncOff(const Output& o) {
    if (o.name.empty()) return;
    const int s = settings().freesync;
    if (s == 1 || (s < 0 && access(cache("freesync").c_str(), F_OK))) return;
    int v = policy(o.name);
    if (v <= 0) return; // 0 = ya apagado, -1 = fuera de KDE / sin kscreen-doctor
    FILE* a = fopen(cache("freesync.antes").c_str(), "a");
    if (!a || fprintf(a, "%s %d\n", o.name.c_str(), v) < 0 || fclose(a)) { LOG("no se pudo leer o guardar el FreeSync de %s: no se toca", o.name.c_str()); return; }
    if (!setPolicy(o.name, 0)) LOG("no se pudo apagar FreeSync en %s", o.name.c_str());
}
static void freesyncRestore() {
    FILE* a = fopen(cache("freesync.antes").c_str(), "r"); if (!a) return;
    char o[64]; int v; bool ok = true;
    while (fscanf(a, "%63[A-Za-z0-9._-] %d ", o, &v) == 2) if (v > 0 && v <= 2) ok &= setPolicy(o, v);
    fclose(a);
    if (ok) unlink(cache("freesync.antes").c_str()); else LOG("no se pudo devolver FreeSync; se reintenta en el próximo arranque");
}

// ---------------------------------------------------------------- arranque

// La capa crea «dentro» mientras interpola ella: entonces por fuera no se toca nada.
static bool byLayer() { return settings().inside && !access(cache("dentro").c_str(), F_OK); }

// Con FG_Inside, el atajo apaga y enciende la capa del juego, que escribe «fps» cada segundo mientras dibuja.
static void toggleInside() {
    struct stat s;
    if (!byLayer() || stat(cache("fps").c_str(), &s) || time(nullptr) - s.st_mtime > 5) return;
    if (unlink(cache("parado").c_str())) close(open(cache("parado").c_str(), O_CREAT | O_CLOEXEC, 0600));
    exit(0);
}

// Si ya hay uno en marcha, el atajo lo para; el encendido automático lo deja como está.
static void toggle(bool stop = true) {
    std::string path = std::string(getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp") + "/freegeneration.pid";
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) die("no se puede crear %s", path.c_str());
    char t[32] = {};
    if (flock(fd, LOCK_EX | LOCK_NB)) { if (stop && read(fd, t, 31) > 0 && atoi(t) > 1) kill(atoi(t), SIGTERM); exit(STOPPED); }
    if (ftruncate(fd, 0) || dprintf(fd, "%d", getpid()) < 0) die("no se puede escribir %s", path.c_str());
}

// Lee una variable del entorno de un proceso en /proc/<pid>/environ (devuelve vacío si no existe o no se puede leer).
static std::string procEnvVal(int pid, const char* key) {
    FILE* e = fopen(("/proc/" + std::to_string(pid) + "/environ").c_str(), "r"); if (!e) return {};
    std::string s(1, '\0'); char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, e))) s.append(b, n);
    fclose(e);
    s.push_back('\0');
    const std::string needle = std::string(1, '\0') + key + '=';
    const size_t pos = s.find(needle);
    if (pos == std::string::npos) return {};
    const size_t v0 = pos + needle.size();
    const size_t v1 = s.find('\0', v0);
    return s.substr(v0, v1 == std::string::npos ? std::string::npos : v1 - v0);
}

// El lanzador marca el entorno del juego, que heredan todos sus procesos, también dentro de Wine y del contenedor de Steam.
// Con «freegeneration vigia» el juego se abrió sin lanzador: también acepta coincidencia de PID, ancestro PPid o mismo SteamGameId.
static bool ofGame(uint32_t pid, int game) {
    if (game <= 0) return false;
    if (int(pid) == game) return true;
    if (procEnvVal(int(pid), "FREEGENERATION_JUEGO") == std::to_string(game)) return true;
    int cur = int(pid);
    for (int depth = 0; depth < 32 && cur > 1; depth++) {
        FILE* f = fopen(("/proc/" + std::to_string(cur) + "/status").c_str(), "r");
        if (!f) break;
        int ppid = 0; char line[256];
        while (fgets(line, sizeof line, f)) if (sscanf(line, "PPid:\t%d", &ppid) == 1) break;
        fclose(f);
        if (ppid <= 1 || ppid == cur) break;
        if (ppid == game) return true;
        cur = ppid;
    }
    const std::string gid = procEnvVal(game, "SteamGameId");
    if (!gid.empty() && gid != "0" && procEnvVal(int(pid), "SteamGameId") == gid) return true;
    return false;
}

// Espera a que una ventana del juego lleve dos segundos delante sin cambiar de tamaño: así se salta la mayoría de presentaciones.
static Window* waitFor(int game) {
    const char* only = getenv("FREEGENERATION_VENTANA"); // app_id del juego, si su lanzador también abre ventanas
    Window* last = nullptr; int w = 0, h = 0;
    for (int still = 0;; usleep(500'000)) {
        if (kill(game, 0) && errno == ESRCH) { unlink(cache("dentro").c_str()); exit(STOPPED); } // el juego se cerró, quizá a lo bruto
        if (wl_display_roundtrip(dpy) < 0 || wl_display_roundtrip(dpy) < 0) exit(STOPPED); // las ventanas nuevas y sus datos
        Window* now = nullptr;
        for (auto& i : windows) if (active(i) && i.w >= 640 && i.hh >= 360 && (!only || i.app == only) && ofGame(i.pid, game)) now = &i;
        still = !byLayer() && now && now == last && now->w == w && now->hh == h ? still + 1 : 0;
        if (still == (settings().inside ? 20 : 4)) {
            if (settings().inside && access(cache("motivo").c_str(), F_OK)) tell("motivo", "por dentro no llegó a arrancar; casi siempre es porque el juego usa OpenGL o es de 32 bits");
            return now;
        } // por dentro, 10 s de margen a la capa: solo entra si ella no puede (HLG, OpenGL, 32 bits)
        if ((last = now)) { w = now->w; h = now->hh; }
    }
}

static void waitForPortal(int game) {
    const int waitSteps = settings().inside ? 20 : 4;
    for (int i = 0; i < waitSteps; i++, usleep(500'000)) {
        if (kill(game, 0) && errno == ESRCH) { unlink(cache("dentro").c_str()); exit(STOPPED); }
        if (byLayer()) exit(STOPPED);
    }
    if (settings().inside && access(cache("motivo").c_str(), F_OK))
        tell("motivo", "por dentro no llegó a arrancar; casi siempre es porque el juego usa OpenGL o es de 32 bits");
}

// El ayudante opcional deja libre Shift+F3 al ocultar la ventana o cerrar el proceso.
static void startFpsKey(pw_loop* loop) {
    char path[4096]{};
    if (readlink("/proc/self/exe", path, sizeof path - 1) <= 0) return;
    std::string exe(path);
    exe.replace(exe.rfind('/') + 1, std::string::npos, "fps-key");
    int fd[2];
    if (access(exe.c_str(), X_OK) || socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fd)) return;
    static pid_t child;
    child = fork();
    if (child == 0) {
        close(fd[0]);
        if (dup2(fd[1], STDIN_FILENO) < 0) _exit(1);
        close(fd[1]);
        execl(exe.c_str(), "fps-key", nullptr);
        _exit(1);
    }
    close(fd[1]);
    if (child < 0) { close(fd[0]); return; }
    fpsKey = fd[0];
    static spa_source* source;
    source = pw_loop_add_io(loop, fpsKey, SPA_IO_IN | SPA_IO_HUP | SPA_IO_ERR, true,
        [](void*, int fd, uint32_t events) {
            char key;
            while (recv(fd, &key, 1, MSG_DONTWAIT) == 1) if (visible && key == 'F') panel.next();
            if (events & (SPA_IO_HUP | SPA_IO_ERR)) {
                pw_loop_destroy_source(pw_main_loop_get_loop(mainLoop), source);
                fpsKey = -1;
                waitpid(child, nullptr, WNOHANG);
            }
        }, nullptr);
    if (!source) { close(fpsKey); fpsKey = -1; }
}

int main(int argc, char** argv) { // sin argumentos: el atajo; «--gpus»: lista GPUs; «--juego PID»: lo pone el lanzador; un uuid: la ventana al reiniciarse
    if (argc == 2 && !strcmp(argv[1], "--gpus")) return listGpus();
    const int game = argc == 3 && !strcmp(argv[1], "--juego") ? atoi(argv[2]) : 0;
    gamePid = game;
    // Al cambiar flujo o capacidad, execl vuelve con el UUID de la ventana.
    // Mantener la identidad para telemetría sin repetir waitFor ni el fork.
    if (argc == 2) {
        if (const char* pid = getenv("FREEGENERATION_RESTART_PID")) gamePid = atoi(pid);
    }
    if (game < 0 || (argc > 2 && !game)) die("no se llama a mano: use freegeneration");
    if (argc == 1) toggleInside();
    while (argc != 2) { // este proceso solo espera: devuelve FreeSync acabe como acabe el otro, incluso con kill -9
        pid_t child = fork();
        if (child < 0) die("no se puede arrancar");
        if (child) {
            for (int s : { SIGTERM, SIGINT, SIGHUP }) signal(s, SIG_IGN);
            int r = 0; while (waitpid(child, &r, 0) < 0 && errno == EINTR) {}
            if (WIFEXITED(r) && WEXITSTATUS(r) == STOPPED) return 0; // FreeSync lo devuelve el que se está parando
            unlink(cache("fps").c_str());
            unlink(cache("ritmo").c_str());
            freesyncRestore();
            if (game && WIFEXITED(r) && !WEXITSTATUS(r)) continue; // el juego cerró esa ventana: a por la siguiente. Con el atajo muere por señal y no vuelve
            return WIFEXITED(r) ? WEXITSTATUS(r) : 1;
        }
        break;
    }
    if (!game) toggle();
    std::atexit(finishBench);
    for (auto v : { "DISABLE_LSFGVK", "DISABLE_MANGOHUD", "DISABLE_FREEGENERATION" }) setenv(v, "1", 1); // que ninguna otra capa se enganche a nuestros cuadros
    pw_init(&argc, &argv);
    dpy = wl_display_connect(nullptr);
    if (!dpy) die("no hay sesión de Wayland");
    wl_registry_add_listener(wl_display_get_registry(dpy), &regL, nullptr);
    wl_display_roundtrip(dpy);
    portalMode = !caster || !wm;
    if (!portalMode && (!shell || !outMgr || !porter || !comp)) die("KWin no da permiso o no es Plasma 6: reinstale con instalar.fish");
    if (portalMode && (!comp || (!shell && !xdgBase))) die("el compositor Wayland no ofrece ni wlr-layer-shell ni xdg-shell");
    if (outMgr) for (auto& o : outputs) zxdg_output_v1_add_listener(zxdg_output_manager_v1_get_xdg_output(outMgr, o.h), &outL, &o);

    uint32_t portalNode = 0;
    int pwFd = -1;
    if (!portalMode) {
        org_kde_plasma_window_management_add_listener(wm, &wmL, nullptr);
        for (int i = 0; i < 3; i++) wl_display_roundtrip(dpy); // lista de ventanas, luego sus datos
        if (!game) for (auto& w : windows) if (argc > 1 ? w.uuid == argv[1] : active(w)) target = &w;
        if (game) { target = waitFor(game); toggle(false); }
        if (argc != 2) freesyncRestore(); // por si el PC se apagó a medias; ya con el candado
        if (!target && argc == 2) exit(0); // se cerró mientras se reiniciaba
        if (!target) die("no hay ventana activa");
        unlink(cache("fallo").c_str());
        if (outputOf(*target) == nullptr || target->w < 64 || target->hh < 64) die("la ventana no se puede capturar");
    } else {
        for (int i = 0; i < 2; i++) wl_display_roundtrip(dpy);
        if (game) { waitForPortal(game); toggle(false); }
        if (argc != 2) freesyncRestore();
        for (int s : { SIGINT, SIGTERM, SIGHUP }) signal(s, [](int) { stopReq = 1; });
        LOG("sin protocolos nativos de KWin: usando XDG Desktop Portal (ScreenCast)");
        if (!portalSetup(portalNode, pwFd)) portalQuit(STOPPED);
        portalSetupShortcuts();
        if (!outputs.empty()) home = &outputs.front();
        unlink(cache("fallo").c_str());
    }

    mainLoop = pw_main_loop_new(nullptr);
    pw_loop* loop = pw_main_loop_get_loop(mainLoop);
    showTimer = pw_loop_add_timer(loop, [](void*, uint64_t) { tick(); }, nullptr);
    static char** args = argv;
    restartTimer = pw_loop_add_timer(loop, [](void*, uint64_t) {
        if (portalMode) {
            const bool sizeChanged = pendingW >= 64 && pendingH >= 64 && (pendingW != capW || pendingH != capH);
            const auto cfg = settings();
            const bool scaleChanged = cfg.scale != scaleUsed;
            const bool aspectChanged = cfg.aspect != aspectUsed;
            const bool cropChanged = cfg.cropTop != cropTopUsed;
            resetPortalView(sizeChanged || scaleChanged || aspectChanged || cropChanged);
            if (sizeChanged) { capW = pendingW; capH = pendingH; pendingW = pendingH = 0; }
            W = H = 0;
            return;
        }
        if (outputOf(*target) != home) freesyncRestore(); // si se mudó de pantalla, no dejar FreeSync apagado en la anterior
        finishBench();
        char self[4096] = {}; if (readlink("/proc/self/exe", self, sizeof self - 1) < 0) exit(1);
        if (gamePid > 0) setenv("FREEGENERATION_RESTART_PID", std::to_string(gamePid).c_str(), 1);
        execl(self, args[0], target->uuid.c_str(), nullptr); exit(1);
    }, nullptr);
    initVulkan();
    if (!portalMode) {
        startFpsKey(loop);
        freesyncOff(*outputOf(*target));
        makeLayer();
        static const zkde_screencast_stream_unstable_v1_listener sl = {
            [](void*, zkde_screencast_stream_unstable_v1*) { exit(0); },
            [](void*, zkde_screencast_stream_unstable_v1*, uint32_t node) { capture(node); },
            [](void*, zkde_screencast_stream_unstable_v1*, const char* e) { die("KWin no deja capturar: %s", e); } };
        const bool wantEmbeddedCursor = (settings().scale > 0 && settings().cursorScale);
        cursorScaleUsed = wantEmbeddedCursor;
        const uint32_t ptrMode = wantEmbeddedCursor
            ? ZKDE_SCREENCAST_UNSTABLE_V1_POINTER_EMBEDDED
            : ZKDE_SCREENCAST_UNSTABLE_V1_POINTER_HIDDEN;
        if (wantEmbeddedCursor) LOG("captura KWin con cursor embebido escalado (FG_CURSOR_SCALE=1)");
        zkde_screencast_stream_unstable_v1_add_listener(zkde_screencast_unstable_v1_stream_window(caster, target->uuid.c_str(), ptrMode), &sl, nullptr);
    } else {
        if (home) freesyncOff(*home);
        for (int s : { SIGINT, SIGTERM, SIGHUP })
            pw_loop_add_signal(loop, s, [](void*, int) { portalQuit(STOPPED); }, nullptr);
        capture(portalNode, pwFd);
        portalPwFd = -1; // PipeWire se encarga de cerrar pwFd
    }

    pw_loop_enter(loop);
    pw_loop_add_io(loop, wl_display_get_fd(dpy), SPA_IO_IN | SPA_IO_ERR | SPA_IO_HUP, false, [](void*, int, uint32_t m) {
        if (m & (SPA_IO_ERR | SPA_IO_HUP)) { if (portalMode) portalQuit(STOPPED); exit(0); }
        if (wl_display_prepare_read(dpy) == 0) wl_display_read_events(dpy);
    }, nullptr);
    if (portalMode && !portalShortcutsSession.empty() && portalConn) {
        int dbusFd = -1;
        if (dbus_connection_get_unix_fd(portalConn, &dbusFd) && dbusFd >= 0) {
            pw_loop_add_io(loop, dbusFd, SPA_IO_IN, false, [](void*, int, uint32_t) { portalShortcutsDispatch(); }, nullptr);
        } else {
            timespec t{ 0, 200'000'000 };
            pw_loop_update_timer(loop, pw_loop_add_timer(loop, [](void*, uint64_t) { portalShortcutsDispatch(); }, nullptr), &t, &t, false);
        }
    }
    if (settings().inside || (portalMode && game > 0)) { // la capa puede despertar más tarde o el juego cerrarse en modo portal
        timespec s{ 1, 0 };
        pw_loop_update_timer(loop, pw_loop_add_timer(loop, [](void*, uint64_t) {
            if (settings().inside && byLayer()) { if (portalMode) portalQuit(STOPPED); exit(0); }
            if (portalMode && gamePid > 0 && kill(gamePid, 0) && errno == ESRCH) portalQuit(STOPPED);
        }, nullptr), &s, &s, false);
    }
    for (;;) { // Mesa lee del mismo conector: puede haber avisos nuestros ya leídos
        if (wl_display_dispatch_pending(dpy) < 0) {
            if (portalMode) portalQuit(STOPPED);
            die("KWin cerró la conexión: %d", wl_display_get_error(dpy));
        }
        if (portalMode && !portalShortcutsSession.empty()) portalShortcutsDispatch();
        wl_display_flush(dpy);
        pw_loop_iterate(loop, -1);
    }
}
