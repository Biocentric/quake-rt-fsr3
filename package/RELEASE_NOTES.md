Quake: Ray Traced 1.0.2 with the upscaler moved to **AMD FSR SDK 2.4** (FidelityFX API).

**New in v0.2.0-beta**
- **FSR reactive mask**: particles, sprites and explosions are marked for the upscaler, so they smear less at low internal resolution (Ultra Performance). `rt_fsr_reactive 0` turns it off.
- **`rt_gputimes`** console command: GPU milliseconds per renderer stage (scene/AS build, primary/direct/indirect rays, denoise, compose, FSR, post effects, HUD). Use it to see what to turn down.
- **Low-power preset** `Play-Handheld-Eco.bat`: 28 % internal resolution, no bloom, no chromatic aberration, no volumetric light.

**From v0.1.0-beta**
- FSR 3.1.6 on all GPUs; FSR 4.1 automatically where AMD supports the GPU. Radeon 760M/780M/Z1 get FSR 3.1.6 (no AMD FSR 4 support for Phoenix/Hawk Point yet).
- `rt_fsr_version 0|3|2` = best available / FSR 3.1 / FSR 2. The console prints the active version.
- Handheld preset (`Play-Handheld.bat`) and a helper that copies the Steam mission packs (`Copy-Steam-Expansions.bat`).

Install: unzip into an empty folder, run `vkQuake.exe`. See `README-FSR.txt` in the zip.

Built by CI. The reactive mask and the GPU timer have not been run on hardware yet: please report what works and what doesn't.
