# Removes Windhawk completely (needs admin). The compiler used for building lives separately in Apps\whlite-toolchain.
$ErrorActionPreference = "Continue"
Stop-ScheduledTask -TaskName WindhawkRunUITask -ErrorAction SilentlyContinue
Unregister-ScheduledTask -TaskName WindhawkRunUITask -Confirm:$false -ErrorAction SilentlyContinue
Stop-Service Windhawk -Force -ErrorAction SilentlyContinue
Get-Process windhawk, windhawk-x64-helper -ErrorAction SilentlyContinue | Stop-Process -Force
sc.exe delete Windhawk | Out-Null
Start-Sleep 2
foreach ($p in "C:\Users\iwert\Apps\Windhawk", "C:\ProgramData\Windhawk") { if (Test-Path $p) { Remove-Item $p -Recurse -Force -ErrorAction Continue } }
foreach ($k in "HKLM:\SOFTWARE\Windhawk", "HKCU:\Software\Windhawk", "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Windhawk", "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Windhawk") { Remove-Item $k -Recurse -Force -ErrorAction SilentlyContinue }
Get-ChildItem "$env:ProgramData\Microsoft\Windows\Start Menu\Programs", "$env:APPDATA\Microsoft\Windows\Start Menu\Programs" -Filter "Windhawk*" -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
"service: " + [bool](Get-Service Windhawk -ErrorAction SilentlyContinue)
"folder: " + (Test-Path "C:\Users\iwert\Apps\Windhawk")
"programdata: " + (Test-Path "C:\ProgramData\Windhawk")
"task: " + [bool](Get-ScheduledTask -TaskName WindhawkRunUITask -ErrorAction SilentlyContinue)
Start-Sleep 4
