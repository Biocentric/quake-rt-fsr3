@echo off
rem Quake RT on the remastered (2021) base game data, with Steam achievements.
rem Needs the "remaster" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once.
rem Steam must be running. Uses your settings in id1\handheld-eco.cfg (change to handheld.cfg if you prefer).
rem Saves of this mode are kept in the "remaster" folder, apart from the original game's saves in "id1".
cd /d "%~dp0"
if not exist "remaster\pak0.pak" (
  echo The "remaster" folder is missing. Run Copy-Steam-Expansions.bat first.
  pause
  exit /b 1
)
start "" vkQuake.exe -game remaster +set rt_framegen 0 +exec handheld-eco.cfg %*
