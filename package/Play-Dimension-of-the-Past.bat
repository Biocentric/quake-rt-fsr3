@echo off
rem Needs the "dopa" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once
cd /d "%~dp0"
start "" vkQuake.exe -game dopa +exec handheld.cfg %*
