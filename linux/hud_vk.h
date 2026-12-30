// Menú HUD in-game estilo OptiScaler para la capa Vulkan (100 % compute shader, 0 dependencias externas).
// Se activa/oculta con Insert, Escape (cerrar) o el archivo ~/.cache/freegeneration/hud-toggle.
// Cuando está oculto, tiene 0 coste de GPU (ni asigna recursos Vulkan ni ejecuta pases).
#pragma once
#include "interpolator_vk.h"
#include "../ajustes.h"
#include "../fps.h"
#include "HudOverlay.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/input.h>
#include <map>
#include <string>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace fg_hud {

inline std::atomic<bool>& visibleFlag() {
    static std::atomic<bool> v{ false };
    return v;
}

inline std::atomic<int>& selectedItem() {
    static std::atomic<int> v{ 0 };
    return v;
}

// ---------------------------------------------------------------- persistencia atómica

inline std::string profilesDir() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg) return std::string(xdg) + "/freegeneration/perfiles";
    const char* h = getenv("HOME");
    return std::string(h ? h : "") + "/.config/freegeneration/perfiles";
}

inline void mkdirP(const std::string& path) {
    if (path.empty()) return;
    std::string cur;
    cur.reserve(path.size());
    for (size_t i = 0; i < path.size(); i++) {
        cur.push_back(path[i]);
        if ((path[i] == '/' && i > 0) || i + 1 == path.size()) {
            mkdir(cur.c_str(), 0755);
        }
    }
}

inline bool writeFileAtomic(const std::string& path, const std::string& content) {
    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) return false;
    const size_t n = content.size();
    const bool ok = (n == 0 || fwrite(content.data(), 1, n, f) == n) && fflush(f) == 0 && !ferror(f);
    if (fclose(f) != 0 || !ok) {
        unlink(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

inline void upsertKeyValue(const std::string& path, const std::string& key, const std::string& val) {
    std::vector<std::string> lines;
    bool replaced = false;
    if (FILE* f = fopen(path.c_str(), "r")) {
        char buf[512];
        while (fgets(buf, sizeof buf, f)) {
            std::string line(buf);
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
            if (line.empty()) continue;
            if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == '=') {
                if (!replaced) {
                    lines.push_back(key + "=" + val);
                    replaced = true;
                }
            } else {
                lines.push_back(std::move(line));
            }
        }
        fclose(f);
    }
    if (!replaced) lines.push_back(key + "=" + val);
    std::string out;
    for (const auto& l : lines) { out += l; out.push_back('\n'); }
    writeFileAtomic(path, out);
}

inline std::string activeGameKey() {
    FILE* f = fopen(cache("juego").c_str(), "r");
    if (!f) return {};
    char buf[512];
    const bool got = fgets(buf, sizeof buf, f) != nullptr;
    fclose(f);
    if (!got) return {};
    std::string line(buf);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    const size_t sp = line.find(' ');
    if (sp == std::string::npos || sp + 1 >= line.size()) return {};
    std::string key = line.substr(sp + 1);
    while (!key.empty() && key.front() == ' ') key.erase(key.begin());
    if (key.empty() || key[0] == '.' || key.find('/') != std::string::npos || key.find("..") != std::string::npos) return {};
    return key;
}

inline void persistSetting(const std::string& key, const std::string& val) {
    const char* h = getenv("HOME");
    if (!h || !*h) return;
    mkdirP(std::string(h) + "/.cache/freegeneration");
    upsertKeyValue(cache("ajustes"), key, val);
    const std::string gk = activeGameKey();
    if (!gk.empty()) {
        const std::string pdir = profilesDir();
        mkdirP(pdir);
        upsertKeyValue(pdir + "/" + gk, key, val);
    }
}

inline void persistPaused(bool paused) {
    const char* h = getenv("HOME");
    if (!h || !*h) return;
    mkdirP(std::string(h) + "/.cache/freegeneration");
    const std::string p = cache("parado");
    if (paused) {
        int fd = open(p.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0600);
        if (fd >= 0) close(fd);
    } else {
        unlink(p.c_str());
    }
}

struct HudSettings {
    Settings base{};
    bool lowLatency = false;
    bool extrapolate = false;
};

inline bool parseBoolVal(const char* v, bool& out) {
    if (!v) return false;
    if (std::strcmp(v, "1") == 0 || std::strcmp(v, "true") == 0 || std::strcmp(v, "TRUE") == 0) {
        out = true;
        return true;
    }
    if (std::strcmp(v, "0") == 0 || std::strcmp(v, "false") == 0 || std::strcmp(v, "FALSE") == 0) {
        out = false;
        return true;
    }
    return false;
}

inline HudSettings readSettingsFresh() {
    HudSettings hs{};
    hs.base.off = access(cache("parado").c_str(), F_OK) == 0;
    if (FILE* f = fopen(cache("ajustes").c_str(), "r")) {
        char n[32], v[32];
        while (fscanf(f, " %31[^=\n]=%31[^\n]", n, v) == 2) {
            hs.base.set(n, v);
            if (std::strcmp(n, "FG_LOW_LATENCY") == 0) parseBoolVal(v, hs.lowLatency);
            else if (std::strcmp(n, "FG_EXTRAPOLATE") == 0) parseBoolVal(v, hs.extrapolate);
        }
        fclose(f);
    }
    return hs;
}

// ---------------------------------------------------------------- entrada de teclado (X11 dlopen + evdev + archivo)

class HudInput {
public:
    enum Action { ACT_TOGGLE = 0, ACT_CLOSE, ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_ENTER, ACT_BENCH, ACT_FPS, ACT_COUNT };

private:
    using FnOpenDisplay = void* (*)(const char*);
    using FnCloseDisplay = int (*)(void*);
    using FnQueryKeymap = int (*)(void*, char[32]);
    using FnKeysymToKeycode = unsigned char (*)(void*, unsigned long);
    using FnGetInputFocus = int (*)(void*, unsigned long*, int*);
    using FnXcbConnect = void* (*)(const char*, int*);
    using FnXcbGrabKey = unsigned (*)(void*, uint8_t, uint32_t, uint16_t, uint8_t, uint8_t, uint8_t);
    using FnXcbPoll = void* (*)(void*);
    using FnXcbConn = void (*)(void*);

    void* x11Lib = nullptr;
    void* x11Dpy = nullptr;
    FnCloseDisplay pXCloseDisplay = nullptr;
    FnQueryKeymap pXQueryKeymap = nullptr;
    FnGetInputFocus pXGetInputFocus = nullptr;
    void* xcbLib = nullptr;
    void* xcbGrabs = nullptr;           // conexión que retiene las teclas del menú; cerrarla las suelta
    FnXcbPoll pXcbPoll = nullptr;
    FnXcbConn pXcbDisconnect = nullptr;
    unsigned char kc[ACT_COUNT][2] = {};
    unsigned char shiftKc[2] = {};
    bool evShiftL = false, evShiftR = false;
    bool x11Prev[ACT_COUNT] = {};
    Clock::time_point x11DownAt[ACT_COUNT] = {};
    Clock::time_point lastFired[ACT_COUNT] = {};
    Clock::time_point nextPoll{};
    std::vector<int> evFds;
    bool initialized = false;

    template <class Fn>
    static Fn loadSym(void* lib, const char* name) {
        void* sym = dlsym(lib, name);
        Fn fn = nullptr;
        static_assert(sizeof(fn) == sizeof(sym), "Function pointer size mismatch");
        std::memcpy(&fn, &sym, sizeof(fn));
        return fn;
    }

    static bool x11KeyDown(const char keys[32], unsigned char code) {
        return code != 0 && ((keys[code >> 3] & (1 << (code & 7))) != 0);
    }

    static bool testBit(const unsigned char* bits, size_t nbytes, unsigned int bit) {
        return (bit / 8u) < nbytes && ((bits[bit / 8u] >> (bit & 7u)) & 1u) != 0u;
    }

    void openEvdev() {
        DIR* dir = opendir("/dev/input");
        if (!dir) return;
        while (const dirent* de = readdir(dir)) {
            if (std::strncmp(de->d_name, "event", 5) != 0) continue;
            std::string path = std::string("/dev/input/") + de->d_name;
            int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            unsigned char evBits[(EV_MAX + 7) / 8 + 1] = {};
            unsigned char keyBits[(KEY_MAX + 7) / 8 + 1] = {};
            const bool hasEv = ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) >= 0 && testBit(evBits, sizeof(evBits), EV_KEY);
            const bool hasKeys = hasEv && ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) >= 0 &&
                                 (testBit(keyBits, sizeof(keyBits), KEY_INSERT) ||
                                  (testBit(keyBits, sizeof(keyBits), KEY_ESC) && testBit(keyBits, sizeof(keyBits), KEY_UP)));
            if (!hasKeys) {
                close(fd);
                continue;
            }
            // Drenar eventos antiguos acumulados antes de arrancar
            struct input_event ev;
            while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {}
            evFds.push_back(fd);
        }
        closedir(dir);
    }

    void openX11() {
        const char* disp = getenv("DISPLAY");
        if (!disp || !*disp) return;
        x11Lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
        if (!x11Lib) return;
        auto pOpen = loadSym<FnOpenDisplay>(x11Lib, "XOpenDisplay");
        pXCloseDisplay = loadSym<FnCloseDisplay>(x11Lib, "XCloseDisplay");
        pXQueryKeymap = loadSym<FnQueryKeymap>(x11Lib, "XQueryKeymap");
        auto pKs = loadSym<FnKeysymToKeycode>(x11Lib, "XKeysymToKeycode");
        pXGetInputFocus = loadSym<FnGetInputFocus>(x11Lib, "XGetInputFocus");
        if (!pOpen || !pXCloseDisplay || !pXQueryKeymap || !pKs) {
            dlclose(x11Lib);
            x11Lib = nullptr;
            return;
        }
        x11Dpy = pOpen(nullptr);
        if (!x11Dpy) {
            dlclose(x11Lib);
            x11Lib = nullptr;
            return;
        }
        xcbLib = dlopen("libxcb.so.1", RTLD_LAZY | RTLD_LOCAL);
        // Keysyms X11 estándar (sin incluir headers de X11)
        kc[ACT_TOGGLE][0] = pKs(x11Dpy, 0xff63UL); // XK_Insert
        kc[ACT_TOGGLE][1] = pKs(x11Dpy, 0xff9eUL); // XK_KP_Insert
        kc[ACT_CLOSE][0]  = pKs(x11Dpy, 0xff1bUL); // XK_Escape
        kc[ACT_UP][0]     = pKs(x11Dpy, 0xff52UL); // XK_Up
        kc[ACT_UP][1]     = pKs(x11Dpy, 0xff97UL); // XK_KP_Up
        kc[ACT_DOWN][0]   = pKs(x11Dpy, 0xff54UL); // XK_Down
        kc[ACT_DOWN][1]   = pKs(x11Dpy, 0xff99UL); // XK_KP_Down
        kc[ACT_LEFT][0]   = pKs(x11Dpy, 0xff51UL); // XK_Left
        kc[ACT_LEFT][1]   = pKs(x11Dpy, 0xff96UL); // XK_KP_Left
        kc[ACT_RIGHT][0]  = pKs(x11Dpy, 0xff53UL); // XK_Right
        kc[ACT_RIGHT][1]  = pKs(x11Dpy, 0xff98UL); // XK_KP_Right
        kc[ACT_ENTER][0]  = pKs(x11Dpy, 0xff0dUL); // XK_Return
        kc[ACT_ENTER][1]  = pKs(x11Dpy, 0xff8dUL); // XK_KP_Enter
        kc[ACT_FPS][0]    = pKs(x11Dpy, 0xffc0UL); // XK_F3 (requiere Shift)
        kc[ACT_BENCH][0]  = pKs(x11Dpy, 0xffc4UL); // XK_F7
        shiftKc[0]        = pKs(x11Dpy, 0xffe1UL); // XK_Shift_L
        shiftKc[1]        = pKs(x11Dpy, 0xffe2UL); // XK_Shift_R

        char keys[32] = {};
        pXQueryKeymap(x11Dpy, keys);
        const bool shiftDown = x11KeyDown(keys, shiftKc[0]) || x11KeyDown(keys, shiftKc[1]);
        for (int a = 0; a < ACT_COUNT; a++) {
            const bool down = x11KeyDown(keys, kc[a][0]) || x11KeyDown(keys, kc[a][1]);
            x11Prev[a] = (a == ACT_FPS) ? (down && shiftDown) : down;
        }
    }

    // Con el menú abierto, sus teclas no llegan a la ventana con foco. Son reservas por tecla y ventana: Alt+Tab y las
    // demás teclas siguen igual. Por xcb porque un error de Xlib (ventana ya cerrada) terminaría el juego.
    void grabKeys() {
        unsigned long win = 0; int revert = 0;
        if (!xcbLib || !pXGetInputFocus) return;
        pXGetInputFocus(x11Dpy, &win, &revert);
        if (win <= 1) return; // None o PointerRoot: el foco no está en una ventana X
        auto pConnect = loadSym<FnXcbConnect>(xcbLib, "xcb_connect");
        auto pGrab = loadSym<FnXcbGrabKey>(xcbLib, "xcb_grab_key");
        auto pFlush = loadSym<int (*)(void*)>(xcbLib, "xcb_flush");
        pXcbPoll = loadSym<FnXcbPoll>(xcbLib, "xcb_poll_for_event");
        pXcbDisconnect = loadSym<FnXcbConn>(xcbLib, "xcb_disconnect");
        if (!pConnect || !pGrab || !pFlush || !pXcbPoll || !pXcbDisconnect) return;
        xcbGrabs = pConnect(nullptr, nullptr);
        for (int a = 0; a < ACT_COUNT; a++) {
            if (a == ACT_FPS) continue; // Shift+F3: no reservar F3 solo
            for (unsigned char code : kc[a])
                if (code) pGrab(xcbGrabs, 0, (uint32_t)win, 1 << 15 /* AnyModifier */, code, 1, 1 /* Async */);
        }
        pFlush(xcbGrabs);
    }

    void releaseKeys() {
        if (xcbGrabs) pXcbDisconnect(xcbGrabs);
        xcbGrabs = nullptr;
    }

    bool tryFire(Action a, Clock::time_point now, int debounceMs) {
        if (lastFired[a].time_since_epoch().count() != 0 &&
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFired[a]).count() < debounceMs) {
            return false;
        }
        lastFired[a] = now;
        return true;
    }

public:
    void init() {
        if (initialized) return;
        initialized = true;
        openX11();
        openEvdev();
    }

    void shutdown() {
        for (int fd : evFds) close(fd);
        evFds.clear();
        evShiftL = evShiftR = false;
        releaseKeys();
        if (xcbLib) dlclose(xcbLib);
        xcbLib = nullptr;
        if (x11Dpy && pXCloseDisplay) {
            pXCloseDisplay(x11Dpy);
            x11Dpy = nullptr;
        }
        if (x11Lib) {
            dlclose(x11Lib);
            x11Lib = nullptr;
        }
        pXCloseDisplay = nullptr;
        pXQueryKeymap = nullptr;
        initialized = false;
    }

    ~HudInput() { shutdown(); }

    bool poll(bool hudOpen, bool out[ACT_COUNT]) {
        const auto now = Clock::now();
        if (now < nextPoll) return false;
        nextPoll = now + std::chrono::milliseconds(16);

        bool any = false;
        for (int a = 0; a < ACT_COUNT; a++) out[a] = false;

        // Ruta 3: trigger atómico por archivo ~/.cache/freegeneration/hud-toggle y bench-toggle
        if (unlink(cache("hud-toggle").c_str()) == 0) {
            if (tryFire(ACT_TOGGLE, now, 120)) {
                out[ACT_TOGGLE] = true;
                any = true;
            }
        }
        if (unlink(cache("fps-toggle").c_str()) == 0 && tryFire(ACT_FPS, now, 150)) {
            out[ACT_FPS] = true;
            any = true;
        }
        if (unlink(cache("bench-toggle").c_str()) == 0) {
            if (tryFire(ACT_BENCH, now, 250)) {
                out[ACT_BENCH] = true;
                any = true;
            }
        }

        // Ruta 1: X11 vía dlopen (Proton / Steam / XWayland)
        if (x11Dpy && pXQueryKeymap) {
            if (!hudOpen) releaseKeys();
            else if (!xcbGrabs) grabKeys();
            else while (void* e = pXcbPoll(xcbGrabs)) free(e);
            char keys[32] = {};
            pXQueryKeymap(x11Dpy, keys);
            const bool shiftDown = x11KeyDown(keys, shiftKc[0]) || x11KeyDown(keys, shiftKc[1]);
            for (int a = 0; a < ACT_COUNT; a++) {
                const bool rawDown = x11KeyDown(keys, kc[a][0]) || x11KeyDown(keys, kc[a][1]);
                const bool down = (a == ACT_FPS) ? (rawDown && shiftDown) : rawDown;
                const bool isArrow = (a == ACT_UP || a == ACT_DOWN || a == ACT_LEFT || a == ACT_RIGHT);
                const int deb = isArrow ? 90 : 250;
                if (down && !x11Prev[a]) {
                    x11DownAt[a] = now;
                    if ((hudOpen || a == ACT_TOGGLE || a == ACT_BENCH || a == ACT_FPS) && tryFire((Action)a, now, deb)) {
                        out[a] = true;
                        any = true;
                    }
                } else if (down && x11Prev[a] && isArrow && hudOpen) {
                    const auto heldMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - x11DownAt[a]).count();
                    if (heldMs >= 350 && tryFire((Action)a, now, 95)) {
                        out[a] = true;
                        any = true;
                    }
                }
                x11Prev[a] = down;
            }
        }

        // Ruta 2: evdev no bloqueante (Wayland nativo / Gamescope / SteamOS)
        for (int fd : evFds) {
            struct input_event ev;
            while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if (ev.type != EV_KEY) continue;
                if (ev.code == KEY_LEFTSHIFT) { evShiftL = (ev.value != 0); continue; }
                if (ev.code == KEY_RIGHTSHIFT) { evShiftR = (ev.value != 0); continue; }
                if (ev.value != 1 && ev.value != 2) continue;
                Action act = ACT_COUNT;
                bool allowRepeat = false;
                switch (ev.code) {
                    case KEY_INSERT:  act = ACT_TOGGLE; break;
                    case KEY_ESC:     act = ACT_CLOSE; break;
                    case KEY_UP:      act = ACT_UP; allowRepeat = true; break;
                    case KEY_DOWN:    act = ACT_DOWN; allowRepeat = true; break;
                    case KEY_LEFT:    act = ACT_LEFT; allowRepeat = true; break;
                    case KEY_RIGHT:   act = ACT_RIGHT; allowRepeat = true; break;
                    case KEY_ENTER:
                    case KEY_KPENTER: act = ACT_ENTER; break;
                    case KEY_F3:      if (evShiftL || evShiftR) act = ACT_FPS; break;
                    case KEY_F7:      act = ACT_BENCH; break;
                    default: break;
                }
                if (act == ACT_COUNT) continue;
                if (ev.value == 2 && (!allowRepeat || !hudOpen)) continue;
                if (!hudOpen && act != ACT_TOGGLE && act != ACT_BENCH && act != ACT_FPS) continue;
                const int deb = allowRepeat ? 90 : 250;
                if (tryFire(act, now, deb)) {
                    out[act] = true;
                    any = true;
                }
            }
        }

        return any;
    }
};

// ---------------------------------------------------------------- overlay Vulkan 100 % compute

struct Telemetry {
    double realFps = 0.0;
    double outFps = 0.0;
    double hz = 0.0;
    double gpuMs = 0.0;
    bool fp16 = false;
    bool antiLag = false;
    bool presentWait = false;
    bool fifoRelaxed = false;
    float sharpen = 0.0f;
    bool paused = false;
    bool benchActive = false;
    double benchSec = 0.0;
    bool showFps = false;
};

class HudOverlay {
    static constexpr uint32_t MAX_ROWS = 20;
    static constexpr uint32_t MAX_COLS = 48;
    static constexpr int NUM_ITEMS = 13;
    static constexpr uint32_t ROW_COUNT = 4u + static_cast<uint32_t>(NUM_ITEMS); // 17 filas (<= MAX_ROWS)
    static_assert(ROW_COUNT <= MAX_ROWS, "HudOverlay::ROW_COUNT exceeds MAX_ROWS");
    static constexpr uint32_t MAX_SETS = Interpolator::SLOTS * Interpolator::MAXM + 6;

    struct alignas(16) Ubo {
        uint32_t meta[4];               // imgW, imgH, scale, numRows (1 = mini-pill FPS)
        uint32_t box[4];                // panelX, panelY, panelW, panelH
        uint32_t state[4];              // selectedRow, active, valueCol, dimMask
        uint32_t text[MAX_ROWS][12];    // 20 filas * 3 uvec4 = 48 ASCII chars por fila
    };
    static_assert(sizeof(Ubo) == 1008, "HudOverlay::Ubo std140 size mismatch");

    struct SrcEntry {
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet ds = VK_NULL_HANDLE;
    };

    const DevFns* f = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    PFN_vkGetDeviceProcAddr gdpa = nullptr;
    VkPhysicalDeviceMemoryProperties mp{};
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 0, h = 0, hdr = 0;

    // Funciones Vulkan extra para UBO (cargadas vía gdpa para no tocar DevFns en interpolator_vk.h)
    PFN_vkCreateBuffer pCreateBuffer = nullptr;
    PFN_vkDestroyBuffer pDestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements pGetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory pBindBufferMemory = nullptr;
    PFN_vkCmdUpdateBuffer pCmdUpdateBuffer = nullptr;

    bool gpuReady = false;
    bool gpuFailed = false;
    VkSampler smp = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkImage hudOut = VK_NULL_HANDLE;
    VkDeviceMemory hudMem = VK_NULL_HANDLE;
    VkImageView hudView = VK_NULL_HANDLE;
    VkBuffer uboBuf = VK_NULL_HANDLE;
    VkDeviceMemory uboMem = VK_NULL_HANDLE;
    std::map<VkImage, SrcEntry> sets;

    HudInput input;
    HudSettings cfg{};
    Clock::time_point nextRefresh{};
    bool benchToggleReq = false;

    static void clearRow(Ubo& u, uint32_t row) {
        if (row >= MAX_ROWS) return;
        std::memset(u.text[row], ' ', MAX_COLS);
    }

    static void putText(Ubo& u, uint32_t row, uint32_t col, const char* s) {
        if (row >= MAX_ROWS || !s) return;
        uint8_t* dst = reinterpret_cast<uint8_t*>(u.text[row]);
        for (; *s && col < MAX_COLS; s++, col++) {
            unsigned char c = static_cast<unsigned char>(*s);
            dst[col] = (c >= 32 && c <= 126) ? c : static_cast<uint8_t>('?');
        }
    }

    static void putRight(Ubo& u, uint32_t row, uint32_t endCol, const char* s) {
        if (!s) return;
        const size_t len = std::strlen(s);
        const uint32_t start = len < endCol ? (endCol - static_cast<uint32_t>(len)) : 0u;
        putText(u, row, start, s);
    }

    static void formatFixed2(char* buf, size_t n, int hundredths) {
        if (hundredths < 0) hundredths = 0;
        std::snprintf(buf, n, "%d.%02d", hundredths / 100, hundredths % 100);
    }

    static void formatFixed1(char* buf, size_t n, int tenths) {
        if (tenths < 0) tenths = 0;
        std::snprintf(buf, n, "%d.%d", tenths / 10, tenths % 10);
    }

    void adjustItem(int item, int dir, bool wrapRange) {
        char buf[32];
        switch (item) {
            case 0: // Estado: Activo / Pausado
                cfg.base.off = !cfg.base.off;
                persistPaused(cfg.base.off);
                break;
            case 1: // Multiplicador: 1x .. 6x
                cfg.base.mult = ((cfg.base.mult - 1 + dir + 6) % 6) + 1;
                std::snprintf(buf, sizeof buf, "%d", cfg.base.mult);
                persistSetting("FG_MULTIPLIER", buf);
                break;
            case 2: // Modo: Fijo / Adaptativo / Rellenar
                cfg.base.adaptive = (cfg.base.adaptive + dir + 3) % 3;
                std::snprintf(buf, sizeof buf, "%d", cfg.base.adaptive);
                persistSetting("FG_ADAPTIVE", buf);
                break;
            case 3: { // Objetivo FPS: auto, 60, 90, 120, 144, 165, 180, 240
                static constexpr int PRESETS[] = { 0, 60, 90, 120, 144, 165, 180, 240 };
                static constexpr int N = static_cast<int>(sizeof(PRESETS) / sizeof(PRESETS[0]));
                int nextVal = 0;
                if (dir > 0) {
                    nextVal = PRESETS[0];
                    for (int i = 0; i < N; i++) {
                        if (PRESETS[i] > cfg.base.target) { nextVal = PRESETS[i]; break; }
                    }
                } else {
                    nextVal = PRESETS[N - 1];
                    if (cfg.base.target > 0) {
                        for (int i = N - 1; i >= 0; i--) {
                            if (PRESETS[i] < cfg.base.target) { nextVal = PRESETS[i]; break; }
                        }
                    }
                }
                cfg.base.target = nextVal;
                if (cfg.base.target == 0) persistSetting("FG_TARGET_FPS", "auto");
                else { std::snprintf(buf, sizeof buf, "%d", cfg.base.target); persistSetting("FG_TARGET_FPS", buf); }
                break;
            }
            case 4: // Rendimiento: No / Si
                cfg.base.perf = !cfg.base.perf;
                persistSetting("FG_PERFORMANCE", cfg.base.perf ? "1" : "0");
                break;
            case 5: // Suavizar: No / Si
                cfg.base.smooth = !cfg.base.smooth;
                persistSetting("FG_SMOOTH", cfg.base.smooth ? "1" : "0");
                break;
            case 6: // Baja latencia: OFF / ON
                cfg.lowLatency = !cfg.lowLatency;
                persistSetting("FG_LOW_LATENCY", cfg.lowLatency ? "1" : "0");
                break;
            case 7: // Extrapolar (exp): OFF / ON
                cfg.extrapolate = !cfg.extrapolate;
                persistSetting("FG_EXTRAPOLATE", cfg.extrapolate ? "1" : "0");
                if (cfg.extrapolate && cfg.base.smooth) {
                    cfg.base.smooth = false;
                    persistSetting("FG_SMOOTH", "0");
                }
                break;
            case 8: { // Flujo (Flow Scale): 0.25 .. 1.00 paso 0.05
                int step = std::clamp(static_cast<int>(std::lround(cfg.base.flow * 20.0f)), 5, 20);
                if (wrapRange) {
                    step += dir;
                    if (step > 20) step = 5;
                    else if (step < 5) step = 20;
                } else {
                    step = std::clamp(step + dir, 5, 20);
                }
                const int pct = step * 5;
                cfg.base.flow = pct / 100.0f;
                formatFixed2(buf, sizeof buf, pct);
                persistSetting("FG_FLOW_SCALE", buf);
                break;
            }
            case 9: { // Proteccion HUD: 0.0 .. 1.0 paso 0.1
                int tenths = std::clamp(static_cast<int>(std::lround(cfg.base.ui * 10.0f)), 0, 10);
                if (wrapRange) {
                    tenths += dir;
                    if (tenths > 10) tenths = 0;
                    else if (tenths < 0) tenths = 10;
                } else {
                    tenths = std::clamp(tenths + dir, 0, 10);
                }
                cfg.base.ui = tenths / 10.0f;
                formatFixed1(buf, sizeof buf, tenths);
                persistSetting("FG_UI_THRESHOLD", buf);
                break;
            }
            case 10: { // Nitidez RCAS: 0% .. 100% paso 10% (FG_SHARPEN=0..1)
                int tenths = std::clamp(static_cast<int>(std::lround(cfg.base.sharpen * 10.0f)), 0, 10);
                if (wrapRange) {
                    tenths += dir;
                    if (tenths > 10) tenths = 0;
                    else if (tenths < 0) tenths = 10;
                } else {
                    tenths = std::clamp(tenths + dir, 0, 10);
                }
                cfg.base.sharpen = tenths / 10.0f;
                if (tenths == 0) persistSetting("FG_SHARPEN", "0");
                else {
                    formatFixed1(buf, sizeof buf, tenths);
                    persistSetting("FG_SHARPEN", buf);
                }
                break;
            }
            case 11: // Log: No / Si
                cfg.base.log = !cfg.base.log;
                persistSetting("FG_LOG", cfg.base.log ? "1" : "0");
                break;
            case 12: // Benchmark CSV (F7)
                benchToggleReq = true;
                break;
            default:
                break;
        }
        nextRefresh = Clock::now() + std::chrono::milliseconds(600);
    }

    void buildUbo(Ubo& u, const Telemetry& tel) {
        std::memset(&u, 0, sizeof(u));
        const uint32_t numRows = ROW_COUNT; // 16 filas (cabecera + FPS/Hz + estado GPU + 12 controles + ayuda)
        const uint32_t lw = 412u;
        const uint32_t lh = 74u + static_cast<uint32_t>(NUM_ITEMS) * 24u + 6u + 24u + 6u; // 398 px lógicos

        uint32_t sc = 1u;
        if (h >= 3400u && w >= 3400u) sc = 3u;
        else if (h >= 1800u && w >= 1800u) sc = 2u;
        while (sc > 1u && (lw * sc + 24u > w || lh * sc + 24u > h)) sc--;

        const uint32_t px = (w > lw * sc + 32u) ? (16u * sc) : 4u;
        const uint32_t py = (h > lh * sc + 32u) ? (16u * sc) : 4u;
        const uint32_t pw = std::min(lw * sc, w > px ? (w - px) : 0u);
        const uint32_t ph = std::min(lh * sc, h > py ? (h - py) : 0u);
        const int sel = std::clamp(selectedItem().load(std::memory_order_relaxed), 0, NUM_ITEMS - 1);

        uint32_t dimMask = 0u;
        if (cfg.base.adaptive == 0) dimMask |= (1u << (3u + 3u)); // Objetivo FPS
        if (cfg.extrapolate) dimMask |= (1u << (3u + 5u));        // Suavizar (prioridad: Extrapolar)
        if (cfg.extrapolate || cfg.base.smooth) dimMask |= (1u << (3u + 6u)); // Baja latencia (ahora compatible con Rellenar)

        u.meta[0] = w;
        u.meta[1] = h;
        u.meta[2] = sc;
        u.meta[3] = numRows;
        u.box[0] = px;
        u.box[1] = py;
        u.box[2] = pw;
        u.box[3] = ph;
        u.state[0] = static_cast<uint32_t>(3 + sel);
        u.state[1] = cfg.base.off ? 0u : 1u;
        u.state[2] = 24u; // columna de inicio de valores
        u.state[3] = dimMask;

        for (uint32_t r = 0; r < MAX_ROWS; r++) clearRow(u, r);

        // Fila 0: cabecera
        putText(u, 0, 0, "freegeneration HUD");
        putRight(u, 0, MAX_COLS, cfg.base.off ? "[PAUSADO]" : "[ACTIVO]");

        // Fila 1: telemetría en vivo (FPS / Hz / HDR)
        char info[64];
        const char* hdrStr = (hdr == 1u) ? "HDR10" : (hdr == 2u) ? "scRGB" : "SDR";
        char fpsPart[24];
        if (tel.realFps > 0.5 && tel.outFps > 0.5) {
            std::snprintf(fpsPart, sizeof fpsPart, "%d -> %d FPS",
                          static_cast<int>(std::lround(tel.realFps)), static_cast<int>(std::lround(tel.outFps)));
        } else {
            std::snprintf(fpsPart, sizeof fpsPart, "-- -> -- FPS");
        }
        char hzPart[16];
        if (tel.hz > 1.0) std::snprintf(hzPart, sizeof hzPart, "%d Hz", static_cast<int>(std::lround(tel.hz)));
        else std::snprintf(hzPart, sizeof hzPart, "-- Hz");
        std::snprintf(info, sizeof info, "%s | %s | %s", fpsPart, hzPart, hdrStr);
        putText(u, 1, 0, info);

        // Fila 2: estado técnico GPU + badges activos (columnas fijas: 0..10 GPU ms, 11 '|', 13..16 FP16/FP32, 18.. badges)
        char gpuPart[16];
        if (tel.gpuMs > 0.005) {
            const double clampedMs = std::min(tel.gpuMs, 99.9);
            std::snprintf(gpuPart, sizeof gpuPart, "GPU %.1fms", clampedMs);
        } else {
            std::snprintf(gpuPart, sizeof gpuPart, "GPU --.-ms");
        }
        putText(u, 2, 0, gpuPart);
        putText(u, 2, 11, "|");
        std::string badges = tel.fp16 ? "FP16" : "FP32";
        if (tel.antiLag) badges += " AL";
        if (tel.presentWait) badges += " PW";
        if (tel.fifoRelaxed) badges += " FR";
        if (tel.sharpen > 0.01f) badges += " RCAS";
        if (tel.benchActive) badges += " REC";
        putText(u, 2, 13, badges.c_str());

        // Filas 3..15: controles interactivos
        static const char* const LABELS[NUM_ITEMS] = {
            "Estado",
            "Multiplicador",
            "Modo",
            "Objetivo FPS",
            "Rendimiento",
            "Suavizar",
            "Baja latencia",
            "Extrapolar (exp)",
            "Flujo (Flow Scale)",
            "Proteccion HUD",
            "Nitidez RCAS",
            "Log",
            "Benchmark CSV"
        };
        char val[32];
        char decorated[40];
        for (int i = 0; i < NUM_ITEMS; i++) {
            const uint32_t row = static_cast<uint32_t>(3 + i);
            putText(u, row, 0, (i == sel) ? "> " : "  ");
            putText(u, row, 2, LABELS[i]);
            switch (i) {
                case 0: std::snprintf(val, sizeof val, "%s", cfg.base.off ? "Pausado" : "Activo"); break;
                case 1: std::snprintf(val, sizeof val, "%dx", cfg.base.mult); break;
                case 2: std::snprintf(val, sizeof val, "%s", cfg.base.adaptive == 2 ? "Rellenar" : cfg.base.adaptive == 1 ? "Adaptativo" : "Fijo"); break;
                case 3:
                    if (cfg.base.target <= 0) std::snprintf(val, sizeof val, "auto");
                    else std::snprintf(val, sizeof val, "%d", cfg.base.target);
                    break;
                case 4: std::snprintf(val, sizeof val, "%s", cfg.base.perf ? "Si" : "No"); break;
                case 5: std::snprintf(val, sizeof val, "%s", cfg.base.smooth ? "Si" : "No"); break;
                case 6: std::snprintf(val, sizeof val, "%s", cfg.lowLatency ? "ON" : "OFF"); break;
                case 7: std::snprintf(val, sizeof val, "%s", cfg.extrapolate ? "ON" : "OFF"); break;
                case 8: formatFixed2(val, sizeof val, std::clamp(static_cast<int>(std::lround(cfg.base.flow * 100.0f)), 25, 100)); break;
                case 9: formatFixed1(val, sizeof val, std::clamp(static_cast<int>(std::lround(cfg.base.ui * 10.0f)), 0, 10)); break;
                case 10: {
                    const int pct = std::clamp(static_cast<int>(std::lround(cfg.base.sharpen * 100.0f)), 0, 100);
                    if (pct <= 0) std::snprintf(val, sizeof val, "OFF");
                    else std::snprintf(val, sizeof val, "%d%%", pct);
                    break;
                }
                case 11: std::snprintf(val, sizeof val, "%s", cfg.base.log ? "Si" : "No"); break;
                case 12:
                    if (tel.benchActive) std::snprintf(val, sizeof val, "REC %ds", static_cast<int>(tel.benchSec));
                    else std::snprintf(val, sizeof val, "Listo (F7)");
                    break;
                default: val[0] = '\0'; break;
            }
            if (i == sel) std::snprintf(decorated, sizeof decorated, "< %s >", val);
            else std::snprintf(decorated, sizeof decorated, "  %s  ", val);
            putRight(u, row, MAX_COLS, decorated);
        }

        // Fila 16: ayuda
        putText(u, numRows - 1u, 0, "Up/Dn:Mov Lt/Rt:Mod F7:CSV Ins/Esc:Cer");
    }

    void buildMiniUbo(Ubo& u, const Telemetry& tel) {
        std::memset(&u, 0, sizeof(u));
        fps.layout(false);
        char txt[48];
        if (tel.benchActive && !tel.showFps)
            std::snprintf(txt, sizeof txt, "REC %ds CSV", int(tel.benchSec));
        else
            std::snprintf(txt, sizeof txt, "%s%s%s", tel.benchActive ? "REC " : "", fps.line[0], tel.paused ? " OFF" : "");
        const char* sep = std::strchr(txt, '>');
        const uint32_t fpsCol = sep ? uint32_t(sep - txt) : 0u;
        const uint32_t len = uint32_t(std::max(std::strlen(txt), std::strlen(fps.line[1])));
        const uint32_t lw = std::max(72u, len * 8u + 20u);
        const uint32_t lh = fps.mode == FpsPanel::Detail ? 64 : fps.mode == FpsPanel::Timing ? 40 : 24;

        uint32_t sc = 1u;
        if (h >= 3400u && w >= 3400u) sc = 3u;
        else if (h >= 1800u && w >= 1800u) sc = 2u;
        while (sc > 1u && (lw * sc + 16u > w || lh * sc + 16u > h)) sc--;

        const uint32_t margin = 16u * sc;
        const uint32_t wantW = lw * sc;
        const uint32_t wantH = lh * sc;
        const uint32_t px = (w > wantW + margin) ? (w - wantW - margin) : (w > wantW ? (w - wantW) : 0u);
        const uint32_t py = (h > wantH + margin) ? margin : 0u;
        const uint32_t pw = std::min(wantW, w > px ? (w - px) : 0u);
        const uint32_t ph = std::min(wantH, h > py ? (h - py) : 0u);

        u.meta[0] = w;
        u.meta[1] = h;
        u.meta[2] = sc;
        u.meta[3] = 1u; // modo mini-pill compacto de 1 fila
        u.box[0] = px;
        u.box[1] = py;
        u.box[2] = pw;
        u.box[3] = ph;
        u.state[0] = 0u;
        u.state[1] = tel.paused ? 0u : 1u;
        u.state[2] = fpsCol;
        u.state[3] = fps.mode;
        clearRow(u, 1);
        putText(u, 1, 0, fps.line[1]);
        if (fps.mode == FpsPanel::Detail) {
            auto* heights = reinterpret_cast<uint8_t*>(u.text[2]);
            for (int i = 0; i < 48; ++i) heights[i] = uint8_t(std::min(20.f, fps.bars[i] * 0.4f + 0.5f));
        }

        clearRow(u, 0);
        putText(u, 0, 0, txt);
    }

    VkResult ensureGpu(VkCommandBuffer c) {
        if (gpuReady) return VK_SUCCESS;
        if (gpuFailed || !f || !dev || !gdpa) return VK_ERROR_INITIALIZATION_FAILED;

        pCreateBuffer = reinterpret_cast<PFN_vkCreateBuffer>(gdpa(dev, "vkCreateBuffer"));
        pDestroyBuffer = reinterpret_cast<PFN_vkDestroyBuffer>(gdpa(dev, "vkDestroyBuffer"));
        pGetBufferMemoryRequirements = reinterpret_cast<PFN_vkGetBufferMemoryRequirements>(gdpa(dev, "vkGetBufferMemoryRequirements"));
        pBindBufferMemory = reinterpret_cast<PFN_vkBindBufferMemory>(gdpa(dev, "vkBindBufferMemory"));
        pCmdUpdateBuffer = reinterpret_cast<PFN_vkCmdUpdateBuffer>(gdpa(dev, "vkCmdUpdateBuffer"));
        if (!pCreateBuffer || !pDestroyBuffer || !pGetBufferMemoryRequirements || !pBindBufferMemory || !pCmdUpdateBuffer) {
            gpuFailed = true;
            return VK_ERROR_FEATURE_NOT_PRESENT;
        }

        auto fail = [&](VkResult r) {
            destroyGpu();
            gpuFailed = true;
            return r;
        };

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (VkResult r = f->CreateSampler(dev, &si, nullptr, &smp); r != VK_SUCCESS) return fail(r);

        const VkDescriptorSetLayoutBinding bindings[3] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
        };
        VkDescriptorSetLayoutCreateInfo dli{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, bindings };
        if (VkResult r = f->CreateDescriptorSetLayout(dev, &dli, nullptr, &dsl); r != VK_SUCCESS) return fail(r);

        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 0, nullptr };
        if (VkResult r = f->CreatePipelineLayout(dev, &pli, nullptr, &pl); r != VK_SUCCESS) return fail(r);

        VkShaderModuleCreateInfo smi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(spvHudOverlay), spvHudOverlay };
        VkShaderModule mod = VK_NULL_HANDLE;
        if (VkResult r = f->CreateShaderModule(dev, &smi, nullptr, &mod); r != VK_SUCCESS) return fail(r);

        const VkSpecializationMapEntry se{ 0, 0, sizeof(hdr) };
        const VkSpecializationInfo spec{ 1, &se, sizeof(hdr), &hdr };
        VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", &spec };
        cpi.layout = pl;
        VkResult pr = f->CreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipe);
        f->DestroyShaderModule(dev, mod, nullptr);
        if (pr != VK_SUCCESS) return fail(pr);

        // Imagen scratch destino (nunca sobreescribe color[s] del interpolador)
        VkImageCreateInfo ici{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = fmt;
        ici.extent = { w, h, 1 };
        ici.mipLevels = ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (VkResult r = f->CreateImage(dev, &ici, nullptr, &hudOut); r != VK_SUCCESS) return fail(r);

        VkMemoryRequirements ir{};
        f->GetImageMemoryRequirements(dev, hudOut, &ir);
        VkMemoryAllocateInfo iai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, ir.size,
                                  memoryType(mp, ir.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        if (VkResult r = f->AllocateMemory(dev, &iai, nullptr, &hudMem); r != VK_SUCCESS) return fail(r);
        if (VkResult r = f->BindImageMemory(dev, hudOut, hudMem, 0); r != VK_SUCCESS) return fail(r);

        VkImageViewCreateInfo ivi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, hudOut, VK_IMAGE_VIEW_TYPE_2D, fmt, {},
                                   { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        if (VkResult r = f->CreateImageView(dev, &ivi, nullptr, &hudView); r != VK_SUCCESS) return fail(r);

        // Buffer UBO DEVICE_LOCAL actualizado en línea vía vkCmdUpdateBuffer (sin races CPU/GPU)
        VkBufferCreateInfo bci{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bci.size = sizeof(Ubo);
        bci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (VkResult r = pCreateBuffer(dev, &bci, nullptr, &uboBuf); r != VK_SUCCESS) return fail(r);

        VkMemoryRequirements br{};
        pGetBufferMemoryRequirements(dev, uboBuf, &br);
        VkMemoryAllocateInfo bai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, br.size,
                                  memoryType(mp, br.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        if (VkResult r = f->AllocateMemory(dev, &bai, nullptr, &uboMem); r != VK_SUCCESS) return fail(r);
        if (VkResult r = pBindBufferMemory(dev, uboBuf, uboMem, 0); r != VK_SUCCESS) return fail(r);

        const VkDescriptorPoolSize ps[3] = {
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MAX_SETS },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_SETS },
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_SETS },
        };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, MAX_SETS, 3, ps };
        if (VkResult r = f->CreateDescriptorPool(dev, &dpi, nullptr, &pool); r != VK_SUCCESS) return fail(r);

        transition(*f, c, hudOut, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        gpuReady = true;
        return VK_SUCCESS;
    }

    VkResult descriptorFor(VkImage src, VkDescriptorSet& outDs) {
        auto it = sets.find(src);
        if (it != sets.end()) {
            outDs = it->second.ds;
            return VK_SUCCESS;
        }
        if (sets.size() >= MAX_SETS) return VK_ERROR_OUT_OF_POOL_MEMORY;

        SrcEntry e{};
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, src, VK_IMAGE_VIEW_TYPE_2D, fmt, {},
                                  { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        FG_VK(f->CreateImageView(dev, &vi, nullptr, &e.view));

        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &dsl };
        if (VkResult r = f->AllocateDescriptorSets(dev, &ai, &e.ds); r != VK_SUCCESS) {
            f->DestroyImageView(dev, e.view, nullptr);
            return r;
        }

        const VkDescriptorImageInfo dstInfo{ VK_NULL_HANDLE, hudView, VK_IMAGE_LAYOUT_GENERAL };
        const VkDescriptorImageInfo srcInfo{ smp, e.view, VK_IMAGE_LAYOUT_GENERAL };
        const VkDescriptorBufferInfo uboInfo{ uboBuf, 0, sizeof(Ubo) };
        const VkWriteDescriptorSet writes[3] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, e.ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dstInfo, nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, e.ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &srcInfo, nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, e.ds, 2, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uboInfo, nullptr },
        };
        f->UpdateDescriptorSets(dev, 3, writes, 0, nullptr);
        sets.emplace(src, e);
        outDs = e.ds;
        return VK_SUCCESS;
    }

    void destroyGpu() {
        if (!f || !dev) return;
        for (auto& kv : sets) {
            if (kv.second.view) f->DestroyImageView(dev, kv.second.view, nullptr);
        }
        sets.clear();
        if (pool) { f->DestroyDescriptorPool(dev, pool, nullptr); pool = VK_NULL_HANDLE; }
        if (uboBuf && pDestroyBuffer) { pDestroyBuffer(dev, uboBuf, nullptr); uboBuf = VK_NULL_HANDLE; }
        if (uboMem) { f->FreeMemory(dev, uboMem, nullptr); uboMem = VK_NULL_HANDLE; }
        if (hudView) { f->DestroyImageView(dev, hudView, nullptr); hudView = VK_NULL_HANDLE; }
        if (hudOut) { f->DestroyImage(dev, hudOut, nullptr); hudOut = VK_NULL_HANDLE; }
        if (hudMem) { f->FreeMemory(dev, hudMem, nullptr); hudMem = VK_NULL_HANDLE; }
        if (pipe) { f->DestroyPipeline(dev, pipe, nullptr); pipe = VK_NULL_HANDLE; }
        if (pl) { f->DestroyPipelineLayout(dev, pl, nullptr); pl = VK_NULL_HANDLE; }
        if (dsl) { f->DestroyDescriptorSetLayout(dev, dsl, nullptr); dsl = VK_NULL_HANDLE; }
        if (smp) { f->DestroySampler(dev, smp, nullptr); smp = VK_NULL_HANDLE; }
        gpuReady = false;
    }

public:
    // Configura parámetros sin asignar ningún recurso GPU (0 coste mientras el HUD esté oculto).
    void configure(const DevFns& fns, VkDevice device, PFN_vkGetDeviceProcAddr getProc,
                   const VkPhysicalDeviceMemoryProperties& memProps, VkFormat format,
                   uint32_t width, uint32_t height, uint32_t hdrModeVal) {
        f = &fns;
        dev = device;
        gdpa = getProc;
        mp = memProps;
        fmt = format;
        w = width;
        h = height;
        hdr = hdrModeVal;
        cfg = readSettingsFresh();
    }

    FpsPanel fps;
    void initInput() { input.init(); }
    void shutdownInput() { input.shutdown(); }

    bool visible() const { return visibleFlag().load(std::memory_order_relaxed); }

    bool consumeBenchToggle() {
        if (!benchToggleReq) return false;
        benchToggleReq = false;
        return true;
    }

    void pollInput() {
        bool open = visible();
        bool acts[HudInput::ACT_COUNT] = {};
        if (input.poll(open, acts)) {
            if (acts[HudInput::ACT_FPS]) fps.next();
            if (acts[HudInput::ACT_BENCH]) {
                benchToggleReq = true;
            }
            if (acts[HudInput::ACT_TOGGLE]) {
                open = !open;
                visibleFlag().store(open, std::memory_order_relaxed);
                if (open) {
                    cfg = readSettingsFresh();
                    nextRefresh = Clock::now() + std::chrono::milliseconds(500);
                }
            }
            if (open && acts[HudInput::ACT_CLOSE]) {
                open = false;
                visibleFlag().store(false, std::memory_order_relaxed);
            }
            if (open) {
                int sel = std::clamp(selectedItem().load(std::memory_order_relaxed), 0, NUM_ITEMS - 1);
                if (acts[HudInput::ACT_UP]) {
                    sel = (sel + NUM_ITEMS - 1) % NUM_ITEMS;
                    selectedItem().store(sel, std::memory_order_relaxed);
                }
                if (acts[HudInput::ACT_DOWN]) {
                    sel = (sel + 1) % NUM_ITEMS;
                    selectedItem().store(sel, std::memory_order_relaxed);
                }
                if (acts[HudInput::ACT_LEFT]) adjustItem(sel, -1, false);
                if (acts[HudInput::ACT_RIGHT]) adjustItem(sel, +1, false);
                if (acts[HudInput::ACT_ENTER]) adjustItem(sel, +1, true);
            }
        }
        if (open && Clock::now() >= nextRefresh) {
            cfg = readSettingsFresh();
            nextRefresh = Clock::now() + std::chrono::milliseconds(500);
        }
    }

    // Dibuja el HUD (menú completo o mini-pill FPS) solo sobre la región box de hudOut leyendo src.
    // Si está oculto y showMiniFps es falso, devuelve VK_NULL_HANDLE con 0 coste de GPU.
    VkResult record(VkCommandBuffer c, VkImage src, const Telemetry& tel, bool showMiniFps,
                    VkImage* outImg, VkRect2D* outRect) {
        *outImg = VK_NULL_HANDLE;
        *outRect = {};
        const bool full = visible();
        if (!full && !showMiniFps) return VK_SUCCESS;
        if (ensureGpu(c) != VK_SUCCESS) return VK_SUCCESS;
        VkDescriptorSet ds = VK_NULL_HANDLE;
        if (descriptorFor(src, ds) != VK_SUCCESS) return VK_SUCCESS;

        Ubo ubo{};
        if (full) buildUbo(ubo, tel);
        else buildMiniUbo(ubo, tel);
        if (ubo.box[2] == 0u || ubo.box[3] == 0u) return VK_SUCCESS;

        barrier(*f, c);
        pCmdUpdateBuffer(c, uboBuf, 0, sizeof(ubo), &ubo);
        barrier(*f, c);
        f->CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        f->CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, nullptr);
        f->CmdDispatch(c, (ubo.box[2] + 7u) / 8u, (ubo.box[3] + 7u) / 8u, 1u);
        barrier(*f, c);

        *outImg = hudOut;
        outRect->offset = { static_cast<int32_t>(ubo.box[0]), static_cast<int32_t>(ubo.box[1]) };
        outRect->extent = { ubo.box[2], ubo.box[3] };
        return VK_SUCCESS;
    }

    ~HudOverlay() {
        shutdownInput();
        destroyGpu();
    }
};

} // namespace fg_hud
