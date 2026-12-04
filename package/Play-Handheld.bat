@echo off
rem Quake RT with the AMD 760M / handheld preset (id1\handheld.cfg)
cd /d "%~dp0"
start "" vkQuake.exe +set rt_framegen 0 +exec handheld.cfg %*
