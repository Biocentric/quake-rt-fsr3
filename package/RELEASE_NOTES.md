Quake: Ray Traced 1.0.2 with the upscaler moved to **AMD FSR SDK 2.4** (FidelityFX API).

**New in v0.3.0-beta: in-game AMD FSR frame generation**
- `Play-Handheld-FrameGen.bat` starts the game with FSR frame generation (FSR SDK 2.4, Vulkan proxy swapchain): one generated frame between each pair of rendered frames, e.g. 40 rendered → 80 on screen. No AMD Software / AFMF needed.
- Startup setting `rt_framegen 1` (or `-framegen`); while playing `rt_framegen 0/1` toggles it. `rt_framegen_debug 1` shows AMD's pacing lines, `rt_gputimes` reports its state.
- The HUD is excluded from interpolation (HUD-less copy of each frame). Camera cuts (teleports, level changes) reset it.
- Cap the rendered fps at half your screen's refresh rate (`host_maxfps` in `id1/handheld-framegen.cfg`). AMD designed FSR 3.1 frame generation for 60+ rendered fps: at 30–40 expect some smearing in fast motion.
- Without `rt_framegen 1` the game uses the normal swapchain exactly as in v0.2.0-beta. Fix: FSR now receives the frame time in milliseconds (was seconds).

**From v0.2.0-beta**: FSR reactive mask (`rt_fsr_reactive`), `rt_gputimes`, `Play-Handheld-Eco.bat`.
**From v0.1.0-beta**: FSR 3.1.6 via FSR SDK 2.4 (FSR 4.1 where AMD supports the GPU; not on 760M/780M/Z1), `rt_fsr_version`, Steam mission pack helper.

Install: unzip into an empty folder, run `vkQuake.exe`. See `README-FSR.txt` in the zip.

Built by CI, **not yet run on hardware**: frame generation is the riskiest change so far. If it crashes or misbehaves, use the other launchers (frame generation off) and report the console messages.
