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

#pragma once

#include "Common.h"
#include "Framebuffers.h"
#include "Queues.h"
#include "UserFunction.h"

#include <RTGL1/RTGL1.h>

#include <memory>

/// Opaque FidelityFX API context handle (ffx_api/ffx_api.h: typedef void* ffxContext)
using ffxContext = void*;

namespace RTGL1
{

class RenderResolutionHelper;

// AMD FSR frame generation (FSR SDK 2.4) through its Vulkan proxy swapchain.
//
// The proxy swapchain replaces vkCreateSwapchainKHR / vkGetSwapchainImagesKHR /
// vkAcquireNextImageKHR / vkQueuePresentKHR. On present it generates a frame between the
// previous and the current one (on the game queue) and presents both from its own thread,
// paced. The HUD is kept out of the interpolation by giving it a copy of the frame made
// right before the HUD is drawn ("HUD-less" image).
class FrameGeneration
{
public:
    FrameGeneration(VkDevice device, VkPhysicalDevice physDevice, std::shared_ptr<Queues> queues, UserPrint* pUserPrint);
    ~FrameGeneration();

    FrameGeneration(const FrameGeneration& other) = delete;
    FrameGeneration(FrameGeneration&& other) noexcept = delete;
    FrameGeneration& operator=(const FrameGeneration& other) = delete;
    FrameGeneration& operator=(FrameGeneration&& other) noexcept = delete;

    // --- proxy swapchain, used by Swapchain ---

    // *pInOutSwapchain == VK_NULL_HANDLE: create the proxy swapchain.
    // Otherwise it must be the proxy swapchain: it is recreated in place (resize, vsync).
    // Returns false if the FidelityFX runtime refused; the caller then uses a normal swapchain.
    bool CreateSwapchain(VkSwapchainCreateInfoKHR info, VkSwapchainKHR* pInOutSwapchain);
    // Destroys the frame generation context, the swapchain context and the proxy swapchain.
    void DestroySwapchain(VkSwapchainKHR proxySwapchain);
    bool HasSwapchain() const { return swapchainContext != nullptr; }

    VkResult GetSwapchainImages(VkSwapchainKHR swapchain, uint32_t* pCount, VkImage* pImages) const;
    VkResult AcquireNextImage(VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* pIndex) const;
    VkResult QueuePresent(VkQueue queue, const VkPresentInfoKHR* pPresentInfo) const;

    // Must be called before anything that needs all queues idle (vkDeviceWaitIdle, swapchain recreation).
    void WaitForPresents();

    // --- per frame, used by VulkanDevice ---

    // Copy of the frame right before the HUD is drawn into it. src: GENERAL layout.
    void CopyHudless(VkCommandBuffer cmd, VkImage src, VkExtent2D srcSize);
    // Configure + prepare dispatch. Call once per frame, after the frame (incl. HUD) is recorded.
    void Prepare(VkCommandBuffer cmd, uint32_t frameIndex,
                 const std::shared_ptr<Framebuffers>& framebuffers,
                 const RenderResolutionHelper& renderResolution,
                 RgFloat2D jitter, float timeDeltaSeconds,
                 float cameraNear, float cameraFar, float fovYRadians,
                 const float invView[16],
                 const RgDrawFrameFrameGenerationParams* pParams);

    bool IsGenerating() const { return generating; }

private:
    void CreateFrameGenerationContext(VkExtent2D displaySize, VkFormat format);
    void DestroyFrameGenerationContext();
    void CreateHudlessImages(VkExtent2D size, VkFormat format);
    void DestroyHudlessImages();
    void Print(const char* msg) const;

private:
    VkDevice                device;
    VkPhysicalDevice        physDevice;
    std::shared_ptr<Queues> queues;
    UserPrint*              pUserPrint;

    ffxContext              swapchainContext;
    ffxContext              fgContext;
    VkSwapchainKHR          proxySwapchain;

    // replacement functions from ffxQueryDescSwapchainReplacementFunctionsVK
    PFN_vkGetSwapchainImagesKHR pfnGetSwapchainImages;
    PFN_vkAcquireNextImageKHR   pfnAcquireNextImage;
    PFN_vkQueuePresentKHR       pfnQueuePresent;
    void*                       pfnCreateSwapchainFFX;   // PFN_vkCreateSwapchainFFXAPI
    void*                       pfnDestroySwapchainFFX;  // PFN_vkDestroySwapchainFFXAPI

    VkExtent2D              displaySize;
    VkFormat                displayFormat;

    static constexpr uint32_t HUDLESS_COUNT = 2;
    VkImage                 hudless[HUDLESS_COUNT];
    VkDeviceMemory          hudlessMemory[HUDLESS_COUNT];
    VkImageLayout           hudlessLayout[HUDLESS_COUNT];
    uint32_t                hudlessCurrent;
    bool                    hudlessWrittenThisFrame;

    uint64_t                frameID;
    bool                    generating;
    bool                    wasEnabled;
    bool                    hasPrevCamera;
    float                   prevCameraPos[3];
};

}
