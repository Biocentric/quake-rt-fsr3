Quake: Ray Traced 1.0.2 with the upscaler moved to **AMD FSR SDK 2.4** (FidelityFX API).

**New in v0.4.0-beta: Steam achievements, play time and friends status**
- The game now reports to your Steam copy of Quake (app 2310), like the official remaster: achievements unlock, play time counts towards Quake, and friends see "Playing Quake" with the map name. The code is ported from Ironwail / vkQuake 1.35+ (GPL).
- It loads `steam_api64.dll` from your own Steam Quake folder (`rerelease`). Nothing from Valve is in the zip. Keep Steam running. `steam_status` in the console shows whether it is connected; `-nosteam` turns it off.
- Achievements come from the remaster's game code, so:
  - `Copy-Steam-Expansions.bat` now also copies the remastered base game into a separate `remaster` folder.
  - `Play-Remaster.bat` plays the main episodes on that data. Its saves live in `remaster`; the original data and saves in `id1` stay as they were (`Play-Handheld*.bat`).
  - The add-on launchers run on the remastered base game when `remaster` exists, as in the official remaster.
- `Play-Remaster.bat` and the add-on launchers use `id1\handheld-eco.cfg`. If you edited that file, keep your copy when you unzip over the old folder.
- Achievements the official engine awards itself (online play, bots), if any, can't unlock.
- Add it to the Steam library as a non-Steam game: see `README-FSR.txt`.

**From v0.3.0-beta**: in-game AMD FSR frame generation (`Play-Handheld-FrameGen.bat`, `rt_framegen`); FSR gets the frame time in milliseconds.
**From v0.2.0-beta**: FSR reactive mask (`rt_fsr_reactive`), `rt_gputimes`, `Play-Handheld-Eco.bat`.
**From v0.1.0-beta**: FSR 3.1.6 via FSR SDK 2.4 (FSR 4.1 where AMD supports the GPU; not on 760M/780M/Z1), `rt_fsr_version`, Steam mission pack helper.

Install: unzip into an empty folder, run `vkQuake.exe`. See `README-FSR.txt` in the zip.

Built by CI, **not yet run on hardware**. Two things to check: that `steam_status` says "connected", and that the remastered maps and models look right with the ray tracing materials. If something is off, the original launchers are unchanged.
