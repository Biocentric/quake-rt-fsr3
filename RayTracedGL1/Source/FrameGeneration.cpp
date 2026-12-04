// Copyright (c) 2026 quake-rt-fsr3 contributors
// 
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
// 
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
// 
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#include "FrameGeneration.h"

#include <ffx_api.h>
#include <ffx_framegeneration.h>
#include <vk/ffx_api_vk.h>
#include <vk/ffx_api_framegeneration_vk.h>

#include "RenderResolutionHelper.h"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#endif

namespace
{
    // A shared VkQueue (also used by RTGL1) needs externally synchronized submits.
    // VkQueueInfoFFXAPI::submitFunc has no user pointer, so one trampoline per role.
    struct SharedQueue
    {
        VkQueue               queue = VK_NULL_HANDLE;
        std::recursive_mutex* lock  = nullptr;
    };
    SharedQueue g_asyncCompute;
    SharedQueue g_imageAcquire;

    VkResult SubmitAsyncComputeLocked(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence)
    {
        std::lock_guard<std::recursive_mutex> l(*g_asyncCompute.lock);
        return vkQueueSubmit(g_asyncCompute.queue, count, pSubmits, fence);
    }

    VkResult SubmitImageAcquireLocked(uint32_t count, const VkSubmitInfo* pSubmits, VkFence fence)
    {
        std::lock_guard<std::recursive_mutex> l(*g_imageAcquire.lock);
        return vkQueueSubmit(g_imageAcquire.queue, count, pSubmits, fence);
    }

    void DebugOut(const char* msg)
    {
#ifdef _WIN32
        OutputDebugStringA(msg);
        OutputDebugStringA("\n");
#else
        fprintf(stderr, "%s\n", msg);
#endif
    }

    uint32_t ToFfxFormat(VkFormat f)
    {
        switch (f)
        {
            case VK_FORMAT_R8G8B8A8_SRGB:              return FFX_API_SURFACE_FORMAT_R8G8B8A8_SRGB;
            case VK_FORMAT_B8G8R8A8_SRGB:              return FFX_API_SURFACE_FORMAT_B8G8R8A8_SRGB;
            case VK_FORMAT_R8G8B8A8_UNORM:             return FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
            case VK_FORMAT_B8G8R8A8_UNORM:             return FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;
            case VK_FORMAT_A2B10G10R10_UNORM_PACK32:   return FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM;
            case VK_FORMAT_R16G16B16A16_SFLOAT:        return FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT;
            case VK_FORMAT_B10G11R11_UFLOAT_PACK32:    return FFX_API_SURFACE_FORMAT_R11G11B10_FLOAT;
            case VK_FORMAT_R16G16_SFLOAT:              return FFX_API_SURFACE_FORMAT_R16G16_FLOAT;
            case VK_FORMAT_R32_SFLOAT:                 return FFX_API_SURFACE_FORMAT_R32_FLOAT;
            default:                                   return FFX_API_SURFACE_FORMAT_UNKNOWN;
        }
    }

    FfxApiResource MakeResource(VkImage image, VkFormat format, VkExtent2D size, bool uav)
    {
        FfxApiResource res = {};
        res.resource             = (void*)image;
        res.description.type     = FFX_API_RESOURCE_TYPE_TEXTURE2D;
        res.description.format   = ToFfxFormat(format);
        res.description.width    = size.width;
        res.description.height   = size.height;
        res.description.depth    = 1;
        res.description.mipCount = 1;
        res.description.flags    = FFX_API_RESOURCE_FLAGS_NONE;
        res.description.usage    = uav ? FFX_API_RESOURCE_USAGE_UAV : FFX_API_RESOURCE_USAGE_READ_ONLY;
        res.state                = uav ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ;
        return res;
    }

    void ImageBarrier(VkCommandBuffer cmd, VkImage image,
                      VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess, VkImageLayout oldLayout,
                      VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess, VkImageLayout newLayout)
    {
        VkImageMemoryBarrier2 b = {};
        b.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b.srcStageMask        = srcStage;
        b.srcAccessMask       = srcAccess;
        b.dstStageMask        = dstStage;
        b.dstAccessMask       = dstAccess;
        b.oldLayout           = oldLayout;
        b.newLayout           = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image               = image;
        b.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

        VkDependencyInfoKHR dep = {};
        dep.sType                   = VK_STRUCTURE_TYPE_DEPENDENCY_INFO_KHR;
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers    = &b;
        RTGL1::svkCmdPipelineBarrier2KHR(cmd, &dep);
    }

    ffxReturnCode_t DispatchFrameGenerationCallback(ffxDispatchDescFrameGeneration* params, void* pUserCtx)
    {
        return ffxDispatch(reinterpret_cast<ffxContext*>(pUserCtx), &params->header);
    }

    // a teleport / level change / respawn: Quake moves at most ~30 units per frame
    constexpr float CAMERA_CUT_DISTANCE = 256.0f;
}

RTGL1::FrameGeneration::FrameGeneration(VkDevice _device, VkPhysicalDevice _physDevice, std::shared_ptr<Queues> _queues, UserPrint* _pUserPrint)
    : device(_device)
    , physDevice(_physDevice)
    , queues(std::move(_queues))
    , pUserPrint(_pUserPrint)
    , swapchainContext(nullptr)
    , fgContext(nullptr)
    , proxySwapchain(VK_NULL_HANDLE)
    , pfnGetSwapchainImages(nullptr)
    , pfnAcquireNextImage(nullptr)
    , pfnQueuePresent(nullptr)
    , pfnCreateSwapchainFFX(nullptr)
    , pfnDestroySwapchainFFX(nullptr)
    , displaySize{ 0, 0 }
    , displayFormat(VK_FORMAT_UNDEFINED)
    , hudless{}
    , hudlessMemory{}
    , hudlessLayout{}
    , hudlessCurrent(0)
    , hudlessWrittenThisFrame(false)
    , frameID(0)
    , generating(false)
    , wasEnabled(false)
    , hasPrevCamera(false)
    , prevCameraPos{}
{
    const auto& ac = queues->GetFrameGenerationAsyncCompute();
    const auto& ia = queues->GetFrameGenerationImageAcquire();
    g_asyncCompute = { ac.queue, &queues->GetLock(ac.queue) };
    g_imageAcquire = { ia.queue, &queues->GetLock(ia.queue) };
}

RTGL1::FrameGeneration::~FrameGeneration()
{
    // normally already done by DestroySwapchain()
    DestroyFrameGenerationContext();
    DestroyHudlessImages();
    if (swapchainContext)
    {
        ffxDestroyContext(&swapchainContext, nullptr);
        swapchainContext = nullptr;
    }
}

void RTGL1::FrameGeneration::Print(const char* msg) const
{
    DebugOut(msg);
    if (pUserPrint)
    {
        pUserPrint->Print(msg);
    }
}

bool RTGL1::FrameGeneration::CreateSwapchain(VkSwapchainCreateInfoKHR info, VkSwapchainKHR* pInOutSwapchain)
{
    if (swapchainContext == nullptr)
    {
        assert(*pInOutSwapchain == VK_NULL_HANDLE);

        const auto& present = queues->GetFrameGenerationPresent();
        const auto& async   = queues->GetFrameGenerationAsyncCompute();
        const auto& acquire = queues->GetFrameGenerationImageAcquire();

        info.oldSwapchain = VK_NULL_HANDLE;

        ffxCreateContextDescFrameGenerationSwapChainVK desc = {};
        desc.header.type    = FFX_API_CREATE_CONTEXT_DESC_TYPE_FGSWAPCHAIN_VK;
        desc.physicalDevice = physDevice;
        desc.device         = device;
        desc.swapchain      = pInOutSwapchain;
        desc.allocator      = nullptr;
        desc.createInfo     = info;
        // the game queue is only used inside our present call (on this thread): no callback needed
        desc.gameQueue          = { queues->GetGraphics(), queues->GetIndexGraphics(), nullptr };
        desc.asyncComputeQueue  = { async.queue, async.family, async.dedicated ? nullptr : SubmitAsyncComputeLocked };
        desc.presentQueue       = { present.queue, present.family, nullptr };
        desc.imageAcquireQueue  = { acquire.queue, acquire.family, acquire.dedicated ? nullptr : SubmitImageAcquireLocked };

        ffxCreateContextDescFrameGenerationSwapChainVersionVK version = {};
        version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_VK;
        version.version     = FFX_FRAMEGENERATION_SWAPCHAIN_VK_VERSION;
        desc.header.pNext   = &version.header;

        ffxReturnCode_t r = ffxCreateContext(&swapchainContext, &desc.header, nullptr);
        if (r != FFX_API_RETURN_OK || *pInOutSwapchain == VK_NULL_HANDLE)
        {
            char buf[160];
            snprintf(buf, sizeof(buf),
                     "FSR frame generation: proxy swapchain not available (ffx code %u), using a normal swapchain", unsigned(r));
            Print(buf);
            if (swapchainContext)
            {
                ffxDestroyContext(&swapchainContext, nullptr);
            }
            swapchainContext = nullptr;
            *pInOutSwapchain = VK_NULL_HANDLE;
            return false;
        }

        ffxQueryDescSwapchainReplacementFunctionsVK fns = {};
        fns.header.type = FFX_API_QUERY_DESC_TYPE_FGSWAPCHAIN_FUNCTIONS_VK;
        r = ffxQuery(&swapchainContext, &fns.header);
        if (r != FFX_API_RETURN_OK || !fns.pOutGetSwapchainImagesKHR || !fns.pOutAcquireNextImageKHR || !fns.pOutQueuePresentKHR ||
            !fns.pOutCreateSwapchainFFXAPI || !fns.pOutDestroySwapchainFFXAPI)
        {
            Print("FSR frame generation: replacement swapchain functions missing, using a normal swapchain");
            ffxDestroyContext(&swapchainContext, nullptr);
            swapchainContext = nullptr;
            if (fns.pOutDestroySwapchainFFXAPI && *pInOutSwapchain != VK_NULL_HANDLE)
            {
                fns.pOutDestroySwapchainFFXAPI(device, *pInOutSwapchain, nullptr, nullptr);
            }
            *pInOutSwapchain = VK_NULL_HANDLE;
            return false;
        }

        pfnGetSwapchainImages  = fns.pOutGetSwapchainImagesKHR;
        pfnAcquireNextImage    = fns.pOutAcquireNextImageKHR;
        pfnQueuePresent        = fns.pOutQueuePresentKHR;
        pfnCreateSwapchainFFX  = reinterpret_cast<void*>(fns.pOutCreateSwapchainFFXAPI);
        pfnDestroySwapchainFFX = reinterpret_cast<void*>(fns.pOutDestroySwapchainFFXAPI);
        proxySwapchain         = *pInOutSwapchain;

        char buf[200];
        snprintf(buf, sizeof(buf), "FSR frame generation: proxy swapchain created (present queue family %u%s)",
                 present.family, (async.dedicated && acquire.dedicated) ? "" : ", shared queues");
        Print(buf);
    }
    else
    {
        // recreate the real swapchain in place (resize, vsync toggle), keep the proxy and its context
        assert(*pInOutSwapchain == proxySwapchain);
        WaitForPresents();

        info.oldSwapchain = VK_NULL_HANDLE;
        VkSwapchainKHR out = proxySwapchain;
        VkResult r = reinterpret_cast<PFN_vkCreateSwapchainFFXAPI>(pfnCreateSwapchainFFX)(
            device, &info, nullptr, &out, reinterpret_cast<void*>(proxySwapchain));
        if (r != VK_SUCCESS)
        {
            Print("FSR frame generation: recreating the proxy swapchain failed");
            return false;
        }
        proxySwapchain   = out;
        *pInOutSwapchain = out;
    }

    // frame generation context and HUD-less images depend on the display size / format
    if (fgContext == nullptr || displaySize.width != info.imageExtent.width ||
        displaySize.height != info.imageExtent.height || displayFormat != info.imageFormat)
    {
        DestroyFrameGenerationContext();
        DestroyHudlessImages();

        displaySize   = info.imageExtent;
        displayFormat = info.imageFormat;

        CreateHudlessImages(displaySize, displayFormat);
        CreateFrameGenerationContext(displaySize, displayFormat);
    }

    return true;
}

void RTGL1::FrameGeneration::DestroySwapchain(VkSwapchainKHR swapchain)
{
    DestroyFrameGenerationContext();
    WaitForPresents();

    if (swapchainContext)
    {
        ffxDestroyContext(&swapchainContext, nullptr);
        swapchainContext = nullptr;
    }

    if (swapchain != VK_NULL_HANDLE && pfnDestroySwapchainFFX)
    {
        // the 4th (context) parameter is legacy and unused
        reinterpret_cast<PFN_vkDestroySwapchainFFXAPI>(pfnDestroySwapchainFFX)(device, swapchain, nullptr, nullptr);
    }

    DestroyHudlessImages();

    proxySwapchain        = VK_NULL_HANDLE;
    pfnGetSwapchainImages = nullptr;
    pfnAcquireNextImage   = nullptr;
    pfnQueuePresent       = nullptr;
    generating            = false;
}

VkResult RTGL1::FrameGeneration::GetSwapchainImages(VkSwapchainKHR swapchain, uint32_t* pCount, VkImage* pImages) const
{
    return pfnGetSwapchainImages(device, swapchain, pCount, pImages);
}

VkResult RTGL1::FrameGeneration::AcquireNextImage(VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* pIndex) const
{
    return pfnAcquireNextImage(device, swapchain, timeout, semaphore, fence, pIndex);
}

VkResult RTGL1::FrameGeneration::QueuePresent(VkQueue queue, const VkPresentInfoKHR* pPresentInfo) const
{
    return pfnQueuePresent(queue, pPresentInfo);
}

void RTGL1::FrameGeneration::WaitForPresents()
{
    if (swapchainContext == nullptr)
    {
        return;
    }
    ffxDispatchDescFrameGenerationSwapChainWaitForPresentsVK wait = {};
    wait.header.type = FFX_API_DISPATCH_DESC_TYPE_FGSWAPCHAIN_WAIT_FOR_PRESENTS_VK;
    ffxDispatch(&swapchainContext, &wait.header);
}

void RTGL1::FrameGeneration::CreateFrameGenerationContext(VkExtent2D size, VkFormat format)
{
    VkDeviceContext devCtx = {};
    devCtx.vkDevice         = device;
    devCtx.vkPhysicalDevice = physDevice;
    devCtx.vkDeviceProcAddr = vkGetDeviceProcAddr;

    ffxCreateBackendVKDesc backend = {};
    backend.header.type   = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backend.deviceContext = devCtx;

    ffxCreateContextDescFrameGenerationVersion version = {};
    version.header.type  = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION;
    version.header.pNext = &backend.header;
    version.version      = FFX_FRAMEGENERATION_VERSION;

    ffxCreateContextDescFrameGeneration desc = {};
    desc.header.type      = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION;
    desc.header.pNext     = &version.header;
    // the back buffer is the tonemapped (LDR) image; depth is [0..1], not inverted
    desc.flags            = 0;
    desc.displaySize      = { size.width, size.height };
    desc.maxRenderSize    = { size.width, size.height };
    desc.backBufferFormat = ToFfxFormat(format);

    ffxReturnCode_t r = ffxCreateContext(&fgContext, &desc.header, nullptr);
    if (r != FFX_API_RETURN_OK)
    {
        fgContext = nullptr;
        char buf[128];
        snprintf(buf, sizeof(buf), "FSR frame generation: context creation failed (ffx code %u)", unsigned(r));
        Print(buf);
        return;
    }

    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    ffxQuery(&fgContext, &pv.header);

    char buf[160];
    snprintf(buf, sizeof(buf), "FSR frame generation: version %s, %ux%u",
             pv.versionName ? pv.versionName : "unknown", size.width, size.height);
    Print(buf);

    frameID = 0;
}

void RTGL1::FrameGeneration::DestroyFrameGenerationContext()
{
    if (fgContext == nullptr)
    {
        return;
    }

    // disable generation first: waits until the proxy swapchain no longer uses our resources
    if (swapchainContext != nullptr)
    {
        ffxConfigureDescFrameGeneration cfg = {};
        cfg.header.type            = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.swapChain              = (void*)proxySwapchain;
        cfg.frameGenerationEnabled = false;
        cfg.HUDLessColor           = {};
        cfg.frameID                = ++frameID;
        ffxConfigure(&fgContext, &cfg.header);
    }

    ffxDestroyContext(&fgContext, nullptr);
    fgContext  = nullptr;
    generating = false;
}

void RTGL1::FrameGeneration::CreateHudlessImages(VkExtent2D size, VkFormat format)
{
    VkPhysicalDeviceMemoryProperties memProps = {};
    vkGetPhysicalDeviceMemoryProperties(physDevice, &memProps);

    for (uint32_t i = 0; i < HUDLESS_COUNT; i++)
    {
        VkImageCreateInfo info = {};
        info.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.flags         = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        info.imageType     = VK_IMAGE_TYPE_2D;
        info.format        = format;
        info.extent        = { size.width, size.height, 1 };
        info.mipLevels     = 1;
        info.arrayLayers   = 1;
        info.samples       = VK_SAMPLE_COUNT_1_BIT;
        info.tiling        = VK_IMAGE_TILING_OPTIMAL;
        info.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        info.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

        VkResult r = vkCreateImage(device, &info, nullptr, &hudless[i]);
        VK_CHECKERROR(r);

        VkMemoryRequirements req = {};
        vkGetImageMemoryRequirements(device, hudless[i], &req);

        uint32_t typeIndex = UINT32_MAX;
        for (uint32_t t = 0; t < memProps.memoryTypeCount; t++)
        {
            if ((req.memoryTypeBits & (1u << t)) &&
                (memProps.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            {
                typeIndex = t;
                break;
            }
        }
        if (typeIndex == UINT32_MAX)
        {
            for (uint32_t t = 0; t < memProps.memoryTypeCount; t++)
            {
                if (req.memoryTypeBits & (1u << t)) { typeIndex = t; break; }
            }
        }

        VkMemoryAllocateInfo alloc = {};
        alloc.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc.allocationSize  = req.size;
        alloc.memoryTypeIndex = typeIndex;

        r = vkAllocateMemory(device, &alloc, nullptr, &hudlessMemory[i]);
        VK_CHECKERROR(r);
        r = vkBindImageMemory(device, hudless[i], hudlessMemory[i], 0);
        VK_CHECKERROR(r);

        SET_DEBUG_NAME(device, hudless[i], VK_OBJECT_TYPE_IMAGE, "FSR frame generation HUD-less");
        hudlessLayout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    hudlessCurrent = 0;
}

void RTGL1::FrameGeneration::DestroyHudlessImages()
{
    for (uint32_t i = 0; i < HUDLESS_COUNT; i++)
    {
        if (hudless[i] != VK_NULL_HANDLE)
        {
            vkDestroyImage(device, hudless[i], nullptr);
            hudless[i] = VK_NULL_HANDLE;
        }
        if (hudlessMemory[i] != VK_NULL_HANDLE)
        {
            vkFreeMemory(device, hudlessMemory[i], nullptr);
            hudlessMemory[i] = VK_NULL_HANDLE;
        }
        hudlessLayout[i] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

void RTGL1::FrameGeneration::CopyHudless(VkCommandBuffer cmd, VkImage src, VkExtent2D srcSize)
{
    hudlessWrittenThisFrame = false;
    if (fgContext == nullptr || hudless[0] == VK_NULL_HANDLE)
    {
        return;
    }

    // double buffered: the proxy may still read the previous one while this frame is rendered
    hudlessCurrent = (hudlessCurrent + 1) % HUDLESS_COUNT;
    VkImage dst = hudless[hudlessCurrent];

    // same filter choice as Swapchain::BlitForPresent, so pixels outside the HUD match exactly
    VkFilter filter = VK_FILTER_LINEAR;
    if (std::abs(int(srcSize.width) - int(displaySize.width)) < 8 &&
        std::abs(int(srcSize.height) - int(displaySize.height)) < 8)
    {
        filter = VK_FILTER_NEAREST;
    }

    ImageBarrier(cmd, src,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    // ALL_COMMANDS also covers the interpolation that read this image two presents ago
    ImageBarrier(cmd, dst,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0, hudlessLayout[hudlessCurrent],
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    VkImageBlit region = {};
    region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.srcOffsets[1]  = { int32_t(srcSize.width), int32_t(srcSize.height), 1 };
    region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.dstOffsets[1]  = { int32_t(displaySize.width), int32_t(displaySize.height), 1 };
    vkCmdBlitImage(cmd, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, filter);

    ImageBarrier(cmd, src,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                 VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT,
                 VK_IMAGE_LAYOUT_GENERAL);
    ImageBarrier(cmd, dst,
                 VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    hudlessLayout[hudlessCurrent] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hudlessWrittenThisFrame       = true;
}

void RTGL1::FrameGeneration::Prepare(VkCommandBuffer cmd, uint32_t frameIndex,
                                     const std::shared_ptr<Framebuffers>& framebuffers,
                                     const RenderResolutionHelper& renderResolution,
                                     RgFloat2D jitter, float timeDeltaSeconds,
                                     float cameraNear, float cameraFar, float fovYRadians,
                                     const float invView[16],
                                     const RgDrawFrameFrameGenerationParams* pParams)
{
    generating = false;
    if (fgContext == nullptr || swapchainContext == nullptr)
    {
        return;
    }

    const bool enable = pParams && pParams->enable && hudlessWrittenThisFrame;

    // camera from the inverse view matrix (column-major; RTGL1 looks down -Z)
    const float pos[3]     = { invView[12], invView[13], invView[14] };
    const float right[3]   = { invView[0], invView[1], invView[2] };
    const float up[3]      = { invView[4], invView[5], invView[6] };
    const float forward[3] = { -invView[8], -invView[9], -invView[10] };

    bool reset = (pParams && pParams->resetHistory) || !wasEnabled || !hasPrevCamera;
    if (hasPrevCamera)
    {
        const float dx = pos[0] - prevCameraPos[0], dy = pos[1] - prevCameraPos[1], dz = pos[2] - prevCameraPos[2];
        if (dx * dx + dy * dy + dz * dz > CAMERA_CUT_DISTANCE * CAMERA_CUT_DISTANCE)
        {
            reset = true;
        }
    }
    memcpy(prevCameraPos, pos, sizeof(prevCameraPos));
    hasPrevCamera = true;
    wasEnabled    = enable;

    frameID++;

    uint32_t flags = 0;
    if (pParams && pParams->debugView)
    {
        flags |= FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_TEAR_LINES | FFX_FRAMEGENERATION_FLAG_DRAW_DEBUG_PACING_LINES;
    }

    ffxConfigureDescFrameGeneration cfg = {};
    cfg.header.type                        = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
    cfg.swapChain                          = (void*)proxySwapchain;
    cfg.presentCallback                    = nullptr;
    cfg.presentCallbackUserContext         = nullptr;
    cfg.frameGenerationCallback            = DispatchFrameGenerationCallback;
    cfg.frameGenerationCallbackUserContext = &fgContext;
    cfg.frameGenerationEnabled             = enable;
    // interpolation on the game queue: an 8 CU iGPU gains little from async compute
    cfg.allowAsyncWorkloads                = false;
    cfg.HUDLessColor = enable ? MakeResource(hudless[hudlessCurrent], displayFormat, displaySize, false) : FfxApiResource{};
    cfg.flags                              = flags;
    cfg.onlyPresentGenerated               = false;
    cfg.generationRect                     = { 0, 0, int32_t(displaySize.width), int32_t(displaySize.height) };
    cfg.frameID                            = frameID;

    ffxReturnCode_t r = ffxConfigure(&fgContext, &cfg.header);
    if (r != FFX_API_RETURN_OK || !enable)
    {
        hudlessWrittenThisFrame = false;
        return;
    }

    using FI = FramebufferImageIndex;
    const ResolutionState& rs = renderResolution.GetResolutionState();

    auto [depthImage, depthView, depthFormat, depthSize] = framebuffers->GetImageHandles(FI::FB_IMAGE_INDEX_DEPTH_NDC, frameIndex, rs);
    auto [mvImage, mvView, mvFormat, mvSize]             = framebuffers->GetImageHandles(FI::FB_IMAGE_INDEX_MOTION_DLSS, frameIndex, rs);

    for (VkImage img : { depthImage, mvImage })
    {
        ImageBarrier(cmd, img,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL,
                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    ffxDispatchDescFrameGenerationPrepareV2 prep = {};
    prep.header.type             = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2;
    prep.frameID                 = frameID;
    prep.flags                   = flags;
    prep.commandList             = cmd;
    prep.renderSize              = { rs.renderWidth, rs.renderHeight };
    // same conventions as the FSR upscaler dispatch (see FSR.cpp)
    prep.jitterOffset            = { -jitter.data[0], -jitter.data[1] };
    prep.motionVectorScale       = { float(rs.renderWidth), float(rs.renderHeight) };
    prep.frameTimeDelta          = timeDeltaSeconds * 1000.0f;
    prep.reset                   = reset;
    prep.cameraNear              = cameraNear;
    prep.cameraFar               = cameraFar;
    prep.cameraFovAngleVertical  = fovYRadians;
    prep.viewSpaceToMetersFactor = 0.0f; // as in AMD's sample
    prep.depth                   = MakeResource(depthImage, depthFormat, depthSize, false);
    prep.motionVectors           = MakeResource(mvImage, mvFormat, mvSize, false);
    memcpy(prep.cameraPosition, pos, sizeof(pos));
    memcpy(prep.cameraUp, up, sizeof(up));
    memcpy(prep.cameraRight, right, sizeof(right));
    memcpy(prep.cameraForward, forward, sizeof(forward));

    r = ffxDispatch(&fgContext, &prep.header);

    for (VkImage img : { depthImage, mvImage })
    {
        ImageBarrier(cmd, img,
                     VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
                     VK_IMAGE_LAYOUT_GENERAL);
    }

    generating              = (r == FFX_API_RETURN_OK);
    hudlessWrittenThisFrame = false;
}
