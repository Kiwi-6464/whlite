# Stops whlite, restarts the shell processes (so the old runtime unloads), copies the new build, starts whlite.
param([switch]$Debug)
$ErrorActionPreference = "Stop"
$src = Join-Path (Split-Path $PSScriptRoot) "dist"
$d = Join-Path $env:LOCALAPPDATA "whlite"
Get-Process whlite -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep 1
Get-Process StartMenuExperienceHost, SearchHost, explorer -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep 4
Copy-Item "$src\windhawk.dll", "$src\whlite.exe" $d -Force
if ($Debug) { New-Item "$d\debug.flag" -ItemType File -Force | Out-Null } else { Remove-Item "$d\debug.flag" -ErrorAction SilentlyContinue }
Remove-Item "$d\logs\*" -ErrorAction SilentlyContinue
Start-Process "$d\whlite.exe" -WorkingDirectory $d
