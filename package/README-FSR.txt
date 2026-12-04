Quake: Ray Traced - FSR SDK 2.4 build
======================================

Quake: Ray Traced (vkQuake-RT 1.0.2 by Sultim Tsyrendashiev) with the upscaler moved from
AMD FSR 2.1 to the AMD FSR SDK 2.4 FidelityFX API:

  * FSR 3.1.6 on every GPU (Radeon, GeForce, Arc)
  * FSR 4.1 automatically on GPUs that AMD supports for it (RX 9000/7000/6000, Strix Point/Halo, Z2)
  * Radeon 760M/780M (Phoenix / Hawk Point) and Z1: AMD does not offer FSR 4 for these yet,
    so they get FSR 3.1.6. If a future AMD driver adds them, this build uses FSR 4 by itself.

The console (~ key) prints which FSR version is active, e.g. "FSR: active upscaler version 3.1.6".

INSTALL (Steam version of Quake, including the 2021 re-release)
---------------------------------------------------------------
1. Unzip everything into an EMPTY folder (not into the Steam Quake folder).
2. Run vkQuake.exe once. It finds Steam Quake and copies the game data (id1) and music.
   Press F in game to switch between ray traced and classic lighting.
3. Optional, for the mission packs / add-ons you own on Steam:
   run Copy-Steam-Expansions.bat once, then use the Play-*.bat files:
     Play-Scourge-of-Armagon.bat      (hipnotic)
     Play-Dissolution-of-Eternity.bat (rogue)
     Play-Dimension-of-the-Past.bat   (dopa)
     Play-Dimension-of-the-Machine.bat (mg1)
   These add-ons come from the 2021 re-release and this engine dates from 2022: not all of them
   may work (an earlier report has a crash in one Dimension of the Past map).

HANDHELD (e.g. Radeon 760M)
---------------------------
Play-Handheld.bat starts the game with id1\handheld.cfg: FSR Performance, simple fog instead
of ray traced volumetrics, one reflection bounce, fewer shadow rays, 40 fps cap.
For more speed, run the game at 1280x800 and let the driver scale it to the screen
(Radeon Super Resolution in AMD Software).

Play-Handheld-Eco.bat (id1\handheld-eco.cfg) goes further for lower power and heat:
28 % internal resolution, no bloom, no chromatic aberration, no volumetric light.

Where does the frame go? Open the console (~) in a busy scene and type
    rt_gputimes
It lists the GPU milliseconds per renderer stage (smoothed). At very low internal
resolutions the stages that run at OUTPUT resolution (upscale, post effects, HUD/present)
become a large share: lowering the output resolution (e.g. 960x600 + Radeon Super Resolution)
then saves more than lowering rt_renderscale further.

Lower power at the same frame rate:
  * cap the frame rate (host_maxfps 40, or 30 + AMD Fluid Motion Frames 2 to show 60)
  * then lower the handheld's TDP step by step until the cap is no longer held
  * turn off CPU boost in the handheld's control software: Quake needs little CPU,
    and the GPU gets the shared power budget

SETTINGS (console)
------------------
  rt_upscale_fsr2 0..5   0 off, 1 Quality, 2 Balanced, 3 Performance, 4 Ultra Performance,
                         5 custom (render scale from rt_renderscale, 20-100 %)
  rt_fsr_version  0|3|2  0 = best available (default), 3 = force FSR 3.1, 2 = force FSR 2
  rt_fsr_reactive 1|0    reactive mask for particles/explosions (default 1)
  rt_gputimes            print GPU time per renderer stage
  rt_ef_chraber   0..1   chromatic aberration (default 0.3, 0 skips the pass)
  rt_bloom_intensity N   bloom (0 skips the bloom passes)
  rt_volume_type  0|1|2  volumetric light: off / simple / ray traced
  rt_reflrefr_depth N    reflection/refraction bounces (default 2)
  rt_shadowrays   N      shadow rays for the first N bounces (default 2)

FILES ADDED BY THIS BUILD
-------------------------
  amd_fidelityfx_loader_vk.dll, amd_fidelityfx_upscaler_vk.dll
      AMD FSR SDK 2.4.0, AMD-signed binaries, redistributed under licenses\AMD-FSR-SDK-license.md
  RayTracedGL1.dll, vkQuake.exe, ovrd\shaders\*.spv   rebuilt from https://github.com/Biocentric/quake-rt-fsr3

Everything else is unchanged from the official Quake: Ray Traced 1.0.2 (AMD) release
(see Readme-original-1.0.2.txt).
