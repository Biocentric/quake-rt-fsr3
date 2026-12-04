@echo off
rem Quake RT with AMD FSR frame generation (id1\handheld-framegen.cfg)
cd /d "%~dp0"
start "" vkQuake.exe +set rt_framegen 1 +exec handheld-framegen.cfg %*
