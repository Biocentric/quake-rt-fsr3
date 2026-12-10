# Quake: Ray Traced on an AMD Radeon 760M handheld: upscaler upgrade and APU speed plan

Written 2026-12-03. Nothing has been built or measured yet. This plan comes from reading the source and checking what AMD and the community have released as of this date.

**Status (2026-12-03):** Phase 1 core is in this repository: FSR SDK 2.4 with best-available provider selection, plus the `rt_fsr_version` cvar. It is built by CI and has not yet been tested on hardware. Reactive and transparency masks (Phase 1, step 4) are still open. The Phase 0 preset ships as `package/id1/handheld.cfg`.

**Status 2026-12-04:**
- **Phase 0 result on the handheld:** 40 fps at max TDP, with all tweaks, lowered output resolution and FSR Ultra Performance. It works, but it is at the power and heat limit.
- **v0.2.0 adds:**
  - FSR reactive mask (Phase 1, step 4), via a FINAL copy plus FidelityFX generate-reactive. `rt_fsr_reactive` toggles it.
  - `rt_gputimes`: a per-stage GPU timer. This is the Phase 3 "profile first" tool, so it runs on the handheld itself, no RGP needed.
  - `handheld-eco.cfg`: 28 % render scale, no bloom, no chromatic aberration, no volumetrics.
- **v0.3.0 (Phase 4, built in):** in-game FSR frame generation via the FSR SDK 2.4 Vulkan proxy swapchain. The user prefers this over AMD Software/AFMF. Enabled at startup with `rt_framegen 1` (`Play-Handheld-FrameGen.bat`). It uses a HUD-less copy for the HUD, runs interpolation on the game queue (no async), and adds extra present/async/acquire queues. It is the riskiest change: it replaces the swapchain path. Without `rt_framegen 1`, behaviour is the same as v0.2.
- **v0.4.0 (Steam):** achievements, play time and rich presence through the user's own Steam copy of Quake (app 2310).
  - `vkquake-rt/Quake/steam.c` is ported from Ironwail / vkQuake 1.35+ (GPL-2.0+). It loads `<Quake>/rerelease/steam_api64.dll` at runtime and forwards `svc_achievement` from the rerelease game code. Console command `steam_status`; `-nosteam` turns it off.
  - The 1996 data has no achievements. `Copy-Steam-Expansions` now also copies `rerelease/id1` into `remaster/`. `Play-Remaster.bat` and the add-on launchers run with `-game remaster` underneath, and the original `id1` stays as it is.
  - To check on hardware: that `steam_status` says connected, and that the remaster maps and models look right with the RT materials.
- **Next:** get `rt_gputimes` output from the handheld in a busy scene, then pick the Phase 3 item that targets the largest stage. At UP the output-resolution stages (FSR, post effects, HUD) are expected to dominate, which would make a lower output resolution the next lever.

---

## 1. Executive summary

- **What the mod ships with today.** vkQuake-RT 1.0.2-AMD (Oct 2022) uses RayTracedGL1 (RTGL1) from the `quake` branch, with **FSR 2.1.0** linked in statically. The menu even calls it "FSR 2.0". The upscaler gets no reactive mask and no transparency mask, so particles, water and explosions smear more than they need to. Neither repo has had a commit since Feb 2023.
- **Can the upscaler be upgraded? Yes, and most of the work already exists.** A community fork of RTGL1 (`sdas234f23f/RayTracedGL1`, `quake` branch, v2.1.0, Aug 2026) has already replaced FSR 2.1 with **FSR 3.1 through AMD's unified FidelityFX API (FFX API)**. It also fixes an AMD memory crash and a denoiser ghosting bug. Moving it from SDK 1.1.4 to **AMD FSR SDK 2.4.0** (28 Oct 2026, the first SDK release with Vulkan at feature parity) is a small step. That gets us FSR 3.1.6, and the code path that loads FSR 4.1.2.
- **The catch: FSR 4.1 does not officially support the 760M.** AMD's FSR 4.1 list covers RX 9000/7000/6000, Strix Halo, and a "Lite" model for Strix Point, Z2 Extreme and Z2 A. **Phoenix and Hawk Point (760M, 780M, Z1, Z1 Extreme) are not on it.** On Windows, an SDK 2.4 build will quietly fall back to FSR 3.1.6 on your GPU. It switches to FSR 4 automatically if AMD ever adds Phoenix, with no code change. On **Linux**, an experimental bridge (`ffx-vk-linux`, Nov 2026) can force AMD's **FSR 4 Lite** model onto any RDNA2/3 GPU. Nobody has tested that on Phoenix yet.
- **FSR 4 does not make the upscaler itself faster. It makes it slower.** My scaled estimates for 1280x800 output: FSR 3.1 ≈ 1–1.5 ms, FSR 4 Lite ≈ 2–3 ms, full FSR 4 ≈ 4–6 ms. The fps gain only comes if FSR 4 looks good enough to drop a quality step, for example Performance instead of Balanced. Path tracing cost scales with the number of rendered pixels, so one step down saves far more than FSR 4 costs. On a 760M, Lite is the only FSR 4 variant that can plausibly pay for itself. The full model at 1080p+ output (≈8–10 ms) will be a net loss.
- **Settings matter more than the upscaler.** The cheapest gains need no code:
  - Output at 1280x800 instead of the panel's native 1080p/1200p, and let the driver (RSR) or gamescope upscale to the panel.
  - Use FSR Performance instead of the default Balanced.
  - Lower the ray-tracing cost settings: simple fog instead of ray-traced volumetrics, one reflection bounce instead of two, fewer shadow rays.
  - On a shared-power APU, give the GPU the power budget: high TDP profile, CPU boost off, a large UMA frame buffer.
  - Fallback: classic lightmap mode (`F` key).
  - My guess is 1.5–2.5x over defaults at native resolution. This is not measured.
- **Code-level speed-ups for an iGPU** come after that, each gated on a profiler capture:
  - indirect lighting at half resolution or checkerboard
  - half-resolution volumetrics
  - trimming any-hit shader work
  - A/B testing an inline ray-query path (a community patch already exists)
  - FP16 framebuffers to save memory bandwidth
  - dynamic resolution. RTGL1 currently stalls and reallocates every buffer when the render size changes, so this needs rework first.
- **Frame generation:** AFMF 2 in the Adrenalin driver (Windows, supports Vulkan and 700M iGPUs) costs no work and is worth a try once the base frame rate is at least ~40 fps. Integrating FSR 3.1 frame generation into RTGL1 is possible but expensive.
- **Recommended order:**
  1. Phase 0 settings (an evening).
  2. Phase 1: FSR 3.1.6 on SDK 2.4 with proper masks (a few evenings).
  3. Phase 2: FSR 4 Lite experiment, only if the handheld runs Linux.
  4. Phase 3 optimizations, guided by the profiler.

  Measure every step with the same timedemo.

---

## 2. What's in the box today (from the source)

| Item | Finding | Where |
|---|---|---|
| vkQuake-RT | Fork of vkQuake 1.20.2. Releases 1.0.1 and 1.0.2-AMD are from Oct 2022, Windows only. The last repo commit was 2023-02-24. 41 open issues. | `sultim-t/vkquake-rt` |
| Renderer library | RTGL1 `quake` branch, last commit 2023-02-23. Other branches (`hl1`, `doom`) moved on with a different API. | `sultim-t/RayTracedGL1` |
| Upscaler | FSR **2.1.0** from prebuilt Windows `.lib` files. On non-Windows, CMake stops with "provide static libraries of FSR2 or disable FSR2". | `CMakeLists.txt`, `Source/FSR2/include/ffx_fsr2.h` |
| FSR inputs | Only colour, depth and motion vectors are passed. `reactive`, `transparencyAndComposition` and `exposure` are empty, and auto-exposure is on. | `Source/FSR2.cpp` |
| Ray tracing style | Ray-tracing pipelines (`vkCmdTraceRaysKHR`) with 7 raygen shaders (primary, direct, indirect init/final, reflection/refraction, volumetric, gradients) and an alpha-test any-hit shader. Opaque geometry is flagged opaque correctly. | `Source/PathTracer.cpp`, `Source/Shaders/` |
| Render-size change | `Framebuffers::PrepareForSize` calls `vkDeviceWaitIdle`, then destroys and recreates every framebuffer and the FSR context. Changing the size every frame (dynamic resolution) would stutter. | `Source/Framebuffers.cpp:199` |
| Upscaler settings | `rt_upscale_fsr2` sets the mode: 0 off, 1 Quality, **2 Balanced (default)**, 3 Performance, 4 Ultra Performance, 5 custom via `rt_renderscale` (20–100 %). FSR always turns on CAS sharpening. | `Quake/gl_vidsdl.c:828` |
| Ray-tracing cost settings | `rt_shadowrays` (2), `rt_indir2bounces` (0), `rt_reflrefr_depth` (2), `rt_volume_type` (2 = ray-traced, 1 = simple, 0 = off), `rt_bloom_intensity`, `rt_classic_render` (lightmaps, `F` key), `rt_vintage` (low-res looks) | `Quake/gl_vidsdl.c:100-215` |
| Known AMD issues | White screen on some AMD setups (a 780M among them); the reported fix is to swap in the official `RayTracedGL1-DLSS.zip` v2.0.1 DLL (issue #44). RDNA3 rainbow pixels on the HUD and menus, an attachment-feedback-loop or DCC problem (issue #45). | GitHub issues |

### Community work to reuse (third-party code: review it and build it yourself, don't run the prebuilt DLLs blind)

| Repo | What it has | Use it for |
|---|---|---|
| `sdas234f23f/RayTracedGL1` branch `quake` (v2.1.0, 2026-08-12) | ~940-line diff on top of upstream `quake`. FSR 3.1 via FFX API (SDK 1.1.4, AMD-signed `amd_fidelityfx_vk.dll`). Runtime choice between FSR 2 and 3.1 via `ffxOverrideVersion`. Logs which provider actually loaded. A Native AA mode. An AMD VMA pool fix. The missing `VK_KHR_get_memory_requirements2`. A denoiser history-clamp ghosting fix. | Base for Phase 1 |
| same author, `QuakeRay` (moved to `sdas234f23f/QuakeRay`, very active, Windows CI builds) | New engine on NVRHI with a Q2RTX-style path tracer (ASVGF, god rays, ReSTIR) and FSR 3.1. FSR 4 is on its roadmap. | Comparison only. It probably costs more per pixel than RTGL1, so it is unlikely to be faster on a 760M. |
| `nydal91/vkquake-rt` (2026-10-24) | Android and Linux build of vkQuake-RT, with a 9-patch RTGL1 series: build without FSR2, **trace rays with `VK_KHR_ray_query`**, volk loader, descriptor-pool fixes. | Phase 2 (Linux build), Phase 3 (ray-query A/B) |
| upstream RTGL1 `hl1` branch (2023-11) | Linux build fixes by a RADV developer: CMake shader generation, "Make FSR2 optional". | Phase 2 (Linux build) |
| `DuIslingr/ffx-vk-linux` (Nov 2026, MIT, 10 stars) | Loads AMD's Windows FSR Vulkan DLLs in **native Linux** programs. Can force **FSR 4 Lite** (`FFXVK_FSR4_MODEL=lite`). Includes RADV performance fixes (cached memory, wave64, `radv_disable_dcc_stores`). | Phase 2 |

---

## 3. The FSR 4 question

### Who gets what (AMD FSR SDK 2.4.0, 2026-10-28, and Adrenalin 26.10.1)

| GPU | FSR 4.1.2 model | Your situation |
|---|---|---|
| RX 9000 (RDNA4) | FP8, the full model | |
| RX 7000 (RDNA3 discrete) | INT8, the full model (since Adrenalin 26.6.2) | |
| RX 6000 (RDNA2 discrete), Strix Halo / Gorgon Halo | INT8, the full model | |
| Strix Point / Gorgon Point, Z2 Extreme, Z2 A | **FSR 4 Lite** (an optimized model under half the size, made for handhelds) | |
| **Phoenix / Hawk Point (760M, 780M), Z1, Z1E** | **none, falls back to FSR 3.1.6** | **← your 760M** |

How the SDK picks a model: the SDK's `amd_fidelityfx_upscaler_vk.dll` contains four FSR 4 providers (FP8, INT8, RX 6000 INT8, Lite). Each one checks the GPU's ASIC family and claims it if it matches. Phoenix is amdgpu family `0x94`, and no provider claims it, so the SDK falls back to FSR 3.1.6. AMD's driver DLL (`amdvkffx64.dll`) gets asked first, so a future driver can add Phoenix without the game changing at all. *(TechPowerUp ran a headline in 2026 saying FSR 4 comes to more APUs "by the end of 2026". I couldn't confirm that it includes Phoenix. Check each Adrenalin release note.)*

### What it would cost on a 760M (estimates, not measurements)

These are scaled from published RX 7900 XTX timings: ffx-vk-linux on RADV gives full 0.68 ms and Lite 0.39 ms at 1080p, and FSR 3.1.6 0.7 ms at 4K. I assumed the 760M is about 12x slower (8 vs 96 CUs, lower clocks, ~100–120 GB/s shared memory). A community figure for the 780M, full model about 6.6 ms at 1080p and 3.3 ms at 720p, fits these numbers. Expect error bars of ±50%.

| Output resolution | FSR 2.1 / 3.1 | FSR 4 Lite | FSR 4 full INT8 |
|---|---|---|---|
| 1280x720 / 1280x800 | ~1–1.5 ms | ~2–3 ms | ~4–6 ms |
| 1920x1080 / 1920x1200 | ~2.5–3 ms | ~4.5–5.5 ms | ~8–10 ms |

**What that means:** a 40 fps target leaves 25 ms per frame. The upscaler only pays for itself if it lets you render fewer pixels. Going from Balanced (59 % per axis, 35 % of pixels) to Performance (50 %, 25 % of pixels) cuts the per-pixel ray-tracing and denoising work by about 28 %. At ~22 ms of render work that saves ~6 ms, which easily covers Lite's extra ~1–1.5 ms at 800p. It does not cover the full model's extra 3–5 ms by much, and at 1080p output the full model is a clear loss. So the experiment to run is **FSR 4 Lite at Performance/Ultra Performance vs FSR 3.1 at Balanced, at 800p output**.

### Routes to FSR 4 on the 760M

| Route | OS | Status | Confidence |
|---|---|---|---|
| Official: SDK 2.4 build (Phase 1) + a future Adrenalin that adds Phoenix | Windows | Waiting on AMD | Zero effort if it happens |
| Native Linux build + `ffx-vk-linux` with `FFXVK_FSR4_MODEL=lite` (Phase 2) | Linux | Possible now. The bridge has only been tested on a 7900 XTX. | Medium |
| OptiScaler: intercept the DLSS-enabled RTGL1 build's DLSS calls, spoof an NVIDIA GPU, run FSR 4 INT8 through its Vulkan→DX12 bridge | Windows | A fragile chain. OptiScaler says Vulkan FSR 4 on Linux is broken by missing Mesa extensions. | Low. A curiosity, not a plan. |

---

## 4. The plan

### Phase 0: settings and system tuning (one evening, no code)

Goal: find the real performance ceiling of what you already have, and record the baseline that every later phase gets compared to.

1. **Record the baseline first.** See §6. Run `timedemo demo1`/`demo2`/`demo3` with your current settings and note the fps.
2. **Use the AMD-fixed build.** That is release 1.0.2-AMD. If you get a white screen, swap in the official `RayTracedGL1-DLSS.zip` v2.0.1 DLL from `sultim-t/RayTracedGL1` releases. Issue #44 confirms it works on a 780M.
3. **Lower the output resolution, not just the internal one.** Upscaling, CAS sharpening, bloom, tonemapping and HUD compositing all run at output resolution.
   - Windows: exclusive fullscreen at 1280x800 (or 1280x720) plus **Radeon Super Resolution (RSR)** in Adrenalin, which scales to the panel with FSR 1 at roughly 0.5 ms.
   - Linux (SteamOS/Bazzite): `gamescope -w 1280 -h 800 -W <panel w> -H <panel h> -F fsr`.
4. **Apply `handheld-autoexec.cfg`:** FSR Performance, simple volumetrics, one reflection/refraction bounce, primary-only shadow rays.
   - Then step through: `rt_upscale_fsr2 4` (Ultra Performance), `rt_volume_type 0`, and finally `rt_classic_render 1` (lightmaps) as the last resort.
   - `rt_vintage 2/3` (320x200 / 640x480) is a stylistic performance mode.
5. **Shift the shared power budget to the GPU.** Quake's CPU load is tiny.
   - Highest sustained TDP the handheld allows, plugged in for testing.
   - CPU boost off, or EPP set to "power" (Windows: the handheld's control centre or PowerCfg; Linux: `amd_pstate` EPP / `cpupower`). The iGPU gets the watts the CPU would otherwise burn.
   - Linux: run under `gamemoderun` or pin the GPU performance level. Low default clocks on AMD+Linux were already reported in issue #17.
   - BIOS: UMA frame buffer at 4–8 GB if exposed. On Windows the carve-out is what Vulkan reports as device-local memory.
6. **Frame pacing:** `host_maxfps 40` on a panel that supports 40/80/120 Hz or VRR. 40 fps looks noticeably smoother than an unlocked 33–45.
7. **Drivers:** the latest Adrenalin, or Mesa ≥ 26.0 on Linux. Mesa 26.0 brought RADV's big ray-tracing gains and moved RDNA3 RT shaders to wave32. In 2025 the Windows driver still beat RADV for ray tracing on RDNA 3.5. If the handheld can dual-boot, measuring both is worth an evening.
8. **Optional frame generation:** turn on **AFMF 2** in Adrenalin (Vulkan supported, 700M iGPUs listed, "Performance" mode is the iGPU default) once the base is ≥ 40 fps.

Done when: you have a baseline table and a tuned-settings table (§6) and know which settings bought what.

### Phase 1: FSR 3.1.6 through FSR SDK 2.4 (2–4 evenings)

Goal: a modern, maintained upscaler in RTGL1 that uses the FSR 4 code path whenever the driver or DLL offers it.

1. **Build pipeline.**
   - Windows: a personal fork with a GitHub Actions `windows-2022` job (VS 2022, Vulkan SDK, CMake) that builds RTGL1 and the `Windows/VisualStudio/vkquake.sln` and uploads the zip. That keeps a toolchain off the handheld and makes builds reproducible. Building locally in VS 2022 works too; the fork fixed MSVC 2022.
   - Linux: Phase 2.
2. **Base.** Start from upstream RTGL1 `quake` (`9efa82d`) and bring in the `sdas234f23f` `quake` commits `457655f..9ac2cd7`, after reading the whole diff:
   - `Source/FSR.{h,cpp}`
   - `MemoryAllocator.*` (AMD pool fix)
   - `VulkanDevice_Init.cpp` (extension fix)
   - `RenderResolutionHelper.h`
   - the denoiser clamp, optional: review it on its own and A/B it.
3. **SDK 1.1.4 → 2.4.0.**
   - Swap the FFX API headers (`ffx_api.h`, `ffx_upscale.h`, `vk/ffx_api_vk.h`) and link `amd_fidelityfx_loader_vk.lib`.
   - Ship `amd_fidelityfx_loader_vk.dll` and `amd_fidelityfx_upscaler_vk.dll` straight from `Kits/FidelityFX/signedbin`. Keep AMD's signatures: driver-provider detection depends on them, per the fork's notes.
   - Ask the loader for the newest provider instead of forcing the FSR 3.1 version id. Print the provider it picked to the console. The fork already queries `GET_PROVIDER_VERSION`.
4. **Feed FSR properly.**
   - Add a reactive mask and a transparency/composition mask. Easiest route: the SDK's generate-reactive dispatch (it needs an opaque-only colour pre-pass copy). Better route: write them from RTGL1's own data for particles, sprites, water and portals.
   - Check the HDR flag and exposure: the fork switched FSR to `ENABLE_HIGH_DYNAMIC_RANGE`, so confirm FSR runs before tonemapping.
   - Expect less smearing on explosions, water and lava. That makes the lower FSR modes usable.
5. **vkQuake-RT side** (`Quake/gl_vidsdl.c`):
   - New settings `rt_upscaler` (0 off / 1 FSR 2 / 2 FSR 3.1 / 3 newest available) and `rt_upscale_mode` (Q/B/P/UP/custom/Native AA).
   - A menu row, and the active provider in the FPS overlay.
   - Keep `rt_upscale_fsr2` as an alias so old configs still work.
6. **Fix RDNA3 HUD corruption (#45)** while in there: use `VK_EXT_attachment_feedback_loop_layout` for the feedback-loop attachment, or turn off compression on that image.

Done when: the build runs on the 760M, the console says the provider is FSR 3.1.6, the timedemo is no slower than FSR 2.1 at equal mode, and FSR 3.1 one mode lower is judged "as good or better" in side-by-side screenshots and a short motion clip.

### Phase 2: FSR 4 Lite experiment (Linux only, 1–2 weeks, mostly the Linux port)

Goal: find out whether FSR 4 Lite at a lower internal resolution beats FSR 3.1 Balanced on the 760M.

1. **Native Linux build of RTGL1 `quake` + vkQuake-RT.**
   - Cherry-pick the upstream `hl1` Linux fixes (`0a92178`, `cba274a`, `c2ede7a`).
   - Crib from `nydal91`'s RTGL1 patch series (0001 portability, 0005 volk, 0006 descriptor pools).
   - Add the RTGL1 dependency to vkQuake-RT's `meson.build`. It does not link RTGL1 today.
2. **Link `ffx-vk-linux`.**
   - Call `ffxvkLoad(dir)` at RTGL1 init.
   - Enable the device features it needs in RTGL1's `vkCreateDevice`: int8/fp16 arithmetic, integer dot product, `subgroupSizeControl`, compute-shader derivatives, storage images without format.
   - Use the SDK 2.4 signedbin DLLs. Leave out the Adrenalin driver DLL; it's optional.
3. **Run with** `FFXVK_FSR4_MODEL=lite radv_disable_dcc_stores=true`. First run the bridge's own `ffxquery --require-fsr4 --dispatch --validate` probe on the handheld, to show Lite runs on Phoenix at all.
4. **Decision gate:** at 800p output, compare FSR 4 Lite at Performance and at Ultra Performance against FSR 3.1 at Balanced. Keep Lite only if fps is at least +10 % at equal or better image quality.
5. On Windows, skip this phase. The Phase 1 build switches to FSR 4 by itself if AMD adds Phoenix.

### Phase 3: renderer optimizations for an RDNA3 iGPU (gated on profiling, 1–4 weeks)

Bandwidth is the 760M's main constraint: no Infinity Cache, and shared LPDDR5(X). So full-screen passes and wide framebuffer formats cost more than ALU work does.

**First, profile.** Take a Radeon GPU Profiler capture at 800p FSR Performance on a fixed demo frame. On Windows, use the Radeon Developer Panel. On Linux, use RADV's RGP capture (`MESA_VK_TRACE=rgp`). Rank the passes by GPU time and work down the list. Don't guess.

| # | Change | Expected gain | Effort | Notes |
|---|---|---|---|---|
| 3.1 | Indirect diffuse at half resolution or checkerboard (Q2RTX-style interleave), then upsample | Large if indirect dominates, which it usually does | 1–2 wk | QuakeRay ported Q2RTX's interleave. Use it as a reference. |
| 3.2 | Half-resolution or checkerboard ray-traced volumetrics, with a bilateral upsample | Medium (or use `rt_volume_type 1`) | 3–5 d | On the fork's own AMD roadmap |
| 3.3 | Any-hit trimming: no texture fetch for materials without alpha; opaque hit group for those | Small to medium in foliage/grate-heavy maps | 2–3 d | On the fork's roadmap. Shadow rays already skip closest-hit. |
| 3.4 | A/B the inline `VK_KHR_ray_query` path (`nydal91` patch 0002) against RT pipelines | Unknown: −10 % to +30 % | 3–5 d | AMD's GPUOpen guidance leans to inline RT for simple visibility rays. RADV RT pipelines have improved a lot, so measure. |
| 3.5 | Narrower framebuffer formats (RGBA32F → RGBA16F / R11G11B10F where precision allows), merge full-screen passes | Small to medium | 3–5 d | Bandwidth win, the most APU-specific item |
| 3.6 | Wave64 for bandwidth-bound compute (denoiser) via `subgroupSizeControl` | Small | 1–2 d | ffx-vk-linux measured wave64 helping FSR on RDNA3 under RADV |
| 3.7 | Dynamic resolution: allocate framebuffers at the largest size, render a sub-rectangle, pass the per-frame render size to FSR | A steady fps target, not a higher peak | 1–2 wk | Today a size change stalls and reallocates everything (`Framebuffers.cpp:199`). That has to change first. |

### Phase 4: frame generation (optional)

- **Zero effort:** AFMF 2 on Windows (Phase 0, step 8). On Linux, a Vulkan-layer frame generator such as lsfg-vk, which needs Lossless Scaling.
- **Built in:** FSR 3.1.6 frame generation for Vulkan (SDK 2.4). It runs on every GPU, the 760M included. It needs a swapchain proxy in RTGL1 and a HUD-less colour plus a UI layer. It's on the fork's roadmap. Only worth it once the base is ≥ 40–45 fps, because frame generation adds latency and its own ~1–2 ms on an iGPU.

---

## 5. What not to spend time on

- **The full FSR 4 INT8 model on a 760M** at 1080p+ output: ~8–10 ms per frame.
- **FSR Ray Regeneration** (AMD's ML denoiser in SDK 2.x): built for RDNA4 and DX12-first. Not for this GPU.
- **Rebasing on upstream vkQuake 1.3x:** its gains are CPU-side, and this game is GPU-bound.
- **Running prebuilt third-party `RayTracedGL1.dll`s** from forks without reading their diffs. Build from reviewed source instead.

---

## 6. How to measure (use the same protocol for every phase)

- **Fixed conditions:** plugged in, the same TDP profile, a 5-minute warm-up so clocks settle, the same output resolution, `scr_showfps 1`.
- **Throughput:** run `timedemo demo1`, `timedemo demo2` and `timedemo demo3` three times each and take the median fps. Timedemo with temporal accumulation still makes a fair A/B test, as long as every run uses the same settings.
- **Frame times:** MangoHud on Linux, or PresentMon / Adrenalin metrics on Windows. Record the 1 % lows along with the average.
- **Image quality:** `screenshot` at fixed demo moments, plus a 10-second motion clip in one map with water and particles (e1m1 start, e1m3 water). Compare side by side, and judge at the handheld's real viewing distance, not zoomed in.
- **Results table** (fill in as you go):

| Config | Output | Upscaler / mode | demo1 | demo2 | demo3 | 1 % low | Notes |
|---|---|---|---|---|---|---|---|
| Baseline (as you play now) | | | | | | | |
| Phase 0 preset | 1280x800 | FSR 2.1 P | | | | | |
| Phase 1 | 1280x800 | FSR 3.1 P | | | | | |
| Phase 2 | 1280x800 | FSR 4 Lite P / UP | | | | | |

---

## 7. Open questions (answers change the route)

1. **Which OS is on the handheld?** Windows means Phase 2 is out and FSR 4 waits on AMD. Linux (SteamOS, Bazzite, other) means Phase 2 is possible, and the Linux port is the main cost.
2. Which handheld exactly: panel resolution, refresh rates (40 Hz? VRR?), RAM speed, BIOS UMA option?
3. What does "not great" mean today: fps, settings and resolution? That becomes the baseline row.
4. Is the classic Quake look acceptable as a performance mode (`rt_classic_render`), or must it stay fully path-traced?

## 8. Risks

- **Phoenix + FSR 4 Lite via the bridge may simply fail.** That means device-feature gaps or shader issues; it has only been run on a 7900 XTX. Mitigation: the bridge's probe (Phase 2, step 3) settles this in minutes before any integration work.
- **AMD can change which GPUs get which model in any DLL update.** Pin the DLL versions in the build.
- **The `sdas234f23f` fork is one person's work from Aug 2026,** and the author has since moved on to QuakeRay. Treat it as a starting point and own the code from here.
- **The FSR 4 cost estimates are scaled, not measured.** The Phase 2 gate exists because of that.

## 9. Sources

- vkQuake-RT: https://github.com/sultim-t/vkquake-rt (issues #2, #17, #20, #44, #45, #48)
- RTGL1: https://github.com/sultim-t/RayTracedGL1 (branches `quake`, `hl1`)
- Fork with FSR 3.1: https://github.com/sdas234f23f/RayTracedGL1 (branch `quake`, `roadmap.md`, `changelog.md`)
- QuakeRay: https://github.com/sdas234f23f/QuakeRay
- Android/Linux patches: https://github.com/nydal91/vkquake-rt (`android/rtgl1-patches/`)
- AMD FSR SDK releases (2.4.0 notes, hardware list): https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases
- FSR SDK 2.4 Vulkan coverage: https://videocardz.com/newz/amd-releases-fsr-redstone-sdk-2-4-with-vulkan-support-and-improved-frame-pacing
- FSR 4.1 for RX 6000 / Ryzen AI driver (Phoenix/Hawk Point excluded): https://www.pcgameshardware.de/FidelityFX-Super-Resolution-Software-277617/News/FSR-4-1-Radeon-RX-6000-Ryzen-AI-Release-Adrenalin-26-10-1-1557314/
- FSR 4.1 on RDNA3 review: https://www.pcgameshardware.de/FidelityFX-Super-Resolution-Software-277617/Specials/FSR-4-RDNA-3-Release-Test-Benchmarks-1546566/
- FSR 4 on older Radeons, 780M community timings: https://www.techpowerup.com/341219/fsr-4-on-older-radeon-gpus-tested-improves-image-quality-with-minor-performance-hit
- APU timeline headline: https://www.techpowerup.com/353477/amd-confirms-fsr-4-is-coming-to-apus-by-the-end-of-2026
- ffx-vk-linux (FSR 4 Lite on Linux, RADV timings): https://github.com/DuIslingr/ffx-vk-linux
- OptiScaler Vulkan FSR 4: https://www.techpowerup.com/346705/optiscaler-one-ups-amd-with-fsr-4-vulkan-support
- RADV RT in Mesa 26.0: https://www.igorslab.de/en/mesa-26-0-radv-catapults-radeon-raytracing-forward-under-linux/ and https://phoronix.com/news/radv-rt-rdna3-rdna4-wave32
- Windows vs Linux on RDNA 3.5 (2025): https://www.phoronix.com/review/amd-rdna35-ubuntu-2504/4
- AFMF 2 (Vulkan, 700M iGPUs): https://www.amd.com/en/resources/support-articles/release-notes/RN-RAD-WIN-AFMF2-TECH-Preview.html
