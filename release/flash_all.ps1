# Vision Gripper Hub v2.4 - flash everything in one go, then check it works.
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
. "$dir\common.ps1"
Start-Transcript -Path "$dir\FLASH_ALL_log.txt" -Force | Out-Null
$host.UI.RawUI.WindowTitle = "Gripper Hub - flash everything"
function Step($n, $t) { Write-Host ""; Write-Host ("  STEP " + $n + "  " + $t) -ForegroundColor Cyan; Write-Host "" }
function Ok($t)   { Write-Host ("  OK   " + $t) -ForegroundColor Green }
function Bad($t)  { Write-Host ("  !!   " + $t) -ForegroundColor Red }
function Ask($t)  { Write-Host ("  >>   " + $t) -ForegroundColor Yellow; [void](Read-Host "       press Enter when done") }
function GlyphPort { $d = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match 'VID_303A' -and $_.Name -match '\(COM\d+\)' }); if ($d.Count) { return [regex]::Match($d[0].Name, 'COM\d+').Value }; return $null }

Write-Host ""
Write-Host "  VISION GRIPPER HUB v2.4 - FLASH EVERYTHING" -ForegroundColor White
$tool = Find-Esptool
if (-not $tool) { Bad "esptool not found. Run:  pip install esptool"; Stop-Transcript | Out-Null; Read-Host; exit 1 }
$exe = $tool[0]; $rest = @($tool | Select-Object -Skip 1)

# ---------- 1. Glyph ----------
Step 1 "GLYPH (screen board)"
Ask "JP1 OPEN, adapter ON, Glyph USB-C plugged into this PC."
$gp = GlyphPort
if (-not $gp) { Bad "Glyph not found on USB. Replug the USB-C (first time: hold BOOT while plugging in)."; Ask "Replug it"; $gp = GlyphPort }
if (-not $gp) { Bad "Still no Glyph - skipping it." } else {
  Write-Host ("       Glyph on " + $gp)
  & $exe @rest --chip esp32s3 --port $gp -b 460800 write-flash 0x0 "$dir\1_glyph\bin\bootloader.bin" 0x8000 "$dir\1_glyph\bin\partition-table.bin" 0x10000 "$dir\1_glyph\bin\gripper_glyph.bin"
  if ($LASTEXITCODE -eq 0) { Ok "Glyph flashed (GLYPH_OK)" } else { Bad "Glyph flash failed (GLYPH_FAILED) - close Arduino IDE / serial monitors" }
}

# ---------- 2. Camera ----------
Step 2 "CAMERA (ESP32S-CAM)"
Ask "Camera power OFF  ->  wire IO0 to GND (or bridge JP2)  ->  camera power ON.  GMOD on J5 (TX-TX, RX-RX, G-G) and plugged in."
$cp = Find-CamPort
if (-not $cp) { Bad "GMOD not found. Check its USB cable."; Ask "Plug the GMOD in"; $cp = Find-CamPort }
$camFlashed = $false
if (-not $cp) { Bad "Still no GMOD - skipping the camera." } else {
  Write-Host ("       Camera (GMOD) on " + $cp)
  & $exe @rest --chip esp32 --port $cp -b 115200 --before no-reset --after no-reset write-flash 0x0 "$dir\2_camera\gripper_camera_v1.3.1_merged.bin"
  if ($LASTEXITCODE -eq 0) { Ok "Camera flashed (CAMERA_OK)"; $camFlashed = $true }
  else { Bad "Camera flash failed (CAMERA_FAILED) - is IO0 wired to GND (or JP2 bridged), and was the camera switched on AFTER that?" }
}

# ---------- 3. Check ----------
Step 3 "CHECK"
if ($cp) {
  Write-Host "  >>   REMOVE the IO0-GND wire (or JP2). Keep the GMOD plugged in. Then switch the camera OFF and ON." -ForegroundColor Yellow
  Write-Host "       Listening to the camera for 20 s..."
  try {
    $sp = New-Object System.IO.Ports.SerialPort $cp, 115200
    $sp.DtrEnable = $false; $sp.RtsEnable = $false; $sp.Open()
    $end = (Get-Date).AddSeconds(20); $camlog = ""
    while ((Get-Date) -lt $end) { $t = $sp.ReadExisting(); if ($t) { $camlog += $t }; Start-Sleep -Milliseconds 200 }
    $sp.Close()
    $camlog -split "`n" | Where-Object { $_ -match 'gripcam|sensor|PSRAM|brightness|camera|link check|thermal' } | ForEach-Object { Write-Host ("       cam| " + $_.Trim()) }
    if ($camlog -match 'camera ready') { Ok "camera started (CAM_READY)" }
    elseif ($camlog -match 'FAILED') { Bad "camera started but the sensor failed (CAM_SENSOR_FAILED)" }
    else { Bad "heard nothing from the camera (CAM_SILENT) - was the IO0-GND wire (or JP2) removed and the camera switched off and on?" }
  } catch { Bad ("could not listen on " + $cp + ": " + $_.Exception.Message) }
}
$gp = GlyphPort
if ($gp) {
  Start-Sleep -Seconds 2
  try {
    $sp = New-Object System.IO.Ports.SerialPort $gp, 115200
    $sp.Open(); Start-Sleep -Milliseconds 300; [void]$sp.ReadExisting()
    $sp.Write("ping`r`n"); Start-Sleep -Milliseconds 1500
    $r = $sp.ReadExisting(); $sp.Close()
    $line = ($r -split "`n" | Where-Object { $_ -match 'camera:' } | Select-Object -First 1)
    if ($line) { Write-Host ("       glyph| " + $line.Trim()) }
    if ($r -match 'camera: online') { Ok "Glyph can talk to the camera (LINK_OK). The screen should show CAM in green." }
    else { Bad "Glyph cannot hear the camera yet (LINK_NO)." }
  } catch { Bad ("could not ask the Glyph on " + $gp + ": " + $_.Exception.Message) }
}
Write-Host ""
Write-Host "  DONE. Next: double-click CHECK_LINK to test the camera link. For normal use: unplug the USB-C and the GMOD, bridge JP1, IO0 free." -ForegroundColor White
Write-Host "  Then: SW6 with the jaws EMPTY (learn), object in, SW4 to grip, SW5 to open." -ForegroundColor White
Stop-Transcript | Out-Null
[void](Read-Host "  press Enter to close")
