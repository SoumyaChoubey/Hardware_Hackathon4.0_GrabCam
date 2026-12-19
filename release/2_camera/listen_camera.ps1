# Record the camera's start-up log. JP2 removed, GMOD on J5. Run this, then switch the adapter OFF and ON within 10 s.
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
. "$dir\common.ps1"
Start-Transcript -Path "$dir\camera_log.txt" -Force | Out-Null
$port = Find-CamPort
if (-not $port) { Write-Host "RESULT: NO_PORT"; Stop-Transcript | Out-Null; Start-Sleep 15; exit 1 }
Write-Host ("Listening on " + $port + " for 25 s. Switch the adapter OFF and ON now.")
try {
  $sp = New-Object System.IO.Ports.SerialPort $port, 115200
  $sp.DtrEnable = $false; $sp.RtsEnable = $false; $sp.Open()
  $end = (Get-Date).AddSeconds(25)
  while ((Get-Date) -lt $end) { $t = $sp.ReadExisting(); if ($t) { Write-Host -NoNewline $t }; Start-Sleep -Milliseconds 200 }
  $sp.Close()
} catch { Write-Host ("Could not open " + $port + ": " + $_.Exception.Message) }
Write-Host "`nDone."
Stop-Transcript | Out-Null
Start-Sleep 10
