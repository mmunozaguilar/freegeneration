// MIT License - adapted from bench_hibrido.cpp, fg-upscaler
#include <vulkan/vulkan.h>
#define FG_SCALE_BENCH
static VkQueryPool fgProfilePool = VK_NULL_HANDLE;
#include "escala_vk.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static void die(const char* msg, VkResult r = VK_SUCCESS) {
    if (r != VK_SUCCESS) fprintf(stderr, "error: %s (VkResult %d)\n", msg, (int)r);
    else fprintf(stderr, "error: %s\n", msg);
    std::exit(1);
}

static void check(VkResult r, const char* what) {
    if (r != VK_SUCCESS) die(what, r);
}

static std::string jsonEscape(const char* s) {
    std::string out;
    for (const char* p = s; *p; ++p) {
        if (*p == '"' || *p == '\\') { out.push_back('\\'); out.push_back(*p); }
        else if ((unsigned char)*p >= 0x20) out.push_back(*p);
    }
    return out;
}

static double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    double idx = p * double(v.size() - 1);
    size_t lo = (size_t)std::floor(idx);
    size_t hi = std::min(v.size() - 1, lo + 1);
    double frac = idx - double(lo);
    return v[lo] * (1.0 - frac) + v[hi] * frac;
}

static double meanOf(const std::vector<double>& v) {
    if (v.empty()) return 0.0;
    double s = 0.0;
    for (double x : v) s += x;
    return s / double(v.size());
}

int main(int argc, char** argv) {
    if (argc < 8) {
        fprintf(stderr, "usage: %s <inW> <inH> <outW> <outH> <frames> <in.rgba> <out.rgba> [--sharp 0.5] --mode 1|2|3|5 [--device substring]\n", argv[0]);
        return 1;
    }

    const uint32_t inW    = (uint32_t)std::strtoul(argv[1], nullptr, 10);
    const uint32_t inH    = (uint32_t)std::strtoul(argv[2], nullptr, 10);
    const uint32_t outW   = (uint32_t)std::strtoul(argv[3], nullptr, 10);
    const uint32_t outH   = (uint32_t)std::strtoul(argv[4], nullptr, 10);
    const uint32_t frames = (uint32_t)std::strtoul(argv[5], nullptr, 10);
    const char* inPath    = argv[6];
    const char* outPath   = argv[7];

    float sharp = 0.5f;
    std::string devReq;
    float flowScale = 0.5f;
    bool flowPerf = false;
    int mode = 3;
    bool forceFp32 = false;

    for (int i = 8; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--sharp" && i + 1 < argc) sharp = (float)std::atof(argv[++i]);
        else if (a == "--device" && i + 1 < argc) devReq = argv[++i];
        else if (a == "--flow-scale" && i + 1 < argc) flowScale = (float)std::atof(argv[++i]);
        else if (a == "--perf" && i + 1 < argc) flowPerf = std::atoi(argv[++i]) != 0;
        else if (a == "--mode" && i + 1 < argc) mode = std::atoi(argv[++i]);
        else if (a == "--fp32") forceFp32 = true;
        else { fprintf(stderr, "unknown option: %s\n", a.c_str()); return 1; }
    }

    if (inW < 64 || inH < 64 || outW < 64 || outH < 64 || frames <= 4 || (mode != 1 && mode != 2 && mode != 3 && mode != 5)) die("invalid dimensions or frames");
    sharp = std::clamp(sharp, 0.0f, 1.0f);

    FILE* fin = std::fopen(inPath, "rb");
    if (!fin) die("failed to open input file");
    FILE* fout = std::fopen(outPath, "wb");
    if (!fout) { std::fclose(fin); die("failed to open output file"); }

    uint32_t loaderVer = VK_API_VERSION_1_1;
    if (auto enumVer = (PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"))
        enumVer(&loaderVer);

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "bench_scale";
    app.apiVersion = loaderVer >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_1;

    VkInstanceCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ii.pApplicationInfo = &app;

    VkInstance inst = VK_NULL_HANDLE;
    check(vkCreateInstance(&ii, nullptr, &inst), "vkCreateInstance");

    uint32_t devCount = 16;
    VkPhysicalDevice pds[16];
    check(vkEnumeratePhysicalDevices(inst, &devCount, pds), "vkEnumeratePhysicalDevices");
    if (devCount == 0) die("no Vulkan physical devices found");

    VkPhysicalDevice pd = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties pp{};
    for (uint32_t i = 0; i < devCount; ++i) {
        const auto candidate = pds[i];
        vkGetPhysicalDeviceProperties(candidate, &pp);
        if (pp.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && devReq.empty()) continue;
        if (std::string(pp.deviceName).find(devReq) == std::string::npos) continue;
        pd = candidate;
        if (std::strstr(pp.deviceName, "9070 XT")) break;
    }
    if (!pd) die("No matching discrete GPU");
    vkGetPhysicalDeviceProperties(pd, &pp);

    uint32_t qfCount = 16;
    VkQueueFamilyProperties qf[16];
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &qfCount, qf);
    uint32_t fam = 0;
    while (fam + 1 < qfCount && !(qf[fam].queueFlags & VK_QUEUE_COMPUTE_BIT)) fam++;

    if (!(qf[fam].queueFlags & VK_QUEUE_COMPUTE_BIT) || !qf[fam].timestampValidBits) die("GPU timestamps unavailable");
    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{};
    qi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qi.queueFamilyIndex = fam;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;

    VkPhysicalDeviceFeatures feat{};
    feat.shaderStorageImageWriteWithoutFormat = VK_TRUE;

    bool hasFp16 = false;
    VkPhysicalDevice16BitStorageFeatures s16Query{};
    s16Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
    VkPhysicalDeviceShaderFloat16Int8Features f16Query{};
    f16Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
    f16Query.pNext = &s16Query;

    if (!forceFp32 && pp.apiVersion >= VK_API_VERSION_1_2 && pp.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
        VkPhysicalDeviceFeatures2 f2{};
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &f16Query;
        vkGetPhysicalDeviceFeatures2(pd, &f2);
        hasFp16 = (f16Query.shaderFloat16 == VK_TRUE);
    }

    VkPhysicalDevice16BitStorageFeatures s16Enable{};
    s16Enable.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
    s16Enable.storageBuffer16BitAccess = s16Query.storageBuffer16BitAccess;
    s16Enable.uniformAndStorageBuffer16BitAccess = s16Query.uniformAndStorageBuffer16BitAccess;

    VkPhysicalDeviceShaderFloat16Int8Features f16Enable{};
    f16Enable.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
    f16Enable.pNext = &s16Enable;
    f16Enable.shaderFloat16 = hasFp16 ? VK_TRUE : VK_FALSE;

    VkDeviceCreateInfo dc{};
    dc.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dc.pNext = hasFp16 ? &f16Enable : nullptr;
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &qi;
    dc.pEnabledFeatures = &feat;

    VkDevice dev = VK_NULL_HANDLE;
    check(vkCreateDevice(pd, &dc, nullptr, &dev), "vkCreateDevice");

    DevFns f;
    f.load(dev, vkGetDeviceProcAddr);
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkQueue q = VK_NULL_HANDLE;
    vkGetDeviceQueue(dev, fam, 0, &q);

    const bool profile = mode == 2 && std::getenv("FG_PROFILE") != nullptr;
    const bool resize = outW != 2 * inW || outH != 2 * inH;
    const uint32_t passCount = profile ? 4u + (resize ? 2u : 0u) + (sharp > 0.01f ? 1u : 0u) : 0u;
    const uint32_t queryCount = 3 + passCount;
    double passMs[7]{};
    std::vector<double> flowMs, incMs, totalMs;

    bool usedFp16 = false;

    {
        Interpolator ip;
        check(ip.init(f, dev, mp, VK_FORMAT_R8G8B8A8_UNORM, inW, inH, flowScale, {}, 0, hasFp16), "Interpolator::init");
        Escala scale;
        check(scale.init(f, dev, mp, VK_FORMAT_R8G8B8A8_UNORM, mode, inW, inH, outW, outH, ip.lumaW(), ip.lumaH(), 0, hasFp16), "Escala");
        usedFp16 = hasFp16;
        const VkDeviceSize inBytes  = (VkDeviceSize)inW  * inH  * 4;
        const VkDeviceSize outBytes = (VkDeviceSize)outW * outH * 4;

        VkBuffer inBuf = VK_NULL_HANDLE, outBuf = VK_NULL_HANDLE;
        VkDeviceMemory inMem = VK_NULL_HANDLE, outMem = VK_NULL_HANDLE;
        unsigned char* inMap = nullptr;
        unsigned char* outMap = nullptr;

        auto makeStaging = [&](VkDeviceSize bytes, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem, unsigned char*& map) {
            VkBufferCreateInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            bi.size = bytes;
            bi.usage = usage;
            check(vkCreateBuffer(dev, &bi, nullptr, &buf), "vkCreateBuffer");
            VkMemoryRequirements mr{};
            vkGetBufferMemoryRequirements(dev, buf, &mr);
            VkMemoryAllocateInfo ma{};
            ma.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ma.allocationSize = mr.size;
            ma.memoryTypeIndex = memoryType(mp, mr.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            check(vkAllocateMemory(dev, &ma, nullptr, &mem), "vkAllocateMemory");
            check(vkBindBufferMemory(dev, buf, mem, 0), "vkBindBufferMemory");
            check(vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, (void**)&map), "vkMapMemory");
        };
        makeStaging(inBytes,  VK_BUFFER_USAGE_TRANSFER_SRC_BIT, inBuf,  inMem,  inMap);
        makeStaging(outBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, outBuf, outMem, outMap);

        VkCommandPool cmdPool = VK_NULL_HANDLE;
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = fam;
        check(vkCreateCommandPool(dev, &cpi, nullptr, &cmdPool), "vkCreateCommandPool");

        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkCommandBufferAllocateInfo cai{};
        cai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cai.commandPool = cmdPool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(dev, &cai, &cmd), "vkAllocateCommandBuffers");

        VkQueryPool qp = VK_NULL_HANDLE;
        VkQueryPoolCreateInfo qpi{};
        qpi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpi.queryCount = queryCount;
        check(vkCreateQueryPool(dev, &qpi, nullptr, &qp), "vkCreateQueryPool");

        if (profile) fgProfilePool = qp;
        flowMs.reserve(frames);
        incMs.reserve(frames);
        totalMs.reserve(frames);

        for (uint32_t k = 0; k < frames; ++k) {
            if (std::fread(inMap, 1, (size_t)inBytes, fin) != (size_t)inBytes) {
                die("unexpected EOF reading input RGBA8");
            }

            const int s = (int)(k % Interpolator::SLOTS);
            VkCommandBufferBeginInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            check(vkBeginCommandBuffer(cmd, &bi), "vkBeginCommandBuffer");

            if (k == 0) {
                ip.prepare(cmd);
                scale.prepare(cmd);
            }

            VkBufferImageCopy inCopy{};
            inCopy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            inCopy.imageExtent = { inW, inH, 1 };
            vkCmdCopyBufferToImage(cmd, inBuf, ip.real(s), VK_IMAGE_LAYOUT_GENERAL, 1, &inCopy);
            vkCmdResetQueryPool(cmd, qp, 0, queryCount);
            barrier(f, cmd);

            // Stage 1: Optical flow + HUD mask (Interpolator)
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 0);
            ip.recordFlow(cmd, s, k > 0, flowPerf, 1.0f);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 1);

            VkImage outImg{};
            check(scale.record(cmd, ip.real(s), true, ip.flowFwd(), ip.flowBwd(), ip.hudMask(), &outImg, sharp), "Escala::record");
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, 2);

            VkBufferImageCopy outCopy{};
            outCopy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            outCopy.imageExtent = { outW, outH, 1 };
            vkCmdCopyImageToBuffer(cmd, outImg, VK_IMAGE_LAYOUT_GENERAL, outBuf, 1, &outCopy);
            barrier(f, cmd);
            check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");

            VkSubmitInfo si{};
            si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            si.commandBufferCount = 1;
            si.pCommandBuffers = &cmd;
            check(vkQueueSubmit(q, 1, &si, VK_NULL_HANDLE), "vkQueueSubmit");
            check(vkQueueWaitIdle(q), "vkQueueWaitIdle");

            uint64_t ts[10]{};
            check(vkGetQueryPoolResults(dev, qp, 0, queryCount, queryCount * sizeof(uint64_t), ts, sizeof(uint64_t),
                                        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "vkGetQueryPoolResults");

            if (k >= 4) {
                const uint64_t mask = UINT64_MAX >> (64 - qf[fam].timestampValidBits);
                const double ms = pp.limits.timestampPeriod / 1e6;
                for (uint32_t j = 0; j < passCount; ++j) {
                    const auto start = j == 0 ? ts[1] : ts[2 + j];
                    const unsigned index = j == 4 && !resize ? 6 : j;
                    passMs[index] += ((ts[3 + j] - start) & mask) * ms;
                }
                flowMs.push_back(((ts[1] - ts[0]) & mask) * ms);
                incMs.push_back(((ts[2] - ts[1]) & mask) * ms);
                totalMs.push_back(((ts[2] - ts[0]) & mask) * ms);
            }

            if (std::fwrite(outMap, 1, (size_t)outBytes, fout) != (size_t)outBytes) {
                die("failed writing output RGBA8");
            }
        }

        vkDestroyQueryPool(dev, qp, nullptr);
        vkDestroyCommandPool(dev, cmdPool, nullptr);
        vkDestroyBuffer(dev, inBuf, nullptr);
        vkFreeMemory(dev, inMem, nullptr);
        vkDestroyBuffer(dev, outBuf, nullptr);
        vkFreeMemory(dev, outMem, nullptr);
    }

    vkDestroyDevice(dev, nullptr);
    vkDestroyInstance(inst, nullptr);
    std::fclose(fin);
    if (std::fclose(fout)) die("Output flush failed");

    const double gpuMean   = meanOf(incMs);
    const double gpuP95    = percentile(incMs, 0.95);
    if (profile) {
        const char* labels[] = {"p1", "p2", "p3", "p4", "down_h", "down_v", "rcas"};
        for (unsigned i = 0; i < 7; ++i)
            std::fprintf(stderr, "%s=%.6f ms\n", labels[i], passMs[i] / incMs.size());
    }
    std::printf(R"({"gpu_ms":%.6f,"p95_ms":%.6f,"flow_ms":%.6f,"total_ms":%.6f,"device":"%s","driver":%u,"fp16_enabled":%s})",
        gpuMean, gpuP95, meanOf(flowMs), meanOf(totalMs), jsonEscape(pp.deviceName).c_str(),
        pp.driverVersion, usedFp16 ? "true" : "false");
    return 0;
}
