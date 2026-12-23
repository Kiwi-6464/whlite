# Compiles glass.hlsl into glass_shader.h with the compiler that is part of Windows.
$ErrorActionPreference = "Stop"
Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
[ComImport, Guid("8BA5FB08-5195-40e2-AC58-0D989C3A0102"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] public interface IBlob { [PreserveSig] IntPtr Ptr(); [PreserveSig] IntPtr Size(); }
public static class Hlsl {
    [DllImport("d3dcompiler_47.dll")] static extern int D3DCompile(byte[] src, IntPtr n, string name, IntPtr def, IntPtr inc, string entry, string target, uint f1, uint f2, out IBlob code, out IBlob err);
    static byte[] Bytes(IBlob b) { byte[] r = new byte[(int)b.Size()]; Marshal.Copy(b.Ptr(), r, 0, r.Length); return r; }
    public static byte[] Make(byte[] src, string entry, string target) { IBlob c, e; int hr = D3DCompile(src, (IntPtr)src.Length, "glass.hlsl", IntPtr.Zero, IntPtr.Zero, entry, target, 1u << 15, 0, out c, out e); if (hr < 0) throw new Exception(System.Text.Encoding.ASCII.GetString(Bytes(e))); return Bytes(c); }
}
'@
$src = [IO.File]::ReadAllBytes("$PSScriptRoot\glass.hlsl"); $out = "// Made from glass.hlsl by glass.ps1: do not edit.`n#pragma once`n"
foreach ($s in @(@("vs", "vs_4_0"), @("ps", "ps_4_0"), @("middle", "ps_4_0"), @("quart", "ps_4_0"))) { $b = [Hlsl]::Make($src, $s[0], $s[1]); $out += "inline const unsigned char kGlass_$($s[0])[] = {`n"; for ($i = 0; $i -lt $b.Length; $i += 40) { $out += ($b[$i..([Math]::Min($i + 39, $b.Length - 1))] -join ",") + ",`n" }; $out += "};`n"; Write-Host "$($s[0]) $($b.Length) bytes" }
[IO.File]::WriteAllText("$PSScriptRoot\glass_shader.h", $out)
