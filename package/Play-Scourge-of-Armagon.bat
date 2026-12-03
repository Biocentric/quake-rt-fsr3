@echo off
rem Needs the "hipnotic" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once
cd /d "%~dp0"
start "" vkQuake.exe -game hipnotic +exec handheld.cfg %*
