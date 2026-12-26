// Agrandar la imagen hasta llenar la pantalla. Rápido: FSR 1 (EASU + RCAS). Calidad: CuNNy 3x12 DS, una red que dobla el brillo, y Lanczos hasta la medida final.
#pragma once
#include "interpolator_vk.h"
#include "Easu.h"
#include "Rcas.h"
#include "CunnyLuma.h"
#include "Cunny0.h"
#include "Cunny1.h"
#include "Cunny2.h"
#include "Cunny3.h"
#include "Cunny4.h"
#include "CunnyUneH.h"
#include "CunnyUneV.h"
#include <map>
#include <cmath>

class Escala { // vive lo que el proceso: nadie la destruye
    static constexpr uint32_t PASSES = 8, SOURCES = Interpolator::SLOTS * Interpolator::MAXM;
    static constexpr int SRC = -1, NONE = -2; // qué lee cada pase: la imagen del juego, nada, o lo que escribió el pase n
    struct Pass { const uint32_t* code; size_t size; int in[2]; uint32_t w, h, gx, gy; VkFormat fmt; bool usesHdr; };
    struct Tex { VkImage i; VkDeviceMemory m; VkImageView v; };
    const DevFns* f; VkDevice dev; VkFormat fmt; float tam[4];
    std::vector<Pass> pass; Tex out[PASSES]; VkPipeline pipe[PASSES];
    VkDescriptorSetLayout sl; VkPipelineLayout pl; VkDescriptorPool pool; VkSampler smp;
    std::map<VkImage, std::vector<VkDescriptorSet>> sets;

    VkResult viewOf(VkImage img, VkFormat fm, VkImageView* v) {
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, img, VK_IMAGE_VIEW_TYPE_2D, fm, {}, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
        return f->CreateImageView(dev, &vi, nullptr, v);
    }

    VkResult setsFor(VkImage src, std::vector<VkDescriptorSet>& ds) {
        VkImageView sv; FG_VK(viewOf(src, fmt, &sv));
        std::vector<VkDescriptorSetLayout> ls(pass.size(), sl); ds.resize(pass.size());
        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, (uint32_t)ls.size(), ls.data() };
        FG_VK(f->AllocateDescriptorSets(dev, &ai, ds.data()));
        for (size_t p = 0; p < pass.size(); p++) {
            VkDescriptorImageInfo ii[3] = { { VK_NULL_HANDLE, out[p].v, VK_IMAGE_LAYOUT_GENERAL } }; VkWriteDescriptorSet w[3]; uint32_t n = 0;
            for (uint32_t b = 0; b < 3; b++) {
                if (b) { int from = pass[p].in[b - 1]; if (from == NONE) continue; ii[b] = { smp, from == SRC ? sv : out[from].v, VK_IMAGE_LAYOUT_GENERAL }; }
                w[n++] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ds[p], b, 0, 1, b ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &ii[b], nullptr, nullptr };
            }
            f->UpdateDescriptorSets(dev, n, w, 0, nullptr);
        }
        return VK_SUCCESS;
    }

public:
    VkResult init(const DevFns& fns, VkDevice d, const VkPhysicalDeviceMemoryProperties& mp, VkFormat format, bool quality, uint32_t w, uint32_t h, uint32_t ow, uint32_t oh, uint32_t hdr = 0) {
        f = &fns; dev = d; fmt = format; tam[0] = w; tam[1] = h; tam[2] = ow; tam[3] = oh;
        const VkFormat half = VK_FORMAT_R16G16B16A16_SFLOAT;
#define P(n) spv##n, sizeof spv##n
        if (quality) pass = {
            { P(CunnyLuma), { SRC, NONE }, w, h, w, h, VK_FORMAT_R16_SFLOAT, true },
            { P(Cunny0), { 0, NONE }, 3 * w, h, w, h, half, false },
            { P(Cunny1), { 1, 0 }, 3 * w, h, w, h, half, false },
            { P(Cunny2), { 2, 0 }, 3 * w, h, w, h, half, false },
            { P(Cunny3), { 3, 0 }, 3 * w, h, w, h, half, false },
            { P(Cunny4), { 4, 0 }, 2 * w, 2 * h, w, h, half, false },
            { P(CunnyUneH), { 5, NONE }, ow, 2 * h, ow, 2 * h, VK_FORMAT_R16_SFLOAT, false },
            { P(CunnyUneV), { SRC, 6 }, ow, oh, ow, oh, fmt, true } };
        else pass = { { P(Easu), { SRC, NONE }, ow, oh, ow, oh, fmt, true }, { P(Rcas), { 0, NONE }, ow, oh, ow, oh, fmt, true } };
#undef P
        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO }; si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        FG_VK(f->CreateSampler(dev, &si, nullptr, &smp));
        VkDescriptorSetLayoutBinding b[3];
        for (uint32_t i = 0; i < 3; i++) b[i] = { i, i ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 3, b };
        FG_VK(f->CreateDescriptorSetLayout(dev, &li, nullptr, &sl));
        VkPushConstantRange pr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof tam };
        VkPipelineLayoutCreateInfo pi{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &sl, 1, &pr };
        FG_VK(f->CreatePipelineLayout(dev, &pi, nullptr, &pl));
        const uint32_t n = SOURCES * PASSES;
        VkDescriptorPoolSize ps[] = { { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, n }, { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * n } };
        VkDescriptorPoolCreateInfo di{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, n, 2, ps };
        FG_VK(f->CreateDescriptorPool(dev, &di, nullptr, &pool));
        const VkSpecializationMapEntry se{ 0, 0, sizeof hdr };
        const VkSpecializationInfo spec{ 1, &se, sizeof hdr, &hdr };
        for (size_t i = 0; i < pass.size(); i++) {
            const Pass& p = pass[i]; Tex& o = out[i];
            VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            ci.imageType = VK_IMAGE_TYPE_2D; ci.format = p.fmt; ci.extent = { p.w, p.h, 1 }; ci.mipLevels = ci.arrayLayers = 1; ci.samples = VK_SAMPLE_COUNT_1_BIT;
            ci.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            FG_VK(f->CreateImage(dev, &ci, nullptr, &o.i));
            VkMemoryRequirements r; f->GetImageMemoryRequirements(dev, o.i, &r);
            VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, r.size, memoryType(mp, r.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
            FG_VK(f->AllocateMemory(dev, &ai, nullptr, &o.m));
            FG_VK(f->BindImageMemory(dev, o.i, o.m, 0));
            FG_VK(viewOf(o.i, p.fmt, &o.v));
            VkShaderModuleCreateInfo mi{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, p.size, p.code };
            VkShaderModule m; FG_VK(f->CreateShaderModule(dev, &mi, nullptr, &m));
            VkComputePipelineCreateInfo pc{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            pc.stage = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, m, "main", p.usesHdr ? &spec : nullptr };
            pc.layout = pl;
            VkResult e = f->CreateComputePipelines(dev, VK_NULL_HANDLE, 1, &pc, nullptr, &pipe[i]);
            f->DestroyShaderModule(dev, m, nullptr);
            FG_VK(e);
        }
        return VK_SUCCESS;
    }

    void prepare(VkCommandBuffer c) { for (size_t i = 0; i < pass.size(); i++) transition(*f, c, out[i].i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); }

    // src en GENERAL. El resultado también, listo para copiar, y vale hasta la siguiente llamada.
    bool includesRcas() const { return pass.back().code == spvRcas; }
    VkResult record(VkCommandBuffer c, VkImage src, VkImage* result, float sharpen) {
        std::vector<VkDescriptorSet>& ds = sets[src];
        if (ds.empty()) FG_VK(setsFor(src, ds));
        barrier(*f, c); // el cuadro anterior usó las mismas imágenes
        f->CmdPushConstants(c, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof tam, tam);
        for (size_t i = 0; i < pass.size(); i++) {
            // EASU ya lleva RCAS. El ajuste sustituye su intensidad, sin otro pase.
            if (pass[i].code == spvRcas && sharpen > 0.01f) {
                const float pc[] = { -1, -std::log2(sharpen), tam[2], tam[3] };
                f->CmdPushConstants(c, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, pc);
            }
            f->CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipe[i]);
            f->CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds[i], 0, nullptr);
            f->CmdDispatch(c, (pass[i].gx + 7) / 8, (pass[i].gy + 7) / 8, 1);
            barrier(*f, c);
        }
        *result = out[pass.size() - 1].i;
        return VK_SUCCESS;
    }
};
