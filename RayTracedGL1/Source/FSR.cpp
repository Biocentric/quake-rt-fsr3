// Copyright (c) 2022 Sultim Tsyrendashiev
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

// FSR through the FidelityFX API of AMD FSR SDK 2.4.0.
// Based on the FSR 3.1 integration by f1am3d (github.com/sdas234f23f/RayTracedGL1, v2.1.0),
// moved to SDK 2.4 (split loader/upscaler DLLs, VkDeviceContext backend, upscaler version
// descriptor) with an "use the best available provider" mode for FSR 4.

#include "FSR.h"

#include <ffx_api.h>
#include <ffx_upscale.h>
#include <vk/ffx_api_vk.h>

#include "RenderResolutionHelper.h"
#include "RgException.h"

#include <algorithm>
#include <cstdio>
#include <vector>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#endif

namespace
{
    void DebugOut(const char* msg)
    {
#ifdef _WIN32
        OutputDebugStringA(msg);
        OutputDebugStringA("\n");
#else
        fprintf(stderr, "%s\n", msg);
#endif
    }

    void FsrMessageCallback(uint32_t type, const wchar_t* msg)
    {
        char buf[512];
        snprintf(buf, sizeof(buf), "[FSR] type=%u: %ls", type, msg ? msg : L"");
        DebugOut(buf);
    }

    FfxApiSurfaceFormat MapVkFormat(VkFormat fmt)
    {
        switch (fmt)
        {
        case VK_FORMAT_R16G16B16A16_SFLOAT:        return FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT;
        case VK_FORMAT_R32G32B32A32_SFLOAT:        return FFX_API_SURFACE_FORMAT_R32G32B32A32_FLOAT;
        case VK_FORMAT_R32G32_SFLOAT:              return FFX_API_SURFACE_FORMAT_R32G32_FLOAT;
        case VK_FORMAT_R32_SFLOAT:                 return FFX_API_SURFACE_FORMAT_R32_FLOAT;
        case VK_FORMAT_R16G16_SFLOAT:              return FFX_API_SURFACE_FORMAT_R16G16_FLOAT;
        case VK_FORMAT_R16_SFLOAT:                 return FFX_API_SURFACE_FORMAT_R16_FLOAT;
        case VK_FORMAT_R8G8B8A8_UNORM:             return FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
        case VK_FORMAT_B8G8R8A8_UNORM:             return FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32:    return FFX_API_SURFACE_FORMAT_R11G11B10_FLOAT;
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32:   return FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM;
        case VK_FORMAT_R16G16_UINT:                return FFX_API_SURFACE_FORMAT_R16G16_UINT;
        default:                                   return FFX_API_SURFACE_FORMAT_UNKNOWN;
        }
    }

    constexpr RTGL1::FramebufferImageIndex OUTPUT_IMAGE_INDEX = RTGL1::FB_IMAGE_INDEX_UPSCALED_PONG;

    FfxApiResource ToFfxApiResource(
        RTGL1::FramebufferImageIndex fbImage, uint32_t frameIndex,
        const RTGL1::Framebuffers& framebuffers,
        const RTGL1::ResolutionState& resolutionState)
    {
        auto [image, view, format, sz] = framebuffers.GetImageHandles(fbImage, frameIndex, resolutionState);

        FfxApiResource res = {};
        res.resource = (void*)image;
        res.description.type     = FFX_API_RESOURCE_TYPE_TEXTURE2D;
        res.description.format   = MapVkFormat(format);
        res.description.width    = sz.width;
        res.description.height   = sz.height;
        res.description.depth    = 1;
        res.description.mipCount = 1;
        res.description.flags    = FFX_API_RESOURCE_FLAGS_NONE;
        res.description.usage    = (fbImage == OUTPUT_IMAGE_INDEX)
            ? FFX_API_RESOURCE_USAGE_UAV
            : FFX_API_RESOURCE_USAGE_READ_ONLY;
        res.state = (fbImage == OUTPUT_IMAGE_INDEX)
            ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS
            : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ;
        return res;
    }

    // FidelityFX expects read-only inputs in SHADER_READ_ONLY_OPTIMAL and the UAV in GENERAL;
    // RTGL1 keeps framebuffers in GENERAL. Forward: GENERAL -> FFX layouts, backwards: reverse.
    template <size_t N>
    void InsertBarriers(
        VkCommandBuffer cmd, uint32_t frameIndex,
        RTGL1::Framebuffers& framebuffers,
        const RTGL1::FramebufferImageIndex (&inputsAndOutput)[N],
        bool isBackwards,
        RTGL1::FramebufferImageIndex uavImage = OUTPUT_IMAGE_INDEX)
    {
        assert(std::find(std::begin(inputsAndOutput), std::end(inputsAndOutput), uavImage) != std::end(inputsAndOutput));

        constexpr VkPipelineStageFlags2 producers =
            VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT |
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        constexpr VkAccessFlags2 producerAccess =
            VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_READ_BIT |
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
            VK_ACCESS_2_TRANSFER_WRITE_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;

        VkImageMemoryBarrier2 barriers[N];
        for (size_t i = 0; i < N; i++)
        {
            auto& b = barriers[i];
            b = {};
            b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            b.srcStageMask = producers;
            b.srcAccessMask = producerAccess;
            b.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            b.dstAccessMask = inputsAndOutput[i] == uavImage ? VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_SHADER_READ_BIT : VK_ACCESS_2_SHADER_READ_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.newLayout = inputsAndOutput[i] == uavImage ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = framebuffers.GetImage(inputsAndOutput[i], frameIndex);
            b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            b.subresourceRange.baseMipLevel = 0;
            b.subresourceRange.levelCount = 1;
            b.subresourceRange.baseArrayLayer = 0;
            b.subresourceRange.layerCount = 1;

            if (isBackwards)
            {
                std::swap(b.srcStageMask, b.dstStageMask);
                std::swap(b.srcAccessMask, b.dstAccessMask);
                std::swap(b.oldLayout, b.newLayout);
                std::swap(b.srcQueueFamilyIndex, b.dstQueueFamilyIndex);
            }
        }

        VkDependencyInfoKHR depInfo = {};
        depInfo.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO_KHR;
        depInfo.imageMemoryBarrierCount = static_cast<uint32_t>(N);
        depInfo.pImageMemoryBarriers = barriers;

        RTGL1::svkCmdPipelineBarrier2KHR(cmd, &depInfo);
    }

    char MajorVersionFor(RgRenderUpscaleTechnique technique)
    {
        switch (technique)
        {
            case RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR2: return '2';
            case RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR3: return '3';
            default:                                   return 0; // AMD_FSR_LATEST: no pin
        }
    }
}

RTGL1::FSR::FSR(VkDevice _device, VkPhysicalDevice _physDevice, UserPrint* pUserPrint)
    : m_device(_device)
    , m_physDevice(_physDevice)
    , m_pUserPrint(pUserPrint)
    , m_context(nullptr)
    , m_requestedTechnique(RG_RENDER_UPSCALE_TECHNIQUE_NEAREST)
    , m_renderWidth(0)
    , m_renderHeight(0)
    , m_displayWidth(0)
    , m_displayHeight(0)
    , m_hasSize(false)
    , m_resetHistory(true)
    , m_opaqueCopied(false)
    , m_reactiveReady(false)
    , m_activeVersionName("FSR (inactive)")
{
}

RTGL1::FSR::~FSR()
{
    DestroyContext();
}

bool RTGL1::FSR::IsFsrTechnique(RgRenderUpscaleTechnique technique)
{
    return technique == RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR2 ||
           technique == RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR3 ||
           technique == RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR_LATEST;
}

void RTGL1::FSR::Print(const char* msg) const
{
    DebugOut(msg);
    if (m_pUserPrint)
    {
        m_pUserPrint->Print(msg);
    }
}

void RTGL1::FSR::SetUpscaleVersion(RgRenderUpscaleTechnique technique)
{
    if (!IsFsrTechnique(technique))
    {
        // FSR is not used, destroy the context (if any) and remember the technique
        m_requestedTechnique = technique;
        if (m_context)
        {
            vkDeviceWaitIdle(m_device);
            DestroyContext();
        }
        return;
    }

    if (technique == m_requestedTechnique && m_context)
    {
        return;
    }

    // The FidelityFX context is recreated on version change. Make sure the GPU
    // is no longer using the old context's resources before destroying them.
    vkDeviceWaitIdle(m_device);

    m_requestedTechnique = technique;
    RecreateContext();
}

void RTGL1::FSR::OnFramebuffersSizeChange(const ResolutionState& resolutionState)
{
    m_renderWidth   = resolutionState.renderWidth;
    m_renderHeight  = resolutionState.renderHeight;
    m_displayWidth  = resolutionState.upscaledWidth;
    m_displayHeight = resolutionState.upscaledHeight;
    m_hasSize = true;

    if (IsFsrTechnique(m_requestedTechnique))
    {
        RecreateContext();
    }
    else
    {
        DestroyContext();
    }
}

uint64_t RTGL1::FSR::FindVersionId(char majorVersion) const
{
    VkDeviceContext devCtx = {};
    devCtx.vkDevice         = m_device;
    devCtx.vkPhysicalDevice = m_physDevice;
    devCtx.vkDeviceProcAddr = vkGetDeviceProcAddr;

    ffxQueryDescGetVersions q = {};
    q.header.type    = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    q.device         = &devCtx;
    uint64_t count   = 0;
    q.outputCount    = &count;

    if (ffxQuery(nullptr, &q.header) != FFX_API_RETURN_OK || count == 0)
    {
        return 0;
    }

    std::vector<uint64_t>    ids(count);
    std::vector<const char*> names(count);
    q.versionIds   = ids.data();
    q.versionNames = names.data();

    if (ffxQuery(nullptr, &q.header) != FFX_API_RETURN_OK)
    {
        return 0;
    }

    // Version names are like "2.3.4", "3.1.6", "4.1.2". The loader lists the best one first.
    for (uint64_t i = 0; i < count; i++)
    {
        const char* name = names[i] ? names[i] : "";
        if (majorVersion == 0 || name[0] == majorVersion)
        {
            return ids[i];
        }
    }

    return 0;
}

bool RTGL1::FSR::IsUpscaleVersionAvailable(RgRenderUpscaleTechnique technique) const
{
    if (!IsFsrTechnique(technique))
    {
        return false;
    }
    return FindVersionId(MajorVersionFor(technique)) != 0;
}

void RTGL1::FSR::RecreateContext()
{
    DestroyContext();

    if (!m_hasSize)
    {
        return;
    }

    const char pinMajor  = MajorVersionFor(m_requestedTechnique);
    uint64_t   versionId = 0;

    if (pinMajor != 0)
    {
        versionId = FindVersionId(pinMajor);
        if (versionId == 0)
        {
            char buf[256];
            snprintf(buf, sizeof(buf),
                     "FSR: FSR %c is not offered by the FidelityFX DLLs, using the best available version",
                     pinMajor);
            Print(buf);
        }
    }

    VkDeviceContext devCtx = {};
    devCtx.vkDevice         = m_device;
    devCtx.vkPhysicalDevice = m_physDevice;
    devCtx.vkDeviceProcAddr = vkGetDeviceProcAddr;

    ffxCreateBackendVKDesc backendDesc = {};
    backendDesc.header.type   = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
    backendDesc.header.pNext  = nullptr;
    backendDesc.deviceContext = devCtx;

    // SDK 2.x: tell the runtime which upscaler API version we were built against
    ffxCreateContextDescUpscaleVersion apiVersionDesc = {};
    apiVersionDesc.header.type  = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    apiVersionDesc.header.pNext = &backendDesc.header;
    apiVersionDesc.version      = FFX_UPSCALER_VERSION;

    ffxOverrideVersion overrideDesc = {};
    overrideDesc.header.type  = FFX_API_DESC_TYPE_OVERRIDE_VERSION;
    overrideDesc.header.pNext = &apiVersionDesc.header;
    overrideDesc.versionId    = versionId;

    ffxCreateContextDescUpscale upscaleDesc = {};
    upscaleDesc.header.type    = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    // only pin a version, if a specific one was requested and found
    upscaleDesc.header.pNext   = versionId != 0 ? &overrideDesc.header : &apiVersionDesc.header;
    // FB_IMAGE_INDEX_FINAL is already tonemapped (ImageComposition::Finalize runs LPM before
    // upscaling), so the input is LDR: no HIGH_DYNAMIC_RANGE flag. Same flags as the
    // original, tested FSR 2.1 integration of RTGL1.
    upscaleDesc.flags          = FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
    upscaleDesc.maxRenderSize  = { m_renderWidth, m_renderHeight };
    upscaleDesc.maxUpscaleSize = { m_displayWidth, m_displayHeight };
    upscaleDesc.fpMessage      = FsrMessageCallback;

    ffxReturnCode_t r = ffxCreateContext(&m_context, &upscaleDesc.header, nullptr);
    if (r != FFX_API_RETURN_OK)
    {
        m_context = nullptr;
        char buf[128];
        snprintf(buf, sizeof(buf), "Failed to create FSR context (ffx return code %u)", unsigned(r));
        Print(buf);
        throw RgException(RG_GRAPHICS_API_ERROR, buf);
    }

    s_contextForJitter = m_context;
    m_resetHistory     = true;

    // Report which provider the loader actually attached: "4.x" means ML FSR 4,
    // "3.1.x" means this GPU/driver has no FSR 4 provider and fell back.
    ffxQueryGetProviderVersion pv = {};
    pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    ffxQuery(&m_context, &pv.header);

    snprintf(m_activeVersionName, sizeof(m_activeVersionName), "FSR %s", pv.versionName ? pv.versionName : "?");

    char buf[256];
    snprintf(buf, sizeof(buf), "FSR: active upscaler version %s (render %ux%u -> %ux%u)",
             pv.versionName ? pv.versionName : "unknown",
             m_renderWidth, m_renderHeight, m_displayWidth, m_displayHeight);
    Print(buf);
}

void RTGL1::FSR::DestroyContext()
{
    if (m_context)
    {
        ffxDestroyContext(&m_context, nullptr);
        m_context = nullptr;
    }
    s_contextForJitter = nullptr;
    snprintf(m_activeVersionName, sizeof(m_activeVersionName), "%s", "FSR (inactive)");
}

RTGL1::FramebufferImageIndex RTGL1::FSR::Apply(
    VkCommandBuffer cmd, uint32_t frameIndex,
    const std::shared_ptr<Framebuffers>& framebuffers,
    const RenderResolutionHelper& renderResolution,
    RgFloat2D jitterOffset,
    float timeDelta,
    float nearPlane, float farPlane, float fovVerticalRad)
{
    if (!m_context)
    {
        return FB_IMAGE_INDEX_FINAL;
    }

    assert(nearPlane > 0.0f && nearPlane < farPlane);

    using FI = RTGL1::FramebufferImageIndex;
    const ResolutionState& rs = renderResolution.GetResolutionState();

    FI images[] =
    {
        FI::FB_IMAGE_INDEX_FINAL,
        FI::FB_IMAGE_INDEX_DEPTH_NDC,
        FI::FB_IMAGE_INDEX_MOTION_DLSS,
        FI::FB_IMAGE_INDEX_FSR_REACTIVE,
        OUTPUT_IMAGE_INDEX
    };
    InsertBarriers(cmd, frameIndex, *framebuffers, images, false);

    ffxDispatchDescUpscale info = {};
    info.header.type        = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    info.commandList        = cmd;
    info.color              = ToFfxApiResource(FI::FB_IMAGE_INDEX_FINAL,       frameIndex, *framebuffers, rs);
    info.depth              = ToFfxApiResource(FI::FB_IMAGE_INDEX_DEPTH_NDC,   frameIndex, *framebuffers, rs);
    info.motionVectors      = ToFfxApiResource(FI::FB_IMAGE_INDEX_MOTION_DLSS, frameIndex, *framebuffers, rs);
    info.exposure           = {};
    // reactive mask from GenerateReactiveMask(): alpha-blended particles / sprites / explosions
    info.reactive           = m_reactiveReady
                                  ? ToFfxApiResource(FI::FB_IMAGE_INDEX_FSR_REACTIVE, frameIndex, *framebuffers, rs)
                                  : FfxApiResource{};
    info.transparencyAndComposition = {};
    info.output             = ToFfxApiResource(OUTPUT_IMAGE_INDEX, frameIndex, *framebuffers, rs);
    // Same sign convention as the original, tested FSR 2.1 integration of RTGL1
    // (RTGL1 adds the jitter to the pixel center, FSR expects the opposite direction).
    info.jitterOffset.x     = -jitterOffset.data[0];
    info.jitterOffset.y     = -jitterOffset.data[1];
    info.motionVectorScale.x = static_cast<float>(rs.renderWidth);
    info.motionVectorScale.y = static_cast<float>(rs.renderHeight);
    info.renderSize.width   = rs.renderWidth;
    info.renderSize.height  = rs.renderHeight;
    info.upscaleSize.width  = m_displayWidth;
    info.upscaleSize.height = m_displayHeight;
    // RCAS inside FSR replaces RTGL1's own CAS pass (see RenderResolutionHelper::IsCASInsideFSR)
    info.enableSharpening   = renderResolution.IsCASInsideFSR();
    info.sharpness          = renderResolution.GetSharpeningIntensity();
    info.frameTimeDelta     = timeDelta * 1000.0f; // RTGL1 keeps seconds, FSR expects milliseconds
    info.preExposure        = 1.0f;
    info.reset              = m_resetHistory;
    info.cameraNear         = nearPlane;
    info.cameraFar          = farPlane;
    info.cameraFovAngleVertical  = fovVerticalRad;
    info.viewSpaceToMetersFactor = 1.0f;
    info.flags              = 0;

    m_resetHistory  = false;
    m_opaqueCopied  = false;
    m_reactiveReady = false;

    ffxReturnCode_t r = ffxDispatch(&m_context, &info.header);
    if (r != FFX_API_RETURN_OK)
    {
        char buf[128];
        snprintf(buf, sizeof(buf), "[FSR] ffxDispatch failed: %u", unsigned(r));
        DebugOut(buf);
        InsertBarriers(cmd, frameIndex, *framebuffers, images, true);
        return FB_IMAGE_INDEX_FINAL;
    }

    InsertBarriers(cmd, frameIndex, *framebuffers, images, true);

    return OUTPUT_IMAGE_INDEX;
}

RgFloat2D RTGL1::FSR::GetJitter(const ResolutionState& resolutionState, uint32_t frameId)
{
    if (!s_contextForJitter)
    {
        return { 0, 0 };
    }

    ffxQueryDescUpscaleGetJitterPhaseCount phaseCountDesc = {};
    phaseCountDesc.header.type    = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
    phaseCountDesc.renderWidth    = resolutionState.renderWidth;
    phaseCountDesc.displayWidth   = resolutionState.upscaledWidth;
    int32_t phaseCount = 0;
    phaseCountDesc.pOutPhaseCount = &phaseCount;
    ffxQuery(&s_contextForJitter, &phaseCountDesc.header);

    if (phaseCount <= 0)
    {
        return { 0, 0 };
    }

    RgFloat2D jitter = {};
    ffxQueryDescUpscaleGetJitterOffset offsetDesc = {};
    offsetDesc.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET;
    offsetDesc.index       = static_cast<int32_t>(frameId % static_cast<uint32_t>(phaseCount));
    offsetDesc.phaseCount  = phaseCount;
    offsetDesc.pOutX       = &jitter.data[0];
    offsetDesc.pOutY       = &jitter.data[1];
    ffxQuery(&s_contextForJitter, &offsetDesc.header);

    return jitter;
}

void RTGL1::FSR::CopyOpaqueColor(VkCommandBuffer cmd, uint32_t frameIndex,
                                 const std::shared_ptr<Framebuffers>& framebuffers,
                                 const RenderResolutionHelper& renderResolution)
{
    m_opaqueCopied  = false;
    m_reactiveReady = false;
    if (!m_context)
    {
        return;
    }

    using FI = RTGL1::FramebufferImageIndex;
    const ResolutionState& rs = renderResolution.GetResolutionState();

    auto [srcImage, srcView, srcFormat, srcSize] = framebuffers->GetImageHandles(FI::FB_IMAGE_INDEX_FINAL, frameIndex, rs);
    auto [dstImage, dstView, dstFormat, dstSize] = framebuffers->GetImageHandles(FI::FB_IMAGE_INDEX_FINAL_OPAQUE, frameIndex, rs);

    const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    {
        VkImageMemoryBarrier2 b[2] = {};
        // FINAL: written by the checkerboard compute pass -> copy source
        b[0].sType         = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b[0].srcStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR;
        b[0].srcAccessMask = VK_ACCESS_2_SHADER_WRITE_BIT;
        b[0].dstStageMask  = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b[0].dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
        b[0].oldLayout     = VK_IMAGE_LAYOUT_GENERAL;
        b[0].newLayout     = VK_IMAGE_LAYOUT_GENERAL;
        b[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[0].image         = srcImage;
        b[0].subresourceRange = range;
        // FINAL_OPAQUE: previous readers (last frame's reactive generation) -> copy destination
        b[1]               = b[0];
        b[1].srcStageMask  = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b[1].srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        b[1].dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b[1].image         = dstImage;

        VkDependencyInfoKHR dep = {};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO_KHR;
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers = b;
        svkCmdPipelineBarrier2KHR(cmd, &dep);
    }

    VkImageCopy region = {};
    region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.extent         = { std::min(rs.renderWidth, std::min(srcSize.width, dstSize.width)),
                              std::min(rs.renderHeight, std::min(srcSize.height, dstSize.height)),
                              1 };
    vkCmdCopyImage(cmd, srcImage, VK_IMAGE_LAYOUT_GENERAL, dstImage, VK_IMAGE_LAYOUT_GENERAL, 1, &region);

    {
        VkImageMemoryBarrier2 b[2] = {};
        // FINAL: copy source -> rasterized geometry (color attachment) and compute passes
        b[0].sType         = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b[0].srcStageMask  = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
        b[0].srcAccessMask = 0;
        b[0].dstStageMask  = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                             VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        b[0].dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                             VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
        b[0].oldLayout     = VK_IMAGE_LAYOUT_GENERAL;
        b[0].newLayout     = VK_IMAGE_LAYOUT_GENERAL;
        b[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[0].image         = srcImage;
        b[0].subresourceRange = range;
        // FINAL_OPAQUE: copy destination -> read by the reactive mask generation
        b[1]               = b[0];
        b[1].srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b[1].dstStageMask  = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        b[1].dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        b[1].image         = dstImage;

        VkDependencyInfoKHR dep = {};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO_KHR;
        dep.imageMemoryBarrierCount = 2;
        dep.pImageMemoryBarriers = b;
        svkCmdPipelineBarrier2KHR(cmd, &dep);
    }

    m_opaqueCopied = true;
}

void RTGL1::FSR::GenerateReactiveMask(VkCommandBuffer cmd, uint32_t frameIndex,
                                      const std::shared_ptr<Framebuffers>& framebuffers,
                                      const RenderResolutionHelper& renderResolution)
{
    m_reactiveReady = false;
    if (!m_context || !m_opaqueCopied)
    {
        return;
    }

    using FI = RTGL1::FramebufferImageIndex;
    const ResolutionState& rs = renderResolution.GetResolutionState();

    FI images[] =
    {
        FI::FB_IMAGE_INDEX_FINAL_OPAQUE,
        FI::FB_IMAGE_INDEX_FINAL,
        FI::FB_IMAGE_INDEX_FSR_REACTIVE,
    };
    InsertBarriers(cmd, frameIndex, *framebuffers, images, false, FI::FB_IMAGE_INDEX_FSR_REACTIVE);

    ffxDispatchDescUpscaleGenerateReactiveMask desc = {};
    desc.header.type       = FFX_API_DISPATCH_DESC_TYPE_UPSCALE_GENERATEREACTIVEMASK;
    desc.commandList       = cmd;
    desc.colorOpaqueOnly   = ToFfxApiResource(FI::FB_IMAGE_INDEX_FINAL_OPAQUE, frameIndex, *framebuffers, rs);
    desc.colorPreUpscale   = ToFfxApiResource(FI::FB_IMAGE_INDEX_FINAL,        frameIndex, *framebuffers, rs);
    desc.outReactive       = ToFfxApiResource(FI::FB_IMAGE_INDEX_FSR_REACTIVE, frameIndex, *framebuffers, rs);
    desc.outReactive.description.usage = FFX_API_RESOURCE_USAGE_UAV;
    desc.outReactive.state             = FFX_API_RESOURCE_STATE_UNORDERED_ACCESS;
    desc.renderSize        = { rs.renderWidth, rs.renderHeight };
    // AMD sample defaults. Both inputs are the HDR image (before RTGL1's tonemapping),
    // so let the runtime tonemap before comparing.
    desc.scale             = 0.9f;
    desc.cutoffThreshold   = 0.2f;
    desc.binaryValue       = 0.9f;
    desc.flags             = FFX_UPSCALE_AUTOREACTIVEFLAGS_APPLY_TONEMAP |
                             FFX_UPSCALE_AUTOREACTIVEFLAGS_APPLY_THRESHOLD |
                             FFX_UPSCALE_AUTOREACTIVEFLAGS_USE_COMPONENTS_MAX;

    const ffxReturnCode_t r = ffxDispatch(&m_context, &desc.header);

    InsertBarriers(cmd, frameIndex, *framebuffers, images, true, FI::FB_IMAGE_INDEX_FSR_REACTIVE);

    m_reactiveReady = (r == FFX_API_RETURN_OK);
}
