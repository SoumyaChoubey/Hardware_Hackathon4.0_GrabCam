# Flash the gripper firmware onto the Glyph (ESP32-S3) only, then listen to it. The camera is not touched.
# Before running: JP1 OPEN, adapter ON, Glyph USB-C plugged into this PC.
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
Start-Transcript -Path "$dir\flash_log.txt" -Force | Out-Null
$bl = Join-Path $dir 'bin\bootloader.bin'; $pt = Join-Path $dir 'bin\partition-table.bin'; $app = Join-Path $dir 'bin\gripper_glyph.bin'
Write-Host "Glyph Gripper Glyph v1.6.2 (screen off, flash at 40 MHz, recognition, heat tracking, power saving) flasher"
$devs = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match 'VID_303A' -and $_.Name -match '\(COM\d+\)' })
if ($devs.Count -eq 0) { Write-Host "RESULT: NO_PORT - no Espressif USB port found. Is the Glyph's USB-C plugged in?"; Stop-Transcript | Out-Null; Start-Sleep 20; exit 1 }
$port = [regex]::Match($devs[0].Name, 'COM\d+').Value
Write-Host ("Glyph port: " + $port)
$tools = @()
foreach ($c in 'python','py') { $g = Get-Command $c -ErrorAction SilentlyContinue; if ($g) { $tools += ,@($g.Source, '-m', 'esptool') } }
Get-ChildItem "$env:USERPROFILE\.espressif\python_env\*\Scripts\python.exe" -ErrorAction SilentlyContinue | ForEach-Object { $tools += ,@($_.FullName, '-m', 'esptool') }
$tool = $null
foreach ($t in $tools) { $exe = $t[0]; $rest = @($t | Select-Object -Skip 1); & $exe @rest version *> $null; if ($LASTEXITCODE -eq 0) { $tool = $t; break } }
if (-not $tool) { Write-Host "RESULT: NO_ESPTOOL - run: pip install esptool"; Stop-Transcript | Out-Null; Start-Sleep 20; exit 1 }
$exe = $tool[0]; $rest = @($tool | Select-Object -Skip 1)
& $exe @rest --chip esp32s3 --port $port -b 460800 write-flash 0x0 $bl 0x8000 $pt 0x10000 $app
if ($LASTEXITCODE -ne 0) { Write-Host "RESULT: FLASH_FAILED - close Arduino IDE / serial monitors and try again."; Stop-Transcript | Out-Null; Start-Sleep 20; exit 1 }
Write-Host "RESULT: FLASHED_OK"
Write-Host "Listening to the Glyph for 12 s..."
Start-Sleep -Seconds 4
try {
  $sp = New-Object System.IO.Ports.SerialPort $port, 115200
  $sp.ReadTimeout = 500; $sp.Open()
  $end = (Get-Date).AddSeconds(15)
  while ((Get-Date) -lt $end) { $t = $sp.ReadExisting(); if ($t) { Write-Host -NoNewline $t }; Start-Sleep -Milliseconds 200 }
  foreach ($c in 'ping', 'status', 'heat', 'power') { $sp.Write($c + "`r`n"); Start-Sleep -Milliseconds 2500; Write-Host ($sp.ReadExisting()) }
  $sp.Close()
} catch { Write-Host ("Could not open " + $port + " to listen: " + $_.Exception.Message) }
Write-Host "`nDone. This window closes in 15 s."
Stop-Transcript | Out-Null
Start-Sleep -Seconds 15
