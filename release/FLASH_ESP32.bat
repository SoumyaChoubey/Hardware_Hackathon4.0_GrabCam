@echo off
REM Flash ONLY the Glyph (ESP32-S3). The camera is left as it is.
REM Before: JP1 OPEN, adapter ON, Glyph USB-C plugged into this PC. Keeps saved settings.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp01_glyph\flash_auto.ps1"
