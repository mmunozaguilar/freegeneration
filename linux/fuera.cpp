// Interpola desde fuera, como Lossless Scaling: captura la ventana activa por PipeWire y dibuja en una capa encima de ella.
// No entra en el proceso del juego ni toca sus archivos. Solo KDE Plasma (Wayland).
#include "escala_vk.h"
#include "../ajustes.h"
#include "zkde-screencast.h"
#include "plasma-window.h"
#define namespace namespace_ // el protocolo usa una palabra reservada de C++
#include "layer-shell.h"
#undef namespace
#include "xdg-output.h"
#include "viewporter.h"
#include "presentation-time.h"
#include <vulkan/vulkan_wayland.h>
#include <pipewire/pipewire.h>
#include <spa/debug/types.h>
#include <spa/param/video/format-utils.h>
#include <spa/param/video/type-info.h>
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
static zxdg_output_manager_v1* outMgr;
static wp_viewporter* porter;
static wp_presentation* presentation;

struct Output { wl_output* h; int x = 0, y = 0, w = 0, hh = 0, physW = 0, physH = 0, rot = 0; std::string name; };
static std::deque<Output> outputs;
struct Window { std::string uuid, title; org_kde_plasma_window* h; uint32_t state = 0, pid = 0; int x = 0, y = 0, w = 0, hh = 0; bool ready = false, gone = false; };
static std::deque<Window> windows;
static Window* target;
static void targetChanged();

static bool active(const Window& w) { return (w.state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_ACTIVE) && !(w.state & ORG_KDE_PLASMA_WINDOW_MANAGEMENT_STATE_MINIMIZED); }

static const org_kde_plasma_window_listener winL = [] {
    org_kde_plasma_window_listener l{};
#define SKIP(name, ...) l.name = [](void*, org_kde_plasma_window*, ##__VA_ARGS__) {}
    SKIP(app_id_changed, const char*); SKIP(virtual_desktop_changed, int32_t); SKIP(themed_icon_name_changed, const char*);
    SKIP(parent_window, org_kde_plasma_window*); SKIP(client_geometry, int32_t, int32_t, uint32_t, uint32_t); SKIP(icon_changed);
    SKIP(virtual_desktop_entered, const char*); SKIP(virtual_desktop_left, const char*); SKIP(application_menu, const char*, const char*);
    SKIP(activity_entered, const char*); SKIP(activity_left, const char*); SKIP(resource_name_changed, const char*);
#undef SKIP
    l.state_changed = [](void* d, org_kde_plasma_window*, uint32_t s) { auto w = (Window*)d; w->state = s; if (w == target) targetChanged(); };
    l.pid_changed = [](void* d, org_kde_plasma_window*, uint32_t p) { ((Window*)d)->pid = p; };
    l.title_changed = [](void* d, org_kde_plasma_window*, const char* t) { ((Window*)d)->title = t; };
    l.initial_state = [](void* d, org_kde_plasma_window*) { ((Window*)d)->ready = true; };
    l.geometry = [](void* d, org_kde_plasma_window*, int32_t x, int32_t y, uint32_t w, uint32_t h) {
        auto o = (Window*)d; o->x = x; o->y = y; o->w = w; o->hh = h; if (o == target) targetChanged();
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
    [](void* d, wl_output*, uint32_t flags, int32_t w, int32_t h, int32_t) { if (flags & WL_OUTPUT_MODE_CURRENT) { ((Output*)d)->physW = w; ((Output*)d)->physH = h; } },
    [](auto...) {}, [](auto...) {} };

static const zxdg_output_v1_listener outL = {
    [](void* d, zxdg_output_v1*, int32_t x, int32_t y) { ((Output*)d)->x = x; ((Output*)d)->y = y; },
    [](void* d, zxdg_output_v1*, int32_t w, int32_t h) { ((Output*)d)->w = w; ((Output*)d)->hh = h; },
    [](auto...) {}, [](void* d, zxdg_output_v1*, const char* n) { ((Output*)d)->name = n; }, [](auto...) {} };

static const wl_registry_listener regL = {
    [](void*, wl_registry* r, uint32_t id, const char* name, uint32_t v) {
        auto is = [&](const wl_interface& i) { return !strcmp(name, i.name); };
        auto bind = [&](auto*& p, const wl_interface& i, uint32_t max) { p = (std::remove_reference_t<decltype(p)>)wl_registry_bind(r, id, &i, std::min(v, max)); };
        if (is(wl_compositor_interface)) bind(comp, wl_compositor_interface, 4);
        else if (is(zkde_screencast_unstable_v1_interface)) bind(caster, zkde_screencast_unstable_v1_interface, 4);
        else if (is(org_kde_plasma_window_management_interface) && v >= 18) bind(wm, org_kde_plasma_window_management_interface, 18);
        else if (is(zwlr_layer_shell_v1_interface)) bind(shell, zwlr_layer_shell_v1_interface, 4);
        else if (is(zxdg_output_manager_v1_interface)) bind(outMgr, zxdg_output_manager_v1_interface, 3);
        else if (is(wp_viewporter_interface)) bind(porter, wp_viewporter_interface, 1);
        else if (is(wp_presentation_interface)) bind(presentation, wp_presentation_interface, 1);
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
static wp_viewport* view;
static Output* home;
static int homeW, homeH;
static int layerW, layerH; // la ventana o, si se agranda, toda la pantalla
static int scaleUsed;      // FG_Scale con el que se hizo la capa
static bool scaled;
static bool configured;

static void arm(spa_source* t, int64_t inNs) {
    inNs = std::max<int64_t>(inNs, 1);
    timespec v{ inNs / 1000000000, inNs % 1000000000 };
    pw_loop_update_timer(pw_main_loop_get_loop(mainLoop), t, &v, nullptr, false);
}

static void place() {
    if (scaled) return; // ya cubre la pantalla
    zwlr_layer_surface_v1_set_margin(layer, target->y - home->y, 0, 0, target->x - home->x);
}

static void makeLayer() {
    home = outputOf(*target);
    if (!home) die("la ventana no está en ninguna pantalla");
    homeW = target->w; homeH = target->hh;
    scaleUsed = settings().scale;
    scaled = scaleUsed && target->w > 0 && target->hh > 0 && std::min(home->w / (double)target->w, home->hh / (double)target->hh) > 1.01;
    layerW = scaled ? home->w : homeW; layerH = scaled ? home->hh : homeH;
    surf = wl_compositor_create_surface(comp);
    layer = zwlr_layer_shell_v1_get_layer_surface(shell, surf, home->h, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "freegeneration");
    static const zwlr_layer_surface_v1_listener l = {
        [](void*, zwlr_layer_surface_v1* s, uint32_t serial, uint32_t, uint32_t) { zwlr_layer_surface_v1_ack_configure(s, serial); configured = true; },
        [](void*, zwlr_layer_surface_v1*) { exit(0); } };
    zwlr_layer_surface_v1_add_listener(layer, &l, nullptr);
    zwlr_layer_surface_v1_set_size(layer, layerW, layerH);
    zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT);
    zwlr_layer_surface_v1_set_exclusive_zone(layer, -1);
    place();
    wl_region* none = wl_compositor_create_region(comp); // ratón y teclado siguen yendo al juego
    wl_surface_set_input_region(surf, none);
    wl_region_destroy(none);
    view = wp_viewporter_get_viewport(porter, surf);
    wp_viewport_set_destination(view, layerW, layerH);
    wl_surface_commit(surf);
    while (!configured) if (wl_display_roundtrip(dpy) < 0) die("KWin rechazó la capa");
}

// ---------------------------------------------------------------- Vulkan

static bool float16; // lo pide CuNNy
static VkInstance inst; static VkPhysicalDevice pd; static VkDevice dev; static VkQueue queue; static uint32_t fam;
static DevFns f; static VkPhysicalDeviceMemoryProperties mp;
static PFN_vkGetMemoryFdPropertiesKHR getFdProps;
static VkCommandPool cmdPool;
static constexpr VkFormat FMT = VK_FORMAT_B8G8R8A8_UNORM;
static std::vector<uint64_t> modifiers;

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

static void initVulkan() {
    const char* ie[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME };
    VkApplicationInfo ai{ VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "freegeneration", 0, nullptr, 0, VK_API_VERSION_1_2 };
    VkInstanceCreateInfo ii{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &ai, 0, nullptr, 2, ie };
    VK(vkCreateInstance(&ii, nullptr, &inst));
    uint32_t n = 0; vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> pds(n); vkEnumeratePhysicalDevices(inst, &n, pds.data());
    if (!n) die("no hay GPU con Vulkan");
    pd = pds[0]; // shortcut: la primera dedicada; con el escritorio en otra GPU habría que elegir la de KWin
    for (auto p : pds) { VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr); if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { pd = p; break; } }
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> q(n); vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, q.data());
    fam = ~0u; // mejor una cola solo de cómputo: no espera a lo que dibuja el juego
    for (VkQueueFlags avoid : { (VkQueueFlags)VK_QUEUE_GRAPHICS_BIT, (VkQueueFlags)0 })
        for (uint32_t i = 0; i < n && fam == ~0u; i++)
            if ((q[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && !(q[i].queueFlags & avoid) && vkGetPhysicalDeviceWaylandPresentationSupportKHR(pd, i, dpy)) fam = i;
    if (fam == ~0u) die("la GPU no puede calcular y mostrar en la misma cola");
    float one = 1; VkDeviceQueueCreateInfo qi{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, fam, 1, &one };
    const char* de[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
                         VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME };
    VkPhysicalDeviceFeatures feat{}; feat.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES };
    VkPhysicalDeviceFeatures2 have{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12, {} };
    VkPhysicalDeviceProperties prop; vkGetPhysicalDeviceProperties(pd, &prop);
    if (prop.apiVersion >= VK_API_VERSION_1_2) vkGetPhysicalDeviceFeatures2(pd, &have);
    float16 = v12.shaderFloat16; v12 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES }; v12.shaderFloat16 = VK_TRUE;
    VkDeviceCreateInfo di{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, float16 ? &v12 : nullptr, 0, 1, &qi, 0, nullptr, 5, de, &feat };
    VK(vkCreateDevice(pd, &di, nullptr, &dev));
    f.load(dev, vkGetDeviceProcAddr);
    getFdProps = (PFN_vkGetMemoryFdPropertiesKHR)vkGetDeviceProcAddr(dev, "vkGetMemoryFdPropertiesKHR");
    f.GetDeviceQueue(dev, fam, 0, &queue);
    VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam };
    VK(f.CreateCommandPool(dev, &pi, nullptr, &cmdPool));

    VkDrmFormatModifierPropertiesListEXT ml{ VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT };
    VkFormatProperties2 fp{ VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &ml, {} };
    vkGetPhysicalDeviceFormatProperties2(pd, FMT, &fp);
    std::vector<VkDrmFormatModifierPropertiesEXT> ms(ml.drmFormatModifierCount); ml.pDrmFormatModifierProperties = ms.data();
    vkGetPhysicalDeviceFormatProperties2(pd, FMT, &fp);
    for (auto& m : ms) if (m.drmFormatModifierPlaneCount == 1 && (m.drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT)) modifiers.push_back(m.drmFormatModifier);
    if (modifiers.empty()) die("la GPU no puede importar capturas");
}

// ---------------------------------------------------------------- generar y mostrar

static uint32_t W, H; static uint64_t modifier;
static std::unique_ptr<Interpolator> ip;
static std::unique_ptr<Escala> up; static uint32_t screenW, screenH, upW, upH; // píxeles de la capa y de la imagen agrandada
struct Slot { VkCommandBuffer c; VkFence done; };
static Slot slot[Interpolator::SLOTS];
struct Blit { VkCommandBuffer c; VkSemaphore acquired; VkFence done; };
static constexpr int RING = 8;
static Blit ring[RING]; static uint32_t turn;
static VkSwapchainKHR swap; static std::vector<VkImage> screen; static std::vector<VkSemaphore> ready;
struct Item { VkImage img; int64_t at, pts; bool real; };
static std::deque<Item> plan; // cuadros por mostrar, en orden
static uint64_t frame; static int64_t lastPts, base; static double dt;
static bool visible;

static int64_t vblank, period, lastAt; // último refresco conocido y su duración
// En qué punto del refresco (0-1) se entregan los cuadros, y en cuál empieza KWin a componer: lo entregado después sale un refresco más tarde.
static double phase, cut = 0.5;
static int64_t retryAt, retryGap = 2'000'000'000; // cuándo volver a probar si se llega antes del corte

// Si no se llega antes del corte, se entrega bien pasado: sale en el mismo refresco y no baila.
static bool early() { return phase <= cut - 0.1; }
static double lane() { return early() || phase > cut + 0.3 ? phase : cut + 0.3; }

static struct { int in, shown, lost; double sum, sum2, worst, lat, latMax, late, gpu, buf, comp; int nlat; int64_t t0, prev; uint32_t flags; } st;

static void report(int64_t t) {
    if (!st.t0) st.t0 = t;
    if (t - st.t0 < 1000000000) return;
    double s = (t - st.t0) / 1e9, n = std::max(st.shown, 1), mean = st.sum / n;
    if (FILE* f = fopen(cache("fps.tmp").c_str(), "w")) { fprintf(f, "%.0f FPS\n", st.shown / s); fclose(f); rename(cache("fps.tmp").c_str(), cache("fps").c_str()); } // lo enseña MangoHud (ver el lanzador)
    if (settings().log) LOG("%.1f -> %.1f fps en pantalla (%d descartados), intervalo %.2f +- %.2f ms, peor %.2f; captura -> pantalla %.1f ms, peor %.1f (llega %.1f, GPU %.1f, cola %.1f, KWin %.1f, entrega %.2f, corte %.2f)%s", st.in / s, st.shown / s, st.lost, mean,
        std::sqrt(std::max(0.0, st.sum2 / n - mean * mean)), st.worst, st.lat / std::max(st.nlat, 1), st.latMax,
        st.late / std::max(st.in, 1), st.gpu / std::max(st.in, 1), st.buf / std::max(st.in, 1), st.comp / std::max(st.nlat, 1), phase, cut, st.flags & WP_PRESENTATION_FEEDBACK_KIND_ZERO_COPY ? ", directo" : "");
    int64_t p = st.prev; st = {}; st.t0 = t; st.prev = p;
}
struct Sent { int64_t pts, at; };
static void measure(const Item& it) { // KWin dice cuándo salió de verdad por la pantalla el próximo commit
    if (!presentation) return;
    static const wp_presentation_feedback_listener l = {
        [](auto...) {},
        [](void* d, struct wp_presentation_feedback* p, uint32_t hi, uint32_t lo, uint32_t ns, uint32_t refresh, uint32_t, uint32_t, uint32_t flags) {
            const Sent s = *(Sent*)d; delete (Sent*)d;
            const int64_t t = (int64_t(hi) << 32 | lo) * 1000000000 + ns, pts = s.pts;
            vblank = t; period = refresh;
            if (const double e = period ? double(t - s.at) / period : 0; e > 0 && e < 1) { if (early()) cut = std::max(cut, 1 - e); } // llegó a tiempo: el corte es posterior
            else if (e >= 1 && e < 2) cut = std::min(cut, 2 - e);                                                  // no llegó: es anterior
            // KWin mueve el corte según lo que tarda en componer: un tropiezo suelto no puede costar un refresco para siempre. Cada prueba espera el doble.
            if (early() || phase > 0.7) retryAt = 0;
            else if (!retryAt) retryAt = t + retryGap;
            else if (t > retryAt) { cut = phase + 0.11; retryAt = 0; retryGap = std::min<int64_t>(retryGap * 2, 64'000'000'000); }
            if (st.prev) { double g = (t - st.prev) / 1e6; if (g < 200) { st.shown++; st.sum += g; st.sum2 += g * g; st.worst = std::max(st.worst, g); } }
            if (pts) { double e = (t - pts) / 1e6; st.lat += e; st.comp += (t - s.at) / 1e6; st.latMax = std::max(st.latMax, e); st.nlat++; }
            st.prev = t; st.flags = flags;
            wp_presentation_feedback_destroy(p); report(t);
        },
        [](void* d, struct wp_presentation_feedback* p) { delete (Sent*)d; st.lost++; wp_presentation_feedback_destroy(p); } };
    wp_presentation_feedback_add_listener(wp_presentation_feedback(presentation, surf), &l, new Sent{ it.real ? it.pts : 0, now() });
}

// Todos los cuadros se entregan en el mismo punto del refresco: en cuanto suelen estar listos, pero lejos del corte de KWin.
static void aim(int64_t t) {
    if (!period) return;
    double e = double(t - vblank) / period - phase; e -= std::round(e);
    phase += e > 0 ? e : std::max(e, -0.002);
    phase -= std::floor(phase);
}
// El punto de entrega más cercano.
static int64_t grid(int64_t at) {
    if (!period) return at;
    const double p = lane();
    return vblank + std::llround(double(at - vblank) / period - p) * period + int64_t(period * p);
}
// Un solo cuadro por refresco. Devuelve 0 si no cabe.
static int64_t snap(int64_t at) {
    if (!period) return at;
    int64_t a = grid(at);
    if (a < lastAt + period * 3 / 4) a += std::llround(double(lastAt + period - a) / period) * period;
    if (a - at > period * 3 / 2) return 0;
    return lastAt = a;
}

// img nula: cuadro transparente, se ve el juego tal cual.
static void show(const Item& it) {
    Blit& b = ring[turn++ % RING];
    wait(b.done);
    uint32_t i; VkResult r = vkAcquireNextImageKHR(dev, swap, 100'000'000, b.acquired, VK_NULL_HANDLE, &i);
    if (r == VK_TIMEOUT) { turn--; return; }
    VK(r);
    begin(b.c);
    transition(f, b.c, screen[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (it.img) {
        VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        VkImageCopy c{ l, {}, l, {}, { W, H, 1 } };
        VkImage img = it.img;
        if (up) {
            VK(up->record(b.c, it.img, &img));
            VkClearColorValue black{ { 0, 0, 0, 1 } }; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
            barrier(f, b.c);
            c.dstOffset = { int32_t(screenW - upW) / 2, int32_t(screenH - upH) / 2, 0 }; c.extent = { upW, upH, 1 };
        }
        f.CmdCopyImage(b.c, img, VK_IMAGE_LAYOUT_GENERAL, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    } else {
        VkClearColorValue zero{}; VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &all);
    }
    transition(f, b.c, screen[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    submit(b.c, b.acquired, ready[i], b.done);
    measure(it);
    VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, 1, &ready[i], 1, &swap, &i, nullptr };
    VK(vkQueuePresentKHR(queue, &pi));
    visible = it.img;
}

static void hide() { plan.clear(); frame = 0; dt = 0; lastAt = 0; if (visible) { show({}); unlink(cache("fps").c_str()); } }

static void tick() { // muestra lo que ya toca y programa lo siguiente
    while (!plan.empty()) {
        int64_t w = plan.front().at - now();
        if (w > 50000) { arm(showTimer, w); return; }
        Item it = plan.front(); plan.pop_front();
        show(it);
    }
}

static float flowScale; // con la que se creó ip
static void build() {
    ip.reset(new Interpolator);
    VK(ip->init(f, dev, mp, FMT, W, H, flowScale = settings().flow));
    for (auto& s : slot) s = { newCmd(), newFence() };
    for (auto& b : ring) b = { newCmd(), newSem(), newFence() };
    screenW = W; screenH = H;
    if (scaleUsed) {
        // Resolución física real del monitor (rotada si procede); si falta, se estima desde el tamaño lógico de la ventana.
        const int outW = (home->rot & 1) ? home->physH : home->physW, outH = (home->rot & 1) ? home->physW : home->physH;
        const uint32_t tgtW = outW > 0 && home->w > 0 ? std::lround(outW * (layerW / (double)home->w)) : std::lround(layerW * (W / (double)homeW));
        const uint32_t tgtH = outH > 0 && home->hh > 0 ? std::lround(outH * (layerH / (double)home->hh)) : std::lround(layerH * (H / (double)homeH));
        const double fit = std::min(tgtW / (double)W, tgtH / (double)H);
        if (fit > 1.01) {
            screenW = std::max(W, tgtW); screenH = std::max(H, tgtH);
            upW = std::min<uint32_t>(std::lround(W * fit), screenW); upH = std::min<uint32_t>(std::lround(H * fit), screenH);
            const bool quality = scaleUsed == 2 && fit > 1.3 && float16; // la red dobla la imagen: para agrandar poco no compensa
            if (scaleUsed == 2 && !quality) LOG("FG_Scale: va con «rapido», %s", float16 ? "agranda menos de 1,3 veces" : "la GPU no puede con «calidad»");
            up.reset(new Escala);
            VK(up->init(f, dev, mp, FMT, quality, W, H, upW, upH));
            LOG("agranda %ux%u a %ux%u, %s", W, H, upW, upH, quality ? "calidad" : "rápido");
        } else LOG("FG_Scale: el juego ya llena la pantalla, no hay nada que agrandar. Póngalo en una ventana sin bordes y más pequeña");
    }
    begin(slot[0].c); ip->prepare(slot[0].c); if (up) up->prepare(slot[0].c); submit(slot[0].c, VK_NULL_HANDLE, VK_NULL_HANDLE, slot[0].done); wait(slot[0].done);

    VkSurfaceKHR vs; VkWaylandSurfaceCreateInfoKHR wi{ VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR, nullptr, 0, dpy, surf };
    VK(vkCreateWaylandSurfaceKHR(inst, &wi, nullptr, &vs));
    VkBool32 ok; vkGetPhysicalDeviceSurfaceSupportKHR(pd, fam, vs, &ok);
    VkSurfaceCapabilitiesKHR caps; VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, vs, &caps));
    uint32_t pmN = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(pd, vs, &pmN, nullptr);
    std::vector<VkPresentModeKHR> pms(pmN); vkGetPhysicalDeviceSurfacePresentModesKHR(pd, vs, &pmN, pms.data());
    const bool hasMailbox = std::find(pms.begin(), pms.end(), VK_PRESENT_MODE_MAILBOX_KHR) != pms.end();
    VkSwapchainCreateInfoKHR ci{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    ci.surface = vs; ci.minImageCount = std::max(caps.minImageCount, 4u); ci.imageFormat = FMT; ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = { screenW, screenH }; ci.imageArrayLayers = 1; ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT; ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR; // no se declara opaca: KWin deja de pedir cuadros a un juego totalmente tapado
    ci.presentMode = hasMailbox ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_FIFO_KHR; ci.clipped = VK_TRUE;
    VK(vkCreateSwapchainKHR(dev, &ci, nullptr, &swap));
    uint32_t n = 0; vkGetSwapchainImagesKHR(dev, swap, &n, nullptr);
    screen.resize(n); vkGetSwapchainImagesKHR(dev, swap, &n, screen.data());
    for (uint32_t i = 0; i < n; i++) ready.push_back(newSem());
    LOG("activo en «%s», %ux%u, x%d", target->title.c_str(), W, H, settings().mult);
}

// Cambió de tamaño o de pantalla: empezar de cero cuando se quede quieta.
static void restart() { hide(); arm(restartTimer, 300'000'000); }

static void targetChanged() {
    if (!layer) return;
    if (target->w != homeW || target->hh != homeH || outputOf(*target) != home) { restart(); return; }
    place(); wl_surface_commit(surf);
    if (!active(*target) && swap) hide();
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
    ci.imageType = VK_IMAGE_TYPE_2D; ci.format = FMT; ci.extent = { W, H, 1 }; ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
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
    const Settings cfg = settings();
    static bool restarting;
    if (cfg.flow != flowScale || cfg.scale != scaleUsed) { if (!restarting) { restarting = true; restart(); } return; }
    auto h = (spa_meta_header*)spa_buffer_find_meta_data(b->buffer, SPA_META_Header, sizeof(spa_meta_header));
    const int64_t pts = h && h->pts > 0 ? h->pts : now();
    const double gap = double(pts - lastPts);
    const bool steady = frame && gap > 0 && gap < 1e8; // tras un parón de más de 100 ms no se interpola
    lastPts = pts;
    static FrameMean mean; static int chosen = 1;
    if (steady) mean.add(gap); else mean = {};
    const double goal = cfg.target ? 1e9 / cfg.target : period; // ns por cuadro; aún sin saber los Hz, manda FG_Multiplier
    const bool fill = cfg.adaptive == 2 && goal > 0;
    if (steady) chosen = fill ? 1 + fillGaps(mean.value / goal, chosen > 1) : cfg.adaptive && goal > 0 ? adaptiveMultiplier(mean.value / goal, chosen) : cfg.mult;
    const int M = steady ? chosen : 1, s = frame++ % Interpolator::SLOTS;
    st.in++;
    // Si el juego pasa de lento a rápido aún puede quedar en cola algo de este hueco, que se va a reescribir.
    auto mine = [&](const Item& i) { bool m = i.img == ip->real(s); for (int k = 1; k < Interpolator::MAXM; k++) m |= i.img == ip->generated(s, k); return m; };
    plan.erase(std::remove_if(plan.begin(), plan.end(), mine), plan.end());

    const int64_t t0 = now(); st.late += (t0 - pts) / 1e6;
    pollfd p{ (int)b->buffer->datas[0].fd, POLLIN, 0 }; poll(&p, 1, 100); // KWin puede no haber terminado de dibujarlo
    VkImage src = import(b);
    VkCommandBuffer c = slot[s].c;
    begin(c);
    VkImageMemoryBarrier in{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                             VK_QUEUE_FAMILY_FOREIGN_EXT, fam, src, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);
    VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    VkImageCopy r{ l, {}, l, {}, { W, H, 1 } };
    f.CmdCopyImage(c, src, VK_IMAGE_LAYOUT_GENERAL, ip->real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    std::swap(in.srcQueueFamilyIndex, in.dstQueueFamilyIndex); in.srcAccessMask = in.dstAccessMask = 0; // y se le devuelve a KWin
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);

    // Las capturas llegan a saltos (KWin las hace al ritmo de la pantalla): el reparto sigue la duración media y solo se atrasa si no hay otra.
    // A 90 fps en 180 Hz las duraciones son 2, 2, 1 y 3 refrescos: una rara suelta no cambia el ritmo, dos seguidas sí.
    static bool odd;
    if (M == 1) dt = 0;
    else if (dt > 0 && gap > dt * 0.4 && gap < dt * 1.75) { dt += (gap - dt) * 0.1; odd = false; }
    else if (dt > 0 && !odd) odd = true;
    else { dt = gap; odd = false; }
    // Entre dos imágenes van refrescos enteros, y cada generado se calcula para el instante en que se verá: a 60 fps x2 en 180 Hz son 1 y 2 refrescos, y toca a 2/3 del camino.
    const double step = M == 1 ? 0 : period ? std::max(1.0, std::floor(dt / M / period + 0.05)) * period : dt / M;
    static const int64_t birth = pts; static Smoother flow; static double lat; Smoother::Out o[Smoother::MAX]; int n = 0;
    const bool smooth = (cfg.smooth || fill) && M > 1;
    if (smooth) {
        if (flow.live && flow.next) flow.next = (grid(birth + int64_t(flow.next * 1e6)) - birth) / 1e6;
        n = flow.plan((pts - birth) / 1e6, lat, M, period / 1e6, o, fill ? std::max(goal, double(period)) / 1e6 : 0);
        float t[Smoother::MAX]; int made = 0; for (int k = 0; k < n; k++) if (o[k].t < 1) t[made++] = o[k].t;
        ip->record(c, s, made, t, cfg.perf, 2 * cfg.ui);
    } else {
        flow.live = false;
        ip->record(c, s, M, cfg.perf, 2 * cfg.ui, M > 1 ? std::min(step / dt, 1.0 / M) : 0);
    }
    submit(c, VK_NULL_HANDLE, VK_NULL_HANDLE, slot[s].done);
    wait(slot[s].done);
    const int64_t t = now(); st.gpu += (t - t0) / 1e6;
    aim(t);
    lat += ((t - pts) / 1e6 - lat) * (lat == 0 ? 1 : (t - pts) / 1e6 > lat ? 0.3 : 0.05);
    if (smooth) {
        for (int k = 0, made = 0; k < n; k++) {
            const bool real = o[k].t == 1;
            plan.push_back({ real ? ip->real(s) : ip->generated(s, ++made), lastAt = birth + int64_t(o[k].at * 1e6), pts, real });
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
        if (hurry && k < M && at < lastAt + period * 3 / 4) continue;
        const int64_t a = M > 1 ? snap(at) : at;
        if (!first) first = a;
        if (a) plan.push_back({ k < M ? ip->generated(s, k) : ip->real(s), a, pts, k == M });
    }
    spare = M > 1 && period && first - t > period * (0.95 + lane() - phase) ? spare + 1 : 0;
    st.buf += (plan.empty() ? 0 : plan.back().at - t) / 1e6;
    tick();
}

static const spa_pod* enumFormat(spa_pod_builder& b) {
    spa_pod_frame fo, ch;
    spa_pod_builder_push_object(&b, &fo, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    spa_pod_builder_add(&b, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
                        SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(3, SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRx), 0);
    spa_pod_builder_prop(&b, SPA_FORMAT_VIDEO_modifier, SPA_POD_PROP_FLAG_MANDATORY | SPA_POD_PROP_FLAG_DONT_FIXATE);
    spa_pod_builder_push_choice(&b, &ch, SPA_CHOICE_Enum, 0);
    spa_pod_builder_long(&b, modifiers[0]);
    for (auto m : modifiers) spa_pod_builder_long(&b, m);
    spa_pod_builder_pop(&b, &ch);
    spa_rectangle s0{ 1920, 1080 }, s1{ 1, 1 }, s2{ 16384, 16384 };
    spa_fraction any{ 0, 1 }, top{ 1000, 1 };
    spa_pod_builder_add(&b, SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&s0, &s1, &s2), SPA_FORMAT_VIDEO_framerate, SPA_POD_Fraction(&any),
                        SPA_FORMAT_VIDEO_maxFramerate, SPA_POD_CHOICE_RANGE_Fraction(&top, &any, &top), 0);
    return (spa_pod*)spa_pod_builder_pop(&b, &fo);
}

static const pw_stream_events streamL = [] {
    pw_stream_events e{}; e.version = PW_VERSION_STREAM_EVENTS;
    e.state_changed = [](void*, pw_stream_state, pw_stream_state s, const char* err) { 
        if (s != PW_STREAM_STATE_ERROR) return;
        const std::string why = err ? err : "error";
        wl_display_roundtrip(dpy); // si es que se cerró la ventana, KWin lo cuenta ahora y se sale por «unmapped»
        die("captura: %s", why.c_str());
    };
    e.param_changed = [](void*, uint32_t id, const spa_pod* p) {
        if (!p || id != SPA_PARAM_Format) return;
        spa_video_info_raw i{}; if (spa_format_video_raw_parse(p, &i) < 0) die("formato de captura desconocido");
        if (settings().log) LOG("captura %ux%u %s, modificador %llx, tope %u/%u fps%s", i.size.width, i.size.height, spa_debug_type_find_name(spa_type_video_format, i.format),
                       (unsigned long long)i.modifier, i.max_framerate.num, i.max_framerate.denom, i.flags & SPA_VIDEO_FLAG_MODIFIER_FIXATION_REQUIRED ? ", por fijar" : "");
        if (W && (i.size.width != W || i.size.height != H)) { restart(); return; }
        modifier = i.modifier;
        if (!W) { W = i.size.width; H = i.size.height; if (W < 64 || H < 64) die("ventana demasiado pequeña"); build(); }
        uint8_t buf[1024]; spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
        const spa_pod* ps[] = {
            (spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_buffers, SPA_POD_CHOICE_RANGE_Int(4, 3, 8),
                                                 SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_DmaBuf)),
            (spa_pod*)spa_pod_builder_add_object(&b, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
                                                 SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_header))) };
        pw_stream_update_params(stream, ps, 2);
    };
    e.add_buffer = [](void*, pw_buffer* b) { b->user_data = new Import; };
    e.remove_buffer = [](void*, pw_buffer* b) {
        auto i = (Import*)b->user_data; // onFrame espera a la GPU antes de volver: ya nadie lo lee
        f.DestroyImage(dev, i->img, nullptr); f.FreeMemory(dev, i->mem, nullptr); delete i;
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
        if (active(*target) && target->w == homeW && target->hh == homeH) onFrame(last);
        pw_stream_queue_buffer(stream, last);
    };
    return e;
}();

static void capture(uint32_t node) {
    auto core = pw_context_connect(pw_context_new(pw_main_loop_get_loop(mainLoop), nullptr, 0), nullptr, 0);
    if (!core) die("PipeWire no responde");
    stream = pw_stream_new(core, "freegeneration", pw_properties_new(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Screen", nullptr));
    static spa_hook hook; pw_stream_add_listener(stream, &hook, &streamL, nullptr);
    uint8_t buf[4096]; spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, sizeof buf);
    const spa_pod* p = enumFormat(b);
    if (pw_stream_connect(stream, PW_DIRECTION_INPUT, node, pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_DONT_RECONNECT), &p, 1) < 0) die("no se pudo abrir la captura");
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
    const int s = settings().freesync;
    if (s == 1 || (s < 0 && access(cache("freesync").c_str(), F_OK))) return;
    int v = policy(o.name);
    if (v == 0) return;
    FILE* a = v < 0 ? nullptr : fopen(cache("freesync.antes").c_str(), "a");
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
static constexpr int STOPPED = 75; // este proceso solo vino a parar al otro
static void toggle(bool stop = true) {
    std::string path = std::string(getenv("XDG_RUNTIME_DIR") ? getenv("XDG_RUNTIME_DIR") : "/tmp") + "/freegeneration.pid";
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) die("no se puede crear %s", path.c_str());
    char t[32] = {};
    if (flock(fd, LOCK_EX | LOCK_NB)) { if (stop && read(fd, t, 31) > 0 && atoi(t) > 1) kill(atoi(t), SIGTERM); exit(STOPPED); }
    if (ftruncate(fd, 0) || dprintf(fd, "%d", getpid()) < 0) die("no se puede escribir %s", path.c_str());
}

// El lanzador marca el entorno del juego, que heredan todos sus procesos, también dentro de Wine y del contenedor de Steam.
static bool ofGame(uint32_t pid, int game) {
    FILE* e = fopen(("/proc/" + std::to_string(pid) + "/environ").c_str(), "r"); if (!e) return false;
    std::string s; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, e))) s.append(b, n);
    fclose(e);
    return (std::string(1, '\0') + s).find(std::string(1, '\0') + "FREEGENERATION_JUEGO=" + std::to_string(game) + '\0') != s.npos;
}

// Espera a que una ventana del juego lleve dos segundos delante sin cambiar de tamaño: así se salta la mayoría de presentaciones.
static Window* waitFor(int game) {
    Window* last = nullptr; int w = 0, h = 0;
    for (int still = 0;; usleep(500'000)) {
        if (kill(game, 0) && errno == ESRCH) { unlink(cache("dentro").c_str()); exit(STOPPED); } // el juego se cerró, quizá a lo bruto
        if (wl_display_roundtrip(dpy) < 0 || wl_display_roundtrip(dpy) < 0) exit(STOPPED); // las ventanas nuevas y sus datos
        Window* now = nullptr;
        for (auto& i : windows) if (active(i) && i.w >= 640 && i.hh >= 360 && ofGame(i.pid, game)) now = &i;
        still = !byLayer() && now && now == last && now->w == w && now->hh == h ? still + 1 : 0;
        if (still == (settings().inside ? 20 : 4)) {
            if (settings().inside && access(cache("motivo").c_str(), F_OK)) tell("motivo", "por dentro no llegó a arrancar; casi siempre es porque el juego usa OpenGL o es de 32 bits");
            return now;
        } // por dentro, 10 s de margen a la capa: solo entra si ella no puede (HLG, OpenGL, 32 bits)
        if ((last = now)) { w = now->w; h = now->hh; }
    }
}

int main(int argc, char** argv) { // sin argumentos: el atajo; «--juego PID»: lo pone el lanzador; un uuid: la ventana al reiniciarse
    const int game = argc == 3 && !strcmp(argv[1], "--juego") ? atoi(argv[2]) : 0;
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
            freesyncRestore();
            if (game && WIFEXITED(r) && !WEXITSTATUS(r)) continue; // el juego cerró esa ventana: a por la siguiente. Con el atajo muere por señal y no vuelve
            return WIFEXITED(r) ? WEXITSTATUS(r) : 1;
        }
        break;
    }
    if (!game) toggle();
    for (auto v : { "DISABLE_LSFGVK", "DISABLE_MANGOHUD", "DISABLE_FREEGENERATION" }) setenv(v, "1", 1); // que ninguna otra capa se enganche a nuestros cuadros
    pw_init(&argc, &argv);
    dpy = wl_display_connect(nullptr);
    if (!dpy) die("no hay sesión de Wayland");
    wl_registry_add_listener(wl_display_get_registry(dpy), &regL, nullptr);
    wl_display_roundtrip(dpy);
    if (!caster || !wm || !shell || !outMgr || !porter || !comp) die("KWin no da permiso o no es Plasma 6: reinstale con instalar.fish");
    org_kde_plasma_window_management_add_listener(wm, &wmL, nullptr);
    for (auto& o : outputs) zxdg_output_v1_add_listener(zxdg_output_manager_v1_get_xdg_output(outMgr, o.h), &outL, &o);
    for (int i = 0; i < 3; i++) wl_display_roundtrip(dpy); // lista de ventanas, luego sus datos
    if (!game) for (auto& w : windows) if (argc > 1 ? w.uuid == argv[1] : active(w)) target = &w;
    if (game) { target = waitFor(game); toggle(false); }
    if (argc != 2) freesyncRestore(); // por si el PC se apagó a medias; ya con el candado
    if (!target && argc == 2) exit(0); // se cerró mientras se reiniciaba
    if (!target) die("no hay ventana activa");
    unlink(cache("fallo").c_str());
    if (outputOf(*target) == nullptr || target->w < 64 || target->hh < 64) die("la ventana no se puede capturar");

    mainLoop = pw_main_loop_new(nullptr);
    pw_loop* loop = pw_main_loop_get_loop(mainLoop);
    showTimer = pw_loop_add_timer(loop, [](void*, uint64_t) { tick(); }, nullptr);
    static char** args = argv;
    restartTimer = pw_loop_add_timer(loop, [](void*, uint64_t) {
        if (outputOf(*target) != home) freesyncRestore(); // si se mudó de pantalla, no dejar FreeSync apagado en la anterior
        char self[4096] = {}; if (readlink("/proc/self/exe", self, sizeof self - 1) < 0) exit(1);
        execl(self, args[0], target->uuid.c_str(), nullptr); exit(1);
    }, nullptr);
    initVulkan();
    freesyncOff(*outputOf(*target));
    makeLayer();
    static const zkde_screencast_stream_unstable_v1_listener sl = {
        [](void*, zkde_screencast_stream_unstable_v1*) { exit(0); },
        [](void*, zkde_screencast_stream_unstable_v1*, uint32_t node) { capture(node); },
        [](void*, zkde_screencast_stream_unstable_v1*, const char* e) { die("KWin no deja capturar: %s", e); } };
    zkde_screencast_stream_unstable_v1_add_listener(zkde_screencast_unstable_v1_stream_window(caster, target->uuid.c_str(), ZKDE_SCREENCAST_UNSTABLE_V1_POINTER_HIDDEN), &sl, nullptr);

    pw_loop_enter(loop);
    pw_loop_add_io(loop, wl_display_get_fd(dpy), SPA_IO_IN | SPA_IO_ERR | SPA_IO_HUP, false, [](void*, int, uint32_t m) {
        if (m & (SPA_IO_ERR | SPA_IO_HUP)) exit(0);
        if (wl_display_prepare_read(dpy) == 0) wl_display_read_events(dpy);
    }, nullptr);
    if (settings().inside) { // la capa puede despertar más tarde, p. ej. tras un lanzador con ventana propia
        timespec s{ 1, 0 };
        pw_loop_update_timer(loop, pw_loop_add_timer(loop, [](void*, uint64_t) { if (byLayer()) exit(0); }, nullptr), &s, &s, false);
    }
    for (;;) { // Mesa lee del mismo conector: puede haber avisos nuestros ya leídos
        if (wl_display_dispatch_pending(dpy) < 0) die("KWin cerró la conexión: %d", wl_display_get_error(dpy));
        wl_display_flush(dpy);
        pw_loop_iterate(loop, -1);
    }
}
