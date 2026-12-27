// Capa de Vulkan: el juego dibuja en imágenes de la capa y un hilo presenta los cuadros reales y los generados.
// No lee memoria del juego ni sus vectores de movimiento, y no modifica sus archivos.
#include "interpolator_vk.h"
#include "../ajustes.h"
#include "../bench.h"
#include "hud_vk.h"
#include "Rcas.h"
#include <vulkan/vk_layer.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unistd.h>

#define LAYER_NAME "VK_LAYER_FREEGENERATION_fg"
#define EXPORT extern "C" __attribute__((visibility("default")))
#define INSTANCE_FNS(X) \
    X(DestroyInstance) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceFeatures) X(GetPhysicalDeviceFeatures2) X(GetPhysicalDeviceFeatures2KHR) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceFormatProperties) \
    X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceQueueFamilyProperties2) X(GetPhysicalDeviceQueueFamilyProperties2KHR) \
    X(EnumerateDeviceExtensionProperties) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfaceCapabilities2KHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(DestroySurfaceKHR)
#define SWAP_FNS(X) \
    X(GetDeviceQueue2) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(AcquireNextImage2KHR) X(QueuePresentKHR) \
    X(GetSwapchainTimingPropertiesEXT) X(AntiLagUpdateAMD) X(WaitForPresentKHR)

static Clock::duration span(double ms) { return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double, std::milli>(ms)); }
static void preciseSleepUntil(Clock::time_point target) {
    using namespace std::chrono;
    const auto now = Clock::now();
    if (now >= target) return;
    if (target - now > microseconds(500))
        std::this_thread::sleep_until(target - microseconds(400));
    while (Clock::now() < target) {
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#elif defined(__aarch64__)
        asm volatile("yield");
#else
        std::this_thread::yield();
#endif
    }
}
static double number(const char* name) { const char* v = getenv(name); return v ? atof(v) : 0; }
static bool envIs1(const char* name) { const char* v = getenv(name); return v && !strcmp(v, "1"); }
static bool disabledByEnv() { return envIs1("DISABLE_FREEGENERATION"); }
static bool capOnlyMode() { return !disabledByEnv() && envIs1("FREEGENERATION_CAP_ONLY") && !envIs1("FREEGENERATION"); }
static double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }
static void* key(const void* handle) { return *(void* const*)handle; }
#define LOG(...) (fprintf(stderr, "freegeneration: " __VA_ARGS__), fputc('\n', stderr))
// Lo enseña la ventana. Se borra al empezar a interpolar.
static void refuse(const char* why) {
    LOG("sin interpolar: %s", why);
    if (FILE* o = fopen(cache("motivo").c_str(), "w")) { fprintf(o, "%s\n", why); fclose(o); }
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice h, const char* name);
static constexpr uint64_t PATIENCE = 5'000'000'000; // ns. Más que cualquier cuadro

struct Instance {
    VkInstance h; PFN_vkGetInstanceProcAddr gipa;
    bool surfaceCaps2 = false;
#define X(n) PFN_vk##n n = nullptr;
    INSTANCE_FNS(X)
#undef X
};

// Modo de HDR para Interpolator::init, o -1 si no se sabe tratar.
static int hdrMode(VkColorSpaceKHR c) {
    return c == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ? 0 : c == VK_COLOR_SPACE_HDR10_ST2084_EXT ? 1 : c == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT ? 2 : -1;
}

struct Swap;
struct CapState {
    std::mutex m;
    Clock::time_point next{};
    uint64_t antiLagFrame = 0;
};
struct Device {
    VkDevice h; VkPhysicalDevice pd; Instance* in; PFN_vkGetDeviceProcAddr gdpa; PFN_vkSetDeviceLoaderData setLoader;
    DevFns f;
#define X(n) PFN_vk##n n = nullptr;
    SWAP_FNS(X)
#undef X
    VkPhysicalDeviceMemoryProperties mp;
    uint32_t fam = ~0u;                 // familia de nuestras colas; ~0: esta GPU no da colas libres, todo pasa sin tocar
    VkQueue work = VK_NULL_HANDLE, sig = VK_NULL_HANDLE; // flujo y presentación; avisos de «imagen disponible»
    std::mutex workM, sigM_;
    std::mutex& sigM() { return sig == work ? workM : sigM_; }
    std::vector<uint32_t> families;     // las del juego y la nuestra
    std::map<VkQueue, uint32_t> queues; // familia de cada cola del juego
    std::map<VkSwapchainKHR, std::unique_ptr<Swap>> swaps;
    std::map<VkSwapchainKHR, std::shared_ptr<CapState>> capSwaps; // solo en FREEGENERATION_CAP_ONLY=1
    std::map<VkSurfaceKHR, VkSwapchainKHR> orphans; // no se pudieron destruir: la GPU aún las usa
    std::shared_mutex m;                // protege queues, swaps, capSwaps y orphans
    std::atomic<bool> broken{ false };  // la GPU no terminó a tiempo: este dispositivo ya no interpola
    bool leaked = false, timing = false, antiLag = false, presentWait = false, fp16 = false, capOnly = false;
};

static void sendAntiLag(Device* d, VkAntiLagStageAMD stage, uint64_t idx) {
    if (!d || !d->antiLag || !d->AntiLagUpdateAMD) return;
    VkAntiLagPresentationInfoAMD pi{ VK_STRUCTURE_TYPE_ANTI_LAG_PRESENTATION_INFO_AMD, nullptr, stage, idx };
    VkAntiLagDataAMD data{ VK_STRUCTURE_TYPE_ANTI_LAG_DATA_AMD, nullptr, VK_ANTI_LAG_MODE_ON_AMD, 0, &pi };
    d->AntiLagUpdateAMD(d->h, &data);
}

// Pase opcional de nitidez FidelityFX RCAS (FG_SHARPEN=0..1). Lazy-init: 0 recursos GPU y 0 coste cuando sharpen <= 0.01.
class RcasPass {
    static constexpr uint32_t MAX_SETS = Interpolator::SLOTS * Interpolator::MAXM + 4;
    struct SrcEntry { VkImageView view = VK_NULL_HANDLE; VkDescriptorSet ds = VK_NULL_HANDLE; };

    const DevFns* f = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mp{};
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    uint32_t w = 0, h = 0, hdr = 0;

    bool gpuReady = false, gpuFailed = false;
    VkSampler smp = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkImage outImg = VK_NULL_HANDLE;
    VkDeviceMemory outMem = VK_NULL_HANDLE;
    VkImageView outView = VK_NULL_HANDLE;
    std::map<VkImage, SrcEntry> sets;

    void destroyGpu() {
        if (!f || !dev) return;
        for (auto& kv : sets) if (kv.second.view) f->DestroyImageView(dev, kv.second.view, nullptr);
        sets.clear();
        if (pool) { f->DestroyDescriptorPool(dev, pool, nullptr); pool = VK_NULL_HANDLE; }
        if (outView) { f->DestroyImageView(dev, outView, nullptr); outView = VK_NULL_HANDLE; }
        if (outImg) { f->DestroyImage(dev, outImg, nullptr); outImg = VK_NULL_HANDLE; }
        if (outMem) { f->FreeMemory(dev, outMem, nullptr); outMem = VK_NULL_HANDLE; }
        if (pipe) { f->DestroyPipeline(dev, pipe, nullptr); pipe = VK_NULL_HANDLE; }
        if (pl) { f->DestroyPipelineLayout(dev, pl, nullptr); pl = VK_NULL_HANDLE; }
        if (dsl) { f->DestroyDescriptorSetLayout(dev, dsl, nullptr); dsl = VK_NULL_HANDLE; }
        if (smp) { f->DestroySampler(dev, smp, nullptr); smp = VK_NULL_HANDLE; }
        gpuReady = false;
    }

    VkResult ensureGpu(VkCommandBuffer c) {
        if (gpuReady) return VK_SUCCESS;
        if (gpuFailed || !f || !dev) return VK_ERROR_INITIALIZATION_FAILED;
        auto fail = [&](VkResult r) { destroyGpu(); gpuFailed = true; return r; };

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (VkResult r = f->CreateSampler(dev, &si, nullptr, &smp); r != VK_SUCCESS) return fail(r);

        const VkDescriptorSetLayoutBinding bindings[2] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
        };
        VkDescriptorSetLayoutCreateInfo dli{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, bindings };
        if (VkResult r = f->CreateDescriptorSetLayout(dev, &dli, nullptr, &dsl); r != VK_SUCCESS) return fail(r);

        const VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, 4u * sizeof(float) };
        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pcr };
        if (VkResult r = f->CreatePipelineLayout(dev, &pli, nullptr, &pl); r != VK_SUCCESS) return fail(r);

        VkShaderModuleCreateInfo smi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(spvRcas), spvRcas };
        VkShaderModule mod = VK_NULL_HANDLE;
        if (VkResult r = f->CreateShaderModule(dev, &smi, nullptr, &mod); r != VK_SUCCESS) return fail(r);

        const VkSpecializationMapEntry se{ 0, 0, sizeof(hdr) };
        const VkSpecializationInfo spec{ 1, &se, sizeof(hdr), &hdr };
        VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", &spec };
        cpi.layout = pl;
        const VkResult pr = f->CreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipe);
        f->DestroyShaderModule(dev, mod, nullptr);
        if (pr != VK_SUCCESS) return fail(pr);

        VkImageCreateInfo ici{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ici.imageType = VK_IMAGE_TYPE_2D; ici.format = fmt; ici.extent = { w, h, 1 };
        ici.mipLevels = ici.arrayLayers = 1; ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (VkResult r = f->CreateImage(dev, &ici, nullptr, &outImg); r != VK_SUCCESS) return fail(r);

        VkMemoryRequirements ir{};
        f->GetImageMemoryRequirements(dev, outImg, &ir);
        VkMemoryAllocateInfo iai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, ir.size,
                                  memoryType(mp, ir.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        if (VkResult r = f->AllocateMemory(dev, &iai, nullptr, &outMem); r != VK_SUCCESS) return fail(r);
        if (VkResult r = f->BindImageMemory(dev, outImg, outMem, 0); r != VK_SUCCESS) return fail(r);

        VkImageViewCreateInfo ivi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, outImg, VK_IMAGE_VIEW_TYPE_2D, fmt, {},
                                   { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        if (VkResult r = f->CreateImageView(dev, &ivi, nullptr, &outView); r != VK_SUCCESS) return fail(r);

        const VkDescriptorPoolSize ps[2] = {
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, MAX_SETS },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_SETS },
        };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, MAX_SETS, 2, ps };
        if (VkResult r = f->CreateDescriptorPool(dev, &dpi, nullptr, &pool); r != VK_SUCCESS) return fail(r);

        transition(*f, c, outImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        gpuReady = true;
        return VK_SUCCESS;
    }

    VkResult descriptorFor(VkImage src, VkDescriptorSet& outDs) {
        if (auto it = sets.find(src); it != sets.end()) { outDs = it->second.ds; return VK_SUCCESS; }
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
        const VkDescriptorImageInfo dstInfo{ VK_NULL_HANDLE, outView, VK_IMAGE_LAYOUT_GENERAL };
        const VkDescriptorImageInfo srcInfo{ smp, e.view, VK_IMAGE_LAYOUT_GENERAL };
        const VkWriteDescriptorSet writes[2] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, e.ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &dstInfo, nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, e.ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &srcInfo, nullptr, nullptr },
        };
        f->UpdateDescriptorSets(dev, 2, writes, 0, nullptr);
        sets.emplace(src, e);
        outDs = e.ds;
        return VK_SUCCESS;
    }

public:
    void configure(const DevFns& fns, VkDevice device, const VkPhysicalDeviceMemoryProperties& memProps,
                   VkFormat format, uint32_t width, uint32_t height, uint32_t hdrModeVal) {
        f = &fns; dev = device; mp = memProps; fmt = format; w = width; h = height; hdr = hdrModeVal;
    }

    VkResult record(VkCommandBuffer c, VkImage src, float sharpen, VkImage* result) {
        if (sharpen <= 0.01f) { *result = src; return VK_SUCCESS; }
        if (ensureGpu(c) != VK_SUCCESS) { *result = src; return VK_SUCCESS; }
        VkDescriptorSet ds = VK_NULL_HANDLE;
        if (descriptorFor(src, ds) != VK_SUCCESS) { *result = src; return VK_SUCCESS; }

        // Escala natural FidelityFX RCAS: FsrRcasCon aplica exp2(-stops), así stops = -log2(sharpen) da respuesta lineal [0.01..1].
        const float stops = -std::log2(std::clamp(sharpen, 0.01f, 1.0f));
        const float pc[4] = { -1.0f, stops, static_cast<float>(w), static_cast<float>(h) };

        barrier(*f, c);
        f->CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        f->CmdPushConstants(c, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), pc);
        f->CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, nullptr);
        f->CmdDispatch(c, (w + 7u) / 8u, (h + 7u) / 8u, 1u);
        barrier(*f, c);

        *result = outImg;
        return VK_SUCCESS;
    }

    ~RcasPass() { destroyGpu(); }
};

static std::shared_mutex g_m;
// Sin destructor a propósito: muchos juegos salen sin destruir el dispositivo, y limpiar entonces, con el hilo aún vivo, tumba el proceso.
static auto& g_inst = *new std::map<void*, std::unique_ptr<Instance>>;
static auto& g_dev = *new std::map<void*, std::unique_ptr<Device>>;
static Instance* inst(const void* h) { std::shared_lock l(g_m); auto i = g_inst.find(key(h)); return i == g_inst.end() ? nullptr : i->second.get(); }
static Device* device(const void* h) { std::shared_lock l(g_m); auto i = g_dev.find(key(h)); return i == g_dev.end() ? nullptr : i->second.get(); }

// ---------------------------------------------------------------- swapchain virtual

struct Swap {
    static constexpr int RING = 8;
    static constexpr const char* STUCK = "la tarjeta tardó más de 5 segundos en responder; reinicia el juego para volver a intentarlo";
    Device* d; const DevFns& f; VkSwapchainKHR real; VkSurfaceKHR surface;
    uint32_t w, h; float scale = settings().flow;
    std::unique_ptr<Interpolator> ip;
    RcasPass rcas;
    fg_hud::HudOverlay hud;
    fg_bench::Recorder bench;
    uint32_t benchHdr = 0;
    double hudRealFps = 0, hudOutFps = 0;

    // Imágenes que ve el juego. La especificación ya obliga al juego a no llamar a la vez a Acquire y Present.
    struct Virtual { VkImage i = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkFence copied = VK_NULL_HANDLE; };
    std::vector<Virtual> virt;
    std::deque<uint32_t> idle;          // devueltas por el juego, la más antigua primero
    VkCommandPool gamePool = VK_NULL_HANDLE; uint32_t gameFam = ~0u;
    VkCommandBuffer copyCmd[Interpolator::SLOTS] = {};
    uint64_t frame = 0, antiLagFrame = 0, presentId = 0; double dt = 0, paceCap = 0; Clock::time_point last, next; // dt: duración media de un cuadro real, en ms
    FrameMean mean; int chosen = 1;

    VkCommandPool calcPool = VK_NULL_HANDLE, showPool = VK_NULL_HANDLE; // uno por hilo: no se pueden compartir
    struct Slot {
        VkCommandBuffer c = VK_NULL_HANDLE, cRest = VK_NULL_HANDLE;
        VkSemaphore copied = VK_NULL_HANDLE, firstDone = VK_NULL_HANDLE;
        VkFence copyDone = VK_NULL_HANDLE, done0 = VK_NULL_HANDLE, done = VK_NULL_HANDLE;
    } slot[Interpolator::SLOTS];
    struct Blit { VkCommandBuffer c = VK_NULL_HANDLE; VkSemaphore acquired = VK_NULL_HANDLE; VkFence done = VK_NULL_HANDLE; } ring[RING];
    std::vector<VkImage> out; std::vector<VkSemaphore> ready; // imágenes reales de la pantalla
    uint32_t turn = 0;

    std::thread th; std::mutex m; std::condition_variable cv;
    struct Pending { int s, n; Smoother::Out o[Smoother::MAX]; bool fixed, split, extrap; Clock::time_point at; double realGap; int mult; }; // fixed: instantes desde `birth`; si no, desde que la GPU termina
    const Clock::time_point birth = Clock::now(); Smoother smooth; std::atomic<double> lat{ 0 }, realHz{ 0 }; // lat: ms GPU; realHz: refresco real de esta pantalla
    bool has = false, stop = false, replaced = false, hasTiming = false, fifoRelaxed = false; Pending pending{};
    std::atomic<VkResult> state{ VK_SUCCESS };

    Swap(Device* dev, VkSwapchainKHR r, VkSurfaceKHR sf, VkExtent2D e) : d(dev), f(dev->f), real(r), surface(sf), w(e.width), h(e.height) {}

    void antiLag(VkAntiLagStageAMD stage, uint64_t idx) { sendAntiLag(d, stage, idx); }

    VkResult begin(VkCommandBuffer c) {
        VkCommandBufferBeginInfo b{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
        return f.BeginCommandBuffer(c, &b);
    }
    VkResult newPool(uint32_t fam, VkCommandPool& p) {
        VkCommandPoolCreateInfo i{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam };
        return f.CreateCommandPool(d->h, &i, nullptr, &p);
    }
    VkResult newCmd(VkCommandPool p, VkCommandBuffer& c) {
        VkCommandBufferAllocateInfo i{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, p, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
        FG_VK(f.AllocateCommandBuffers(d->h, &i, &c));
        return d->setLoader(d->h, c);
    }
    VkResult newSem(VkSemaphore& s) { VkSemaphoreCreateInfo i{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO }; return f.CreateSemaphore(d->h, &i, nullptr, &s); }
    VkResult newFence(VkFence& x) { VkFenceCreateInfo i{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT }; return f.CreateFence(d->h, &i, nullptr, &x); }
    // Espera a la GPU, pero no para siempre: si no termina, el juego recibe «rehaz la pantalla» y sigue sin interpolar.
    VkResult finish(VkFence x) {
        const VkResult r = f.WaitForFences(d->h, 1, &x, VK_TRUE, d->broken ? 0 : PATIENCE);
        if (r != VK_TIMEOUT) return r;
        if (!d->broken.exchange(true)) refuse(STUCK);
        return VK_ERROR_OUT_OF_DATE_KHR;
    }

    void copy(VkCommandBuffer c, VkImage src, VkImageLayout sl, VkImage dst, VkImageLayout dl) {
        VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        VkImageCopy r{ l, {}, l, {}, { w, h, 1 } };
        f.CmdCopyImage(c, src, sl, dst, dl, 1, &r); // copia los bits tal cual, también entre UNORM y SRGB
    }

    VkResult init(const VkSwapchainCreateInfoKHR& ci, VkFormat fmt) {
        ip.reset(new Interpolator);
        const int hm = hdrMode(ci.imageColorSpace);
        benchHdr = hm > 0 ? static_cast<uint32_t>(hm) : 0u;
        FG_VK(ip->init(f, d->h, d->mp, fmt, w, h, scale, d->families, hm, d->fp16));
        rcas.configure(f, d->h, d->mp, fmt, w, h, (uint32_t)hm);
        hud.configure(f, d->h, d->gdpa, d->mp, fmt, w, h, (uint32_t)hm);
        virt.resize(std::max(ci.minImageCount, 3u));
        for (uint32_t i = 0; i < virt.size(); i++) {
            VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            ii.imageType = VK_IMAGE_TYPE_2D; ii.format = ci.imageFormat; ii.extent = { w, h, 1 }; ii.mipLevels = ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT;
            ii.usage = ci.imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            ii.sharingMode = ci.imageSharingMode; ii.queueFamilyIndexCount = ci.queueFamilyIndexCount; ii.pQueueFamilyIndices = ci.pQueueFamilyIndices;
            FG_VK(f.CreateImage(d->h, &ii, nullptr, &virt[i].i));
            VkMemoryRequirements r; f.GetImageMemoryRequirements(d->h, virt[i].i, &r);
            VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memoryType(d->mp, r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
            FG_VK(f.AllocateMemory(d->h, &ai, nullptr, &virt[i].mem));
            FG_VK(f.BindImageMemory(d->h, virt[i].i, virt[i].mem, 0));
            FG_VK(newFence(virt[i].copied));
            idle.push_back(i);
        }
        FG_VK(newPool(d->fam, calcPool)); FG_VK(newPool(d->fam, showPool));
        for (auto& s : slot) {
            FG_VK(newCmd(calcPool, s.c)); FG_VK(newCmd(calcPool, s.cRest));
            FG_VK(newSem(s.copied)); FG_VK(newSem(s.firstDone));
            FG_VK(newFence(s.copyDone)); FG_VK(newFence(s.done0)); FG_VK(newFence(s.done));
        }
        for (auto& b : ring) { FG_VK(newCmd(showPool, b.c)); FG_VK(newSem(b.acquired)); FG_VK(newFence(b.done)); }
        uint32_t n = 0;
        FG_VK(d->GetSwapchainImagesKHR(d->h, real, &n, nullptr));
        out.resize(n); ready.resize(n);
        FG_VK(d->GetSwapchainImagesKHR(d->h, real, &n, out.data()));
        for (auto& s : ready) FG_VK(newSem(s));

        FG_VK(begin(ring[0].c));
        ip->prepare(ring[0].c);
        FG_VK(submit(ring[0].c, VK_NULL_HANDLE, VK_NULL_HANDLE, ring[0].done));
        FG_VK(finish(ring[0].done));
        th = std::thread([this] { run(); });
        return VK_SUCCESS;
    }

    // Cierra y envía a nuestra cola.
    VkResult submit(VkCommandBuffer c, VkSemaphore before, VkSemaphore after, VkFence done) {
        FG_VK(f.EndCommandBuffer(c));
        VkPipelineStageFlags st = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, before ? 1u : 0u, &before, &st, 1, &c, after ? 1u : 0u, &after };
        FG_VK(f.ResetFences(d->h, 1, &done));
#ifdef FG_ATASCO // solo pruebas: el envío número FG_ATASCO queda retenido 8 s, como si la GPU se hubiera atascado
        static std::atomic<int> sent{ 0 };
        VkTimelineSemaphoreSubmitInfo ti{ VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO };
        VkSemaphore waits[2] = { VK_NULL_HANDLE, before }; const uint64_t values[2] = { 1, 0 }; const VkPipelineStageFlags sts[2] = { st, st };
        if (++sent == (int)number("FG_ATASCO")) {
            VkSemaphoreTypeCreateInfo tc{ VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, nullptr, VK_SEMAPHORE_TYPE_TIMELINE, 0 };
            VkSemaphoreCreateInfo sc{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &tc }; FG_VK(f.CreateSemaphore(d->h, &sc, nullptr, &waits[0]));
            ti.waitSemaphoreValueCount = si.waitSemaphoreCount = before ? 2 : 1; ti.pWaitSemaphoreValues = values;
            si.pNext = &ti; si.pWaitSemaphores = waits; si.pWaitDstStageMask = sts;
            const auto go = (PFN_vkSignalSemaphore)GetDeviceProcAddr(d->h, "vkSignalSemaphore");
            LOG("atasco provocado");
            std::thread([go, h = d->h, x = waits[0]] { std::this_thread::sleep_for(std::chrono::seconds(8)); VkSemaphoreSignalInfo i{ VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, nullptr, x, 1 }; go(h, &i); LOG("atasco soltado"); }).detach();
        }
#endif
        std::lock_guard l(d->workM);
        return f.QueueSubmit(d->work, 1, &si, done);
    }

    VkResult acquire(uint64_t timeout, VkSemaphore sem, VkFence fence, uint32_t* index) {
        if (state < 0) return state;
        const VkResult none = timeout ? VK_TIMEOUT : VK_NOT_READY;
        if (idle.empty()) return none;
        const auto start = Clock::now();
        const uint32_t i = idle.front();
        VkResult r = timeout < PATIENCE ? f.WaitForFences(d->h, 1, &virt[i].copied, VK_TRUE, timeout) : finish(virt[i].copied); // muchos juegos piden esperar para siempre
        if (r != VK_SUCCESS) return r == VK_TIMEOUT ? none : r;
        // Limitador de FPS just-in-time: duerme aquí (no en present) para que el juego lea teclado/ratón/mando justo antes de dibujar.
        if (paceCap > 0) {
            const auto now = Clock::now(), want = next + span(1000.0 / paceCap);
            if (want > now) {
                if (timeout < PATIENCE && start + std::chrono::nanoseconds(timeout) < want) { // aún no toca y el juego no quiere esperar tanto
                    std::this_thread::sleep_until(start + std::chrono::nanoseconds(timeout));
                    return none;
                }
                preciseSleepUntil(want);
                next = want;
            } else next = now;
        }
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.signalSemaphoreCount = sem ? 1 : 0; si.pSignalSemaphores = &sem;
        { std::lock_guard l(d->sigM()); FG_VK(f.QueueSubmit(d->sig, 1, &si, fence)); }
        idle.pop_front();
        *index = i;
        antiLag(VK_ANTI_LAG_STAGE_INPUT_AMD, ++antiLagFrame);
        return VK_SUCCESS;
    }

    VkResult present(VkQueue q, uint32_t fam, uint32_t waits, const VkSemaphore* sems, uint32_t index) {
        { // como mucho un cuadro en espera: frena al juego en vez de acumular retraso
            std::unique_lock l(m);
            cv.wait(l, [&] { return !has || state < 0; });
        }
        std::vector<VkPipelineStageFlags> st(waits, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, waits, sems, st.data(), 0, nullptr, 0, nullptr };
        const Settings cfg = settings();
        if (state < 0 || cfg.flow != scale) { // hay que consumir los semáforos aunque no se presente; cambio de FG_Flow_Scale pide recrear la swapchain
            if (waits) f.QueueSubmit(q, 1, &si, VK_NULL_HANDLE);
            idle.push_back(index);
            if (state >= 0) { std::lock_guard l(m); state = VK_ERROR_OUT_OF_DATE_KHR; cv.notify_all(); }
            return state;
        }
        if (gameFam != fam) {
            if (gamePool) { for (auto& v : virt) FG_VK(finish(v.copied)); f.DestroyCommandPool(d->h, gamePool, nullptr); gamePool = VK_NULL_HANDLE; }
            FG_VK(newPool(fam, gamePool));
            for (auto& c : copyCmd) FG_VK(newCmd(gamePool, c));
            gameFam = fam;
        }
        const int s = frame % Interpolator::SLOTS;
        const auto now = Clock::now();
        const double gap = ms(now - last);
        const bool steady = frame && gap > 0 && gap < 100; // tras un parón no se interpola
        if (steady) mean.add(gap); else mean = {};
        static const double envHz = number("FREEGENERATION_HZ"), userCap = number("FREEGENERATION_CAP"); // los pone el lanzador
        const double liveHz = realHz.load(std::memory_order_relaxed), hz = liveHz > 0 ? liveHz : envHz;
        const double goal = cfg.target ? cfg.target : hz;
        const double most = hz > 0 ? std::min(goal, hz * 0.98) : goal; // al ras de los Hz se llenaría la cola de la pantalla y subiría el retraso
        const bool fill = cfg.adaptive == 2 && most > 0;
        if (steady) chosen = fill ? 1 + fillGaps(most * mean.value / 1000, chosen > 1) : cfg.adaptive && goal > 0 ? adaptiveMultiplier(goal * mean.value / 1000, chosen) : cfg.mult;
        const int M = steady && !cfg.off ? chosen : 1;
        last = now;
        if (M == 1) dt = 0;
        else dt = dt > 0 && std::fabs(gap - dt) < dt * 0.5 ? dt + (gap - dt) * 0.2 : gap;
        const double step = dt / M;
        const bool extrap = cfg.extrapolate && M > 1;
        const bool fixed = !extrap && (cfg.smooth || fill) && M > 1;
        const bool lowLat = !extrap && !fixed && cfg.lowLatency && M > 1;
        Pending p{ s, M, {}, fixed, false, extrap, now, steady ? gap : 0.0, M };
        if (extrap) {
            smooth.live = false;
            p.o[0] = { 0.0, 1.0f };
            for (int k = 1; k < M; k++) p.o[k] = { k * step, 1.0f + float(k) / M };
        } else if (p.fixed) {
            p.n = smooth.plan(ms(now - birth), lat, M, 0, p.o, fill ? 1000 / most : 0);
        } else if (lowLat) {
            // Suelta el cuadro real antes (0.65 * step -> ahorra ~2.9 ms en 60->120, ideal con VRR) ajustando t al instante real en pantalla.
            smooth.live = false;
            const double llStep = step * 0.65, realAt = (M - 1) * llStep;
            for (int k = 0; k < M; k++) {
                const double at = k * llStep;
                p.o[k] = { at, k + 1 == M ? 1.0f : (dt > 0 ? std::clamp(float(1.0 - (realAt - at) / dt), 0.05f, 0.95f) : float(k + 1) / M) };
            }
        } else {
            smooth.live = false;
            for (int k = 0; k < M; k++) p.o[k] = { k * step, float(k + 1) / M };
        }
        float t[Smoother::MAX]; int made = 0;
        for (int k = 0; k < p.n; k++) if (p.o[k].t != 1.0f) t[made++] = p.o[k].t;

        VkCommandBuffer c = copyCmd[s];
        FG_VK(begin(c));
        transition(f, c, virt[index].i, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        copy(c, virt[index].i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ip->real(s), VK_IMAGE_LAYOUT_GENERAL);
        transition(f, c, virt[index].i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        FG_VK(f.EndCommandBuffer(c));
        si.commandBufferCount = 1; si.pCommandBuffers = &c; si.signalSemaphoreCount = 1; si.pSignalSemaphores = &slot[s].copied;
        FG_VK(f.ResetFences(d->h, 1, &virt[index].copied));
        FG_VK(f.QueueSubmit(q, 1, &si, virt[index].copied));
        if (extrap) {
            FG_VK(f.ResetFences(d->h, 1, &slot[s].copyDone));
            FG_VK(f.QueueSubmit(q, 0, nullptr, slot[s].copyDone));
        }
        antiLag(VK_ANTI_LAG_STAGE_PRESENT_AMD, antiLagFrame ? antiLagFrame : ++antiLagFrame);
        idle.push_back(index);

        if (made >= 2) {
            // Pipeline split en 3x/4x: el 1er cuadro generado sale apenas acaba el flujo + 1er Render sin esperar al resto.
            p.split = true;
            FG_VK(begin(slot[s].c));
            ip->recordFlow(slot[s].c, s, true, cfg.perf, 2 * cfg.ui);
            ip->recordGen(slot[s].c, s, 0, 1, &t[0], cfg.perf);
            FG_VK(submit(slot[s].c, slot[s].copied, slot[s].firstDone, slot[s].done0));
            FG_VK(begin(slot[s].cRest));
            ip->recordGen(slot[s].cRest, s, 1, made - 1, &t[1], cfg.perf);
            FG_VK(submit(slot[s].cRest, slot[s].firstDone, VK_NULL_HANDLE, slot[s].done));
        } else {
            FG_VK(begin(slot[s].c));
            ip->record(slot[s].c, s, made, t, cfg.perf, 2 * cfg.ui);
            FG_VK(submit(slot[s].c, slot[s].copied, VK_NULL_HANDLE, slot[s].done));
        }
        frame++;
        { std::lock_guard l(m); pending = p; has = true; }
        cv.notify_all();

        // Tope del juego (aplicado just-in-time en acquire()). MangoHud no sirve: va por debajo y contaría los generados.
        const int mult = fill ? 1 : cfg.adaptive ? 2 : cfg.mult; // con Auto no cuenta el que quedó elegido; ×2 es el tope más alto que aún genera
        const double asked = cfg.limit ? cfg.limit : userCap, cap = asked > 0 ? asked : most / mult;
        paceCap = (cap > 0 && (asked > 0 || ((fill || mult > 1) && !cfg.off))) ? cap : 0; // el que pide el usuario vale también sin interpolar
        return state;
    }

    void refreshHz() {
        if (!hasTiming || !d->GetSwapchainTimingPropertiesEXT) return;
        VkSwapchainTimingPropertiesEXT tp{ VK_STRUCTURE_TYPE_SWAPCHAIN_TIMING_PROPERTIES_EXT };
        uint64_t cnt = 0;
        if (d->GetSwapchainTimingPropertiesEXT(d->h, real, &tp, &cnt) == VK_SUCCESS && tp.refreshDuration >= 1'000'000 && tp.refreshDuration <= 100'000'000) {
            const double hz = 1e9 / tp.refreshDuration, prev = realHz.exchange(hz, std::memory_order_relaxed);
            if (std::fabs(hz - prev) > 0.5) LOG("pantalla %.1f Hz", hz);
        }
    }

    void finishBench() {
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

    void toggleBench(const Settings& cfg) {
        if (bench.active()) {
            finishBench();
            return;
        }
        static const double envHz = number("FREEGENERATION_HZ");
        const double liveHz = realHz.load(std::memory_order_relaxed);
        fg_bench::Meta meta{};
        meta.mode = "layer";
        meta.game = fg_hud::activeGameKey();
        meta.width = w;
        meta.height = h;
        meta.hz = liveHz > 0 ? liveHz : envHz;
        meta.mult = cfg.mult;
        meta.adaptive = cfg.adaptive;
        meta.targetFps = cfg.target;
        meta.smooth = cfg.smooth;
        meta.lowLatency = cfg.lowLatency;
        meta.extrapolate = cfg.extrapolate;
        meta.perf = cfg.perf;
        meta.flow = cfg.flow;
        meta.fp16 = d->fp16;
        meta.antiLag = d->antiLag;
        meta.presentWait = d->presentWait;
        meta.fifoRelaxed = fifoRelaxed;
        meta.hdr = benchHdr > 0;
        bench.start(meta, ms(Clock::now() - birth));
        LOG("benchmark CSV iniciado (F7 o «freegeneration bench» para detener)");
    }

    // ---- hilo de presentación
    void run() {
        hud.initInput();
        struct InputGuard {
            Swap* self;
            ~InputGuard() { self->finishBench(); self->hud.shutdownInput(); }
        } inputGuard{ this };
        Clock::time_point t0 = Clock::now(), prev = t0; int real = 0, shown = 0; double sum2 = 0, worst = 0;
        refreshHz();
        for (;;) {
            Pending p;
            {
                std::unique_lock l(m);
                cv.wait(l, [&] { return has || stop; });
                if (stop) return;
                p = pending;
            }
            auto updateLat = [&](bool late, Clock::time_point done) {
                if (const double x = ms(done - p.at), y = lat; !late || x < y) lat = y + (x - y) * (x > y ? 0.3 : 0.05); // si ya había terminado, x es de más
            };
            bool waitedFirst = false, waitedAll = false;
            VkResult r = VK_SUCCESS;
            auto releaseAll = [&](bool measureLat) {
                if (waitedAll) return;
                const bool late = measureLat && f.GetFenceStatus(d->h, slot[p.s].done) == VK_SUCCESS;
                const VkResult r2 = finish(slot[p.s].done);
                if (r >= 0) r = r2;
                waitedAll = true;
                // A partir de aquí la GPU ha terminado todo lo del cuadro anterior: el juego puede reutilizar su hueco.
                { std::lock_guard l(m); has = false; if (r < 0) state = r; }
                cv.notify_all();
                if (measureLat && r2 >= 0) updateLat(late, Clock::now());
            };
            Clock::time_point base;
            if (p.extrap) {
                // Extrapolación: solo esperamos la copia del cuadro real para mostrarlo al instante (antes de que termine el flujo/extrapolación).
                r = finish(slot[p.s].copyDone);
                base = Clock::now();
            } else if (p.split) {
                const bool late = f.GetFenceStatus(d->h, slot[p.s].done0) == VK_SUCCESS;
                r = finish(slot[p.s].done0);
                waitedFirst = true;
                const auto done = Clock::now();
                base = p.fixed ? birth : done;
                if (r >= 0) updateLat(late, done);
            } else {
                const bool late = f.GetFenceStatus(d->h, slot[p.s].done) == VK_SUCCESS;
                r = finish(slot[p.s].done);
                waitedAll = true;
                { std::lock_guard l(m); has = false; if (r < 0) state = r; }
                cv.notify_all();
                const auto done = Clock::now();
                base = p.fixed ? birth : done;
                if (r >= 0) updateLat(late, done);
            }
            for (int k = 0, g = 1; r >= 0 && k < p.n; k++) {
                const bool isGen = p.o[k].t != 1.0f;
                const int curG = isGen ? g++ : 0;
                const VkImage img = isGen ? ip->generated(p.s, curG) : ip->real(p.s);
                if (isGen) {
                    if (curG == 1 && !waitedFirst && !waitedAll) {
                        if (p.split) {
                            const bool late = f.GetFenceStatus(d->h, slot[p.s].done0) == VK_SUCCESS;
                            r = finish(slot[p.s].done0);
                            waitedFirst = true;
                            if (r >= 0) updateLat(late, Clock::now());
                        } else {
                            releaseAll(true);
                        }
                    } else if (curG >= 2 && !waitedAll) {
                        releaseAll(false);
                    }
                } else if (!p.extrap && !waitedAll) {
                    releaseAll(false);
                }
                if (r < 0) break;
                if (p.fixed && k + 1 < p.n && Clock::now() > base + span(p.o[k + 1].at)) { // ya toca la siguiente
                    if (bench.active()) {
                        bench.record(ms(Clock::now() - birth), 0.0, isGen ? 0.0 : p.realGap,
                                     lat.load(std::memory_order_relaxed), !isGen, p.o[k].t, p.mult, true, 0.0);
                    }
                    continue;
                }
                preciseSleepUntil(base + span(p.o[k].at));
                r = show(img);
                auto t = Clock::now(); double e = ms(t - prev); prev = t; shown++; sum2 += e * e; worst = std::max(worst, e);
                if (r >= 0 && bench.active()) {
                    bench.record(ms(t - birth), e, isGen ? 0.0 : p.realGap,
                                 lat.load(std::memory_order_relaxed), !isGen, p.o[k].t, p.mult, false, 0.0);
                }
            }
            if (!waitedAll) releaseAll(!waitedFirst);
            if (r != VK_SUCCESS && r != VK_NOT_READY) { std::lock_guard l(m); state = r; }
            if (r < 0) { cv.notify_all(); return; }
            real++;
            if (realHz.load(std::memory_order_relaxed) == 0) refreshHz();
            if (double e = ms(prev - t0); e >= 1000) {
                refreshHz();
                hudRealFps = real * 1000.0 / e;
                hudOutFps = shown * 1000.0 / e;
                const Settings cfg = settings();
                double mean = e / shown;
                if (FILE* o = fopen(cache("fps.tmp").c_str(), "w")) { fprintf(o, cfg.off ? "apagado\n" : "%.0f FPS\n", shown * 1000 / e); fclose(o); rename(cache("fps.tmp").c_str(), cache("fps").c_str()); } // lo enseña MangoHud (ver el lanzador)
                if (int fd = open(cache("dentro").c_str(), O_CREAT | O_CLOEXEC, 0600); fd >= 0) close(fd); // «fuera» no hace falta
                if (cfg.log) LOG("%.1f -> %.1f fps, intervalo %.2f +- %.2f ms, peor %.2f", real * 1000 / e, shown * 1000 / e, mean, std::sqrt(std::max(0.0, sum2 / shown - mean * mean)), worst);
                t0 = prev; real = shown = 0; sum2 = worst = 0;
            } else if (hudRealFps == 0 && e >= 250 && real > 0) {
                hudRealFps = real * 1000.0 / e;
                hudOutFps = shown * 1000.0 / e;
            }
        }
    }

    VkResult show(VkImage img) {
        hud.pollInput();
        const Settings cfg = settings();
        if (hud.consumeBenchToggle()) toggleBench(cfg);
        // Si hay >1 presentación en vuelo en la swapchain real, esperar a que termine la penúltima para no acumular cola en el compositor.
        if (d->presentWait && d->WaitForPresentKHR && presentId >= 2) {
            const uint64_t waitId = presentId - 1;
            for (int tries = 0; tries < 4; tries++) {
                { std::lock_guard l(m); if (stop) return VK_NOT_READY; }
                VkResult wr = d->WaitForPresentKHR(d->h, real, waitId, 50'000'000);
                if (wr == VK_SUCCESS) break;
                if (wr != VK_TIMEOUT) { if (wr < 0) return wr; break; }
            }
        }
        Blit& b = ring[turn++ % RING];
        FG_VK(finish(b.done));
        uint32_t i; VkResult a = VK_SUCCESS;
        do { // espera finita: con la ventana oculta puede no haber imagen y aun así hay que poder cerrar
            { std::lock_guard l(m); if (stop) return VK_NOT_READY; }
            if (a) FG_VK(finish(ring[(turn + RING - 2) % RING].done)); // la copia anterior distingue ventana oculta de GPU atascada
            a = d->AcquireNextImageKHR(d->h, real, 50'000'000, b.acquired, VK_NULL_HANDLE, &i);
        } while (a == VK_TIMEOUT || a == VK_NOT_READY);
        if (a < 0) return a;
        FG_VK(begin(b.c));
        VkImage src = img;
        if (cfg.sharpen > 0.01f) rcas.record(b.c, img, cfg.sharpen, &src);
        VkImage hudImg = VK_NULL_HANDLE;
        VkRect2D hudRect{};
        const bool drawMenu = hud.visible();
        const bool benchOn = bench.active();
        const bool drawMini = !drawMenu && (cfg.showFps || benchOn);
        if (drawMenu || drawMini) {
            static const double envHz = number("FREEGENERATION_HZ");
            const double liveHz = realHz.load(std::memory_order_relaxed);
            const fg_hud::Telemetry tel{
                hudRealFps, hudOutFps, liveHz > 0 ? liveHz : envHz,
                lat.load(std::memory_order_relaxed),
                d->fp16, d->antiLag, d->presentWait, fifoRelaxed,
                cfg.sharpen, cfg.off,
                benchOn, benchOn ? bench.elapsedSec(ms(Clock::now() - birth)) : 0.0,
                cfg.showFps
            };
            hud.record(b.c, src, tel, drawMini, &hudImg, &hudRect);
        }
        transition(f, b.c, out[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        copy(b.c, src, VK_IMAGE_LAYOUT_GENERAL, out[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        if (hudImg != VK_NULL_HANDLE && hudRect.extent.width > 0 && hudRect.extent.height > 0) {
            barrier(f, b.c);
            VkImageSubresourceLayers l{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            VkImageCopy reg{ l, { hudRect.offset.x, hudRect.offset.y, 0 }, l, { hudRect.offset.x, hudRect.offset.y, 0 }, { hudRect.extent.width, hudRect.extent.height, 1 } };
            f.CmdCopyImage(b.c, hudImg, VK_IMAGE_LAYOUT_GENERAL, out[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        }
        transition(f, b.c, out[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        FG_VK(submit(b.c, b.acquired, ready[i], b.done));
        const uint64_t pid = d->presentWait ? presentId + 1 : 0;
        VkPresentIdKHR pidInfo{ VK_STRUCTURE_TYPE_PRESENT_ID_KHR, nullptr, 1, &pid };
        VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, d->presentWait ? &pidInfo : nullptr, 1, &ready[i], 1, &real, &i, nullptr };
        std::lock_guard l(d->workM);
        VkResult r = d->QueuePresentKHR(d->work, &pi);
        if (r >= 0 && d->presentWait) presentId = pid;
        return r == VK_SUCCESS ? a : r;
    }

    // El juego la sustituye por otra: deja de usar la pantalla.
    void retire() {
        { std::lock_guard l(m); stop = true; if (state >= 0) state = VK_ERROR_OUT_OF_DATE_KHR; }
        cv.notify_all();
        if (th.joinable()) { th.join(); unlink(cache("fps").c_str()); unlink(cache("dentro").c_str()); }
    }

    // Falso si la GPU sigue usando algo de esto.
    bool drain() {
        retire();
        auto busy = [&](VkFence x) { return x && finish(x) == VK_ERROR_OUT_OF_DATE_KHR; };
        for (auto& v : virt) if (busy(v.copied)) return false;
        for (auto& s : slot) if (busy(s.copyDone) || busy(s.done0) || busy(s.done)) return false;
        for (auto& b : ring) if (busy(b.done)) return false;
        { std::lock_guard l(d->workM); f.QueueWaitIdle(d->work); }
        { std::lock_guard l(d->sigM()); f.QueueWaitIdle(d->sig); }
        return true;
    }

    ~Swap() { // solo tras drain()
        for (auto s : ready) f.DestroySemaphore(d->h, s, nullptr);
        for (auto& s : slot) {
            f.DestroySemaphore(d->h, s.copied, nullptr); f.DestroySemaphore(d->h, s.firstDone, nullptr);
            f.DestroyFence(d->h, s.copyDone, nullptr); f.DestroyFence(d->h, s.done0, nullptr); f.DestroyFence(d->h, s.done, nullptr);
        }
        for (auto& b : ring) { f.DestroySemaphore(d->h, b.acquired, nullptr); f.DestroyFence(d->h, b.done, nullptr); }
        for (auto& v : virt) { f.DestroyFence(d->h, v.copied, nullptr); f.DestroyImage(d->h, v.i, nullptr); f.FreeMemory(d->h, v.mem, nullptr); }
        f.DestroyCommandPool(d->h, calcPool, nullptr);
        f.DestroyCommandPool(d->h, showPool, nullptr);
        f.DestroyCommandPool(d->h, gamePool, nullptr);
    }
};

// Verdadero si ya se puede destruir la pantalla real. Si no, se abandona todo sin liberar: tocar lo que la GPU usa tumbaría el juego.
static bool close(Device* d, std::unique_ptr<Swap> s) {
    if (s->drain()) return true;
    std::unique_lock l(d->m);
    if (!s->replaced) d->orphans[s->surface] = s->real;
    d->leaked = true;
    s.release();
    return false;
}

static Swap* find(Device* d, VkSwapchainKHR h) { std::shared_lock l(d->m); auto i = d->swaps.find(h); return i == d->swaps.end() ? nullptr : i->second.get(); }
static std::shared_ptr<CapState> findCap(Device* d, VkSwapchainKHR h) {
    { std::shared_lock l(d->m); auto i = d->capSwaps.find(h); if (i != d->capSwaps.end()) return i->second; }
    std::unique_lock l(d->m);
    auto& p = d->capSwaps[h];
    if (!p) p = std::make_shared<CapState>();
    return p;
}
static void capAfterAcquire(Device* d, VkSwapchainKHR sc, VkResult r) {
    if (!d || !d->capOnly || (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)) return;
    auto cs = findCap(d, sc);
    std::lock_guard lk(cs->m);
    const double cap = settings().limit;
    if (cap > 0) {
        const auto now = Clock::now();
        if (cs->next.time_since_epoch().count() == 0) cs->next = now;
        else {
            const auto want = cs->next + span(1000.0 / cap);
            if (want > now) { preciseSleepUntil(want); cs->next = want; }
            else cs->next = now;
        }
    } else {
        cs->next = {};
    }
    sendAntiLag(d, VK_ANTI_LAG_STAGE_INPUT_AMD, ++cs->antiLagFrame);
}

// ---------------------------------------------------------------- instancia

template <class T> static T* chainInfo(const void* p, VkStructureType type) {
    auto c = (T*)p;
    while (c && !(c->sType == type && c->function == VK_LAYER_LINK_INFO)) c = (T*)c->pNext;
    return c;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* al, VkInstance* out) {
    auto link = chainInfo<VkLayerInstanceCreateInfo>(ci->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!link) return VK_ERROR_INITIALIZATION_FAILED;
    auto gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    const auto nextLayer = link->u.pLayerInfo->pNext;
    link->u.pLayerInfo = nextLayer;
#ifdef FG_ATASCO // solo pruebas: el semáforo que retiene el envío pide Vulkan 1.2
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO }; if (ci->pApplicationInfo) app = *ci->pApplicationInfo;
    app.apiVersion = VK_API_VERSION_1_2; VkInstanceCreateInfo raised = *ci; raised.pApplicationInfo = &app; ci = &raised;
#endif
    bool hasSurface = false, hasCaps2 = false;
    std::vector<const char*> exts(ci->ppEnabledExtensionNames, ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
    for (auto e : exts) {
        hasSurface |= !strcmp(e, VK_KHR_SURFACE_EXTENSION_NAME);
        hasCaps2 |= !strcmp(e, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
    }
    VkInstanceCreateInfo mod = *ci;
    bool addedCaps2 = false;
    if (!disabledByEnv() && !capOnlyMode() && hasSurface && !hasCaps2) {
        // Preguntar antes de crear la instancia rompe capas como device_select; si no la hay, se reintenta sin ella.
        exts.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
        mod.enabledExtensionCount = exts.size(); mod.ppEnabledExtensionNames = exts.data();
        addedCaps2 = hasCaps2 = true;
    }
    auto create = (PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance");
    VkResult res = create(&mod, al, out);
    if (res != VK_SUCCESS && addedCaps2) { link->u.pLayerInfo = nextLayer; hasCaps2 = false; res = create(ci, al, out); }
    FG_VK(res);
    auto i = std::make_unique<Instance>();
    i->h = *out; i->gipa = gipa; i->surfaceCaps2 = hasCaps2;
#define X(n) i->n = (PFN_vk##n)gipa(*out, "vk" #n);
    INSTANCE_FNS(X)
#undef X
    std::unique_lock l(g_m);
    g_inst[key(*out)] = std::move(i);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance h, const VkAllocationCallbacks* al) {
    if (!h) return;
    std::unique_ptr<Instance> i;
    { std::unique_lock l(g_m); auto it = g_inst.find(key(h)); i = std::move(it->second); g_inst.erase(it); }
    i->DestroyInstance(h, al);
}

static VKAPI_ATTR void VKAPI_CALL DestroySurfaceKHR(VkInstance h, VkSurfaceKHR sf, const VkAllocationCallbacks* al) {
    Instance* i = inst(h);
    { std::shared_lock l(g_m); for (auto& [_, d] : g_dev) if (d->in == i) { std::unique_lock k(d->m); d->orphans.erase(sf); } } // el número se puede repetir
    i->DestroySurfaceKHR(h, sf, al);
}

// Colas que nos guardamos: hasta 2 de cómputo. Se le ocultan al juego para que no las pida todas (vkd3d lo hace).
static uint32_t reserved(Instance* in, VkPhysicalDevice pd, uint32_t& fam) {
    if (disabledByEnv() || capOnlyMode()) { fam = ~0u; return 0; }
    uint32_t n = 0; in->GetPhysicalDeviceQueueFamilyProperties(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> q(n); in->GetPhysicalDeviceQueueFamilyProperties(pd, &n, q.data());
    for (VkQueueFlags avoid : { (VkQueueFlags)VK_QUEUE_GRAPHICS_BIT, (VkQueueFlags)0 })
        for (fam = 0; fam < n; fam++)
            if ((q[fam].queueFlags & VK_QUEUE_COMPUTE_BIT) && !(q[fam].queueFlags & avoid) && q[fam].queueCount > 1) return std::min(2u, q[fam].queueCount - 1);
    fam = ~0u;
    return 0;
}

static VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceQueueFamilyProperties(VkPhysicalDevice pd, uint32_t* n, VkQueueFamilyProperties* p) {
    Instance* in = inst(pd); uint32_t fam, r = reserved(in, pd, fam);
    in->GetPhysicalDeviceQueueFamilyProperties(pd, n, p);
    if (p && fam < *n) p[fam].queueCount -= r;
}
static void families2(PFN_vkGetPhysicalDeviceQueueFamilyProperties2 next, Instance* in, VkPhysicalDevice pd, uint32_t* n, VkQueueFamilyProperties2* p) {
    uint32_t fam, r = reserved(in, pd, fam);
    next(pd, n, p);
    if (p && fam < *n) p[fam].queueFamilyProperties.queueCount -= r;
}
static VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceQueueFamilyProperties2(VkPhysicalDevice pd, uint32_t* n, VkQueueFamilyProperties2* p) {
    Instance* in = inst(pd); families2(in->GetPhysicalDeviceQueueFamilyProperties2, in, pd, n, p);
}
static VKAPI_ATTR void VKAPI_CALL GetPhysicalDeviceQueueFamilyProperties2KHR(VkPhysicalDevice pd, uint32_t* n, VkQueueFamilyProperties2* p) {
    Instance* in = inst(pd); families2(in->GetPhysicalDeviceQueueFamilyProperties2KHR, in, pd, n, p);
}

// Extensiones que cuentan o esperan presentaciones: con cuadros intercalados darían datos falsos.
static bool hidden(const char* name) {
    static const char* const list[] = {
        "VK_KHR_present_id", "VK_KHR_present_id2", "VK_KHR_present_wait", "VK_KHR_present_wait2", "VK_EXT_swapchain_maintenance1", "VK_KHR_swapchain_maintenance1",
        "VK_NV_low_latency2", "VK_GOOGLE_display_timing", "VK_EXT_present_timing", "VK_EXT_full_screen_exclusive", "VK_KHR_shared_presentable_image", "VK_KHR_swapchain_mutable_format" };
    for (auto n : list) if (!strcmp(n, name)) return true;
    return false;
}

static VKAPI_ATTR VkResult VKAPI_CALL EnumerateDeviceExtensionProperties(VkPhysicalDevice pd, const char* layer, uint32_t* n, VkExtensionProperties* p) {
    if (layer && !strcmp(layer, LAYER_NAME)) { *n = 0; return VK_SUCCESS; }
    Instance* in = inst(pd);
    if (layer || disabledByEnv() || capOnlyMode()) return in->EnumerateDeviceExtensionProperties(pd, layer, n, p);
    uint32_t c = 0; FG_VK(in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, nullptr));
    std::vector<VkExtensionProperties> all(c); FG_VK(in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, all.data()));
    all.resize(c);
    all.erase(std::remove_if(all.begin(), all.end(), [](auto& e) { return hidden(e.extensionName); }), all.end());
    if (!p) { *n = all.size(); return VK_SUCCESS; }
    const bool cut = *n < all.size();
    *n = std::min<uint32_t>(*n, all.size());
    std::copy_n(all.begin(), *n, p);
    return cut ? VK_INCOMPLETE : VK_SUCCESS;
}

// ---------------------------------------------------------------- dispositivo

static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* al, VkDevice* out) {
    Instance* in = inst(pd);
    auto link = chainInfo<VkLayerDeviceCreateInfo>(ci->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!in || !link) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkSetDeviceLoaderData setLoader = nullptr;
    for (auto c = (VkLayerDeviceCreateInfo*)ci->pNext; c; c = (VkLayerDeviceCreateInfo*)c->pNext)
        if (c->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && c->function == VK_LOADER_DATA_CALLBACK) setLoader = c->u.pfnSetDeviceLoaderData;
    auto gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr; auto gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    const auto nextLayer = link->u.pLayerInfo->pNext;
    link->u.pLayerInfo = nextLayer;
    auto create = (PFN_vkCreateDevice)gipa(in->h, "vkCreateDevice");

    const bool disabled = disabledByEnv();
    const bool capOnly = capOnlyMode();
    uint32_t fam = ~0u, r = (disabled || capOnly) ? 0u : reserved(in, pd, fam), first = 0;
    bool swapchain = false, blocked = !r || !setLoader;
    for (uint32_t i = 0; i < ci->enabledExtensionCount; i++) {
        swapchain |= !strcmp(ci->ppEnabledExtensionNames[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        if (!disabled && !capOnly) blocked |= hidden(ci->ppEnabledExtensionNames[i]);
    }
    VkPhysicalDeviceFeatures have{};
    if (!disabled && !capOnly) {
        in->GetPhysicalDeviceFeatures(pd, &have);
        blocked |= !have.shaderStorageImageWriteWithoutFormat;
    }

    // Lo mismo que pide el juego, más nuestras colas y la escritura de imágenes sin formato declarado
    std::vector<VkDeviceQueueCreateInfo> qi(ci->pQueueCreateInfos, ci->pQueueCreateInfos + ci->queueCreateInfoCount);
    std::vector<uint32_t> fams; std::vector<float> prio;
    size_t mineIdx = qi.size();
    for (size_t i = 0; i < qi.size(); i++) {
        if (std::find(fams.begin(), fams.end(), qi[i].queueFamilyIndex) == fams.end()) fams.push_back(qi[i].queueFamilyIndex);
        if (qi[i].queueFamilyIndex == fam) { mineIdx = i; blocked |= qi[i].flags != 0; }
    }
    if (disabled || capOnly || !swapchain || blocked) {
        if (!disabled && !capOnly && swapchain) refuse("la tarjeta o el juego no dejan sitio libre para trabajar por dentro");
        fam = ~0u;
    }
    VkDeviceCreateInfo mod = *ci; VkPhysicalDeviceFeatures feat{}; VkPhysicalDeviceFeatures2 f2{};
    VkBool32* restore = nullptr; VkBool32 old = 0;
    const std::vector<const char*> baseExts(ci->ppEnabledExtensionNames, ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
    const void* origMinePNext = nullptr;
    const char* prioExt = nullptr;
    bool wantTiming = false, wantPrio = false, wantAntiLag = false, wantPresentWait = false, wantFp16 = false, hasFp16Ext = false;
    bool appHasAntiLag = false;
    for (auto e : baseExts) if (!strcmp(e, VK_AMD_ANTI_LAG_EXTENSION_NAME)) appHasAntiLag = true;
    VkPhysicalDeviceVulkan12Features* appV12 = nullptr;
    VkPhysicalDeviceShaderFloat16Int8Features* appFp16 = nullptr;
    VkBool32 oldV12Fp16 = VK_FALSE, oldFp16 = VK_FALSE;
    for (auto s = (VkBaseOutStructure*)ci->pNext; s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD) appHasAntiLag = true;
        else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) { appV12 = (VkPhysicalDeviceVulkan12Features*)s; oldV12Fp16 = appV12->shaderFloat16; }
        else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES) { appFp16 = (VkPhysicalDeviceShaderFloat16Int8Features*)s; oldFp16 = appFp16->shaderFloat16; }
    }
    if (fam != ~0u) {
        if (mineIdx < qi.size()) {
            first = qi[mineIdx].queueCount;
            prio.assign(qi[mineIdx].pQueuePriorities, qi[mineIdx].pQueuePriorities + first);
            origMinePNext = qi[mineIdx].pNext;
        } else {
            qi.push_back({ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, fam, 0, nullptr });
            mineIdx = qi.size() - 1;
            fams.push_back(fam);
        }
        prio.resize(first + r, 1.0f);
        qi[mineIdx].queueCount = first + r; qi[mineIdx].pQueuePriorities = prio.data();
        mod.queueCreateInfoCount = qi.size(); mod.pQueueCreateInfos = qi.data();
        if (ci->pNext && ((const VkBaseInStructure*)ci->pNext)->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) {
            f2 = *(const VkPhysicalDeviceFeatures2*)ci->pNext; f2.features.shaderStorageImageWriteWithoutFormat = VK_TRUE; mod.pNext = &f2;
        } else {
            for (auto s = (VkBaseOutStructure*)ci->pNext; s; s = s->pNext)
                if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2) restore = &((VkPhysicalDeviceFeatures2*)s)->features.shaderStorageImageWriteWithoutFormat;
            if (restore) { old = *restore; if (!old) *restore = VK_TRUE; else restore = nullptr; }
            else { if (ci->pEnabledFeatures) feat = *ci->pEnabledFeatures; feat.shaderStorageImageWriteWithoutFormat = VK_TRUE; mod.pEnabledFeatures = &feat; }
        }
        bool hasQueuePrio = false;
        for (auto s = (const VkBaseInStructure*)origMinePNext; s; s = s->pNext)
            if (s->sType == VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR) { hasQueuePrio = true; break; }
        uint32_t c = 0;
        if (in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, nullptr) == VK_SUCCESS && c) {
            std::vector<VkExtensionProperties> avail(c);
            if (in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, avail.data()) == VK_SUCCESS) {
                auto has = [&](const char* name) {
                    for (uint32_t j = 0; j < c; j++) if (!strcmp(avail[j].extensionName, name)) return true;
                    return false;
                };
                if (!hasQueuePrio) {
                    if (has(VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME)) prioExt = VK_KHR_GLOBAL_PRIORITY_EXTENSION_NAME;
                    else if (has(VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME)) prioExt = VK_EXT_GLOBAL_PRIORITY_EXTENSION_NAME;
                    wantPrio = prioExt != nullptr;
                }
                auto getF2 = in->GetPhysicalDeviceFeatures2 ? in->GetPhysicalDeviceFeatures2 : in->GetPhysicalDeviceFeatures2KHR;
                // Si la GPU admite VK_EXT_present_timing, lo activamos internamente para saber los Hz reales de cada pantalla (p. ej. TV secundaria).
                if (in->surfaceCaps2 && getF2 && has(VK_EXT_PRESENT_TIMING_EXTENSION_NAME) && has(VK_KHR_PRESENT_ID_2_EXTENSION_NAME) && has(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
                    VkPhysicalDevicePresentTimingFeaturesEXT qpt{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT };
                    VkPhysicalDevicePresentId2FeaturesKHR qid{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR, &qpt };
                    VkPhysicalDeviceFeatures2 qf2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qid };
                    getF2(pd, &qf2);
                    if (qpt.presentTiming && qid.presentId2) wantTiming = true;
                }
                // VK_AMD_anti_lag: activar solo si el juego no lo pidió ya.
                if (!appHasAntiLag && getF2 && has(VK_AMD_ANTI_LAG_EXTENSION_NAME)) {
                    VkPhysicalDeviceAntiLagFeaturesAMD qal{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD };
                    VkPhysicalDeviceFeatures2 qf2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qal };
                    getF2(pd, &qf2);
                    if (qal.antiLag) wantAntiLag = true;
                }
                // VK_KHR_present_wait + VK_KHR_present_id: limita presentaciones en vuelo en la swapchain real.
                if (getF2 && has(VK_KHR_PRESENT_WAIT_EXTENSION_NAME) && has(VK_KHR_PRESENT_ID_EXTENSION_NAME)) {
                    VkPhysicalDevicePresentWaitFeaturesKHR qpw{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR };
                    VkPhysicalDevicePresentIdFeaturesKHR qpi{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR, &qpw };
                    VkPhysicalDeviceFeatures2 qf2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qpi };
                    getF2(pd, &qf2);
                    if (qpw.presentWait && qpi.presentId) wantPresentWait = true;
                }
                // shaderFloat16 para pases ALU FP16 opcionales del interpolador.
                VkPhysicalDeviceProperties pdProp{}; in->GetPhysicalDeviceProperties(pd, &pdProp);
                hasFp16Ext = has(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
                if (getF2 && (pdProp.apiVersion >= VK_API_VERSION_1_2 || hasFp16Ext)) {
                    VkPhysicalDeviceShaderFloat16Int8Features qfp{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
                    VkPhysicalDeviceFeatures2 qf2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qfp };
                    getF2(pd, &qf2);
                    if (qfp.shaderFloat16) wantFp16 = true;
                }
            }
        }
    } else if (capOnly && swapchain && !appHasAntiLag) {
        uint32_t c = 0;
        if (in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, nullptr) == VK_SUCCESS && c) {
            std::vector<VkExtensionProperties> avail(c);
            if (in->EnumerateDeviceExtensionProperties(pd, nullptr, &c, avail.data()) == VK_SUCCESS) {
                bool hasAl = false;
                for (uint32_t j = 0; j < c; j++) if (!strcmp(avail[j].extensionName, VK_AMD_ANTI_LAG_EXTENSION_NAME)) { hasAl = true; break; }
                auto getF2 = in->GetPhysicalDeviceFeatures2 ? in->GetPhysicalDeviceFeatures2 : in->GetPhysicalDeviceFeatures2KHR;
                if (hasAl && getF2) {
                    VkPhysicalDeviceAntiLagFeaturesAMD qal{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD };
                    VkPhysicalDeviceFeatures2 qf2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &qal };
                    getF2(pd, &qf2);
                    if (qal.antiLag) wantAntiLag = true;
                }
            }
        }
    }
    auto tryCreate = [&](bool useTiming, bool usePrio, bool useAntiLag, bool usePresentWait, bool useFp16) {
        link->u.pLayerInfo = nextLayer;
        VkDeviceCreateInfo cur = mod;
        std::vector<const char*> curExts = baseExts;
        auto addExt = [&](const char* name) {
            for (auto e : curExts) if (!strcmp(e, name)) return;
            curExts.push_back(name);
        };
        VkDeviceQueueGlobalPriorityCreateInfoKHR gpInfo{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR, (void*)origMinePNext, VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR };
        if (fam != ~0u) {
            qi[mineIdx].pNext = usePrio ? (const void*)&gpInfo : origMinePNext;
            if (usePrio) addExt(prioExt);
        }
        VkPhysicalDevicePresentId2FeaturesKHR pid2F{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR };
        VkPhysicalDevicePresentTimingFeaturesEXT ptF{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT };
        if (useTiming) {
            addExt(VK_EXT_PRESENT_TIMING_EXTENSION_NAME);
            addExt(VK_KHR_PRESENT_ID_2_EXTENSION_NAME);
            addExt(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
            pid2F.presentId2 = VK_TRUE; pid2F.pNext = (void*)cur.pNext;
            ptF.presentTiming = VK_TRUE; ptF.pNext = &pid2F;
            cur.pNext = &ptF;
        }
        VkPhysicalDeviceAntiLagFeaturesAMD alF{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD };
        if (useAntiLag) {
            addExt(VK_AMD_ANTI_LAG_EXTENSION_NAME);
            alF.antiLag = VK_TRUE; alF.pNext = (void*)cur.pNext;
            cur.pNext = &alF;
        }
        VkPhysicalDevicePresentIdFeaturesKHR pidF{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR };
        VkPhysicalDevicePresentWaitFeaturesKHR pwF{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR };
        if (usePresentWait) {
            addExt(VK_KHR_PRESENT_ID_EXTENSION_NAME);
            addExt(VK_KHR_PRESENT_WAIT_EXTENSION_NAME);
            pidF.presentId = VK_TRUE; pidF.pNext = (void*)cur.pNext;
            pwF.presentWait = VK_TRUE; pwF.pNext = &pidF;
            cur.pNext = &pwF;
        }
        VkPhysicalDeviceShaderFloat16Int8Features fp16F{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
        if (fam != ~0u) {
            if (appV12) appV12->shaderFloat16 = useFp16 ? VK_TRUE : oldV12Fp16;
            else if (appFp16) {
                appFp16->shaderFloat16 = useFp16 ? VK_TRUE : oldFp16;
                if (useFp16 && hasFp16Ext) addExt(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
            } else if (useFp16) {
                if (hasFp16Ext) addExt(VK_KHR_SHADER_FLOAT16_INT8_EXTENSION_NAME);
                fp16F.shaderFloat16 = VK_TRUE; fp16F.pNext = (void*)cur.pNext;
                cur.pNext = &fp16F;
            }
        }
        cur.enabledExtensionCount = curExts.size(); cur.ppEnabledExtensionNames = curExts.data();
#ifdef FG_ATASCO
        VkPhysicalDeviceTimelineSemaphoreFeatures line{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES, (void*)cur.pNext, VK_TRUE }; cur.pNext = &line;
#endif
        return create(pd, &cur, al, out);
    };
    VkResult res = tryCreate(wantTiming, wantPrio, wantAntiLag, wantPresentWait, wantFp16);
    if (res != VK_SUCCESS && wantPrio) { wantPrio = false; res = tryCreate(wantTiming, false, wantAntiLag, wantPresentWait, wantFp16); }
    if (res != VK_SUCCESS && wantAntiLag) { wantAntiLag = false; res = tryCreate(wantTiming, wantPrio, false, wantPresentWait, wantFp16); }
    if (res != VK_SUCCESS && wantPresentWait) { wantPresentWait = false; res = tryCreate(wantTiming, wantPrio, wantAntiLag, false, wantFp16); }
    if (res != VK_SUCCESS && wantTiming) { wantTiming = false; res = tryCreate(false, wantPrio, wantAntiLag, wantPresentWait, wantFp16); }
    if (res != VK_SUCCESS && wantFp16) { wantFp16 = false; res = tryCreate(false, wantPrio, wantAntiLag, wantPresentWait, false); }
    if (restore) *restore = old;
    if (appV12) appV12->shaderFloat16 = oldV12Fp16;
    if (appFp16) appFp16->shaderFloat16 = oldFp16;
    if (res != VK_SUCCESS && fam != ~0u) {
        link->u.pLayerInfo = nextLayer;
        refuse("la tarjeta o el juego no dejaron abrir colas extra para trabajar por dentro");
        fam = ~0u; wantTiming = false; wantPrio = false; wantAntiLag = false; wantPresentWait = false; wantFp16 = false;
        res = create(pd, ci, al, out);
    }
    FG_VK(res);

    auto d = std::make_unique<Device>();
    d->h = *out; d->pd = pd; d->in = in; d->gdpa = gdpa; d->setLoader = setLoader; d->fam = fam; d->families = fams;
    d->timing = wantTiming; d->fp16 = wantFp16; d->capOnly = capOnly && swapchain;
    d->f.load(*out, gdpa);
#define X(n) d->n = (PFN_vk##n)gdpa(*out, "vk" #n);
    SWAP_FNS(X)
#undef X
    d->antiLag = wantAntiLag && d->AntiLagUpdateAMD != nullptr;
    d->presentWait = wantPresentWait && d->WaitForPresentKHR != nullptr;
    if (settings().log && fam != ~0u)
        LOG("dispositivo listo%s%s%s%s", wantPrio ? ", prio alta" : "", d->antiLag ? ", Anti-Lag" : "", d->presentWait ? ", present_wait" : "", d->fp16 ? ", FP16" : "");
    else if (settings().log && d->capOnly)
        LOG("modo solo limitador JIT%s", d->antiLag ? ", Anti-Lag" : "");
    in->GetPhysicalDeviceMemoryProperties(pd, &d->mp);
    if (fam != ~0u) {
        d->f.GetDeviceQueue(*out, fam, first, &d->work); setLoader(*out, d->work);
        d->sig = d->work;
        if (r > 1) { d->f.GetDeviceQueue(*out, fam, first + 1, &d->sig); setLoader(*out, d->sig); }
    }
    std::unique_lock l(g_m);
    g_dev[key(*out)] = std::move(d);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice h, const VkAllocationCallbacks* al) {
    if (!h) return;
    std::unique_ptr<Device> d;
    { std::unique_lock l(g_m); auto it = g_dev.find(key(h)); d = std::move(it->second); g_dev.erase(it); }
    for (auto& [_, s] : d->swaps) close(d.get(), std::move(s));
    if (d->leaked) { d.release(); return; } // la GPU aún lo usa
    d->f.DestroyDevice(h, al);
}

static VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice h) {
    Device* d = device(h);
    if (d->work && !d->broken) { // esto espera también a nuestra cola: antes, comprobar con tope que avanza
        VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO }; VkFence x;
        FG_VK(d->f.CreateFence(h, &fi, nullptr, &x));
        VkResult r;
        { std::lock_guard l(d->workM); r = d->f.QueueSubmit(d->work, 0, nullptr, x); }
        if (r == VK_SUCCESS) r = d->f.WaitForFences(h, 1, &x, VK_TRUE, PATIENCE);
        if (r == VK_TIMEOUT) { d->broken = true; refuse(Swap::STUCK); } // la cola aún usa la fence: no se destruye
        else d->f.DestroyFence(h, x, nullptr);
    }
    if (d->broken) { // la nuestra no termina: solo las del juego
        std::shared_lock l(d->m);
        for (auto& [q, _] : d->queues) FG_VK(d->f.QueueWaitIdle(q));
        return VK_SUCCESS;
    }
    std::unique_lock a(d->workM), b(d->sigM_); // nadie más puede usar las colas mientras tanto
    return d->f.DeviceWaitIdle(h);
}

static VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice h, uint32_t fam, uint32_t i, VkQueue* q) {
    Device* d = device(h); d->f.GetDeviceQueue(h, fam, i, q);
    std::unique_lock l(d->m); if (*q) d->queues[*q] = fam;
}
static VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice h, const VkDeviceQueueInfo2* qi, VkQueue* q) {
    Device* d = device(h); d->GetDeviceQueue2(h, qi, q);
    std::unique_lock l(d->m); if (*q) d->queues[*q] = qi->queueFamilyIndex;
}

// ---------------------------------------------------------------- swapchain

static VkFormat linearFormat(VkFormat f) {
    switch (f) {
        case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
        case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
        default: return f;
    }
}

// Motivo por el que no se puede interpolar, o nulo.
static const char* unsupported(Device* d, const VkSwapchainCreateInfoKHR& ci, const VkSurfaceCapabilitiesKHR& caps, VkFormat fmt) {
    VkFormatProperties fp; d->in->GetPhysicalDeviceFormatProperties(d->pd, fmt, &fp);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    VkBool32 ok = VK_FALSE; d->in->GetPhysicalDeviceSurfaceSupportKHR(d->pd, d->fam, ci.surface, &ok);
    if (ci.imageExtent.width < 64 || ci.imageExtent.height < 64) return "la ventana del juego es demasiado pequeña";
    if (ci.imageArrayLayers != 1 || ci.flags) return "el juego usa una pantalla especial (3D o protegida)";
    if (hdrMode(ci.imageColorSpace) < 0) return "el juego usa un tipo de HDR que no es HDR10 ni scRGB; ponlo en SDR en sus opciones de imagen";
    if ((fp.optimalTilingFeatures & need) != need) return "el formato de color del juego no es compatible";
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) return "la pantalla no admite copias";
    if (!ok) return "la tarjeta no deja mostrar cuadros desde su cola de cómputo";
    return nullptr;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice h, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* al, VkSwapchainKHR* out) {
    Device* d = device(h);
    if (ci->oldSwapchain) if (Swap* s = find(d, ci->oldSwapchain)) { s->retire(); s->replaced = true; }
    if (d->fam == ~0u) {
        const VkResult r = d->CreateSwapchainKHR(h, ci, al, out);
        if (d->capOnly && r == VK_SUCCESS) {
            std::unique_lock l(d->m);
            d->capSwaps[*out] = std::make_shared<CapState>();
        }
        return r;
    }
    VkSwapchainKHR old = ci->oldSwapchain;
    { // la abandonada sigue ocupando la ventana: hay que relevarla
        std::unique_lock l(d->m);
        if (auto o = d->orphans.find(ci->surface); o != d->orphans.end()) { if (!old) old = o->second; d->orphans.erase(o); }
    }
    VkSurfaceCapabilitiesKHR caps; FG_VK(d->in->GetPhysicalDeviceSurfaceCapabilitiesKHR(d->pd, ci->surface, &caps));
    const VkFormat fmt = linearFormat(ci->imageFormat);
    const char* why = d->broken ? Swap::STUCK : unsupported(d, *ci, caps, fmt);
    VkSwapchainCreateInfoKHR mod = *ci; mod.oldSwapchain = old;
    if (!why) {
        const Settings cfg = settings();
        mod.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        mod.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; mod.queueFamilyIndexCount = 0;
        mod.presentMode = VK_PRESENT_MODE_FIFO_KHR; // cada cuadro se ve una vez: así el ritmo es parejo
        if ((ci->presentMode != VK_PRESENT_MODE_FIFO_KHR || cfg.lowLatency) && d->in->GetPhysicalDeviceSurfacePresentModesKHR) {
            uint32_t pmN = 0;
            if (d->in->GetPhysicalDeviceSurfacePresentModesKHR(d->pd, ci->surface, &pmN, nullptr) == VK_SUCCESS && pmN) {
                std::vector<VkPresentModeKHR> pms(pmN);
                if (d->in->GetPhysicalDeviceSurfacePresentModesKHR(d->pd, ci->surface, &pmN, pms.data()) == VK_SUCCESS) {
                    pms.resize(pmN);
                    if (std::find(pms.begin(), pms.end(), VK_PRESENT_MODE_FIFO_RELAXED_KHR) != pms.end())
                        mod.presentMode = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
                }
            }
        }
        const uint32_t wantImages = (cfg.lowLatency && caps.minImageCount <= 2 && mod.presentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR) ? 2u : 3u;
        mod.minImageCount = std::max(caps.minImageCount, wantImages);
        if (caps.maxImageCount) mod.minImageCount = std::min(mod.minImageCount, caps.maxImageCount);
        bool useTiming = false;
        if (d->timing && d->GetSwapchainTimingPropertiesEXT && d->in->GetPhysicalDeviceSurfaceCapabilities2KHR) {
            VkPresentTimingSurfaceCapabilitiesEXT ptc{ VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT };
            VkSurfaceCapabilities2KHR sc2{ VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR, &ptc };
            VkPhysicalDeviceSurfaceInfo2KHR si2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR, nullptr, ci->surface };
            if (d->in->GetPhysicalDeviceSurfaceCapabilities2KHR(d->pd, &si2, &sc2) == VK_SUCCESS && ptc.presentTimingSupported) {
                mod.flags |= VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT; useTiming = true;
            }
        }
        VkResult cr = d->CreateSwapchainKHR(h, &mod, al, out);
        if (cr != VK_SUCCESS && useTiming) { mod.flags &= ~VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT; useTiming = false; cr = d->CreateSwapchainKHR(h, &mod, al, out); }
        FG_VK(cr);
        auto s = std::make_unique<Swap>(d, *out, ci->surface, ci->imageExtent);
        s->hasTiming = useTiming;
        s->fifoRelaxed = (mod.presentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR);
        VkResult r = s->init(*ci, fmt);
        if (r == VK_SUCCESS) {
            unlink(cache("motivo").c_str());
            LOG("activo, %ux%u, x%d, flujo %.2f%s", ci->imageExtent.width, ci->imageExtent.height, settings().mult, s->scale,
                mod.presentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR ? ", FIFO_RELAXED" : "");
            std::unique_lock l(d->m); d->swaps[*out] = std::move(s);
            return r;
        }
        mod = *ci; mod.oldSwapchain = VK_NULL_HANDLE; // la anterior ya quedó retirada
        if (close(d, std::move(s))) d->DestroySwapchainKHR(h, *out, al);
        else { mod.oldSwapchain = *out; std::unique_lock l(d->m); d->orphans.erase(ci->surface); }
        why = d->broken ? Swap::STUCK : "falta memoria de vídeo o el controlador rechazó algo";
    }
    refuse(why);
    return d->CreateSwapchainKHR(h, &mod, al, out);
}

static VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice h, VkSwapchainKHR sc, const VkAllocationCallbacks* al) {
    Device* d = device(h); std::unique_ptr<Swap> s;
    {
        std::unique_lock l(d->m);
        if (auto it = d->swaps.find(sc); it != d->swaps.end()) { s = std::move(it->second); d->swaps.erase(it); }
        d->capSwaps.erase(sc);
    }
    if (!s || close(d, std::move(s))) d->DestroySwapchainKHR(h, sc, al);
}

static VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice h, VkSwapchainKHR sc, uint32_t* n, VkImage* p) {
    Device* d = device(h); Swap* s = find(d, sc);
    if (!s) return d->GetSwapchainImagesKHR(h, sc, n, p);
    const uint32_t all = s->virt.size();
    if (!p) { *n = all; return VK_SUCCESS; }
    *n = std::min(*n, all);
    for (uint32_t i = 0; i < *n; i++) p[i] = s->virt[i].i;
    return *n < all ? VK_INCOMPLETE : VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice h, VkSwapchainKHR sc, uint64_t t, VkSemaphore sem, VkFence fence, uint32_t* i) {
    Device* d = device(h);
    if (Swap* s = find(d, sc)) return s->acquire(t, sem, fence, i);
    const VkResult r = d->AcquireNextImageKHR(h, sc, t, sem, fence, i);
    if (d->capOnly) capAfterAcquire(d, sc, r);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice h, const VkAcquireNextImageInfoKHR* a, uint32_t* i) {
    Device* d = device(h);
    if (Swap* s = find(d, a->swapchain)) return s->acquire(a->timeout, a->semaphore, a->fence, i);
    const VkResult r = d->AcquireNextImage2KHR(h, a, i);
    if (d->capOnly) capAfterAcquire(d, a->swapchain, r);
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue q, const VkPresentInfoKHR* pi) {
    Device* d = device(q);
    if (d->capOnly) {
        if (d->antiLag && d->AntiLagUpdateAMD) {
            for (uint32_t i = 0; i < pi->swapchainCount; i++) {
                auto cs = findCap(d, pi->pSwapchains[i]);
                uint64_t idx = 0;
                { std::lock_guard lk(cs->m); idx = cs->antiLagFrame ? cs->antiLagFrame : ++cs->antiLagFrame; }
                sendAntiLag(d, VK_ANTI_LAG_STAGE_PRESENT_AMD, idx);
            }
        }
        return d->QueuePresentKHR(q, pi);
    }
    bool any = false;
    for (uint32_t i = 0; i < pi->swapchainCount; i++) any |= find(d, pi->pSwapchains[i]) != nullptr;
    if (!any) return d->QueuePresentKHR(q, pi);
    uint32_t fam; { std::shared_lock l(d->m); auto it = d->queues.find(q); fam = it == d->queues.end() ? d->families[0] : it->second; }
    VkResult worst = VK_SUCCESS; uint32_t waits = pi->waitSemaphoreCount; // los consume el primero
    for (uint32_t i = 0; i < pi->swapchainCount; i++) {
        VkResult r;
        if (Swap* s = find(d, pi->pSwapchains[i])) r = s->present(q, fam, waits, pi->pWaitSemaphores, pi->pImageIndices[i]);
        else {
            VkPresentInfoKHR one{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, nullptr, waits, pi->pWaitSemaphores, 1, &pi->pSwapchains[i], &pi->pImageIndices[i], nullptr };
            r = d->QueuePresentKHR(q, &one);
        }
        waits = 0;
        if (pi->pResults) pi->pResults[i] = r;
        if (r < 0 || (r > 0 && worst == VK_SUCCESS)) worst = r;
    }
    return worst;
}

// ---------------------------------------------------------------- tablas

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance h, const char* name);
struct Hook { const char* name; PFN_vkVoidFunction fn; };
#define X(n) { "vk" #n, (PFN_vkVoidFunction)n },
static const Hook deviceHooks[] = { X(GetDeviceProcAddr) X(DestroyDevice) X(DeviceWaitIdle) X(GetDeviceQueue) X(GetDeviceQueue2) X(CreateSwapchainKHR) X(DestroySwapchainKHR)
    X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) X(AcquireNextImage2KHR) X(QueuePresentKHR) };
static const Hook instanceHooks[] = { X(GetInstanceProcAddr) X(CreateInstance) X(DestroyInstance) X(DestroySurfaceKHR) X(CreateDevice) X(EnumerateDeviceExtensionProperties)
    X(GetPhysicalDeviceQueueFamilyProperties) X(GetPhysicalDeviceQueueFamilyProperties2) X(GetPhysicalDeviceQueueFamilyProperties2KHR) };
#undef X

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice h, const char* name) {
    Device* d = device(h);
    PFN_vkVoidFunction next = d->gdpa(h, name);
    if (next) for (auto& k : deviceHooks) if (!strcmp(k.name, name)) return k.fn; // solo si el juego activó esa función
    return next;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance h, const char* name) {
    Instance* i = h ? inst(h) : nullptr;
    PFN_vkVoidFunction next = i ? i->gipa(h, name) : nullptr;
    if (next || !i) {
        for (auto& k : instanceHooks) if (!strcmp(k.name, name)) return k.fn;
        for (auto& k : deviceHooks) if (!strcmp(k.name, name)) return k.fn;
    }
    return next;
}

EXPORT VkResult vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = GetInstanceProcAddr; v->pfnGetDeviceProcAddr = GetDeviceProcAddr; v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}
