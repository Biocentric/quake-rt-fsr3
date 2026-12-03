@echo off
rem Needs the "mg1" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once
cd /d "%~dp0"
start "" vkQuake.exe -game mg1 +exec handheld.cfg %*
