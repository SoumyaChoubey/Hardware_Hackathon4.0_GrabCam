@echo off
REM Record the camera start-up log. JP2 removed. Then switch the adapter OFF and ON.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0listen_camera.ps1"
