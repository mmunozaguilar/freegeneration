// Pasa un vídeo crudo por freegeneration: video W H flowScale M [rendimiento 0|1] [umbral HUD 0-1] [HDR 0|1|2] < base.rgba > salida.rgba
// HDR: 1 = HDR10 en RGB10A2, 2 = scRGB en RGBA16F. Por cada cuadro de entrada (RGBA8 en SDR) escribe M-1 generados y el real; el primero sale tal cual.
// Variables opcionales de prueba: FG_VIDEO_FP16=1 (activa shaders FP16 si shaderFloat16 existe),
// FG_VIDEO_SPLIT=1 (usa recordFlow + recordGen en command buffers separados),
// FG_VIDEO_EXTRAP=1 (extrapola t = 1 + g/M; emite real y luego los M-1 extrapolados para k >= 1).
#include "rcas_vk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void check(VkResult r, const char* what) { if (r != VK_SUCCESS) { fprintf(stderr, "%s: VkResult %d\n", what, r); exit(1); } }
static bool envFlag(const char* name) { const char* v = getenv(name); return v && atoi(v) != 0; }

int main(int argc, char** argv) {
    if (argc < 5) { fputs("uso: video W H flowScale M [rendimiento] [umbral HUD] [HDR] < entrada > salida\n", stderr); return 1; }
    const uint32_t W = atoi(argv[1]), H = atoi(argv[2]); const int M = atoi(argv[4]); const float fs = atof(argv[3]); const uint32_t hdr = argc > 7 ? atoi(argv[7]) : 0;
    if (W < 64 || H < 64 || M < 2 || M > 6 || hdr > 2 || !(fs >= 0.25f && fs <= 1)) { fputs("tamaño, flowScale o multiplicador no válidos\n", stderr); return 1; }
    const bool wantFp16 = envFlag("FG_VIDEO_FP16");
    const bool useSplit = envFlag("FG_VIDEO_SPLIT");
    const bool useExtrap = envFlag("FG_VIDEO_EXTRAP");

    uint32_t loaderVer = VK_API_VERSION_1_1;
    if (auto enumVer = (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion")) enumVer(&loaderVer);
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = loaderVer >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;
    VkInstanceCreateInfo ii{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO }; ii.pApplicationInfo = &app;
    VkInstance inst; check(vkCreateInstance(&ii, nullptr, &inst), "instancia");
    uint32_t n = 16; VkPhysicalDevice pds[16]; vkEnumeratePhysicalDevices(inst, &n, pds);
    if (!n) { fputs("no hay GPU con Vulkan\n", stderr); return 1; }
    VkPhysicalDevice pd = pds[0]; VkPhysicalDeviceProperties pp;
    for (uint32_t i = n; i--;) { vkGetPhysicalDeviceProperties(pds[i], &pp); if (pp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) pd = pds[i]; }
    vkGetPhysicalDeviceProperties(pd, &pp);
    n = 16; VkQueueFamilyProperties qf[16]; vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, qf);
    uint32_t fam = 0; while (fam + 1 < n && !(qf[fam].queueFlags & VK_QUEUE_COMPUTE_BIT)) fam++;
    const float prio = 1;
    VkDeviceQueueCreateInfo qi{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, fam, 1, &prio };
    VkPhysicalDeviceFeatures feat{}; feat.shaderStorageImageWriteWithoutFormat = VK_TRUE;
    bool hasFp16 = false;
    VkPhysicalDeviceShaderFloat16Int8Features f16{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
    if (wantFp16 && pp.apiVersion >= VK_API_VERSION_1_2) {
        VkPhysicalDeviceFeatures2 f2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f16 };
        vkGetPhysicalDeviceFeatures2(pd, &f2);
        hasFp16 = f16.shaderFloat16 == VK_TRUE;
    }
    VkPhysicalDeviceShaderFloat16Int8Features f16Enable{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES };
    f16Enable.shaderFloat16 = hasFp16 ? VK_TRUE : VK_FALSE;
    VkDeviceCreateInfo dc{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dc.pNext = hasFp16 ? &f16Enable : nullptr;
    dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qi; dc.pEnabledFeatures = &feat;
    VkDevice dev; check(vkCreateDevice(pd, &dc, nullptr, &dev), "dispositivo");
    DevFns f; f.load(dev, vkGetDeviceProcAddr);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkQueue q; vkGetDeviceQueue(dev, fam, 0, &q);

    double gpuMs = 0; int frames = 0;
    {
        Interpolator ip;
        const auto format = hdr == 2 ? VK_FORMAT_R16G16B16A16_SFLOAT : hdr ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM;
        const int outputs = envFlag("FG_VIDEO_FULL_POOL") ? Interpolator::MAXM - 1 : M - 1;
        check(ip.init(f, dev, mp, format, W, H, fs, {}, hdr, hasFp16, outputs), "init");
        if (envFlag("FG_VIDEO_POOL")) fprintf(stderr, "pool=%llu bytes\n", (unsigned long long)ip.bytes());
        RcasPass sharp;
        sharp.configure(f, dev, mp, format, W, H, hdr);
        const float strength = getenv("FG_VIDEO_SHARPEN") ? std::atof(getenv("FG_VIDEO_SHARPEN")) : 0;
        if (strength && useSplit) { fputs("RCAS requiere modo sin split\n", stderr); return 1; }
        const VkDeviceSize size = (VkDeviceSize)W * H * (hdr == 2 ? 8 : 4);
        VkBuffer buf; VkDeviceMemory mem; unsigned char* map; // [0] entrada y cuadro real, [1…] generados
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO }; bi.size = size * M; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vkCreateBuffer(dev, &bi, nullptr, &buf), "búfer");
        VkMemoryRequirements mr; vkGetBufferMemoryRequirements(dev, buf, &mr);
        VkMemoryAllocateInfo ma{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size,
            memoryType(mp, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT) };
        check(vkAllocateMemory(dev, &ma, nullptr, &mem), "memoria"); check(vkBindBufferMemory(dev, buf, mem, 0), "memoria");
        check(vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, (void**)&map), "memoria");
        VkCommandPool pool; VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam };
        check(vkCreateCommandPool(dev, &pi, nullptr, &pool), "pool");
        VkCommandBuffer c[2]; VkCommandBufferAllocateInfo ca{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2 };
        check(vkAllocateCommandBuffers(dev, &ca, c), "comandos");
        VkSemaphore firstDone; VkSemaphoreCreateInfo sci{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        check(vkCreateSemaphore(dev, &sci, nullptr, &firstDone), "semáforo");
        VkQueryPool qp; VkQueryPoolCreateInfo qpi{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, 2, 0 };
        check(vkCreateQueryPool(dev, &qpi, nullptr, &qp), "consultas");

        const bool perf = argc > 5 && atoi(argv[5]);
        const float hud = argc > 6 ? 2 * atof(argv[6]) : 1;
        float tVals[Interpolator::MAXM];
        for (int g = 0; g < M - 1; g++)
            tVals[g] = useExtrap ? (1.0f + float(g + 1) / M) : float(g + 1) / M;

        for (int k = 0; fread(map, 1, size, stdin) == size; k++) {
            const int s = k % Interpolator::SLOTS;
            VkCommandBufferBeginInfo b{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
            VkBufferImageCopy r{ 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, {}, { W, H, 1 } };
            if (useSplit && M >= 3) {
                check(vkBeginCommandBuffer(c[0], &b), "comandos");
                if (!k) ip.prepare(c[0]);
                vkCmdCopyBufferToImage(c[0], buf, ip.real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
                vkCmdResetQueryPool(c[0], qp, 0, 2);
                barrier(f, c[0]);
                vkCmdWriteTimestamp(c[0], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
                ip.recordFlow(c[0], s, k > 0, perf, hud);
                if (k > 0) {
                    ip.recordGen(c[0], s, 0, 1, &tVals[0], perf);
                    r.bufferOffset = size; vkCmdCopyImageToBuffer(c[0], ip.generated(s, 1), VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r);
                }
                barrier(f, c[0]);
                check(vkEndCommandBuffer(c[0]), "comandos");
                VkSubmitInfo si0{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
                si0.commandBufferCount = 1; si0.pCommandBuffers = &c[0];
                si0.signalSemaphoreCount = 1; si0.pSignalSemaphores = &firstDone;
                check(vkQueueSubmit(q, 1, &si0, VK_NULL_HANDLE), "envío");

                check(vkBeginCommandBuffer(c[1], &b), "comandos");
                if (k > 0) {
                    ip.recordGen(c[1], s, 1, M - 2, &tVals[1], perf);
                    for (int g = 2; g < M; g++) { r.bufferOffset = size * g; vkCmdCopyImageToBuffer(c[1], ip.generated(s, g), VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r); }
                }
                vkCmdWriteTimestamp(c[1], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
                barrier(f, c[1]);
                check(vkEndCommandBuffer(c[1]), "comandos");
                VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
                VkSubmitInfo si1{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
                si1.waitSemaphoreCount = 1; si1.pWaitSemaphores = &firstDone; si1.pWaitDstStageMask = &waitStage;
                si1.commandBufferCount = 1; si1.pCommandBuffers = &c[1];
                check(vkQueueSubmit(q, 1, &si1, VK_NULL_HANDLE), "envío");
                check(vkQueueWaitIdle(q), "espera");
            } else {
                check(vkBeginCommandBuffer(c[0], &b), "comandos");
                if (!k) ip.prepare(c[0]);
                vkCmdCopyBufferToImage(c[0], buf, ip.real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
                vkCmdResetQueryPool(c[0], qp, 0, 2);
                barrier(f, c[0]);
                vkCmdWriteTimestamp(c[0], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
                if (useSplit) {
                    ip.recordFlow(c[0], s, k > 0, perf, hud);
                    if (k > 0) ip.recordGen(c[0], s, 0, M - 1, tVals, perf);
                } else if (useExtrap) {
                    ip.record(c[0], s, k > 0 ? M - 1 : 0, tVals, perf, hud);
                } else {
                    ip.record(c[0], s, k ? M : 1, perf, hud);
                }
                vkCmdWriteTimestamp(c[0], VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
                if (k) for (int g = 1; g < M; g++) {
                    VkImage img = ip.generated(s, g);
                    check(sharp.record(c[0], img, strength, &img), "RCAS");
                    r.bufferOffset = size * g;
                    vkCmdCopyImageToBuffer(c[0], img, VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r);
                }
                barrier(f, c[0]);
                check(vkEndCommandBuffer(c[0]), "comandos");
                VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.commandBufferCount = 1; si.pCommandBuffers = &c[0];
                check(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE), "envío"); check(vkQueueWaitIdle(q), "espera");
            }
            uint64_t ts[2]; vkGetQueryPoolResults(dev, qp, 0, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
            if (k) { gpuMs += (ts[1] - ts[0]) * pp.limits.timestampPeriod / 1e6; frames++; }
            if (useExtrap) {
                if (fwrite(map, 1, size, stdout) != size) return 1;
                if (k) for (int g = 1; g < M; g++) if (fwrite(map + size * g, 1, size, stdout) != size) return 1;
            } else {
                for (int g = k ? 1 : M; g <= M; g++) // el primero no tiene anterior
                    if (fwrite(map + (g < M ? size * g : 0), 1, size, stdout) != size) return 1;
            }
        }
        vkDestroyQueryPool(dev, qp, nullptr); vkDestroySemaphore(dev, firstDone, nullptr); vkDestroyCommandPool(dev, pool, nullptr); vkDestroyBuffer(dev, buf, nullptr); vkFreeMemory(dev, mem, nullptr);
    }
    if (frames) fprintf(stderr, "%s%s: %.2f ms de GPU por cuadro real\n", pp.deviceName, hasFp16 ? " [FP16]" : "", gpuMs / frames);
    vkDestroyDevice(dev, nullptr); vkDestroyInstance(inst, nullptr);
}
