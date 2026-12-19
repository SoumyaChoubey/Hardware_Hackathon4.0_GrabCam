@echo off
REM Flash the camera. Adapter OFF, bridge JP2, adapter ON, GMOD on J5 and plugged in.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash_camera.ps1"
