# Listens to BOTH boards at once and says which camera-link wire is dead.
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
. "$dir\common.ps1"
Start-Transcript -Path "$dir\CHECK_LINK_log.txt" -Force | Out-Null
Write-Host ""
Write-Host "  CAMERA LINK CHECK" -ForegroundColor Cyan
Write-Host "  Needs: JP2 OPEN (IO0 not to GND), GMOD plugged in, Glyph USB-C plugged in." -ForegroundColor Yellow
$g = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPDeviceID -match 'VID_303A' -and $_.Name -match '\(COM\d+\)' })
$gp = if ($g.Count) { [regex]::Match($g[0].Name, 'COM\d+').Value } else { $null }
$cp = Find-CamPort
Write-Host "  Glyph port: $gp    Camera (GMOD) port: $cp"
$sg = $null; $sc = $null
if ($gp) { try { $sg = New-Object System.IO.Ports.SerialPort $gp, 115200; $sg.DtrEnable = $false; $sg.RtsEnable = $false; $sg.Open() } catch { Write-Host "  cannot open Glyph port: $_"; $sg = $null } }
if ($cp) { try { $sc = New-Object System.IO.Ports.SerialPort $cp, 115200; $sc.DtrEnable = $false; $sc.RtsEnable = $false; $sc.Open() } catch { Write-Host "  cannot open camera port: $_"; $sc = $null } }
Write-Host ""
Write-Host "  >> NOW switch the CAMERA power OFF and ON once. Listening for 25 s..." -ForegroundColor Yellow
$camTxt = ""; $glyTxt = ""
$t0 = Get-Date; $pinged = 0
while (((Get-Date) - $t0).TotalSeconds -lt 25) {
  Start-Sleep -Milliseconds 200
  if ($sc) { $camTxt += $sc.ReadExisting() }
  if ($sg) {
    $s = ((Get-Date) - $t0).TotalSeconds
    if (($pinged -eq 0 -and $s -gt 10) -or ($pinged -eq 1 -and $s -gt 18)) { $sg.Write("ping`r`n"); $pinged++ }
    $glyTxt += $sg.ReadExisting()
  }
}
if ($sc) { $sc.Close() }; if ($sg) { $sg.Write("status`r`n"); Start-Sleep -Milliseconds 1500; $glyTxt += $sg.ReadExisting(); $sg.Close() }
Write-Host "`n----- CAMERA SAID -----"; Write-Host $camTxt
Write-Host "`n----- GLYPH SAID -----"; Write-Host $glyTxt
Write-Host "`n----- VERDICT -----" -ForegroundColor Cyan
$camAlive = $camTxt -match 'gripcam|camera|sensor|link check'
$glyOk = $glyTxt -match 'camera: (online|ok|found)|READY'
if (-not $sc) { Write-Host "  GMOD not found - plug it in." }
elseif (-not $camAlive) { Write-Host "  CAMERA_NOT_RUNNING: camera printed nothing. Check: JP2/IO0 removed, camera 5V + GND, GMOD on J5." -ForegroundColor Red }
elseif ($camTxt -match 'link check: 0 bytes') { Write-Host "  WIRE_GLYPH_TO_CAM_DEAD: nothing reaches camera IO13. Check Glyph D14 -> camera IO13 and GND-GND." -ForegroundColor Red }
elseif ($camTxt -match 'link check: [1-9]\d* bytes, 0 good') { Write-Host "  NOISE_ON_IO13: bytes arrive but garbled. Check GND-GND and a short wire." -ForegroundColor Red }
if ($glyTxt -match 'so far: 0 \(none') { Write-Host "  WIRE_CAM_TO_GLYPH_DEAD: nothing reaches Glyph D13. Check camera IO14 -> Glyph D13." -ForegroundColor Red }
if ($glyOk) { Write-Host "  LINK_OK" -ForegroundColor Green }
Stop-Transcript | Out-Null
Write-Host "`n  Done. Tell Claude 'checked'."; Start-Sleep 8
