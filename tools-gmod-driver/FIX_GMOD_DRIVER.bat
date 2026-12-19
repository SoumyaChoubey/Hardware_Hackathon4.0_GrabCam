@echo off
REM Installs the CP210x driver on the GMOD so it gets a COM port. Windows will ask for administrator rights once.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0fix_gmod_driver.ps1"
