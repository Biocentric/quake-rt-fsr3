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

#pragma once

#include "Framebuffers.h"
#include "UserFunction.h"

#include <string>

/// Opaque FidelityFX API context handle (ffx_api/ffx_api.h: typedef void* ffxContext)
using ffxContext = void*;

namespace RTGL1
{
    class RenderResolutionHelper;

    // AMD FSR through the FidelityFX API (AMD FSR SDK 2.4: amd_fidelityfx_loader_vk.dll
    // + amd_fidelityfx_upscaler_vk.dll).
    //
    //   RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR2       -> pin the FSR 2.x provider
    //   RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR3       -> pin the FSR 3.1.x provider
    //   RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR_LATEST -> no pin: the loader picks the best provider
    //                                                 for this GPU (FSR 4.x where the driver/DLL
    //                                                 supports it, otherwise FSR 3.1.x)
    class FSR : public IFramebuffersDependency
    {
    public:
        FSR(VkDevice device, VkPhysicalDevice physDevice, UserPrint* pUserPrint);
        ~FSR() override;

        FSR(const FSR& other) = delete;
        FSR(FSR&& other) noexcept = delete;
        FSR& operator=(const FSR& other) = delete;
        FSR& operator=(FSR&& other) noexcept = delete;

        static bool IsFsrTechnique(RgRenderUpscaleTechnique technique);

        // Selects which FSR version to use. Recreates the FidelityFX context if the version changed.
        void SetUpscaleVersion(RgRenderUpscaleTechnique technique);

        void OnFramebuffersSizeChange(const ResolutionState &resolutionState) override;

        FramebufferImageIndex Apply(
            VkCommandBuffer cmd, uint32_t frameIndex,
            const std::shared_ptr<Framebuffers> &framebuffers,
            const RenderResolutionHelper &renderResolution,
            RgFloat2D jitterOffset,
            float timeDelta,
            float nearPlane, float farPlane, float fovVerticalRad);

        static RgFloat2D GetJitter(const ResolutionState &resolutionState, uint32_t frameId);

        // Reactive mask (tells FSR where alpha-blended geometry is: particles, sprites, explosions):
        // 1) copy FINAL right before rasterized geometry is drawn into it,
        // 2) after that geometry, let the FidelityFX runtime compare both images.
        // Both are no-ops if FSR is not active. Apply() uses the mask if step 2 ran this frame.
        void CopyOpaqueColor(VkCommandBuffer cmd, uint32_t frameIndex,
                             const std::shared_ptr<Framebuffers> &framebuffers,
                             const RenderResolutionHelper &renderResolution);
        void GenerateReactiveMask(VkCommandBuffer cmd, uint32_t frameIndex,
                                  const std::shared_ptr<Framebuffers> &framebuffers,
                                  const RenderResolutionHelper &renderResolution);

        // Checks whether the FidelityFX DLLs offer a provider for the requested technique on this device.
        bool IsUpscaleVersionAvailable(RgRenderUpscaleTechnique technique) const;

        // "FSR 3.1.6" etc. of the current context, or "FSR (inactive)"
        const char* GetActiveVersionName() const { return m_activeVersionName; }

    private:
        void RecreateContext();
        void DestroyContext();
        // majorVersion: '2', '3', '4'... Returns 0 if not found.
        uint64_t FindVersionId(char majorVersion) const;
        void Print(const char* msg) const;

        VkDevice         m_device;
        VkPhysicalDevice m_physDevice;
        UserPrint*       m_pUserPrint;

        ffxContext       m_context;
        // Version requested by the application (never changed by fallback)
        RgRenderUpscaleTechnique m_requestedTechnique;

        uint32_t         m_renderWidth;
        uint32_t         m_renderHeight;
        uint32_t         m_displayWidth;
        uint32_t         m_displayHeight;

        bool             m_hasSize;
        bool             m_resetHistory;
        bool             m_opaqueCopied;
        bool             m_reactiveReady;
        char             m_activeVersionName[32];

        static inline ffxContext s_contextForJitter = nullptr;
    };
}
