// Núcleo en Vulkan: las mismas pasadas de ../interpolator.h con el mismo fg.hlsl.
#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "Luma.h"
#include "Down.h"
#include "Search.h"
#include "Median.h"
#include "Cut.h"
#include "Hud.h"
#include "Layers.h"
#include "Conf.h"
#include "Render.h"
#include "Render2.h"
#include "Median16.h"
#include "Layers16.h"

#define FG_VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) return r_; } while (0)

#define FG_DEVICE_FNS(X) \
    X(DestroyDevice) X(GetDeviceQueue) X(QueueSubmit) X(QueueWaitIdle) X(DeviceWaitIdle) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory) \
    X(CreateBuffer) X(DestroyBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) X(MapMemory) X(UnmapMemory) \
    X(CreateImageView) X(DestroyImageView) X(CreateSampler) X(DestroySampler) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateComputePipelines) X(DestroyPipeline) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
    X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) \
    X(CmdPipelineBarrier) X(CmdCopyImage) X(CmdCopyImageToBuffer) X(CmdCopyBufferToImage) X(CmdUpdateBuffer) X(CmdClearColorImage) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdDispatch) \
    X(CreateFence) X(DestroyFence) X(WaitForFences) X(GetFenceStatus) X(ResetFences) X(CreateSemaphore) X(DestroySemaphore)

struct DevFns {
#define X(n) PFN_vk##n n = nullptr;
    FG_DEVICE_FNS(X)
#undef X
    void load(VkDevice d, PFN_vkGetDeviceProcAddr get) {
#define X(n) n = (PFN_vk##n)get(d, "vk" #n);
        FG_DEVICE_FNS(X)
#undef X
    }
};

inline uint32_t memoryType(const VkPhysicalDeviceMemoryProperties& mp, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits >> i & 1) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) if (bits >> i & 1) return i;
    return 0;
}

inline void barrier(const DevFns& f, VkCommandBuffer c) {
    VkMemoryBarrier b{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

inline void computeBarrier(const DevFns& f, VkCommandBuffer c, bool fromTransfer = false, bool toTransfer = false) {
    VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkAccessFlags srcAccess = VK_ACCESS_SHADER_WRITE_BIT;
    VkAccessFlags dstAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    if (fromTransfer) { srcStage |= VK_PIPELINE_STAGE_TRANSFER_BIT; srcAccess |= VK_ACCESS_TRANSFER_WRITE_BIT; }
    if (toTransfer)   { dstStage |= VK_PIPELINE_STAGE_TRANSFER_BIT; dstAccess |= VK_ACCESS_TRANSFER_READ_BIT; }
    VkMemoryBarrier b{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, srcAccess, dstAccess };
    f.CmdPipelineBarrier(c, srcStage, dstStage, 0, 1, &b, 0, nullptr, 0, nullptr);
}

inline void transition(const DevFns& f, VkCommandBuffer c, VkImage img, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                            from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    f.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

class Interpolator {
public:
    static constexpr int SLOTS = 3, MAXM = 7; // cuadros reales vivos a la vez; imágenes por cuadro real (hasta 6x + margen Smoother)

private:
    struct Tex { VkImage i = VK_NULL_HANDLE; VkImageView v = VK_NULL_HANDLE; uint32_t w = 0, h = 0; VkFormat f{}; };
    struct Level { Tex luma[SLOTS], flow[2], tmp[2]; }; // luma[cuadro], flow[sentido]
    struct Consts { float w, h, lw = 0, lh = 0, t = 0, scale = 1; uint32_t coarsest = 0; float opt = 0; };
    enum { LUMA, DOWN, SEARCH, MEDIAN, CUT, HUD, LAYERS, CONF, RENDER, RENDER2, SHADERS };
    struct Pass { int shader; VkDescriptorSet set; Consts c; bool wait; }; // wait: lee lo que escribió la pasada anterior

    const DevFns* f = nullptr;
    VkDevice dev = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkPipelineLayout pl = VK_NULL_HANDLE;
    VkPipeline pipe[SHADERS] = {};
    VkSampler smp = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDeviceSize allocated = 0;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    static constexpr VkDeviceSize CUT_STRIDE = 16;
    VkBuffer cutBuf = VK_NULL_HANDLE;
    VkDeviceMemory cutMem = VK_NULL_HANDLE;
    uint8_t* cutPtr = nullptr;
    int capacity = MAXM - 1, history = 0, lastHud = 0;

    static float halfToFloat(uint16_t h) {
        const uint32_t s = uint32_t(h & 0x8000u) << 16, e = (h >> 10) & 0x1Fu, m = h & 0x03FFu;
        if (e == 0) return m ? std::ldexp(float(m), -24) * (s ? -1.0f : 1.0f) : (s ? -0.0f : 0.0f);
        const uint32_t bits = s | ((e == 31 ? 0xFFu : e + 112u) << 23) | (m << 13);
        float out; std::memcpy(&out, &bits, 4); return out;
    }
    Tex color[SLOTS], out[SLOTS][MAXM - 1], hud[SLOTS], layers, conf;
    std::vector<Level> lv;
    std::vector<Tex*> all;
    std::vector<Pass> flow[SLOTS];
    Pass gen[SLOTS][MAXM - 1];
    Pass gen2[SLOTS][MAXM - 2];

    VkResult make(Tex& x, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags use, const std::vector<uint32_t>& shared = {}) {
        x.w = w; x.h = h; x.f = fmt;
        VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt; ci.extent = { w, h, 1 }; ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT; ci.usage = use;
        if (shared.size() > 1) { ci.sharingMode = VK_SHARING_MODE_CONCURRENT; ci.queueFamilyIndexCount = shared.size(); ci.pQueueFamilyIndices = shared.data(); }
        FG_VK(f->CreateImage(dev, &ci, nullptr, &x.i));
        all.push_back(&x);
        return VK_SUCCESS;
    }

    VkResult pass(Pass& p, int shader, Consts c, bool wait, Tex& o, std::initializer_list<Tex*> in, Tex* o2 = nullptr) {
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1, &dsl };
        p = { shader, VK_NULL_HANDLE, c, wait };
        FG_VK(f->AllocateDescriptorSets(dev, &ai, &p.set));
        VkDescriptorImageInfo ii[9]; VkWriteDescriptorSet w[9];
        for (uint32_t i = 0; i < 9; i++) {
            Tex* t = i == 7 ? &o : i == 8 ? (o2 ? o2 : &o) : (i < in.size() && in.begin()[i] ? in.begin()[i] : *in.begin()); // hueco: algo válido que el shader no lee
            ii[i] = { VK_NULL_HANDLE, t->v, VK_IMAGE_LAYOUT_GENERAL };
            w[i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, p.set, i >= 7 ? i + 2 : i + 1, 0, 1,
                     i >= 7 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &ii[i], nullptr, nullptr };
        }
        f->UpdateDescriptorSets(dev, 9, w, 0, nullptr);
        return VK_SUCCESS;
    }

    // Los dos sentidos no dependen uno del otro: van en paralelo.
    VkResult search(int cur, Level& l, Level* from, float scale) {
        int prev = (cur + SLOTS - 1) % SLOTS;
        Consts c{ (float)l.tmp[0].w, (float)l.tmp[0].h, (float)l.luma[0].w, (float)l.luma[0].h, 0, scale, !from, 0 };
        for (int d = 0; d < 2; d++) {
            Tex &a = l.luma[d ? cur : prev], &b = l.luma[d ? prev : cur];
            Consts cs = c; cs.t = (from && scale > 1) ? (d ? 1.0f : -1.0f) : 0.0f;
            flow[cur].emplace_back();
            FG_VK(pass(flow[cur].back(), SEARCH, cs, !d, l.tmp[d], { &a, &b, from ? &from->flow[d] : nullptr, &l.flow[1] }));
        }
        for (int d = 0; d < 2; d++) {
            flow[cur].emplace_back();
            FG_VK(pass(flow[cur].back(), MEDIAN, c, !d, l.flow[d], { &l.tmp[d], &l.tmp[d], &l.tmp[d] }));
        }
        return VK_SUCCESS;
    }

    void run(VkCommandBuffer c, const Pass& p) {
        if (p.wait) computeBarrier(*f, c, p.shader == LUMA, false);
        f->CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe[p.shader]);
        f->CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &p.set, 0, nullptr);
        f->CmdPushConstants(c, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof p.c, &p.c);
        f->CmdDispatch(c, ((uint32_t)p.c.w + 7) / 8, ((uint32_t)p.c.h + 7) / 8, 1);
    }

public:
    // fmt: formato UNORM o SFLOAT que se pueda muestrear con filtro y escribir como imagen de almacenamiento.
    // writers: familias de colas que copian los cuadros reales, si no es solo la que calcula.
    // hdr: 0 = SDR, 1 = HDR10, 2 = scRGB (HDR en fg.hlsl).
    // useFp16: usa variantes SPIR-V con OpCapability Float16 en los pases ALU pesados (requiere shaderFloat16).
    VkResult init(const DevFns& fns, VkDevice device, const VkPhysicalDeviceMemoryProperties& mp, VkFormat fmt, uint32_t w, uint32_t h, float flowScale,
                  const std::vector<uint32_t>& writers = {}, uint32_t hdr = 0, bool useFp16 = false, int outputs = MAXM - 1) {
        capacity = std::clamp(outputs, 0, MAXM - 1);
        f = &fns; dev = device;
        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f->CreateSampler(dev, &si, nullptr, &smp));

        VkDescriptorSetLayoutBinding b[10];
        for (uint32_t i = 0; i < 10; i++)
            b[i] = { i + 1, i < 7 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : i == 7 ? VK_DESCRIPTOR_TYPE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                     1, VK_SHADER_STAGE_COMPUTE_BIT, i == 7 ? &smp : nullptr };
        VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 10, b };
        FG_VK(f->CreateDescriptorSetLayout(dev, &li, nullptr, &dsl));
        VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Consts) };
        VkPipelineLayoutCreateInfo pi{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pr };
        FG_VK(f->CreatePipelineLayout(dev, &pi, nullptr, &pl));
        const struct { const uint32_t* p; size_t n; const uint32_t* p16; size_t n16; const char* e; } code[SHADERS] = {
            { spvLuma, sizeof spvLuma, nullptr, 0, "Luma" },
            { spvDown, sizeof spvDown, nullptr, 0, "Down" },
            { spvSearch, sizeof spvSearch, nullptr, 0, "Search" },
            { spvMedian, sizeof spvMedian, spvMedian16, sizeof spvMedian16, "Median" },
            { spvCut, sizeof spvCut, nullptr, 0, "Cut" },
            { spvHud, sizeof spvHud, nullptr, 0, "Hud" },
            { spvLayers, sizeof spvLayers, spvLayers16, sizeof spvLayers16, "Layers" },
            { spvConf, sizeof spvConf, nullptr, 0, "Conf" },
            { spvRender, sizeof spvRender, nullptr, 0, "Render" },
            { spvRender2, sizeof spvRender2, nullptr, 0, "Render2" } };
        const VkSpecializationMapEntry se{ 0, 0, sizeof hdr }; const VkSpecializationInfo spec{ 1, &se, sizeof hdr, &hdr };
        auto buildPipe = [&](const uint32_t* words, size_t bytes, const char* entry, VkPipeline& outPipe) -> VkResult {
            VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, bytes, words };
            VkShaderModule m = VK_NULL_HANDLE;
            FG_VK(f->CreateShaderModule(dev, &mi, nullptr, &m));
            VkComputePipelineCreateInfo ci{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            ci.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, entry, &spec };
            ci.layout = pl;
            VkResult r = f->CreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, nullptr, &outPipe);
            f->DestroyShaderModule(dev, m, nullptr);
            return r;
        };
        for (int i = 0; i < SHADERS; i++) {
            VkResult r = VK_ERROR_FEATURE_NOT_PRESENT;
            if (useFp16 && code[i].p16) r = buildPipe(code[i].p16, code[i].n16, code[i].e, pipe[i]);
            if (r != VK_SUCCESS) FG_VK(buildPipe(code[i].p, code[i].n, code[i].e, pipe[i]));
        }

        const VkImageUsageFlags rw = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
        const VkImageUsageFlags cp = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        for (int s = 0; s < SLOTS; s++) {
            FG_VK(make(color[s], w, h, fmt, VK_IMAGE_USAGE_SAMPLED_BIT | cp, writers));
            for (int k = 0; k < capacity; k++) FG_VK(make(out[s][k], w, h, fmt, rw | cp));
        }
        for (int s = 0; s < SLOTS; s++) FG_VK(make(hud[s], w, h, VK_FORMAT_R16_SFLOAT, rw | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
        uint32_t lw = std::max(16u, (uint32_t)(w * flowScale)), lh = std::max(16u, (uint32_t)(h * flowScale));
        FG_VK(make(layers, (lw + 7) / 8, (lh + 7) / 8, VK_FORMAT_R16G16B16A16_SFLOAT, rw));
        FG_VK(make(conf, (lw + 1) / 2, (lh + 1) / 2, VK_FORMAT_R8G8B8A8_UNORM, rw));
        std::vector<VkExtent2D> dim;
        do { dim.push_back({ lw, lh }); lw = (lw + 1) / 2; lh = (lh + 1) / 2; } while (std::min(lw, lh) >= 16);
        lv.resize(dim.size()); // antes de make(): `all` guarda punteros
        for (size_t i = 0; i < lv.size(); i++) {
            for (auto& x : lv[i].luma) FG_VK(make(x, dim[i].width, dim[i].height, VK_FORMAT_R16_SFLOAT, rw));
            for (int d = 0; d < 2; d++) {
                const VkImageUsageFlags flowUse = rw | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (i == 0 && d == 0 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
                FG_VK(make(lv[i].flow[d], (dim[i].width + 3) / 4, (dim[i].height + 3) / 4, VK_FORMAT_R16G16_SFLOAT, flowUse));
                FG_VK(make(lv[i].tmp[d], (dim[i].width + 3) / 4, (dim[i].height + 3) / 4, VK_FORMAT_R16G16_SFLOAT, rw | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
            }
        }

        // Una sola reserva de memoria para todo
        uint32_t bits = ~0u; VkDeviceSize total = 0; std::vector<VkDeviceSize> at;
        for (Tex* x : all) {
            VkMemoryRequirements r; f->GetImageMemoryRequirements(dev, x->i, &r);
            total = (total + r.alignment - 1) / r.alignment * r.alignment;
            at.push_back(total); total += r.size; bits &= r.memoryTypeBits;
        }
        if (!bits) return VK_ERROR_FEATURE_NOT_PRESENT;
        VkMemoryAllocateInfo mi{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, total, memoryType(mp, bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        FG_VK(f->AllocateMemory(dev, &mi, nullptr, &mem));
        allocated = total;
        for (size_t i = 0; i < all.size(); i++) {
            FG_VK(f->BindImageMemory(dev, all[i]->i, mem, at[i]));
            VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, all[i]->i, VK_IMAGE_VIEW_TYPE_2D, all[i]->f, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
            FG_VK(f->CreateImageView(dev, &vi, nullptr, &all[i]->v));
        }

        // Buffer HOST_VISIBLE|HOST_COHERENT de SLOTS * 16 B para leer el texel (0,0) de Cut sin stalls tras el fence.
        VkBufferCreateInfo cbi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, SLOTS * CUT_STRIDE, VK_BUFFER_USAGE_TRANSFER_DST_BIT };
        FG_VK(f->CreateBuffer(dev, &cbi, nullptr, &cutBuf));
        VkMemoryRequirements cbr{}; f->GetBufferMemoryRequirements(dev, cutBuf, &cbr);
        VkMemoryAllocateInfo cmi{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, cbr.size,
                                  memoryType(mp, cbr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
        FG_VK(f->AllocateMemory(dev, &cmi, nullptr, &cutMem));
        FG_VK(f->BindBufferMemory(dev, cutBuf, cutMem, 0));
        FG_VK(f->MapMemory(dev, cutMem, 0, VK_WHOLE_SIZE, 0, (void**)&cutPtr));
        if (cutPtr) std::memset(cutPtr, 0, SLOTS * CUT_STRIDE);

        const uint32_t gen2Count = capacity > 1 ? (uint32_t)(capacity - 1) : 0;
        const uint32_t sets = SLOTS * ((uint32_t)lv.size() * 5 + 12 + capacity + gen2Count);
        VkDescriptorPoolSize ps[] = { { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, sets * 7 }, { VK_DESCRIPTOR_TYPE_SAMPLER, sets }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets * 2 } };
        VkDescriptorPoolCreateInfo di{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, sets, 3, ps };
        FG_VK(f->CreateDescriptorPool(dev, &di, nullptr, &pool));
        for (int s = 0; s < SLOTS; s++) {
            for (size_t i = 0; i < lv.size(); i++) {
                Tex& o = lv[i].luma[s];
                flow[s].emplace_back();
                FG_VK(pass(flow[s].back(), i ? DOWN : LUMA, { (float)o.w, (float)o.h }, true, o, { i ? &lv[i - 1].luma[s] : &color[s] }));
            }
            for (size_t i = lv.size(); i--;) {
                FG_VK(search(s, lv[i], i + 1 == lv.size() ? nullptr : &lv[i + 1], 2));
                if (i == 1) FG_VK(search(s, lv[1], &lv[1], 1)); // repasar aquí cuesta la cuarta parte y el nivel 0 parte de un movimiento mejor
            }
            FG_VK(search(s, lv[0], &lv[0], 1)); // segunda vuelta: los vecinos corrigen los bordes
            size_t g = 0; while (g + 1 < lv.size() && lv[g + 1].luma[0].h >= 32) g++; // el nivel más parecido a la rejilla de 64x36
            flow[s].emplace_back();
            FG_VK(pass(flow[s].back(), CUT, { 1, 1 }, true, lv[0].flow[0], { &lv[g].luma[(s + SLOTS - 1) % SLOTS], &lv[g].luma[s], &lv[g].luma[(s + SLOTS - 2) % SLOTS] }));
            const Consts full{ (float)w, (float)h, (float)lv[0].luma[0].w, (float)lv[0].luma[0].h };
            Tex* prev = &color[(s + SLOTS - 1) % SLOTS];
            Tex* hudPrev = &hud[(s + SLOTS - 1) % SLOTS];
            flow[s].emplace_back();
            FG_VK(pass(flow[s].back(), HUD, full, true, hud[s], { prev, &color[s], &lv[0].flow[0], &lv[0].flow[1], hudPrev, &color[(s + SLOTS - 2) % SLOTS] }));
            flow[s].emplace_back();
            FG_VK(pass(flow[s].back(), LAYERS, { (float)layers.w, (float)layers.h, full.lw, full.lh }, false, layers, { &lv[0].luma[(s + SLOTS - 1) % SLOTS], &lv[0].luma[s], &lv[0].flow[0], &lv[0].flow[1] }));
            flow[s].emplace_back();
            FG_VK(pass(flow[s].back(), CONF, { (float)conf.w, (float)conf.h, full.lw, full.lh }, true, conf, { &lv[0].luma[(s + SLOTS - 1) % SLOTS], &lv[0].luma[s], &lv[0].flow[0], &lv[0].flow[1], &hud[s], &layers }));
            for (int k = 0; k < capacity; k++)
                FG_VK(pass(gen[s][k], RENDER, full, false, out[s][k], { prev, &color[s], &lv[0].flow[0], &lv[0].flow[1], &hud[s], &layers, &conf }));
            for (int k = 0; k + 1 < capacity; k++)
                FG_VK(pass(gen2[s][k], RENDER2, full, false, out[s][k], { prev, &color[s], &lv[0].flow[0], &lv[0].flow[1], &hud[s], &layers, &conf }, &out[s][k + 1]));
        }
        return VK_SUCCESS;
    }

    // Una vez, antes de nada: todo se queda en GENERAL.
    void prepare(VkCommandBuffer c) {
        for (Tex* x : all) transition(*f, c, x->i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        const VkClearColorValue z{}; const VkImageSubresourceRange r{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        for (int s = 0; s < SLOTS; s++) f->CmdClearColorImage(c, hud[s].i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        for (auto& l : lv) for (int d = 0; d < 2; d++) f->CmdClearColorImage(c, l.flow[d].i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        if (cutPtr) std::memset(cutPtr, 0, SLOTS * CUT_STRIDE);
    }

    // Fase 1: prepara luminancia y, si needFlow, calcula flujo óptico, corte, HUD y capas.
    void recordFlow(VkCommandBuffer c, int s, bool needFlow, bool perf, float hud) {
        const size_t l = lv.size(), fine = 5 * l + (l > 1 ? 4 : 0); // las 4 son la segunda vuelta del nivel 1
        for (size_t i = 0; i < (needFlow ? flow[s].size() : l); i++) {
            if (perf && i >= fine && i < fine + 4) continue; // sin segunda vuelta en el nivel 0
            Pass p = flow[s][i];
            p.c.opt = p.shader == HUD ? hud : perf;
            if (p.shader == HUD) p.c.t = history >= 2 ? 1.f : 0.f;
            run(c, p);
        }
        if (needFlow) lastHud = s;
        history = needFlow ? std::min(history + 1, 2) : 1;
        computeBarrier(*f, c, true, true); // el cuadro real se copia a pantalla sin más barrera
        if (needFlow && cutBuf && !lv.empty()) {
            VkBufferImageCopy reg{};
            reg.bufferOffset = VkDeviceSize(s % SLOTS) * CUT_STRIDE;
            reg.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            reg.imageOffset = { 0, 0, 0 };
            reg.imageExtent = { 1, 1, 1 };
            f->CmdCopyImageToBuffer(c, lv[0].flow[0].i, VK_IMAGE_LAYOUT_GENERAL, cutBuf, 1, &reg);
            VkMemoryBarrier hb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
            f->CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, nullptr, 0, nullptr);
        }
    }

    // Fase 2: genera count cuadros a partir del índice first (0..MAXM-2) en los instantes t[0..count-1].
    // t en (0,1): interpolación; t = 1: cuadro real; t > 1: extrapolación hacia adelante.
    // Seguro en un command buffer separado para first > 0 (tras semáforo/barrera desde recordFlow).
    void recordGen(VkCommandBuffer c, int s, int first, int count, const float* t, bool perf) {
        const int cap = std::clamp(capacity, 0, MAXM - 1);
        if (count <= 0 || first < 0 || first >= cap) return;
        const uint32_t n = (uint32_t)std::min(count, cap - first);
        for (uint32_t i = 0; i < n; ) {
            const uint32_t idx = (uint32_t)first + i;
            if (n >= 2 && i + 1 < n && idx < (uint32_t)(MAXM - 2) && t[i] < 1.0f && t[i + 1] < 1.0f) {
                Pass p = gen2[s][idx]; p.c.t = t[i]; p.c.scale = t[i + 1]; p.c.opt = perf; run(c, p);
                i += 2;
            } else {
                Pass p = gen[s][idx]; p.c.t = t[i]; p.c.opt = perf; run(c, p);
                i += 1;
            }
        }
        computeBarrier(*f, c, true, true);
    }

    // El color del hueco s ya está copiado. Calcula el flujo contra el hueco anterior y genera n cuadros, en t[i] (0 = el anterior, 1 = este, >1 = extrapolación).
    // Con n = 0 solo prepara la luminancia que necesitará el cuadro siguiente.
    // perf: más barato, algo peor. hud: protección del HUD, 1 = normal.
    void record(VkCommandBuffer c, int s, int n, const float* t, bool perf, float hud) {
        recordFlow(c, s, n > 0, perf, hud);
        if (n > 0) recordGen(c, s, 0, n, t, perf);
    }
    // M-1 cuadros; step: qué parte del cuadro real separa dos imágenes en pantalla.
    void record(VkCommandBuffer c, int s, int M, bool perf, float hud, double step = 0) {
        if (step <= 0) step = 1.0 / M;
        float t[MAXM]; for (int k = 1; k < M; k++) t[k - 1] = float(1 - (M - k) * step);
        record(c, s, M - 1, t, perf, hud);
    }

    VkImage real(int s) const { return color[s].i; }
    VkDeviceSize bytes() const { return allocated; }
    int outputs() const { return capacity; }
    VkImage generated(int s, int k) const { return out[s][k - 1].i; } // k = 1 … M-1
    VkImage flowFwd() const { return lv.empty() ? VK_NULL_HANDLE : lv[0].flow[0].i; }
    VkImage flowBwd() const { return lv.empty() ? VK_NULL_HANDLE : lv[0].flow[1].i; }
    VkImage hudMask() const { return hud[lastHud].i; }
    uint32_t lumaW() const { return lv.empty() ? 0 : lv[0].luma[0].w; }
    uint32_t lumaH() const { return lv.empty() ? 0 : lv[0].luma[0].h; }

    // Señal de Cut del slot s (solo leer tras esperar el fence del slot: cero stalls):
    // 0 = normal, 1 = corte de escena, 2 = escena estática, 3 = cuadro duplicado exacto.
    int cutSignal(int s) const {
        if (!cutPtr || s < 0 || s >= SLOTS) return 0;
        uint16_t raw[2]{};
        std::memcpy(raw, cutPtr + size_t(s) * CUT_STRIDE, sizeof raw);
        const float x = halfToFloat(raw[0]);
        const float y = halfToFloat(raw[1]);
        if (!(x >= 59400.0f)) return 0;
        if (y < 0.5f) return 1;
        if (y < 1.5f) return 2;
        return 3;
    }

    ~Interpolator() {
        if (!dev) return;
        if (cutPtr && cutMem) f->UnmapMemory(dev, cutMem);
        if (cutBuf) f->DestroyBuffer(dev, cutBuf, nullptr);
        if (cutMem) f->FreeMemory(dev, cutMem, nullptr);
        for (Tex* x : all) { f->DestroyImageView(dev, x->v, nullptr); f->DestroyImage(dev, x->i, nullptr); }
        f->FreeMemory(dev, mem, nullptr);
        f->DestroyDescriptorPool(dev, pool, nullptr);
        for (auto p : pipe) f->DestroyPipeline(dev, p, nullptr);
        f->DestroyPipelineLayout(dev, pl, nullptr);
        f->DestroyDescriptorSetLayout(dev, dsl, nullptr);
        f->DestroySampler(dev, smp, nullptr);
    }
};
