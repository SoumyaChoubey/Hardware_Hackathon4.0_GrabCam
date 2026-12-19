@echo off
REM Flash the Glyph. JP1 OPEN, adapter ON, Glyph USB-C plugged in. Keeps saved settings.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash_auto.ps1"
