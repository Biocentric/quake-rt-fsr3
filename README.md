# Quake: Ray Traced with AMD FSR SDK 2.4 (FSR 3.1 / FSR 4)

[Quake: Ray Traced](https://github.com/sultim-t/vkquake-rt) (vkQuake-RT 1.0.2 by Sultim Tsyrendashiev, built on [RayTracedGL1](https://github.com/sultim-t/RayTracedGL1)) shipped in 2022 with AMD FSR 2.1. This repository moves its upscaler to the **AMD FSR SDK 2.4.0** FidelityFX API:

| GPU | Upscaler you get |
|---|---|
| Any Vulkan RT GPU (Radeon, GeForce, Arc) | FSR 3.1.6 |
| GPUs AMD supports for FSR 4.1 (RX 9000 / 7000 / 6000, Strix Point / Halo, Z2 family) | FSR 4.1 (picked by AMD's loader) |
| Radeon 760M / 780M (Phoenix, Hawk Point), Z1 / Z1 Extreme | FSR 3.1.6: AMD has no FSR 4 for these yet. A future driver that adds them is picked up without a rebuild. |

The game console prints the active version (`FSR: active upscaler version ...`).

## Install

Download the zip from [Releases](../../releases), unzip it into an empty folder and run `vkQuake.exe`. It finds the Steam version of Quake and copies the game data. `README-FSR.txt` in the zip covers the Steam mission packs (`Copy-Steam-Expansions.bat`), Steam achievements (`Play-Remaster.bat`) and the handheld preset (`Play-Handheld.bat`).

Untested builds are also available as artifacts of each [CI run](../../actions).

## What changed

**RayTracedGL1** (`RayTracedGL1/`, base: upstream branch `quake` @ `9efa82d`, plus the FSR 3.1 port by f1am3d from [sdas234f23f/RayTracedGL1](https://github.com/sdas234f23f/RayTracedGL1) branch `quake` @ `9ac2cd7`)

- `Source/FSR.{h,cpp}`: FidelityFX API of SDK 2.4 (`amd_fidelityfx_loader_vk` + `amd_fidelityfx_upscaler_vk`, AMD-signed). Uses the `VkDeviceContext` backend descriptor and the `UPSCALE_VERSION` descriptor.
- New `RG_RENDER_UPSCALE_TECHNIQUE_AMD_FSR_LATEST`: no version pin, so AMD's loader picks the best provider for the GPU. `AMD_FSR3` and `AMD_FSR2` still pin those versions.
- Fixes over the f1am3d port:
  - jitter sign restored to the tested FSR 2.1 convention
  - FSR's RCAS sharpening restored (it was disabled while RTGL1's own CAS pass was also skipped)
  - no `HIGH_DYNAMIC_RANGE` flag, because the input is already tonemapped
  - history reset when the context is recreated
- Device creation enables `shaderInt8` and `shaderIntegerDotProduct` where the GPU supports them (used by the INT8 FSR 4 models).
- FSR reactive mask: `FINAL` is copied to the new `FinalOpaque` image before rasterized (alpha-blended) geometry is drawn; afterwards the FidelityFX generate-reactive dispatch writes `FsrReactive`, which is passed to the upscaler. Switch: `RgDrawFrameRenderResolutionParams::disableFsrReactiveMask`.
- `Source/GpuProfiler.{h,cpp}` and `rgGetGpuTimings()`: timestamp queries around 13 renderer stages, read back one frame-index cycle later (no stall) and smoothed.
- `Source/FrameGeneration.{h,cpp}`: FSR frame generation through the FSR SDK 2.4 Vulkan proxy swapchain (`RgInstanceCreateInfo::enableFsrFrameGeneration`, per frame `RgDrawFrameFrameGenerationParams`). `Swapchain` uses the replacement create/acquire/present functions. `Queues` reserves the extra present, async compute and image acquire queues, with per-queue locks where a queue has to be shared. A HUD-less copy of each frame goes to FSR, and the prepare pass uses the same depth, motion vectors and jitter as the upscaler. The timeline semaphore feature is enabled.
- Kept from the f1am3d port: the AMD VMA pool fix, the missing `VK_KHR_get_memory_requirements2`, and the denoiser history clamp (less muzzle-flash burn-in).
- `CMakeLists.txt`: `FFX_SDK_DIR` points to a FidelityFX-SDK v2.4.0 checkout.

**vkQuake-RT** (`vkquake-rt/`, base: upstream `master` @ `bb4a10e`)

- New cvar `rt_fsr_version` (0 = best available, the default; 3 = FSR 3.1; 2 = FSR 2). `rt_upscale_fsr2` stays the quality mode, so old configs keep working.
- New cvar `rt_fsr_reactive` (default 1) and console command `rt_gputimes`.
- New cvars `rt_framegen` (read at startup, also `-framegen`) and `rt_framegen_debug`.
- `Quake/steam.{c,h}`: Steam achievements, play time and rich presence, ported from [Ironwail](https://github.com/andrei-drexler/ironwail) / [vkQuake](https://github.com/Novum/vkQuake) 1.35+ (GPL-2.0+). It finds the Steam copy of Quake (app 2310), loads its `rerelease/steam_api64.dll` at runtime (not redistributed) and forwards the rerelease game code's `svc_achievement` messages. Unlike vkQuake it doesn't require the game data to live in the Steam folder. Console command `steam_status`; `-nosteam` turns it off.
- The menu row now reads "AMD FSR".

**package/**: launchers, the handheld presets `id1/handheld.cfg`, `id1/handheld-eco.cfg` and `id1/handheld-framegen.cfg`, and `Copy-Steam-Expansions.ps1`. The script also copies the remastered base game (`rerelease/id1`) into `remaster/`, which `Play-Remaster.bat` and the add-on launchers put under the game (`-game remaster`): achievements come from the remaster's game code.

## Building

`.github/workflows/build-windows.yml` is the reference build. It runs on windows-2022 with VS 2022, Vulkan SDK 1.3.296 and Ninja:

1. Fetch FidelityFX-SDK `v2.4.0` into `RayTracedGL1/External/FidelityFX-SDK` (only `Kits/FidelityFX/{api,upscalers/include,signedbin}`).
2. Compile the shaders with `glslc --target-env=vulkan1.2` into `RayTracedGL1/Build/*.spv`.
3. Run `cmake -G Ninja -DRG_WITH_SURFACE_WIN32=ON` for RayTracedGL1 into `RayTracedGL1/Build/x64-Release`.
4. Run `msbuild vkquake-rt/Windows/VisualStudio/vkquake.sln` with `RTGL1_SDK_PATH` pointing to `RayTracedGL1`.
5. Package on top of the official 1.0.2 release zip: replace the exe, `RayTracedGL1.dll` and `ovrd/shaders`, and add the AMD DLLs.

Push a `v*` tag to publish a release.

## Roadmap

See [docs/PLAN.md](docs/PLAN.md). Next steps:
- use `rt_gputimes` numbers from real hardware to pick renderer optimizations (half-resolution indirect light, cheaper denoising)
- FSR 4 Lite on Linux through [ffx-vk-linux](https://github.com/DuIslingr/ffx-vk-linux)
- renderer optimizations for small RDNA3 iGPUs

## Licenses

- vkQuake / vkQuake-RT: GPL-2.0 (`vkquake-rt/LICENSE.txt`); `steam.c` from Ironwail, GPL-2.0+
- Steam's `steam_api64.dll` is not included: the game loads it from your own Steam copy of Quake.
- RayTracedGL1: MIT (`RayTracedGL1/LICENSE`)
- AMD FSR SDK binaries (`amd_fidelityfx_*_vk.dll`, in the release zip only): AMD's binary redistribution license, included as `licenses/AMD-FSR-SDK-license.md`.
- Quake game data is not included. You need your own copy (Steam).

Not affiliated with AMD, id Software, Bethesda or the original authors.
