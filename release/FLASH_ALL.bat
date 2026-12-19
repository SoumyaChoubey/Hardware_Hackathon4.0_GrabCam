@echo off
REM This release updates ONLY the Glyph (ESP32-S3); the camera keeps its firmware.
REM (To reflash the camera on purpose: 2_camera\FLASH_CAMERA.bat)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp01_glyph\flash_auto.ps1"
