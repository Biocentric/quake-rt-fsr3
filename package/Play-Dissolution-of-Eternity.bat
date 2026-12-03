@echo off
rem Needs the "rogue" folder next to vkQuake.exe: run Copy-Steam-Expansions.bat once
cd /d "%~dp0"
start "" vkQuake.exe -game rogue +exec handheld.cfg %*
