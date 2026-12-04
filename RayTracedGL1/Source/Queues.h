// Copyright (c) 2020-2021 Sultim Tsyrendashiev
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

#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include "Common.h"

namespace RTGL1
{

class Queues
{
public:
    // A queue for the FSR frame generation proxy swapchain.
    struct ExtraQueue
    {
        uint32_t family   = UINT32_MAX;
        uint32_t index    = 0;
        VkQueue  queue    = VK_NULL_HANDLE;
        // false: it is the same VkQueue as one RTGL1 submits to, so submissions must be locked
        bool     dedicated = false;
    };

    // requestFrameGenerationQueues: also reserve the async compute, present and image acquire
    // queues the FSR frame generation swapchain needs (see HasFrameGenerationQueues).
    explicit Queues(VkPhysicalDevice physDevice, VkSurfaceKHR surface, bool requestFrameGenerationQueues = false);
    ~Queues();

    Queues(const Queues& other) = delete;
    Queues(Queues&& other) noexcept = delete;
    Queues& operator=(const Queues& other) = delete;
    Queues& operator=(Queues&& other) noexcept = delete;

    void SetDevice(VkDevice device);

    void GetDeviceQueueCreateInfos(std::vector<VkDeviceQueueCreateInfo> &outInfos) const;

    uint32_t GetIndexGraphics() const;
    uint32_t GetIndexCompute() const;
    uint32_t GetIndexTransfer() const;
    VkQueue GetGraphics() const;
    VkQueue GetCompute() const;
    VkQueue GetTransfer() const;

    // Frame generation queues. The present queue must be dedicated (vkQueuePresentKHR on it
    // can't be synchronized from outside), the others may be shared with RTGL1's queues.
    bool HasFrameGenerationQueues() const;
    const ExtraQueue& GetFrameGenerationPresent() const      { return fgPresent; }
    const ExtraQueue& GetFrameGenerationAsyncCompute() const { return fgAsyncCompute; }
    const ExtraQueue& GetFrameGenerationImageAcquire() const { return fgImageAcquire; }

    // External synchronization of a VkQueue (vkQueueSubmit / vkQueueWaitIdle / vkQueuePresentKHR),
    // needed because the frame generation swapchain submits from its own thread.
    std::recursive_mutex& GetLock(VkQueue queue);

private:
    void PickFrameGenerationQueues(VkPhysicalDevice physDevice, VkSurfaceKHR surface);

    std::vector<VkQueueFamilyProperties> queueFamilyProperties;
    // how many queues are requested from each family
    std::vector<uint32_t> usedPerFamily;
    std::vector<float> queuePriorities;

    uint32_t indexGraphics;
    uint32_t indexCompute;
    uint32_t indexTransfer;

    VkQueue graphics;
    VkQueue compute;
    VkQueue transfer;

    ExtraQueue fgPresent;
    ExtraQueue fgAsyncCompute;
    ExtraQueue fgImageAcquire;

    std::mutex lockMapMutex;
    std::map<VkQueue, std::unique_ptr<std::recursive_mutex>> locks;
};

}
