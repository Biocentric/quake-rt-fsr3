@echo off
rem Quake RT, low power preset for small iGPUs (id1\handheld-eco.cfg)
cd /d "%~dp0"
start "" vkQuake.exe +set rt_framegen 0 +exec handheld-eco.cfg %*
