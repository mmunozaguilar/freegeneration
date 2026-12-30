#pragma once
#include "interpolator_vk.h"
#include "contador.h"
#include "ContadorSpv.h"
#include <future>

namespace contador {
class Overlay {
    const DevFns* f = nullptr;
    VkDevice dev{};
    VkBuffer buf{};
    VkDeviceMemory memory{};
    VkPipeline pipe{};
    VkPipelineLayout layout{};
    VkDescriptorSetLayout dsl{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    unsigned width=0, height=0, fmt=0, offset=0, pw=0, ph=0;
    bool failed=false;
    uint64_t requested=0;
    unsigned current=0, pending=0;
    std::chrono::steady_clock::time_point lastDraw{};
    std::future<Picture> drawing;

    VkResult create(const VkPhysicalDeviceMemoryProperties& mp) {
        unsigned maxW = unsigned(std::ceil(576*std::min(height/1440.,1.5)));
        unsigned maxH = unsigned(std::ceil(1200*std::min(height/1440.,1.5)));
        offset = (maxW*maxH+1u)&~1u;
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = VkDeviceSize(offset) * (fmt==4 ? 12 : 8);
        bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        FG_VK(f->CreateBuffer(dev,&bi,nullptr,&buf));
        VkMemoryRequirements req;
        f->GetBufferMemoryRequirements(dev,buf,&req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,nullptr,req.size,
            memoryType(mp,req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        FG_VK(f->AllocateMemory(dev,&ai,nullptr,&memory));
        FG_VK(f->BindBufferMemory(dev,buf,memory,0));
        VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,nullptr,0,1,&binding};
        FG_VK(f->CreateDescriptorSetLayout(dev,&li,nullptr,&dsl));
        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,1,1,&poolSize};
        FG_VK(f->CreateDescriptorPool(dev,&pi,nullptr,&pool));
        VkDescriptorSetAllocateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,pool,1,&dsl};
        FG_VK(f->AllocateDescriptorSets(dev,&si,&set));
        VkDescriptorBufferInfo buffer{buf,0,bi.size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,0,0,1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,nullptr,&buffer,nullptr};
        f->UpdateDescriptorSets(dev,1,&write,0,nullptr);
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,16};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,nullptr,0,1,&dsl,1,&range};
        FG_VK(f->CreatePipelineLayout(dev,&pl,nullptr,&layout));
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,nullptr,0,sizeof(spvContador),spvContador};
        VkShaderModule module{};
        FG_VK(f->CreateShaderModule(dev,&sm,nullptr,&module));
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_COMPUTE_BIT,module,"main",nullptr};
        cp.layout=layout;
        VkResult result=f->CreateComputePipelines(dev,VK_NULL_HANDLE,1,&cp,nullptr,&pipe);
        f->DestroyShaderModule(dev,module,nullptr);
        return result;
    }
public:
    Info info;
    void configure(const DevFns& funcs, VkDevice device, const VkPhysicalDeviceMemoryProperties& mp,
                   const VkPhysicalDeviceProperties& props,VkFormat format,unsigned w,unsigned h,unsigned hdr,bool fp16) {
        f=&funcs; dev=device; width=w; height=h;
        info.vendor=props.vendorID; info.device=props.deviceID;
        info.gpu=props.deviceName; info.api=props.apiVersion; info.hdr=hdr; info.fp16=fp16;
        for (unsigned i=0;i<mp.memoryHeapCount;++i)
            if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                info.capacity+=mp.memoryHeaps[i].size/1073741824.;
        switch(format) {
            case VK_FORMAT_B8G8R8A8_UNORM: fmt=0; break;
            case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_A8B8G8R8_UNORM_PACK32: fmt=1; break;
            case VK_FORMAT_A2B10G10R10_UNORM_PACK32: fmt=2; break;
            case VK_FORMAT_A2R10G10B10_UNORM_PACK32: fmt=3; break;
            case VK_FORMAT_R16G16B16A16_SFLOAT: fmt=4; break;
            default: failed=true;
        }
    }

    // La cola serializa las copias. El hilo de dibujo solo recibe una instantánea.
    bool record(VkCommandBuffer c, const VkPhysicalDeviceMemoryProperties& mp, VkImage src, VkImage dst,
                const FpsPanel& panel, bool rec) {
        if (!f || failed || width<64 || height<64) return false;
        if (!pipe && create(mp)!=VK_SUCCESS) { failed=true; return false; }
        unsigned wanted=unsigned(panel.mode)*2+rec;
        try {
            if (drawing.valid() && drawing.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                auto pic=drawing.get();
                if (pic.pixels.empty() || pic.pixels.size()>offset) { failed=true; return false; }
                if (pending==wanted) {
                    pw=pic.w; ph=pic.h; current=pending;
                    barrier(*f,c);
                    for (size_t at=0;at<pic.pixels.size();at+=16384)
                        f->CmdUpdateBuffer(c,buf,at*4,std::min<size_t>(16384,pic.pixels.size()-at)*4,pic.pixels.data()+at);
                }
            }
            const auto tag=panel.revision*2+rec;
            auto now=std::chrono::steady_clock::now();
            bool scroll=panel.mode==FpsPanel::Detail && now-lastDraw>=std::chrono::milliseconds(200);
            if (!drawing.valid() && (requested!=tag || current!=wanted || scroll)) {
                lastDraw=now;
                pending=wanted; requested=tag;
                drawing=std::async(std::launch::async,render,panel,info,width,height,rec);
            }
        } catch (const std::exception&) { failed=true; return false; }
        if (current!=wanted || !pw || pw>width || ph>height) return true;
        unsigned edge=std::min({width-pw,height-ph,std::max(3u,height/80)});
        VkBufferImageCopy region{VkDeviceSize(offset)*4,0,0,{VK_IMAGE_ASPECT_COLOR_BIT,0,0,1},
            {int(width-pw-edge),int(edge),0},{pw,ph,1}};
        const bool same=src==dst;
        if (same) transition(*f,c,dst,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        else barrier(*f,c);
        f->CmdCopyImageToBuffer(c,src,same ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL,buf,1,&region);
        barrier(*f,c);
        const uint32_t args[]={pw*ph,offset,fmt,uint32_t(info.hdr)};
        f->CmdBindPipeline(c,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        f->CmdBindDescriptorSets(c,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
        f->CmdPushConstants(c,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof args,args);
        f->CmdDispatch(c,(pw*ph+127)/128,1,1);
        if (same) transition(*f,c,dst,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        barrier(*f,c);
        f->CmdCopyBufferToImage(c,buf,dst,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
        return true;
    }
    ~Overlay() {
        if (!dev) return;
        if (pipe) f->DestroyPipeline(dev,pipe,nullptr);
        if (layout) f->DestroyPipelineLayout(dev,layout,nullptr);
        if (pool) f->DestroyDescriptorPool(dev,pool,nullptr);
        if (dsl) f->DestroyDescriptorSetLayout(dev,dsl,nullptr);
        if (buf) f->DestroyBuffer(dev,buf,nullptr);
        if (memory) f->FreeMemory(dev,memory,nullptr);
    }
};
} // namespace contador
