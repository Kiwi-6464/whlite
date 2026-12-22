# The Windhawk dlls are still loaded in running programs, so Windows cannot delete them now. Queue them for deletion at the next restart.
Add-Type @"
using System; using System.Runtime.InteropServices;
public class Pend { [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool MoveFileEx(string a, string b, int f); }
"@
foreach ($root in "C:\Users\iwert\Apps\Windhawk", "C:\ProgramData\Windhawk") {
    if (-not (Test-Path $root)) { continue }
    $items = Get-ChildItem $root -Recurse -Force -ErrorAction SilentlyContinue | sort { $_.FullName.Length } -Descending
    foreach ($i in $items) { [Pend]::MoveFileEx($i.FullName, [NullString]::Value, 4) | Out-Null }   # 4 = delay until reboot
    [Pend]::MoveFileEx($root, [NullString]::Value, 4) | Out-Null
}
"queued"
Start-Sleep 2
