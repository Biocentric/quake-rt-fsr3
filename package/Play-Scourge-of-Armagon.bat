@echo off
rem Needs the "hipnotic" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once
rem With the "remaster" folder (also from Copy-Steam-Expansions.bat) the add-on runs on the remastered
rem base game, as in the official remaster; Steam achievements need that. Settings: id1\handheld-eco.cfg
cd /d "%~dp0"
set QBASE=
if exist "remaster\pak0.pak" set QBASE=-game remaster
start "" vkQuake.exe %QBASE% -game hipnotic +set rt_framegen 0 +exec handheld-eco.cfg %*
