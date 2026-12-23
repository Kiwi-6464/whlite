# Builds windhawk.dll (runtime) and whlite.exe (loader) with the clang kept in Apps\whlite-toolchain.
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$clang = "C:\Users\iwert\Apps\whlite-toolchain\Compiler\bin\clang++.exe"
$mh = "$root\third_party\minhook-1.3.4"
$out = "$root\dist"
New-Item -ItemType Directory -Force $out | Out-Null

$common = @("-target", "x86_64-w64-mingw32", "-O2", "-DUNICODE", "-D_UNICODE", "-DWINVER=0x0A00", "-D_WIN32_WINNT=0x0A00",
            "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-Wno-pragma-pack", "-Wno-deprecated-declarations")

# MinHook (C)
$mhObjs = @()
foreach ($f in "buffer.c", "hook.c", "trampoline.c", "hde\hde64.c") {
    $o = Join-Path $out ([IO.Path]::GetFileName($f) + ".o")
    & $clang -x c @common "-I$mh\include" "-I$mh\src" -c "$mh\src\$f" -o $o
    if ($LASTEXITCODE) { throw "minhook $f failed" }
    $mhObjs += $o
}

# runtime DLL: Win32 only, no C++ standard library
& $clang -std=c++20 @common -nostdlib++ -shared "-I$mh\include" -x c++ "$root\src\runtime.cpp" -x none @mhObjs `
    -o "$out\windhawk.dll" -lwinhttp -ladvapi32 -ldbghelp
if ($LASTEXITCODE) { throw "runtime failed" }

# loader exe
& $clang -std=c++20 @common -static -mwindows -municode -x c++ "$root\src\loader.cpp" -x none "$root\src\whlite.res" -o "$out\whlite.exe" `
    -lshell32 -luser32 -lgdi32 -ladvapi32 -ldwmapi -lole32 -lshlwapi -lws2_32 -lbcrypt -luuid
if ($LASTEXITCODE) { throw "loader failed" }
# the shader of the glass, when it is newer than what was made of it
if ((Get-Item "$root\sdk\glass.hlsl").LastWriteTime -gt (Get-Item "$root\sdk\glass_shader.h").LastWriteTime) { & "$root\sdk\glass.ps1" }
# tool mods (standalone exes, static libc++): mods\<id>\main.cpp -> dist\mods\<id>\whlite.exe (same name as the loader: Task Manager groups them)
New-Item -ItemType Directory -Force "$out\mods" | Out-Null
Remove-Item "$out\mods\*.exe" -ErrorAction SilentlyContinue
foreach ($d in Get-ChildItem "$root\mods" -Directory) {
    $id = $d.Name
    New-Item -ItemType Directory -Force "$out\mods\$id" | Out-Null
    $res = "$root\src\mod-$id.res"; if (-not (Test-Path $res)) { $res = "$root\src\mod.res" }
    & $clang -std=c++20 -O2 -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 -target x86_64-w64-mingw32 -mwindows -municode -static `
        -Wno-pragma-pack -Wno-deprecated-declarations -x c++ "$($d.FullName)\main.cpp" -x none $res -o "$out\mods\$id\whlite.exe" `
        -ld2d1 -ld3d11 -ldxgi -ldcomp -ldwrite -lwindowscodecs -ldwmapi -lshlwapi -lshell32 -lole32 -loleaut32 -luuid -lversion -luser32 -lgdi32 -ladvapi32 -lpowrprof -liphlpapi -lmfplat -lmf -lmfuuid -lwinmm -lwinhttp -lwlanapi -lwbemuuid -lruntimeobject -lwindowsapp
    if ($LASTEXITCODE) { throw "mod $id failed" }
}
Write-Host "OK"
