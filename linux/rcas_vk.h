#pragma once
#include "interpolator_vk.h"
#include "Rcas.h"
#include <cmath>
#include <map>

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
