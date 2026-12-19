# Flash the ESP32S-CAM through the GMOD on J5.
# Before: camera OFF -> IO0 wired to GND (or JP2 bridged) -> camera ON -> GMOD wired to J5 and plugged into this PC.
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
. "$dir\common.ps1"
Start-Transcript -Path "$dir\flash_log.txt" -Force | Out-Null
Write-Host "Camera firmware v1.3.1 (recognition + cooling) flasher"
$port = Find-CamPort
if (-not $port) { Write-Host "RESULT: NO_PORT - the GMOD USB-TTL adapter is not showing up. Is it plugged in?"; Stop-Transcript | Out-Null; Start-Sleep 20; exit 1 }
Write-Host ("Camera (GMOD) port: " + $port)
$tool = Find-Esptool
if (-not $tool) { Write-Host "RESULT: NO_ESPTOOL - run: pip install esptool"; Stop-Transcript | Out-Null; Start-Sleep 20; exit 1 }
$exe = $tool[0]; $rest = @($tool | Select-Object -Skip 1)
& $exe @rest --chip esp32 --port $port -b 115200 --before no-reset --after no-reset write-flash 0x0 (Join-Path $dir 'gripper_camera_v1.3.1_merged.bin')
if ($LASTEXITCODE -eq 0) { Write-Host "RESULT: FLASHED_OK"; Write-Host "Now: REMOVE the IO0-GND wire (or JP2), then switch the camera OFF and ON." }
else { Write-Host "RESULT: FLASH_FAILED - is IO0 wired to GND (or JP2 bridged) and was the camera switched on AFTER that? Are GMOD TX/RX the right way round?" }
Stop-Transcript | Out-Null
Start-Sleep 25
