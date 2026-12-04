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

#include "GpuProfiler.h"

#include <cstring>
#include <vector>

namespace
{
    const char* const STAGE_NAMES[RTGL1::GpuProfiler::STAGE_COUNT] = {
        "scene/AS build",
        "sky raster",
        "light grid",
        "primary rays",
        "refl/refr rays",
        "direct light",
        "indirect light",
        "volumetric",
        "denoise",
        "compose/tonemap",
        "upscale (FSR)",
        "post effects",
        "HUD/present",
    };

    constexpr float EMA_ALPHA = 0.05f;
}

RTGL1::GpuProfiler::GpuProfiler(VkDevice _device, VkPhysicalDevice physDevice, uint32_t graphicsQueueFamily)
    : device(_device)
    , pool(VK_NULL_HANDLE)
    , nsPerTick(0.0f)
    , enabled(false)
    , frameHasQueries{}
    , stageMs{}
    , totalMs(0.0f)
    , sampleCount(0)
{
    VkPhysicalDeviceProperties props = {};
    vkGetPhysicalDeviceProperties(physDevice, &props);

    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physDevice, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physDevice, &familyCount, families.data());

    const bool validBits = graphicsQueueFamily < familyCount && families[graphicsQueueFamily].timestampValidBits > 0;
    if (!validBits || props.limits.timestampPeriod <= 0.0f)
    {
        return;
    }

    nsPerTick = props.limits.timestampPeriod;

    VkQueryPoolCreateInfo info = {};
    info.sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType  = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = QUERIES_PER_FRAME * MAX_FRAMES_IN_FLIGHT;

    if (vkCreateQueryPool(device, &info, nullptr, &pool) == VK_SUCCESS)
    {
        enabled = true;
    }
}

RTGL1::GpuProfiler::~GpuProfiler()
{
    if (pool != VK_NULL_HANDLE)
    {
        vkDestroyQueryPool(device, pool, nullptr);
    }
}

void RTGL1::GpuProfiler::ReadResults(uint32_t frameIndex)
{
    if (!frameHasQueries[frameIndex])
    {
        return;
    }

    // pairs of (timestamp, availability)
    uint64_t data[QUERIES_PER_FRAME * 2] = {};

    VkResult r = vkGetQueryPoolResults(device,
                                       pool,
                                       frameIndex * QUERIES_PER_FRAME,
                                       QUERIES_PER_FRAME,
                                       sizeof(data),
                                       data,
                                       2 * sizeof(uint64_t),
                                       VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (r != VK_SUCCESS && r != VK_NOT_READY)
    {
        return;
    }

    // query 0: frame start; query i+1: end of stage i
    if (data[1] == 0)
    {
        return;
    }

    float    frameStageMs[STAGE_COUNT] = {};
    uint64_t prev  = data[0];
    uint64_t first = data[0];
    uint64_t last  = data[0];

    for (uint32_t s = 0; s < STAGE_COUNT; s++)
    {
        const uint64_t t     = data[(s + 1) * 2];
        const bool     avail = data[(s + 1) * 2 + 1] != 0;
        if (!avail || t < prev)
        {
            continue;
        }
        frameStageMs[s] = float(double(t - prev) * double(nsPerTick) * 1e-6);
        prev = t;
        last = t;
    }

    const float frameTotalMs = float(double(last - first) * double(nsPerTick) * 1e-6);

    const float a = sampleCount == 0 ? 1.0f : EMA_ALPHA;
    for (uint32_t s = 0; s < STAGE_COUNT; s++)
    {
        stageMs[s] = stageMs[s] + a * (frameStageMs[s] - stageMs[s]);
    }
    totalMs = totalMs + a * (frameTotalMs - totalMs);
    sampleCount++;
}

void RTGL1::GpuProfiler::BeginFrame(VkCommandBuffer cmd, uint32_t frameIndex)
{
    if (!enabled)
    {
        return;
    }

    ReadResults(frameIndex);

    vkCmdResetQueryPool(cmd, pool, frameIndex * QUERIES_PER_FRAME, QUERIES_PER_FRAME);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, frameIndex * QUERIES_PER_FRAME);
    frameHasQueries[frameIndex] = true;
}

void RTGL1::GpuProfiler::Mark(VkCommandBuffer cmd, uint32_t frameIndex, Stage endedStage)
{
    if (!enabled || !frameHasQueries[frameIndex] || endedStage >= STAGE_COUNT)
    {
        return;
    }

    vkCmdWriteTimestamp(cmd,
                        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                        pool,
                        frameIndex * QUERIES_PER_FRAME + 1 + endedStage);
}

void RTGL1::GpuProfiler::Fill(RgGpuTimings* pResult) const
{
    pResult->available  = enabled && sampleCount > 0;
    pResult->stageCount = STAGE_COUNT;
    for (uint32_t s = 0; s < STAGE_COUNT && s < RG_GPU_TIMINGS_MAX_STAGES; s++)
    {
        pResult->stageNames[s] = STAGE_NAMES[s];
        pResult->stageMs[s]    = stageMs[s];
    }
    pResult->totalMs = totalMs;
}
