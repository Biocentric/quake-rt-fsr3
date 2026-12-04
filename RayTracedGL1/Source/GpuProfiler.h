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

#include <RTGL1/RTGL1.h>

namespace RTGL1
{

// Per-pass GPU time from timestamp queries. Results of a frame are read when the same
// frame index comes around again (its fence has been waited on), so it never stalls.
// Times are smoothed (exponential moving average) to make them readable.
class GpuProfiler
{
public:
    enum Stage : uint32_t
    {
        STAGE_SCENE_AS,         // geometry upload, acceleration structure build
        STAGE_SKY_RASTER,       // rasterized sky to cubemap / albedo
        STAGE_LIGHT_GRID,       // light grid, decals/portals submit
        STAGE_PRIMARY,          // primary rays + decals
        STAGE_REFL_REFR,        // reflection / refraction rays
        STAGE_DIRECT,           // initial reservoirs + direct illumination
        STAGE_INDIRECT,         // indirect illumination
        STAGE_VOLUMETRIC,       // volumetric rays
        STAGE_DENOISE,          // gradients, SVGF, scattering, exposure
        STAGE_COMPOSE,          // rasterized geometry, tonemapping, bloom prepare
        STAGE_UPSCALE,          // FSR / DLSS / blit
        STAGE_POSTFX,           // sharpening, bloom, post effects
        STAGE_HUD_PRESENT,      // HUD, wipe/CRT, blit to swapchain

        STAGE_COUNT
    };

    GpuProfiler(VkDevice device, VkPhysicalDevice physDevice, uint32_t graphicsQueueFamily);
    ~GpuProfiler();

    GpuProfiler(const GpuProfiler& other) = delete;
    GpuProfiler(GpuProfiler&& other) noexcept = delete;
    GpuProfiler& operator=(const GpuProfiler& other) = delete;
    GpuProfiler& operator=(GpuProfiler&& other) noexcept = delete;

    // Call right after the frame's fence was waited on and the cmd buffer was started.
    void BeginFrame(VkCommandBuffer cmd, uint32_t frameIndex);
    // Marks the end of a stage. Stages that were not marked in a frame are reported as 0.
    void Mark(VkCommandBuffer cmd, uint32_t frameIndex, Stage endedStage);

    void Fill(RgGpuTimings* pResult) const;

private:
    void ReadResults(uint32_t frameIndex);

    static constexpr uint32_t QUERIES_PER_FRAME = STAGE_COUNT + 1; // +1: frame start

    VkDevice    device;
    VkQueryPool pool;
    float       nsPerTick;
    bool        enabled;
    bool        frameHasQueries[MAX_FRAMES_IN_FLIGHT];

    float       stageMs[STAGE_COUNT];
    float       totalMs;
    uint32_t    sampleCount;
};

}
