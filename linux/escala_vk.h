// Escaladores 100% MIT para Linux (Vulkan):
//   1 = Rápido:  FSR 1 (EASU + RCAS)
//   2 = Calidad: FGNet v2 (CNN propia FP16, 4 pases, 5.380 params + Catmull-Rom 5-tap + Lanczos2 no-2x + RCAS)
//   3 = Máximo:  FGHíbrido (FGNet v2 en cuadros reales + FGTemp temporal-espacial con flujo óptico/HUD de Interpolator;
//                cuadros interpolados usan FGNet v2 sin contaminar el historial temporal)
//   4 = Entero:  resuelto en fuera.cpp vía vkCmdBlitImage(VK_FILTER_NEAREST) con 0 pases de shader extra (pixel art)
//   5 = Anime:   Escalador 2D/cel-shading (bilateral guiado por bordes + Sobel + Catmull-Rom 5-tap + refinamiento de trazos + RCAS opcional)
#pragma once
#include "interpolator_vk.h"
#include "Easu.h"
#include "Rcas.h"
#include "anime_prep.h"
#include "anime_up.h"
#include "fgnet_p1_fp32.h"
#include "fgnet_p1_fp16.h"
#include "fgnet_p2_fp32.h"
#include "fgnet_p2_fp16.h"
#include "fgnet_p3_fp32.h"
#include "fgnet_p3_fp16.h"
#include "fgnet_p4_2x_fp32.h"
#include "fgnet_p4_2x_fp16.h"
#include "fgnet_p4_y2x_fp32.h"
#include "fgnet_p4_y2x_fp16.h"
#include "fgnet_down_h.h"
#include "fgnet_down_v.h"
#include "fgnet_rcas.h"
#include "fgtemp_spatial_fp32.h"
#include "fgtemp_spatial_fp16.h"
#include "fgtemp_accum_fp32.h"
#include "fgtemp_accum_fp16.h"
#include "fgtemp_rcas_fp32.h"
#include "fgtemp_rcas_fp16.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

class EscalaFsr1 {
    static constexpr uint32_t PASSES = 2, SOURCES = Interpolator::SLOTS * Interpolator::MAXM;
    struct Pass { const uint32_t* code; size_t size; int in; uint32_t gx, gy; };
    struct Tex { VkImage i = VK_NULL_HANDLE; VkDeviceMemory m = VK_NULL_HANDLE; VkImageView v = VK_NULL_HANDLE; };
    const DevFns* f_ = nullptr; VkDevice dev_ = VK_NULL_HANDLE; VkFormat fmt_{}; float tam_[4]{};
    Pass pass_[PASSES]{}; Tex out_[PASSES]{}; VkPipeline pipe_[PASSES]{};
    VkDescriptorSetLayout sl_ = VK_NULL_HANDLE; VkPipelineLayout pl_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE; VkSampler smp_ = VK_NULL_HANDLE;
    std::map<VkImage, std::pair<VkImageView, std::vector<VkDescriptorSet>>> sets_;

    VkResult viewOf(VkImage img, VkFormat fm, VkImageView* v) {
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img, VK_IMAGE_VIEW_TYPE_2D, fm, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        return f_->CreateImageView(dev_, &vi, nullptr, v);
    }

    VkResult setsFor(VkImage src, std::vector<VkDescriptorSet>& ds) {
        VkImageView sv = VK_NULL_HANDLE;
        FG_VK(viewOf(src, fmt_, &sv));
        std::vector<VkDescriptorSetLayout> ls(PASSES, sl_);
        ds.resize(PASSES);
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, PASSES, ls.data() };
        FG_VK(f_->AllocateDescriptorSets(dev_, &ai, ds.data()));
        for (uint32_t p = 0; p < PASSES; p++) {
            VkDescriptorImageInfo ii[2] = {
                { VK_NULL_HANDLE, out_[p].v, VK_IMAGE_LAYOUT_GENERAL },
                { smp_, pass_[p].in < 0 ? sv : out_[pass_[p].in].v, VK_IMAGE_LAYOUT_GENERAL }
            };
            VkWriteDescriptorSet w[2] = {
                { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds[p], 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[0], nullptr, nullptr },
                { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds[p], 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[1], nullptr, nullptr }
            };
            f_->UpdateDescriptorSets(dev_, 2, w, 0, nullptr);
        }
        sets_[src] = { sv, ds };
        return VK_SUCCESS;
    }

public:
    ~EscalaFsr1() { destroy(); }

    VkResult init(const DevFns& fns, VkDevice d, const VkPhysicalDeviceMemoryProperties& mp, VkFormat format,
                  uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, uint32_t hdr) {
        destroy();
        f_ = &fns; dev_ = d; fmt_ = format;
        tam_[0] = float(w); tam_[1] = float(h); tam_[2] = float(ow); tam_[3] = float(oh);
        pass_[0] = { spvEasu, sizeof spvEasu, -1, ow, oh };
        pass_[1] = { spvRcas, sizeof spvRcas,  0, ow, oh };

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f_->CreateSampler(dev_, &si, nullptr, &smp_));

        VkDescriptorSetLayoutBinding b[2] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
        };
        VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, b };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &li, nullptr, &sl_));
        VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof tam_ };
        VkPipelineLayoutCreateInfo pi{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &sl_, 1, &pr };
        FG_VK(f_->CreatePipelineLayout(dev_, &pi, nullptr, &pl_));
        const uint32_t n = SOURCES * PASSES;
        VkDescriptorPoolSize ps[] = { { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, n }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, n } };
        VkDescriptorPoolCreateInfo di{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, n, 2, ps };
        FG_VK(f_->CreateDescriptorPool(dev_, &di, nullptr, &pool_));
        const VkSpecializationMapEntry se{ 0, 0, sizeof hdr };
        const VkSpecializationInfo spec{ 1, &se, sizeof hdr, &hdr };

        for (uint32_t i = 0; i < PASSES; i++) {
            Tex& o = out_[i];
            VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            ci.imageType = VK_IMAGE_TYPE_2D; ci.format = fmt_; ci.extent = { ow, oh, 1 };
            ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            FG_VK(f_->CreateImage(dev_, &ci, nullptr, &o.i));
            VkMemoryRequirements r; f_->GetImageMemoryRequirements(dev_, o.i, &r);
            VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memoryType(mp, r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
            FG_VK(f_->AllocateMemory(dev_, &ai, nullptr, &o.m));
            FG_VK(f_->BindImageMemory(dev_, o.i, o.m, 0));
            FG_VK(viewOf(o.i, fmt_, &o.v));
            VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, pass_[i].size, pass_[i].code };
            VkShaderModule m = VK_NULL_HANDLE; FG_VK(f_->CreateShaderModule(dev_, &mi, nullptr, &m));
            VkComputePipelineCreateInfo pc{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            pc.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", &spec };
            pc.layout = pl_;
            VkResult e = f_->CreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &pc, nullptr, &pipe_[i]);
            f_->DestroyShaderModule(dev_, m, nullptr);
            FG_VK(e);
        }
        return VK_SUCCESS;
    }

    void prepare(VkCommandBuffer c) {
        for (uint32_t i = 0; i < PASSES; i++) transition(*f_, c, out_[i].i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    }

    VkResult record(VkCommandBuffer c, VkImage src, VkImage* result, float sharpen) {
        auto it = sets_.find(src);
        std::vector<VkDescriptorSet> ds;
        if (it == sets_.end()) FG_VK(setsFor(src, ds));
        else ds = it->second.second;
        barrier(*f_, c);
        f_->CmdPushConstants(c, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof tam_, tam_);
        const uint32_t passes = sharpen > 0.01f ? PASSES : 1u;
        for (uint32_t i = 0; i < passes; i++) {
            if (pass_[i].code == spvRcas) {
                const float pc[] = { -1.0f, -std::log2(sharpen), tam_[2], tam_[3] };
                f_->CmdPushConstants(c, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
            }
            f_->CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe_[i]);
            f_->CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &ds[i], 0, nullptr);
            f_->CmdDispatch(c, (pass_[i].gx + 7) / 8, (pass_[i].gy + 7) / 8, 1);
            barrier(*f_, c);
        }
        *result = out_[passes - 1].i;
        return VK_SUCCESS;
    }

    void destroy() {
        if (!dev_ || !f_) return;
        for (auto& kv : sets_) if (kv.second.first) f_->DestroyImageView(dev_, kv.second.first, nullptr);
        sets_.clear();
        for (uint32_t i = 0; i < PASSES; i++) {
            if (pipe_[i]) { f_->DestroyPipeline(dev_, pipe_[i], nullptr); pipe_[i] = VK_NULL_HANDLE; }
            if (out_[i].v) f_->DestroyImageView(dev_, out_[i].v, nullptr);
            if (out_[i].i) f_->DestroyImage(dev_, out_[i].i, nullptr);
            if (out_[i].m) f_->FreeMemory(dev_, out_[i].m, nullptr);
            out_[i] = {};
        }
        if (pool_) { f_->DestroyDescriptorPool(dev_, pool_, nullptr); pool_ = VK_NULL_HANDLE; }
        if (pl_) { f_->DestroyPipelineLayout(dev_, pl_, nullptr); pl_ = VK_NULL_HANDLE; }
        if (sl_) { f_->DestroyDescriptorSetLayout(dev_, sl_, nullptr); sl_ = VK_NULL_HANDLE; }
        if (smp_) { f_->DestroySampler(dev_, smp_, nullptr); smp_ = VK_NULL_HANDLE; }
        dev_ = VK_NULL_HANDLE; f_ = nullptr;
    }
};

class EscalaFGNet {
    static constexpr uint32_t MAX_SOURCES = Interpolator::SLOTS * Interpolator::MAXM + 4;
    static constexpr uint32_t NUM_FEATURE_TEX = 4;
    struct Tex { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };
    struct PushConsts { uint32_t inW, inH, outW, outH; float sharp, pad0; };
    struct SrcSets { VkImageView srcView = VK_NULL_HANDLE; VkDescriptorSet p1 = VK_NULL_HANDLE, p4 = VK_NULL_HANDLE, downV = VK_NULL_HANDLE; };

    const DevFns* f_ = nullptr; VkDevice dev_ = VK_NULL_HANDLE; VkFormat fmt_{};
    uint32_t inW_ = 0, inH_ = 0, outW_ = 0, outH_ = 0, hdr_ = 0;
    bool fp16_ = false, exact2x_ = false, hasSharpTex_ = true;
    VkSampler smp_ = VK_NULL_HANDLE; VkDescriptorSetLayout dsl_ = VK_NULL_HANDLE;
    VkPipelineLayout pl_ = VK_NULL_HANDLE; VkDescriptorPool pool_ = VK_NULL_HANDLE;
    Tex featA_[NUM_FEATURE_TEX]{}, featB_[NUM_FEATURE_TEX]{}, y2x_{}, lumH_{}, outBase_{}, outSharp_{};
    VkPipeline pipeP1_ = VK_NULL_HANDLE, pipeP2_ = VK_NULL_HANDLE, pipeP3_ = VK_NULL_HANDLE, pipeP4_ = VK_NULL_HANDLE;
    VkPipeline pipeDownH_ = VK_NULL_HANDLE, pipeDownV_ = VK_NULL_HANDLE, pipeRcas_ = VK_NULL_HANDLE;
    VkDescriptorSet dsP2_ = VK_NULL_HANDLE, dsP3_ = VK_NULL_HANDLE, dsDownH_ = VK_NULL_HANDLE, dsRcas_ = VK_NULL_HANDLE;
    std::map<VkImage, SrcSets> srcSets_;

    VkResult createView(VkImage img, VkFormat fm, VkImageView* out) {
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img, VK_IMAGE_VIEW_TYPE_2D, fm, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        return f_->CreateImageView(dev_, &vi, nullptr, out);
    }
    VkResult createTex(Tex& t, const VkPhysicalDeviceMemoryProperties& mp, uint32_t w, uint32_t h, VkFormat fm, VkImageUsageFlags extra = 0) {
        VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, fm, { w, h, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT,
                              VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | extra };
        FG_VK(f_->CreateImage(dev_, &ci, nullptr, &t.img));
        VkMemoryRequirements mr; f_->GetImageMemoryRequirements(dev_, t.img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, memoryType(mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        FG_VK(f_->AllocateMemory(dev_, &ai, nullptr, &t.mem));
        FG_VK(f_->BindImageMemory(dev_, t.img, t.mem, 0));
        return createView(t.img, fm, &t.view);
    }
    void destroyTex(Tex& t) {
        if (t.view) f_->DestroyImageView(dev_, t.view, nullptr);
        if (t.img) f_->DestroyImage(dev_, t.img, nullptr);
        if (t.mem) f_->FreeMemory(dev_, t.mem, nullptr);
        t = {};
    }
    VkResult createPipeline(const uint32_t* code, size_t sizeBytes, bool useHdrSpec, VkPipeline* outPipe) {
        VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeBytes, code };
        VkShaderModule mod = VK_NULL_HANDLE; FG_VK(f_->CreateShaderModule(dev_, &mi, nullptr, &mod));
        const VkSpecializationMapEntry se{ 0, 0, sizeof(hdr_) };
        const VkSpecializationInfo spec{ 1, &se, sizeof(hdr_), &hdr_ };
        VkComputePipelineCreateInfo pc{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        pc.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", useHdrSpec ? &spec : nullptr };
        pc.layout = pl_;
        VkResult r = f_->CreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &pc, nullptr, outPipe);
        f_->DestroyShaderModule(dev_, mod, nullptr);
        return r;
    }
    VkResult allocSet(VkDescriptorSet* out) {
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dsl_ };
        return f_->AllocateDescriptorSets(dev_, &ai, out);
    }
    void writeSet(VkDescriptorSet ds, const VkImageView storage[4], const VkImageView sampled[5]) {
        VkDescriptorImageInfo ii[9]; VkWriteDescriptorSet w[9]; uint32_t n = 0;
        for (uint32_t i = 0; i < 4; i++) if (storage[i]) {
            ii[n] = { VK_NULL_HANDLE, storage[i], VK_IMAGE_LAYOUT_GENERAL };
            w[n] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, i, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[n], nullptr, nullptr };
            n++;
        }
        for (uint32_t i = 0; i < 5; i++) if (sampled[i]) {
            ii[n] = { smp_, sampled[i], VK_IMAGE_LAYOUT_GENERAL };
            w[n] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 4 + i, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[n], nullptr, nullptr };
            n++;
        }
        if (n) f_->UpdateDescriptorSets(dev_, n, w, 0, nullptr);
    }
    VkResult getOrCreateSrcSets(VkImage src, SrcSets** outPtr) {
        auto it = srcSets_.find(src);
        if (it != srcSets_.end()) { *outPtr = &it->second; return VK_SUCCESS; }
        SrcSets s{};
        FG_VK(createView(src, fmt_, &s.srcView));
        FG_VK(allocSet(&s.p1)); FG_VK(allocSet(&s.p4));
        if (!exact2x_) FG_VK(allocSet(&s.downV));
        VkImageView st1[4] = { featA_[0].view, featA_[1].view, featA_[2].view, featA_[3].view };
        VkImageView sm1[5] = { s.srcView };
        writeSet(s.p1, st1, sm1);
        VkImageView st4[4] = { exact2x_ ? outBase_.view : y2x_.view };
        VkImageView sm4[5] = { featA_[0].view, featA_[1].view, featA_[2].view, featA_[3].view, s.srcView };
        writeSet(s.p4, st4, sm4);
        if (!exact2x_) {
            VkImageView stV[4] = { outBase_.view };
            VkImageView smV[5] = { lumH_.view, s.srcView };
            writeSet(s.downV, stV, smV);
        }
        *outPtr = &srcSets_.emplace(src, s).first->second;
        return VK_SUCCESS;
    }

public:
    ~EscalaFGNet() { destroy(); }

    VkResult init(const DevFns& fns, VkDevice dev, const VkPhysicalDeviceMemoryProperties& mp, VkFormat fmt,
                  uint32_t inW, uint32_t inH, uint32_t outW, uint32_t outH, uint32_t hdr, bool hasFp16, bool withSharpTex) {
        destroy();
        f_ = &fns; dev_ = dev; fmt_ = fmt; inW_ = inW; inH_ = inH; outW_ = outW; outH_ = outH; hdr_ = hdr;
        fp16_ = hasFp16; exact2x_ = (outW == inW * 2u && outH == inH * 2u); hasSharpTex_ = withSharpTex;

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f_->CreateSampler(dev_, &si, nullptr, &smp_));

        VkDescriptorSetLayoutBinding bindings[9];
        for (uint32_t i = 0; i < 4; i++) bindings[i] = { i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        for (uint32_t i = 0; i < 5; i++) bindings[4 + i] = { 4 + i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo dli{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 9, bindings };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &dli, nullptr, &dsl_));
        VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PushConsts) };
        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl_, 1, &pr };
        FG_VK(f_->CreatePipelineLayout(dev_, &pli, nullptr, &pl_));
        const uint32_t maxSets = 4 + MAX_SOURCES * 3;
        VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, maxSets * 4 }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets * 5 } };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, maxSets, 2, ps };
        FG_VK(f_->CreateDescriptorPool(dev_, &dpi, nullptr, &pool_));

        for (uint32_t i = 0; i < NUM_FEATURE_TEX; i++) {
            FG_VK(createTex(featA_[i], mp, inW_, inH_, VK_FORMAT_R16G16B16A16_SFLOAT));
            FG_VK(createTex(featB_[i], mp, inW_, inH_, VK_FORMAT_R16G16B16A16_SFLOAT));
        }
        if (!exact2x_) {
            FG_VK(createTex(y2x_, mp, inW_ * 2u, inH_ * 2u, VK_FORMAT_R16_SFLOAT));
            FG_VK(createTex(lumH_, mp, outW_, inH_ * 2u, VK_FORMAT_R16_SFLOAT));
        }
        FG_VK(createTex(outBase_, mp, outW_, outH_, fmt_, VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        if (hasSharpTex_) FG_VK(createTex(outSharp_, mp, outW_, outH_, fmt_, VK_IMAGE_USAGE_TRANSFER_SRC_BIT));

        auto build = [&](const uint32_t* w32, size_t s32, const uint32_t* w16, size_t s16, bool usesHdr, VkPipeline* outP) -> VkResult {
            if (fp16_ && w16 && createPipeline(w16, s16, usesHdr, outP) == VK_SUCCESS) return VK_SUCCESS;
            return createPipeline(w32, s32, usesHdr, outP);
        };
        FG_VK(build(spv_fgnet_p1_fp32, sizeof spv_fgnet_p1_fp32, spv_fgnet_p1_fp16, sizeof spv_fgnet_p1_fp16, true, &pipeP1_));
        FG_VK(build(spv_fgnet_p2_fp32, sizeof spv_fgnet_p2_fp32, spv_fgnet_p2_fp16, sizeof spv_fgnet_p2_fp16, false, &pipeP2_));
        FG_VK(build(spv_fgnet_p3_fp32, sizeof spv_fgnet_p3_fp32, spv_fgnet_p3_fp16, sizeof spv_fgnet_p3_fp16, false, &pipeP3_));
        if (exact2x_) FG_VK(build(spv_fgnet_p4_2x_fp32, sizeof spv_fgnet_p4_2x_fp32, spv_fgnet_p4_2x_fp16, sizeof spv_fgnet_p4_2x_fp16, true, &pipeP4_));
        else {
            FG_VK(build(spv_fgnet_p4_y2x_fp32, sizeof spv_fgnet_p4_y2x_fp32, spv_fgnet_p4_y2x_fp16, sizeof spv_fgnet_p4_y2x_fp16, true, &pipeP4_));
            FG_VK(createPipeline(spv_fgnet_down_h_fp32, sizeof spv_fgnet_down_h_fp32, false, &pipeDownH_));
            FG_VK(createPipeline(spv_fgnet_down_v_fp32, sizeof spv_fgnet_down_v_fp32, true, &pipeDownV_));
        }
        if (hasSharpTex_) FG_VK(createPipeline(spv_fgnet_rcas_fp32, sizeof spv_fgnet_rcas_fp32, true, &pipeRcas_));

        FG_VK(allocSet(&dsP2_)); FG_VK(allocSet(&dsP3_));
        VkImageView vA[4] = { featA_[0].view, featA_[1].view, featA_[2].view, featA_[3].view };
        VkImageView vB[4] = { featB_[0].view, featB_[1].view, featB_[2].view, featB_[3].view };
        VkImageView smA[5] = { vA[0], vA[1], vA[2], vA[3] };
        VkImageView smB[5] = { vB[0], vB[1], vB[2], vB[3] };
        writeSet(dsP2_, vB, smA);
        writeSet(dsP3_, vA, smB);
        if (hasSharpTex_) {
            FG_VK(allocSet(&dsRcas_));
            VkImageView stR[4] = { outSharp_.view }, smR[5] = { outBase_.view };
            writeSet(dsRcas_, stR, smR);
        }
        if (!exact2x_) {
            FG_VK(allocSet(&dsDownH_));
            VkImageView stH[4] = { lumH_.view }, smH[5] = { y2x_.view };
            writeSet(dsDownH_, stH, smH);
        }
        return VK_SUCCESS;
    }

    void prepare(VkCommandBuffer cmd) {
        for (uint32_t i = 0; i < NUM_FEATURE_TEX; i++) {
            transition(*f_, cmd, featA_[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            transition(*f_, cmd, featB_[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        }
        if (!exact2x_) {
            transition(*f_, cmd, y2x_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            transition(*f_, cmd, lumH_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        }
        transition(*f_, cmd, outBase_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        if (hasSharpTex_) transition(*f_, cmd, outSharp_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    }

    VkResult record(VkCommandBuffer cmd, VkImage srcLowRes, VkImage* outHighRes, float sharp) {
        SrcSets* ss = nullptr;
        FG_VK(getOrCreateSrcSets(srcLowRes, &ss));
        const float s = hasSharpTex_ ? std::clamp(sharp, 0.0f, 1.0f) : 0.0f;
        PushConsts pc{ inW_, inH_, outW_, outH_, s, 0.0f };
        const uint32_t gxIn = (inW_ + 15u) / 16u, gyIn = (inH_ + 15u) / 16u;
        const uint32_t gxOut = (outW_ + 15u) / 16u, gyOut = (outH_ + 15u) / 16u;
        barrier(*f_, cmd);
        f_->CmdPushConstants(cmd, pl_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
#ifdef FG_SCALE_BENCH
        uint32_t query = 3;
#endif
        auto run = [&](VkPipeline p, VkDescriptorSet ds, uint32_t gx, uint32_t gy, bool toTransfer = false) {
            f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
            f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl_, 0, 1, &ds, 0, nullptr);
            f_->CmdDispatch(cmd, gx, gy, 1);
            computeBarrier(*f_, cmd, false, toTransfer);
#ifdef FG_SCALE_BENCH
            if (fgProfilePool) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, fgProfilePool, query++);
#endif
        };
        const bool doSharp = hasSharpTex_ && s > 0.01f;
        run(pipeP1_, ss->p1, gxIn, gyIn);
        const uint32_t gxHidden = (inW_ + 7u) / 8u, gyHidden = (inH_ + 7u) / 8u;
        run(pipeP2_, dsP2_, gxHidden, gyHidden);
        run(pipeP3_, dsP3_, gxHidden, gyHidden);
        run(pipeP4_, ss->p4, gxIn, gyIn, exact2x_ && !doSharp);
        if (!exact2x_) {
            run(pipeDownH_, dsDownH_, gxOut, (inH_ * 2u + 15u) / 16u);
            run(pipeDownV_, ss->downV, gxOut, gyOut, !doSharp);
        }
        if (doSharp) { run(pipeRcas_, dsRcas_, gxOut, gyOut, true); *outHighRes = outSharp_.img; }
        else *outHighRes = outBase_.img;
        return VK_SUCCESS;
    }

    void destroy() {
        if (!dev_ || !f_) return;
        for (auto& kv : srcSets_) if (kv.second.srcView) f_->DestroyImageView(dev_, kv.second.srcView, nullptr);
        srcSets_.clear();
        auto killP = [&](VkPipeline& p) { if (p) { f_->DestroyPipeline(dev_, p, nullptr); p = VK_NULL_HANDLE; } };
        killP(pipeP1_); killP(pipeP2_); killP(pipeP3_); killP(pipeP4_); killP(pipeDownH_); killP(pipeDownV_); killP(pipeRcas_);
        for (uint32_t i = 0; i < NUM_FEATURE_TEX; i++) { destroyTex(featA_[i]); destroyTex(featB_[i]); }
        destroyTex(y2x_); destroyTex(lumH_); destroyTex(outBase_); destroyTex(outSharp_);
        if (pool_) { f_->DestroyDescriptorPool(dev_, pool_, nullptr); pool_ = VK_NULL_HANDLE; }
        if (pl_) { f_->DestroyPipelineLayout(dev_, pl_, nullptr); pl_ = VK_NULL_HANDLE; }
        if (dsl_) { f_->DestroyDescriptorSetLayout(dev_, dsl_, nullptr); dsl_ = VK_NULL_HANDLE; }
        if (smp_) { f_->DestroySampler(dev_, smp_, nullptr); smp_ = VK_NULL_HANDLE; }
        dsP2_ = dsP3_ = dsDownH_ = dsRcas_ = VK_NULL_HANDLE;
        dev_ = VK_NULL_HANDLE; f_ = nullptr;
    }
};

class EscalaFGTemp {
    struct Tex { VkImage i = VK_NULL_HANDLE; VkImageView v = VK_NULL_HANDLE; uint32_t w = 0, h = 0; VkFormat f{}; };
    struct SpatialPC { float inW, inH, outW, outH; };
    struct AccumPC { float inW, inH, outW, outH, lumaW, lumaH, flowUvScaleX, flowUvScaleY; uint32_t flags; float alphaMin, alphaMax, pad0; };
    struct RcasPC { float outW, outH, sharp, pad0; };

    const DevFns* f_ = nullptr; VkDevice dev_ = VK_NULL_HANDLE; VkFormat fmt_{};
    uint32_t inW_ = 0, inH_ = 0, outW_ = 0, outH_ = 0, lumaW_ = 0, lumaH_ = 0;
    float flowUvScaleX_ = 1.0f, flowUvScaleY_ = 1.0f, alphaMin_ = 0.16f, alphaMax_ = 0.28f;
    bool historyValid_ = false, withSpatial_ = false;
    int ping_ = 0;

    VkSampler smpLin_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout dsl2_ = VK_NULL_HANDLE, dsl7_ = VK_NULL_HANDLE;
    VkPipelineLayout plSpatial_ = VK_NULL_HANDLE, plAccum_ = VK_NULL_HANDLE, plRcas_ = VK_NULL_HANDLE;
    VkPipeline pipeSpatial_ = VK_NULL_HANDLE, pipeAccum_ = VK_NULL_HANDLE, pipeRcas_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE; VkDeviceMemory mem_ = VK_NULL_HANDLE;
    Tex spatial_{}, hist_[2]{}, rcas_{}, dummyFlow_{}, dummyHud_{};
    std::vector<Tex*> own_;
    std::map<std::pair<VkImage, VkFormat>, VkImageView> extViews_;
    std::map<VkImage, VkDescriptorSet> dsSpatial_, dsRcas_;
    using AccumKey = std::tuple<VkImage, VkImage, VkImage, VkImage, VkImage, VkImage, VkImage>;
    std::map<AccumKey, VkDescriptorSet> dsAccum_;

    VkResult makeImg(Tex& t, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags use) {
        t.w = w; t.h = h; t.f = fmt;
        VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, fmt, { w, h, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, use };
        FG_VK(f_->CreateImage(dev_, &ci, nullptr, &t.i));
        own_.push_back(&t);
        return VK_SUCCESS;
    }
    VkResult getView(VkImage img, VkFormat fmt, VkImageView* out) {
        auto key = std::make_pair(img, fmt);
        auto it = extViews_.find(key);
        if (it != extViews_.end()) { *out = it->second; return VK_SUCCESS; }
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img, VK_IMAGE_VIEW_TYPE_2D, fmt, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        VkImageView v = VK_NULL_HANDLE; FG_VK(f_->CreateImageView(dev_, &vi, nullptr, &v));
        extViews_[key] = v; *out = v; return VK_SUCCESS;
    }
    VkResult buildPipeline(const uint32_t* words, size_t bytes, VkPipelineLayout layout, const VkSpecializationInfo* spec, VkPipeline* outPipe) {
        VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, bytes, words };
        VkShaderModule mod = VK_NULL_HANDLE; FG_VK(f_->CreateShaderModule(dev_, &mi, nullptr, &mod));
        VkComputePipelineCreateInfo ci{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        ci.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", spec };
        ci.layout = layout;
        VkResult r = f_->CreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &ci, nullptr, outPipe);
        f_->DestroyShaderModule(dev_, mod, nullptr);
        return r;
    }
    VkResult getRcasDS(VkImage inImg, VkDescriptorSet* outDs) {
        auto it = dsRcas_.find(inImg);
        if (it != dsRcas_.end()) { *outDs = it->second; return VK_SUCCESS; }
        VkImageView v = (inImg == hist_[0].i) ? hist_[0].v : (inImg == hist_[1].i) ? hist_[1].v : VK_NULL_HANDLE;
        if (!v) FG_VK(getView(inImg, fmt_, &v));
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dsl2_ };
        VkDescriptorSet ds = VK_NULL_HANDLE; FG_VK(f_->AllocateDescriptorSets(dev_, &ai, &ds));
        VkDescriptorImageInfo ii[2] = { { smpLin_, v, VK_IMAGE_LAYOUT_GENERAL }, { VK_NULL_HANDLE, rcas_.v, VK_IMAGE_LAYOUT_GENERAL } };
        VkWriteDescriptorSet w[2] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[0], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[1], nullptr, nullptr }
        };
        f_->UpdateDescriptorSets(dev_, 2, w, 0, nullptr);
        dsRcas_[inImg] = ds; *outDs = ds;
        return VK_SUCCESS;
    }
    VkResult getAccumDS(VkImage srcLow, VkImage spatialHi, VkImage histPrev, VkImage flowFwd, VkImage flowBwd, VkImage hudMask, const Tex& histCurr, VkDescriptorSet* outDs) {
        VkImage fFwdImg = flowFwd ? flowFwd : dummyFlow_.i, fBwdImg = flowBwd ? flowBwd : dummyFlow_.i, hudImg = hudMask ? hudMask : dummyHud_.i;
        AccumKey key{ srcLow, spatialHi, histPrev, fFwdImg, fBwdImg, hudImg, histCurr.i };
        auto it = dsAccum_.find(key);
        if (it != dsAccum_.end()) { *outDs = it->second; return VK_SUCCESS; }
        VkImageView vSrc = VK_NULL_HANDLE, vSpatial = VK_NULL_HANDLE, vFwd = VK_NULL_HANDLE, vBwd = VK_NULL_HANDLE, vHud = VK_NULL_HANDLE;
        FG_VK(getView(srcLow, fmt_, &vSrc));
        if (withSpatial_ && spatialHi == spatial_.i) vSpatial = spatial_.v; else FG_VK(getView(spatialHi, fmt_, &vSpatial));
        VkImageView vHistPrev = (histPrev == hist_[0].i) ? hist_[0].v : hist_[1].v;
        vFwd = (fFwdImg == dummyFlow_.i) ? dummyFlow_.v : VK_NULL_HANDLE;
        if (!vFwd) FG_VK(getView(fFwdImg, VK_FORMAT_R16G16_SFLOAT, &vFwd));
        vBwd = (fBwdImg == dummyFlow_.i) ? dummyFlow_.v : VK_NULL_HANDLE;
        if (!vBwd) FG_VK(getView(fBwdImg, VK_FORMAT_R16G16_SFLOAT, &vBwd));
        vHud = (hudImg == dummyHud_.i) ? dummyHud_.v : VK_NULL_HANDLE;
        if (!vHud) FG_VK(getView(hudImg, VK_FORMAT_R16_SFLOAT, &vHud));
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dsl7_ };
        VkDescriptorSet ds = VK_NULL_HANDLE; FG_VK(f_->AllocateDescriptorSets(dev_, &ai, &ds));
        VkDescriptorImageInfo ii[7] = {
            { smpLin_, vSrc, VK_IMAGE_LAYOUT_GENERAL }, { smpLin_, vSpatial, VK_IMAGE_LAYOUT_GENERAL }, { smpLin_, vHistPrev, VK_IMAGE_LAYOUT_GENERAL },
            { smpLin_, vFwd, VK_IMAGE_LAYOUT_GENERAL }, { smpLin_, vBwd, VK_IMAGE_LAYOUT_GENERAL }, { smpLin_, vHud, VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, histCurr.v, VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet w[7];
        for (uint32_t i = 0; i < 7; i++) w[i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds, i, 0, 1, i < 6 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[i], nullptr, nullptr };
        f_->UpdateDescriptorSets(dev_, 7, w, 0, nullptr);
        dsAccum_[key] = ds; *outDs = ds;
        return VK_SUCCESS;
    }

public:
    ~EscalaFGTemp() { destroy(); }

    VkResult init(const DevFns& fns, VkDevice dev, const VkPhysicalDeviceMemoryProperties& mp, VkFormat fmt,
                  uint32_t inW, uint32_t inH, uint32_t outW, uint32_t outH, uint32_t flowW, uint32_t flowH, uint32_t hdr, bool hasFp16, bool withSpatial) {
        destroy();
        f_ = &fns; dev_ = dev; fmt_ = fmt; inW_ = inW; inH_ = inH; outW_ = outW; outH_ = outH;
        lumaW_ = flowW ? flowW : inW; lumaH_ = flowH ? flowH : inH;
        withSpatial_ = withSpatial;
        const uint32_t gridW = (lumaW_ + 3u) / 4u, gridH = (lumaH_ + 3u) / 4u;
        flowUvScaleX_ = float(lumaW_) / float(gridW * 4u);
        flowUvScaleY_ = float(lumaH_) / float(gridH * 4u);

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f_->CreateSampler(dev_, &si, nullptr, &smpLin_));
        VkDescriptorSetLayoutBinding b2[2] = {
            { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
        };
        VkDescriptorSetLayoutCreateInfo l2{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, b2 };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &l2, nullptr, &dsl2_));
        VkDescriptorSetLayoutBinding b7[7];
        for (uint32_t i = 0; i < 7; i++) b7[i] = { i, i < 6 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo l7{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 7, b7 };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &l7, nullptr, &dsl7_));
        auto makePL = [&](VkDescriptorSetLayout dsl, uint32_t bytes, VkPipelineLayout* outPL) {
            VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, bytes };
            VkPipelineLayoutCreateInfo pi{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pr };
            return f_->CreatePipelineLayout(dev_, &pi, nullptr, outPL);
        };
        if (withSpatial_) FG_VK(makePL(dsl2_, sizeof(SpatialPC), &plSpatial_));
        FG_VK(makePL(dsl7_, sizeof(AccumPC), &plAccum_));
        FG_VK(makePL(dsl2_, sizeof(RcasPC), &plRcas_));

        const VkSpecializationMapEntry se{ 0, 0, sizeof hdr };
        const VkSpecializationInfo spec{ 1, &se, sizeof hdr, &hdr };
        auto build = [&](const uint32_t* w32, size_t s32, const uint32_t* w16, size_t s16, VkPipelineLayout pl, VkPipeline* outP) {
            if (hasFp16 && w16 && buildPipeline(w16, s16, pl, &spec, outP) == VK_SUCCESS) return VK_SUCCESS;
            return buildPipeline(w32, s32, pl, &spec, outP);
        };
        if (withSpatial_) FG_VK(build(spv_fgtemp_spatial_fp32, sizeof spv_fgtemp_spatial_fp32, spv_fgtemp_spatial_fp16, sizeof spv_fgtemp_spatial_fp16, plSpatial_, &pipeSpatial_));
        FG_VK(build(spv_fgtemp_accum_fp32, sizeof spv_fgtemp_accum_fp32, spv_fgtemp_accum_fp16, sizeof spv_fgtemp_accum_fp16, plAccum_, &pipeAccum_));
        FG_VK(build(spv_fgtemp_rcas_fp32, sizeof spv_fgtemp_rcas_fp32, spv_fgtemp_rcas_fp16, sizeof spv_fgtemp_rcas_fp16, plRcas_, &pipeRcas_));

        const VkImageUsageFlags rw = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (withSpatial_) FG_VK(makeImg(spatial_, outW_, outH_, fmt_, rw));
        FG_VK(makeImg(hist_[0], outW_, outH_, fmt_, rw | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
        FG_VK(makeImg(hist_[1], outW_, outH_, fmt_, rw | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
        FG_VK(makeImg(rcas_, outW_, outH_, fmt_, rw));
        FG_VK(makeImg(dummyFlow_, 1, 1, VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
        FG_VK(makeImg(dummyHud_, 1, 1, VK_FORMAT_R16_SFLOAT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));

        uint32_t bits = ~0u; VkDeviceSize total = 0; std::vector<VkDeviceSize> offsets;
        for (Tex* t : own_) {
            VkMemoryRequirements mr; f_->GetImageMemoryRequirements(dev_, t->i, &mr);
            total = (total + mr.alignment - 1) / mr.alignment * mr.alignment;
            offsets.push_back(total); total += mr.size; bits &= mr.memoryTypeBits;
        }
        VkMemoryAllocateInfo ma{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, total, memoryType(mp, bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        FG_VK(f_->AllocateMemory(dev_, &ma, nullptr, &mem_));
        for (size_t i = 0; i < own_.size(); i++) {
            FG_VK(f_->BindImageMemory(dev_, own_[i]->i, mem_, offsets[i]));
            VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, own_[i]->i, VK_IMAGE_VIEW_TYPE_2D, own_[i]->f, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
            FG_VK(f_->CreateImageView(dev_, &vi, nullptr, &own_[i]->v));
        }
        const uint32_t maxSets = 128;
        VkDescriptorPoolSize ps[2] = { { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets * 6 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, maxSets } };
        VkDescriptorPoolCreateInfo dp{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, maxSets, 2, ps };
        return f_->CreateDescriptorPool(dev_, &dp, nullptr, &pool_);
    }

    void prepare(VkCommandBuffer cmd) {
        for (Tex* t : own_) transition(*f_, cmd, t->i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        const VkClearColorValue z{}; const VkImageSubresourceRange r{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        f_->CmdClearColorImage(cmd, hist_[0].i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        f_->CmdClearColorImage(cmd, hist_[1].i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        f_->CmdClearColorImage(cmd, dummyFlow_.i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        f_->CmdClearColorImage(cmd, dummyHud_.i, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &r);
        barrier(*f_, cmd); historyValid_ = false; ping_ = 0;
    }

    void resetHistory() { historyValid_ = false; }

    VkResult applyRcas(VkCommandBuffer cmd, VkImage inImg, float sharp, VkImage* outHighRes) {
        if (sharp <= 0.01f) { *outHighRes = inImg; return VK_SUCCESS; }
        VkDescriptorSet dsRc = VK_NULL_HANDLE; FG_VK(getRcasDS(inImg, &dsRc));
        RcasPC rpc{ float(outW_), float(outH_), std::clamp(sharp, 0.0f, 1.0f), 0.0f };
        f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeRcas_);
        f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plRcas_, 0, 1, &dsRc, 0, nullptr);
        f_->CmdPushConstants(cmd, plRcas_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof rpc, &rpc);
        f_->CmdDispatch(cmd, (outW_ + 7u) / 8u, (outH_ + 7u) / 8u, 1);
        barrier(*f_, cmd);
        *outHighRes = rcas_.i;
        return VK_SUCCESS;
    }

    VkResult record(VkCommandBuffer cmd, VkImage srcLowRes, VkImage spatialHiRes,
                    VkImage flowFwd, VkImage flowBwd, VkImage hudMask, bool sceneCut, float sharp, VkImage* outHighRes) {
        const Tex& histPrev = hist_[ping_]; const Tex& histCurr = hist_[1 - ping_];
        VkDescriptorSet dsAcc = VK_NULL_HANDLE;
        FG_VK(getAccumDS(srcLowRes, spatialHiRes, histPrev.i, flowFwd, flowBwd, hudMask, histCurr, &dsAcc));
        const bool hasFlow = (flowFwd && flowBwd), hasHud = (hudMask != VK_NULL_HANDLE);
        const bool doReset = (!historyValid_ || sceneCut || !hasFlow);
        uint32_t flags = (doReset ? 1u : 0u) | (hasFlow ? 2u : 0u) | (hasHud ? 4u : 0u);
        AccumPC apc{ float(inW_), float(inH_), float(outW_), float(outH_), float(lumaW_), float(lumaH_), flowUvScaleX_, flowUvScaleY_, flags, alphaMin_, alphaMax_, 0.0f };
        f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeAccum_);
        f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plAccum_, 0, 1, &dsAcc, 0, nullptr);
        f_->CmdPushConstants(cmd, plAccum_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof apc, &apc);
        f_->CmdDispatch(cmd, (outW_ + 7u) / 8u, (outH_ + 7u) / 8u, 1);
        barrier(*f_, cmd);
        historyValid_ = true; ping_ = 1 - ping_;
        return applyRcas(cmd, histCurr.i, sharp, outHighRes);
    }

    void destroy() {
        if (!dev_ || !f_) return;
        for (auto& kv : extViews_) f_->DestroyImageView(dev_, kv.second, nullptr);
        extViews_.clear(); dsSpatial_.clear(); dsAccum_.clear(); dsRcas_.clear();
        for (Tex* t : own_) { if (t->v) f_->DestroyImageView(dev_, t->v, nullptr); if (t->i) f_->DestroyImage(dev_, t->i, nullptr); *t = {}; }
        own_.clear();
        if (mem_) { f_->FreeMemory(dev_, mem_, nullptr); mem_ = VK_NULL_HANDLE; }
        if (pool_) { f_->DestroyDescriptorPool(dev_, pool_, nullptr); pool_ = VK_NULL_HANDLE; }
        auto killP = [&](VkPipeline& p) { if (p) { f_->DestroyPipeline(dev_, p, nullptr); p = VK_NULL_HANDLE; } };
        auto killPL = [&](VkPipelineLayout& p) { if (p) { f_->DestroyPipelineLayout(dev_, p, nullptr); p = VK_NULL_HANDLE; } };
        killP(pipeSpatial_); killP(pipeAccum_); killP(pipeRcas_);
        killPL(plSpatial_); killPL(plAccum_); killPL(plRcas_);
        if (dsl2_) { f_->DestroyDescriptorSetLayout(dev_, dsl2_, nullptr); dsl2_ = VK_NULL_HANDLE; }
        if (dsl7_) { f_->DestroyDescriptorSetLayout(dev_, dsl7_, nullptr); dsl7_ = VK_NULL_HANDLE; }
        if (smpLin_) { f_->DestroySampler(dev_, smpLin_, nullptr); smpLin_ = VK_NULL_HANDLE; }
        dev_ = VK_NULL_HANDLE; f_ = nullptr; historyValid_ = false; ping_ = 0;
    }
};

class EscalaAnime {
    static constexpr uint32_t MAX_SOURCES = Interpolator::SLOTS * Interpolator::MAXM + 4;
    struct Tex { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };
    struct PushConsts { uint32_t inW, inH, outW, outH; float sharp, pad0; };
    struct RcasPC { float outW, outH, sharp, pad0; };
    struct SrcSets { VkImageView srcView = VK_NULL_HANDLE; VkDescriptorSet prep = VK_NULL_HANDLE; };

    const DevFns* f_ = nullptr; VkDevice dev_ = VK_NULL_HANDLE; VkFormat fmt_{};
    uint32_t inW_ = 0, inH_ = 0, outW_ = 0, outH_ = 0, hdr_ = 0;
    VkSampler smp_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout dslPrep_ = VK_NULL_HANDLE, dslUp_ = VK_NULL_HANDLE, dslRcas_ = VK_NULL_HANDLE;
    VkPipelineLayout plPrep_ = VK_NULL_HANDLE, plUp_ = VK_NULL_HANDLE, plRcas_ = VK_NULL_HANDLE;
    VkPipeline pipePrep_ = VK_NULL_HANDLE, pipeUp_ = VK_NULL_HANDLE, pipeRcas_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    Tex clean_{}, grad_{}, outBase_{}, outSharp_{};
    VkDescriptorSet dsUp_ = VK_NULL_HANDLE, dsRcas_ = VK_NULL_HANDLE;
    std::map<VkImage, SrcSets> srcSets_;

    VkResult createView(VkImage img, VkFormat fm, VkImageView* out) {
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img, VK_IMAGE_VIEW_TYPE_2D, fm, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        return f_->CreateImageView(dev_, &vi, nullptr, out);
    }
    VkResult createTex(Tex& t, const VkPhysicalDeviceMemoryProperties& mp, uint32_t w, uint32_t h, VkFormat fm, VkImageUsageFlags extra = 0) {
        VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, fm, { w, h, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT,
                              VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | extra };
        FG_VK(f_->CreateImage(dev_, &ci, nullptr, &t.img));
        VkMemoryRequirements mr; f_->GetImageMemoryRequirements(dev_, t.img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, memoryType(mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        FG_VK(f_->AllocateMemory(dev_, &ai, nullptr, &t.mem));
        FG_VK(f_->BindImageMemory(dev_, t.img, t.mem, 0));
        return createView(t.img, fm, &t.view);
    }
    void destroyTex(Tex& t) {
        if (t.view) f_->DestroyImageView(dev_, t.view, nullptr);
        if (t.img) f_->DestroyImage(dev_, t.img, nullptr);
        if (t.mem) f_->FreeMemory(dev_, t.mem, nullptr);
        t = {};
    }
    VkResult createPipeline(const uint32_t* code, size_t sizeBytes, VkPipelineLayout layout, VkPipeline* outPipe) {
        VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeBytes, code };
        VkShaderModule mod = VK_NULL_HANDLE; FG_VK(f_->CreateShaderModule(dev_, &mi, nullptr, &mod));
        const VkSpecializationMapEntry se{ 0, 0, sizeof(hdr_) };
        const VkSpecializationInfo spec{ 1, &se, sizeof(hdr_), &hdr_ };
        VkComputePipelineCreateInfo pc{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        pc.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", &spec };
        pc.layout = layout;
        VkResult r = f_->CreateComputePipelines(dev_, VK_NULL_HANDLE, 1, &pc, nullptr, outPipe);
        f_->DestroyShaderModule(dev_, mod, nullptr);
        return r;
    }
    VkResult getOrCreateSrcSets(VkImage src, SrcSets** outPtr) {
        auto it = srcSets_.find(src);
        if (it != srcSets_.end()) { *outPtr = &it->second; return VK_SUCCESS; }
        SrcSets s{};
        FG_VK(createView(src, fmt_, &s.srcView));
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dslPrep_ };
        FG_VK(f_->AllocateDescriptorSets(dev_, &ai, &s.prep));
        VkDescriptorImageInfo ii[3] = {
            { VK_NULL_HANDLE, clean_.view, VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, grad_.view,  VK_IMAGE_LAYOUT_GENERAL },
            { smp_,           s.srcView,   VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet w[3] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.prep, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[0], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.prep, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[1], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, s.prep, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &ii[2], nullptr, nullptr }
        };
        f_->UpdateDescriptorSets(dev_, 3, w, 0, nullptr);
        *outPtr = &srcSets_.emplace(src, s).first->second;
        return VK_SUCCESS;
    }

public:
    ~EscalaAnime() { destroy(); }

    VkResult init(const DevFns& fns, VkDevice dev, const VkPhysicalDeviceMemoryProperties& mp, VkFormat fmt,
                  uint32_t inW, uint32_t inH, uint32_t outW, uint32_t outH, uint32_t hdr, bool hasFp16) {
        destroy();
        f_ = &fns; dev_ = dev; fmt_ = fmt; inW_ = inW; inH_ = inH; outW_ = outW; outH_ = outH; hdr_ = hdr;

        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f_->CreateSampler(dev_, &si, nullptr, &smp_));

        VkDescriptorSetLayoutBinding bPrep[3] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
        };
        VkDescriptorSetLayoutCreateInfo lPrep{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, bPrep };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &lPrep, nullptr, &dslPrep_));

        VkDescriptorSetLayoutBinding bUp[3] = {
            { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
        };
        VkDescriptorSetLayoutCreateInfo lUp{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, bUp };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &lUp, nullptr, &dslUp_));

        VkDescriptorSetLayoutBinding bRcas[2] = {
            { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
            { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }
        };
        VkDescriptorSetLayoutCreateInfo lRcas{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, bRcas };
        FG_VK(f_->CreateDescriptorSetLayout(dev_, &lRcas, nullptr, &dslRcas_));

        auto makePL = [&](VkDescriptorSetLayout dsl, uint32_t bytes, VkPipelineLayout* outPL) {
            VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, bytes };
            VkPipelineLayoutCreateInfo pi{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pr };
            return f_->CreatePipelineLayout(dev_, &pi, nullptr, outPL);
        };
        FG_VK(makePL(dslPrep_, sizeof(PushConsts), &plPrep_));
        FG_VK(makePL(dslUp_, sizeof(PushConsts), &plUp_));
        FG_VK(makePL(dslRcas_, sizeof(RcasPC), &plRcas_));

        const uint32_t maxSets = MAX_SOURCES + 2;
        VkDescriptorPoolSize ps[2] = {
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, maxSets * 2 + 2 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxSets + 3 }
        };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, maxSets, 2, ps };
        FG_VK(f_->CreateDescriptorPool(dev_, &dpi, nullptr, &pool_));

        FG_VK(createTex(clean_, mp, inW_, inH_, fmt_));
        FG_VK(createTex(grad_, mp, inW_, inH_, VK_FORMAT_R16G16B16A16_SFLOAT));
        FG_VK(createTex(outBase_, mp, outW_, outH_, fmt_, VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
        FG_VK(createTex(outSharp_, mp, outW_, outH_, fmt_, VK_IMAGE_USAGE_TRANSFER_SRC_BIT));

        FG_VK(createPipeline(spv_anime_prep, sizeof spv_anime_prep, plPrep_, &pipePrep_));
        FG_VK(createPipeline(spv_anime_up, sizeof spv_anime_up, plUp_, &pipeUp_));
        if (!hasFp16 || createPipeline(spv_fgtemp_rcas_fp16, sizeof spv_fgtemp_rcas_fp16, plRcas_, &pipeRcas_) != VK_SUCCESS) {
            FG_VK(createPipeline(spv_fgtemp_rcas_fp32, sizeof spv_fgtemp_rcas_fp32, plRcas_, &pipeRcas_));
        }

        VkDescriptorSetAllocateInfo aiUp{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dslUp_ };
        FG_VK(f_->AllocateDescriptorSets(dev_, &aiUp, &dsUp_));
        VkDescriptorImageInfo iiUp[3] = {
            { VK_NULL_HANDLE, outBase_.view, VK_IMAGE_LAYOUT_GENERAL },
            { smp_,           clean_.view,   VK_IMAGE_LAYOUT_GENERAL },
            { smp_,           grad_.view,    VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet wUp[3] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsUp_, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &iiUp[0], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsUp_, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iiUp[1], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsUp_, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iiUp[2], nullptr, nullptr }
        };
        f_->UpdateDescriptorSets(dev_, 3, wUp, 0, nullptr);

        VkDescriptorSetAllocateInfo aiRcas{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool_, 1, &dslRcas_ };
        FG_VK(f_->AllocateDescriptorSets(dev_, &aiRcas, &dsRcas_));
        VkDescriptorImageInfo iiRcas[2] = {
            { smp_,           outBase_.view,  VK_IMAGE_LAYOUT_GENERAL },
            { VK_NULL_HANDLE, outSharp_.view, VK_IMAGE_LAYOUT_GENERAL }
        };
        VkWriteDescriptorSet wRcas[2] = {
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsRcas_, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &iiRcas[0], nullptr, nullptr },
            { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dsRcas_, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &iiRcas[1], nullptr, nullptr }
        };
        f_->UpdateDescriptorSets(dev_, 2, wRcas, 0, nullptr);
        return VK_SUCCESS;
    }

    void prepare(VkCommandBuffer cmd) {
        transition(*f_, cmd, clean_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        transition(*f_, cmd, grad_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        transition(*f_, cmd, outBase_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        transition(*f_, cmd, outSharp_.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    }

    VkResult record(VkCommandBuffer cmd, VkImage src, VkImage* outHighRes, float sharpen) {
        SrcSets* ss = nullptr;
        FG_VK(getOrCreateSrcSets(src, &ss));
        const float s = std::clamp(sharpen, 0.0f, 1.0f);
        const bool doSharp = s > 0.01f;
        PushConsts pc{ inW_, inH_, outW_, outH_, s, 0.0f };

        barrier(*f_, cmd);
        f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipePrep_);
        f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plPrep_, 0, 1, &ss->prep, 0, nullptr);
        f_->CmdPushConstants(cmd, plPrep_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
        f_->CmdDispatch(cmd, (inW_ + 7u) / 8u, (inH_ + 7u) / 8u, 1);
        computeBarrier(*f_, cmd, false, false);

        f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeUp_);
        f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plUp_, 0, 1, &dsUp_, 0, nullptr);
        f_->CmdPushConstants(cmd, plUp_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
        f_->CmdDispatch(cmd, (outW_ + 7u) / 8u, (outH_ + 7u) / 8u, 1);
        computeBarrier(*f_, cmd, false, !doSharp);

        if (doSharp) {
            RcasPC rpc{ float(outW_), float(outH_), s, 0.0f };
            f_->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeRcas_);
            f_->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, plRcas_, 0, 1, &dsRcas_, 0, nullptr);
            f_->CmdPushConstants(cmd, plRcas_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof rpc, &rpc);
            f_->CmdDispatch(cmd, (outW_ + 7u) / 8u, (outH_ + 7u) / 8u, 1);
            computeBarrier(*f_, cmd, false, true);
            *outHighRes = outSharp_.img;
        } else {
            *outHighRes = outBase_.img;
        }
        return VK_SUCCESS;
    }

    void destroy() {
        if (!dev_ || !f_) return;
        for (auto& kv : srcSets_) if (kv.second.srcView) f_->DestroyImageView(dev_, kv.second.srcView, nullptr);
        srcSets_.clear();
        auto killP = [&](VkPipeline& p) { if (p) { f_->DestroyPipeline(dev_, p, nullptr); p = VK_NULL_HANDLE; } };
        auto killPL = [&](VkPipelineLayout& p) { if (p) { f_->DestroyPipelineLayout(dev_, p, nullptr); p = VK_NULL_HANDLE; } };
        auto killDSL = [&](VkDescriptorSetLayout& d) { if (d) { f_->DestroyDescriptorSetLayout(dev_, d, nullptr); d = VK_NULL_HANDLE; } };
        killP(pipePrep_); killP(pipeUp_); killP(pipeRcas_);
        killPL(plPrep_); killPL(plUp_); killPL(plRcas_);
        killDSL(dslPrep_); killDSL(dslUp_); killDSL(dslRcas_);
        destroyTex(clean_); destroyTex(grad_); destroyTex(outBase_); destroyTex(outSharp_);
        if (pool_) { f_->DestroyDescriptorPool(dev_, pool_, nullptr); pool_ = VK_NULL_HANDLE; }
        if (smp_) { f_->DestroySampler(dev_, smp_, nullptr); smp_ = VK_NULL_HANDLE; }
        dsUp_ = dsRcas_ = VK_NULL_HANDLE;
        dev_ = VK_NULL_HANDLE; f_ = nullptr;
    }
};

class Escala {
    int mode_ = 1; // 1 = FSR 1, 2 = FGNet v2, 3 = FGHíbrido (FGNet v2 + FGTemp), 5 = Anime (2D/cel-shading)
    EscalaFsr1 fsr1_;
    EscalaFGNet fgnet_;
    EscalaFGTemp fgtemp_;
    EscalaAnime anime_;

public:
    VkResult init(const DevFns& fns, VkDevice d, const VkPhysicalDeviceMemoryProperties& mp, VkFormat format,
                  int mode, uint32_t w, uint32_t h, uint32_t ow, uint32_t oh,
                  uint32_t lumaW, uint32_t lumaH, uint32_t hdr = 0, bool hasFp16 = true) {
        fsr1_.destroy();
        fgnet_.destroy();
        fgtemp_.destroy();
        anime_.destroy();
        mode_ = (mode == 1 || mode == 2 || mode == 3 || mode == 5) ? mode : 1;
        if (mode_ == 1) return fsr1_.init(fns, d, mp, format, w, h, ow, oh, hdr);
        if (mode_ == 2) return fgnet_.init(fns, d, mp, format, w, h, ow, oh, hdr, hasFp16, true);
        if (mode_ == 5) return anime_.init(fns, d, mp, format, w, h, ow, oh, hdr, hasFp16);
        // Modo 3 (Híbrido): omite outSharp_ en FGNet y spatial_ en FGTemp (~30 MB menos en 1440p).
        // FGTemp::applyRcas sirve tanto para el cuadro real acumulado como para los cuadros interpolados.
        FG_VK(fgnet_.init(fns, d, mp, format, w, h, ow, oh, hdr, hasFp16, false));
        return fgtemp_.init(fns, d, mp, format, w, h, ow, oh, lumaW, lumaH, hdr, hasFp16, false);
    }

    void prepare(VkCommandBuffer c) {
        if (mode_ == 1) fsr1_.prepare(c);
        else if (mode_ == 5) anime_.prepare(c);
        else { fgnet_.prepare(c); if (mode_ == 3) fgtemp_.prepare(c); }
    }

    void resetHistory() { if (mode_ == 3) fgtemp_.resetHistory(); }
    bool includesRcas() const { return true; }
    int mode() const { return mode_; }

    VkResult record(VkCommandBuffer c, VkImage src, bool isReal, VkImage flowFwd, VkImage flowBwd, VkImage hudMask, VkImage* result, float sharpen) {
        if (mode_ == 1) return fsr1_.record(c, src, result, sharpen);
        if (mode_ == 2) return fgnet_.record(c, src, result, sharpen);
        if (mode_ == 5) return anime_.record(c, src, result, sharpen);
        VkImage cnnOut = VK_NULL_HANDLE;
        FG_VK(fgnet_.record(c, src, &cnnOut, 0.0f));
        if (isReal && flowFwd && flowBwd) {
            return fgtemp_.record(c, src, cnnOut, flowFwd, flowBwd, hudMask, false, sharpen, result);
        }
        return fgtemp_.applyRcas(c, cnnOut, sharpen, result);
    }
};
