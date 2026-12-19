function Find-CamPort {
  # The GMOD USB-TTL adapter: any serial port that is not the Glyph (Espressif VID 303A)
  $all = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\(COM\d+\)' -and $_.PNPDeviceID -notmatch 'VID_303A' -and $_.PNPDeviceID -notmatch '^BTHENUM' -and $_.Name -notmatch 'Bluetooth' })
  $pref = @($all | Where-Object { $_.PNPDeviceID -match 'VID_(1A86|10C4|0403|067B)' })
  if ($pref.Count -gt 0) { $all = $pref }
  foreach ($d in $all) { Write-Host ("  serial port seen: " + $d.Name) }
  if ($all.Count -eq 0) { return $null }
  return [regex]::Match($all[0].Name, 'COM\d+').Value
}
function Find-Esptool {
  $tools = @()
  foreach ($c in 'python','py') { $g = Get-Command $c -ErrorAction SilentlyContinue; if ($g) { $tools += ,@($g.Source, '-m', 'esptool') } }
  Get-ChildItem "$env:USERPROFILE\.espressif\python_env\*\Scripts\python.exe" -ErrorAction SilentlyContinue | ForEach-Object { $tools += ,@($_.FullName, '-m', 'esptool') }
  foreach ($t in $tools) { $exe = $t[0]; $rest = @($t | Select-Object -Skip 1); & $exe @rest version *> $null; if ($LASTEXITCODE -eq 0) { return ,$t } }
  return $null
}
