// Pasa un vídeo crudo por freegeneration: video W H flowScale M [rendimiento 0|1] [umbral HUD 0-1] [HDR 0|1|2] < base.rgba > salida.rgba
// HDR: 1 = HDR10 en RGB10A2, 2 = scRGB en RGBA16F. Por cada cuadro de entrada (RGBA8 en SDR) escribe M-1 generados y el real; el primero sale tal cual.
#include "interpolator_vk.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

static void check(VkResult r, const char* what) { if (r != VK_SUCCESS) { fprintf(stderr, "%s: VkResult %d\n", what, r); exit(1); } }

int main(int argc, char** argv) {
    if (argc < 5) { fputs("uso: video W H flowScale M [rendimiento] [umbral HUD] [HDR] < entrada > salida\n", stderr); return 1; }
    const uint32_t W = atoi(argv[1]), H = atoi(argv[2]); const int M = atoi(argv[4]); const float fs = atof(argv[3]); const uint32_t hdr = argc > 7 ? atoi(argv[7]) : 0;
    if (W < 64 || H < 64 || M < 2 || M > 4 || hdr > 2 || !(fs >= 0.25f && fs <= 1)) { fputs("tamaño, flowScale o multiplicador no válidos\n", stderr); return 1; }

    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO }; app.apiVersion = VK_API_VERSION_1_1;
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
    VkDeviceCreateInfo dc{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO }; dc.queueCreateInfoCount = 1; dc.pQueueCreateInfos = &qi; dc.pEnabledFeatures = &feat;
    VkDevice dev; check(vkCreateDevice(pd, &dc, nullptr, &dev), "dispositivo");
    DevFns f; f.load(dev, vkGetDeviceProcAddr);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkQueue q; vkGetDeviceQueue(dev, fam, 0, &q);

    double gpuMs = 0; int frames = 0;
    {
        Interpolator ip;
        check(ip.init(f, dev, mp, hdr == 2 ? VK_FORMAT_R16G16B16A16_SFLOAT : hdr ? VK_FORMAT_A2B10G10R10_UNORM_PACK32 : VK_FORMAT_R8G8B8A8_UNORM, W, H, fs, {}, hdr), "init");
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
        VkCommandBuffer c; VkCommandBufferAllocateInfo ca{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
        check(vkAllocateCommandBuffers(dev, &ca, &c), "comandos");
        VkQueryPool qp; VkQueryPoolCreateInfo qpi{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0, VK_QUERY_TYPE_TIMESTAMP, 2, 0 };
        check(vkCreateQueryPool(dev, &qpi, nullptr, &qp), "consultas");

        for (int k = 0; fread(map, 1, size, stdin) == size; k++) {
            const int s = k % Interpolator::SLOTS;
            VkCommandBufferBeginInfo b{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr };
            check(vkBeginCommandBuffer(c, &b), "comandos");
            if (!k) ip.prepare(c);
            VkBufferImageCopy r{ 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, {}, { W, H, 1 } };
            vkCmdCopyBufferToImage(c, buf, ip.real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            vkCmdResetQueryPool(c, qp, 0, 2);
            barrier(f, c);
            vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
            ip.record(c, s, M, argc > 5 && atoi(argv[5]), argc > 6 ? 2 * atof(argv[6]) : 1);
            vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);
            for (int g = 1; g < M; g++) { r.bufferOffset = size * g; vkCmdCopyImageToBuffer(c, ip.generated(s, g), VK_IMAGE_LAYOUT_GENERAL, buf, 1, &r); }
            barrier(f, c);
            check(vkEndCommandBuffer(c), "comandos");
            VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO }; si.commandBufferCount = 1; si.pCommandBuffers = &c;
            check(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE), "envío"); check(vkQueueWaitIdle(q), "espera");
            uint64_t ts[2]; vkGetQueryPoolResults(dev, qp, 0, 2, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
            if (k) { gpuMs += (ts[1] - ts[0]) * pp.limits.timestampPeriod / 1e6; frames++; }
            for (int g = k ? 1 : M; g <= M; g++) // el primero no tiene anterior
                if (fwrite(map + (g < M ? size * g : 0), 1, size, stdout) != size) return 1;
        }
        vkDestroyQueryPool(dev, qp, nullptr); vkDestroyCommandPool(dev, pool, nullptr); vkDestroyBuffer(dev, buf, nullptr); vkFreeMemory(dev, mem, nullptr);
    }
    if (frames) fprintf(stderr, "%s: %.2f ms de GPU por cuadro real\n", pp.deviceName, gpuMs / frames);
    vkDestroyDevice(dev, nullptr); vkDestroyInstance(inst, nullptr);
}
