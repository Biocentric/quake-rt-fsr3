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
3. Optional, for the mission packs / add-ons you own on Steam and for Steam achievements:
   run Copy-Steam-Expansions.bat once, then use the Play-*.bat files:
     Play-Remaster.bat                (remastered base game, see STEAM ACHIEVEMENTS below)
     Play-Scourge-of-Armagon.bat      (hipnotic)
     Play-Dissolution-of-Eternity.bat (rogue)
     Play-Dimension-of-the-Past.bat   (dopa)
     Play-Dimension-of-the-Machine.bat (mg1)
   These add-ons come from the 2021 re-release and this engine dates from 2022: not all of them
   may work (an earlier report has a crash in one Dimension of the Past map).
   Updating from an earlier release: unzip over your folder, but keep your own
   id1\handheld-eco.cfg if you edited it (don't let Windows replace that file).

STEAM ACHIEVEMENTS, PLAY TIME AND FRIENDS STATUS
------------------------------------------------
The game reports to your Steam copy of Quake (app 2310) like the official remaster does:
achievements unlock, play time counts towards Quake, and friends see "Playing Quake".
  * Keep Steam running and signed in to the account that owns Quake. If Steam is not running
    the game says so at startup ("Don't show again" turns the message off).
  * The console (~) shows the state at startup; type  steam_status  to see it again.
    "Steam: connected as Quake (app 2310)" means achievements are reported.
  * Achievements come from the remaster's own game code. The original 1996 data (id1, used by
    Play-Handheld*.bat) has none, so for the main episodes use Play-Remaster.bat. It runs the
    remastered base game (copied into the "remaster" folder by Copy-Steam-Expansions.bat).
    Its saves are kept in "remaster", apart from your original saves in "id1".
  * The add-on launchers run on the remastered base game too when the "remaster" folder exists,
    as in the official remaster (Dimension of the Past needs that for its achievements).
  * Play-Remaster.bat and the add-on launchers use your settings in id1\handheld-eco.cfg.
  * Achievements that the official engine awards itself (online play, bots), if any, can't unlock.
  * The engine loads steam_api64.dll from your Steam Quake folder (rerelease); nothing from
    Valve is included in this zip. Start with -nosteam to turn all of this off.

Add it to your Steam library (optional, for a library tile and Steam Input):
  Steam > Games > Add a Non-Steam Game to My Library > Browse > pick vkQuake.exe in this folder.
  Then right-click the new entry > Properties, rename it (e.g. "Quake RT"), and set
  LAUNCH OPTIONS to:
      -game remaster +set rt_framegen 0 +exec handheld-eco.cfg
  The achievements still go to your Quake entry. If they don't show up when started this way,
  start Play-Remaster.bat with Steam running instead and check steam_status.

HANDHELD (e.g. Radeon 760M)
---------------------------
Play-Handheld.bat starts the game with id1\handheld.cfg: FSR Performance, simple fog instead
of ray traced volumetrics, one reflection bounce, fewer shadow rays, 40 fps cap.
For more speed, run the game at 1280x800 and let the driver scale it to the screen
(Radeon Super Resolution in AMD Software).

Play-Handheld-Eco.bat (id1\handheld-eco.cfg) goes further for lower power and heat:
28 % internal resolution, no bloom, no chromatic aberration, no volumetric light.

FSR FRAME GENERATION (in-game, no AMD Software needed)
-----------------------------------------------------
Play-Handheld-FrameGen.bat starts the game with AMD FSR frame generation (FSR SDK 2.4):
one generated frame between each pair of rendered frames, so 40 rendered fps show as 80.
  * It is chosen at startup (it needs a different swapchain): the launcher passes
    +set rt_framegen 1. While playing, "rt_framegen 0" / "rt_framegen 1" switch it off/on.
  * Cap the rendered frame rate at HALF your screen's refresh rate (host_maxfps in
    id1\handheld-framegen.cfg): 30 for 60 Hz, 40 for 80 Hz, 60 for 120 Hz. With VRR /
    FreeSync anything inside its range works.
  * Input lag is that of the rendered frame rate plus a little; AMD designed FSR 3.1 frame
    generation for 60+ rendered fps, so at 30-40 fast motion shows some smearing.
  * The HUD is kept out of the interpolation (a HUD-less copy of each frame is given to FSR).
  * rt_framegen_debug 1 draws AMD's pacing/tear lines to check it is running; rt_gputimes
    also reports whether it is on. If the console says the proxy swapchain is not available,
    the game runs normally without it.
  * Play-Handheld.bat and Play-Handheld-Eco.bat start with frame generation off.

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
  rt_framegen     0|1    FSR frame generation (startup: +set rt_framegen 1 or -framegen)
  rt_framegen_debug 0|1  frame generation debug lines
  rt_gputimes            print GPU time per renderer stage
  rt_ef_chraber   0..1   chromatic aberration (default 0.3, 0 skips the pass)
  rt_bloom_intensity N   bloom (0 skips the bloom passes)
  rt_volume_type  0|1|2  volumetric light: off / simple / ray traced
  rt_reflrefr_depth N    reflection/refraction bounces (default 2)
  rt_shadowrays   N      shadow rays for the first N bounces (default 2)
  steam_status           whether achievements are reported to Steam, or why not

FILES ADDED BY THIS BUILD
-------------------------
  amd_fidelityfx_loader_vk.dll, amd_fidelityfx_upscaler_vk.dll, amd_fidelityfx_framegeneration_vk.dll
      AMD FSR SDK 2.4.0, AMD-signed binaries, redistributed under licenses\AMD-FSR-SDK-license.md
  RayTracedGL1.dll, vkQuake.exe, ovrd\shaders\*.spv   rebuilt from https://github.com/Biocentric/quake-rt-fsr3
      (the Steam support in vkQuake.exe is ported from Ironwail / vkQuake, GPL)

Everything else is unchanged from the official Quake: Ray Traced 1.0.2 (AMD) release
(see Readme-original-1.0.2.txt).
