@echo off
setlocal
cd /d "%~dp0"

REM Launch Triune 3D In-World Floating Combat Text loader (auto-exits cleanly after eqgame.exe closes)
start "" "%~dp0extra\TriuneFCT3D\TriuneFCT3DLoader.exe" --auto-exit

REM Launch Project Triune NMS Patcher
start "" "%~dp0nmspatcher.exe"
