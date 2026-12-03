Quake: Ray Traced 1.0.2 with the upscaler moved to **AMD FSR SDK 2.4** (FidelityFX API).

- FSR 3.1.6 on all GPUs; FSR 4.1 automatically where AMD supports the GPU. Radeon 760M/780M/Z1 get FSR 3.1.6 (no AMD FSR 4 support for Phoenix/Hawk Point yet).
- The console prints the active FSR version. `rt_fsr_version 0|3|2` = best available / FSR 3.1 / FSR 2.
- Fixes over the community FSR 3.1 port it builds on: correct jitter sign, FSR sharpening restored, no HDR flag on the already-tonemapped input, history reset on context creation.
- Handheld preset (`Play-Handheld.bat`) and a helper that copies the Steam mission packs (`Copy-Steam-Expansions.bat`).

Install: unzip into an empty folder, run `vkQuake.exe`. See `README-FSR.txt` in the zip.

**Untested build**: it was produced by CI and has not been run on hardware yet. Please report what works and what doesn't.
