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

#include "Queues.h"

#include <algorithm>

using namespace RTGL1;

uint32_t Queues::GetIndexGraphics() const
{
    return indexGraphics;
}

uint32_t Queues::GetIndexCompute() const
{
    return indexCompute;
}

uint32_t Queues::GetIndexTransfer() const
{
    return indexTransfer;
}

VkQueue Queues::GetGraphics() const
{
    return graphics;
}

VkQueue Queues::GetCompute() const
{
    return compute;
}

VkQueue Queues::GetTransfer() const
{
    return transfer;
}

Queues::Queues(VkPhysicalDevice physDevice, VkSurfaceKHR surface, bool requestFrameGenerationQueues) :
    indexGraphics(UINT32_MAX),
    indexCompute(UINT32_MAX),
    indexTransfer(UINT32_MAX),
    graphics(VK_NULL_HANDLE),
    compute(VK_NULL_HANDLE),
    transfer(VK_NULL_HANDLE)
{
    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physDevice, &queueFamilyCount, nullptr);
    assert(queueFamilyCount > 0);

    queueFamilyProperties.resize(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physDevice, &queueFamilyCount, queueFamilyProperties.data());

    for (uint32_t i = 0; i < queueFamilyProperties.size(); i++)
    {
        auto flags = queueFamilyProperties[i].queueFlags;

        VkBool32 presentSupported;
        VkResult r = vkGetPhysicalDeviceSurfaceSupportKHR(physDevice, i, surface, &presentSupported);
        VK_CHECKERROR(r);

        if ((flags & VK_QUEUE_GRAPHICS_BIT) != 0 &&
            (flags & VK_QUEUE_COMPUTE_BIT)  != 0 &&
            (flags & VK_QUEUE_TRANSFER_BIT) != 0 &&
            presentSupported)
        {
            indexGraphics = i;
        }

        if ((flags & VK_QUEUE_GRAPHICS_BIT) == 0 &&
            (flags & VK_QUEUE_COMPUTE_BIT)  != 0 &&
            (flags & VK_QUEUE_TRANSFER_BIT) == 0)
        {
            indexCompute = i;
        }

        if ((flags & VK_QUEUE_GRAPHICS_BIT) == 0 &&
            (flags & VK_QUEUE_COMPUTE_BIT)  == 0 &&
            (flags & VK_QUEUE_TRANSFER_BIT) != 0)
        {
            indexTransfer = i;
        }
    }

    assert(indexGraphics != UINT32_MAX);

    if (indexCompute == UINT32_MAX)
    {
        indexCompute = indexGraphics;
    }

    if (indexTransfer == UINT32_MAX)
    {
        indexTransfer = indexGraphics;
    }

    // RTGL1's own queues: index 0 of their families
    usedPerFamily.assign(queueFamilyCount, 0);
    usedPerFamily[indexGraphics] = 1;
    usedPerFamily[indexCompute]  = 1;
    usedPerFamily[indexTransfer] = 1;

    if (requestFrameGenerationQueues)
    {
        PickFrameGenerationQueues(physDevice, surface);
    }

    uint32_t maxCount = 1;
    for (uint32_t u : usedPerFamily)
    {
        maxCount = std::max(maxCount, u);
    }
    queuePriorities.assign(maxCount, 0.0f);
}

// Same preferences as AMD's own FSR sample (Cauldron2 DeviceInternal).
void Queues::PickFrameGenerationQueues(VkPhysicalDevice physDevice, VkSurfaceKHR surface)
{
    const uint32_t familyCount = static_cast<uint32_t>(queueFamilyProperties.size());

    auto hasFree = [&](uint32_t f) {
        return usedPerFamily[f] < queueFamilyProperties[f].queueCount;
    };
    auto supportsPresent = [&](uint32_t f) {
        VkBool32 s = VK_FALSE;
        return vkGetPhysicalDeviceSurfaceSupportKHR(physDevice, f, surface, &s) == VK_SUCCESS && s;
    };
    auto take = [&](ExtraQueue& q, uint32_t f) {
        q.family    = f;
        q.index     = usedPerFamily[f]++;
        q.dedicated = true;
    };
    auto pick = [&](ExtraQueue& q, auto predicate) {
        if (q.family != UINT32_MAX)
        {
            return;
        }
        for (uint32_t f = 0; f < familyCount; f++)
        {
            if (hasFree(f) && predicate(queueFamilyProperties[f].queueFlags, f))
            {
                take(q, f);
                return;
            }
        }
    };

    constexpr VkQueueFlags G = VK_QUEUE_GRAPHICS_BIT;
    constexpr VkQueueFlags C = VK_QUEUE_COMPUTE_BIT;
    constexpr VkQueueFlags T = VK_QUEUE_TRANSFER_BIT;

    // present: graphics or compute family that can present, else any transfer-capable that can present
    pick(fgPresent, [&](VkQueueFlags fl, uint32_t f) { return (fl & (G | C)) != 0 && supportsPresent(f); });
    pick(fgPresent, [&](VkQueueFlags fl, uint32_t f) { return (fl & (G | C | T)) != 0 && supportsPresent(f); });

    // image acquire: no capability needed, prefer the least capable family
    pick(fgImageAcquire, [&](VkQueueFlags fl, uint32_t) { return (fl & (G | C | T)) == 0; });
    pick(fgImageAcquire, [&](VkQueueFlags fl, uint32_t) { return (fl & (G | C)) == 0; });
    pick(fgImageAcquire, [&](VkQueueFlags fl, uint32_t) { return (fl & G) == 0; });

    // async compute: compute-only family, else any compute family
    pick(fgAsyncCompute, [&](VkQueueFlags fl, uint32_t) { return (fl & C) != 0 && (fl & G) == 0; });
    pick(fgAsyncCompute, [&](VkQueueFlags fl, uint32_t) { return (fl & C) != 0; });

    // no free queue: share one of RTGL1's queues (submissions are then locked)
    if (fgImageAcquire.family == UINT32_MAX)
    {
        fgImageAcquire.family    = indexTransfer;
        fgImageAcquire.index     = 0;
        fgImageAcquire.dedicated = false;
    }
    if (fgAsyncCompute.family == UINT32_MAX)
    {
        fgAsyncCompute.family    = indexCompute;
        fgAsyncCompute.index     = 0;
        fgAsyncCompute.dedicated = false;
    }
}

bool Queues::HasFrameGenerationQueues() const
{
    return fgPresent.family != UINT32_MAX && fgPresent.dedicated && fgPresent.queue != VK_NULL_HANDLE &&
           fgAsyncCompute.queue != VK_NULL_HANDLE && fgImageAcquire.queue != VK_NULL_HANDLE;
}

std::recursive_mutex& Queues::GetLock(VkQueue queue)
{
    std::lock_guard<std::mutex> guard(lockMapMutex);

    auto& m = locks[queue];
    if (!m)
    {
        m = std::make_unique<std::recursive_mutex>();
    }
    return *m;
}

Queues::~Queues()
{}

void Queues::SetDevice(VkDevice device)
{
    vkGetDeviceQueue(device, indexGraphics, 0, &graphics);
    vkGetDeviceQueue(device, indexCompute, 0, &compute);
    vkGetDeviceQueue(device, indexTransfer, 0, &transfer);

    for (ExtraQueue* q : { &fgPresent, &fgAsyncCompute, &fgImageAcquire })
    {
        if (q->family != UINT32_MAX)
        {
            vkGetDeviceQueue(device, q->family, q->index, &q->queue);
        }
    }
}

void Queues::GetDeviceQueueCreateInfos(std::vector<VkDeviceQueueCreateInfo>& outInfos) const
{
    for (uint32_t f = 0; f < usedPerFamily.size(); f++)
    {
        if (usedPerFamily[f] == 0)
        {
            continue;
        }

        VkDeviceQueueCreateInfo queueInfo = {};
        queueInfo.sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueInfo.queueFamilyIndex = f;
        queueInfo.queueCount       = usedPerFamily[f];
        queueInfo.pQueuePriorities = queuePriorities.data();
        outInfos.push_back(queueInfo);
    }
}
