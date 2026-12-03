#Requires -Version 7
param([string]$ExePath = 'build-win\qcnote.exe')

# 只把 EXE 作为数据资源打开，不运行应用、不创建窗口。
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding = [System.Text.Encoding]::UTF8
chcp 65001 | Out-Null
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [IO.Path]::IsPathRooted($ExePath)) { $ExePath = Join-Path $root $ExePath }
$ExePath = (Resolve-Path -LiteralPath $ExePath).Path
$source = [IO.File]::ReadAllBytes((Join-Path $root 'src/icons/qcnote.ico'))
Add-Type -AssemblyName System.Drawing.Common
Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.Runtime.InteropServices;

public static class QcIconResources {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true, SetLastError=true)]
    public static extern IntPtr LoadLibraryExW(string path, IntPtr file, uint flags);
    [DllImport("kernel32.dll")]
    public static extern bool FreeLibrary(IntPtr module);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, ExactSpelling=true, SetLastError=true)]
    static extern IntPtr FindResourceW(IntPtr module, IntPtr name, IntPtr type);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern int SizeofResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll", SetLastError=true)]
    static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")]
    static extern IntPtr LockResource(IntPtr resource);

    public static byte[] Read(IntPtr module, int id, int type) {
        var resource = FindResourceW(module, (IntPtr)id, (IntPtr)type);
        if (resource == IntPtr.Zero) throw new Win32Exception();
        var size = SizeofResource(module, resource);
        if (size <= 0) throw new Win32Exception();
        var loaded = LoadResource(module, resource);
        if (loaded == IntPtr.Zero) throw new Win32Exception();
        var data = LockResource(loaded);
        if (data == IntPtr.Zero) throw new InvalidOperationException("LockResource");
        var result = new byte[size];
        Marshal.Copy(data, result, 0, size);
        return result;
    }
}
'@

function Assert-Icon([bool]$Condition, [string]$What) {
    if (-not $Condition) { throw $What }
    Write-Output "[PASS] $What"
}
function Get-Sha([byte[]]$Bytes) {
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($Bytes))
}

$module = [QcIconResources]::LoadLibraryExW($ExePath, [IntPtr]::Zero, 0x22) # DATAFILE | IMAGE_RESOURCE
if ($module -eq [IntPtr]::Zero) {
    throw [ComponentModel.Win32Exception]::new([Runtime.InteropServices.Marshal]::GetLastWin32Error())
}
try {
    $group = [QcIconResources]::Read($module, 101, 14) # IDI_ICON1, RT_GROUP_ICON
    $sizes = @(16, 24, 32, 48, 64, 256)
    Assert-Icon ($group.Length -eq (6 + 14 * $sizes.Count)) 'EXE 内有完整的 RT_GROUP_ICON'
    foreach ($header in $source, $group) {
        Assert-Icon ([BitConverter]::ToUInt16($header,0) -eq 0 -and
                     [BitConverter]::ToUInt16($header,2) -eq 1 -and
                     [BitConverter]::ToUInt16($header,4) -eq $sizes.Count) 'ICO 头与六帧计数'
    }
    for ($i = 0; $i -lt $sizes.Count; ++$i) {
        $size = $sizes[$i]
        $srcEntry = 6 + 16 * $i
        $groupEntry = 6 + 14 * $i
        $encoded = $size % 256
        $id = [BitConverter]::ToUInt16($group, $groupEntry + 12)
        $frame = [QcIconResources]::Read($module, $id, 3) # RT_ICON
        $offset = [BitConverter]::ToUInt32($source, $srcEntry + 12)
        $length = [BitConverter]::ToUInt32($source, $srcEntry + 8)
        Assert-Icon ($group[$groupEntry] -eq $encoded -and $group[$groupEntry + 1] -eq $encoded -and
            $source[$srcEntry] -eq $encoded -and $source[$srcEntry + 1] -eq $encoded -and
            [BitConverter]::ToUInt16($group, $groupEntry + 6) -eq 32 -and
            $frame.Length -eq $length -and
            $frame.Length -eq [BitConverter]::ToUInt32($group, $groupEntry + 8) -and
            (Get-Sha $frame) -eq (Get-Sha $source[$offset..($offset + $length - 1)])) "$size px：尺寸、32 位深度、内嵌帧与 ICO 逐字节一致"
        $stream = [IO.MemoryStream]::new($frame)
        try {
            $image = [Drawing.Bitmap]::new($stream)
            try {
                Assert-Icon ($image.Width -eq $size -and $image.Height -eq $size -and
                             $image.GetPixel(0,0).A -eq 0 -and
                             $image.GetPixel([int]($size / 2),[int]($size / 2)).A -eq 255) "$size px：可解码，有透明外角及不透明图面"
                if ($size -eq 16) {
                    $body = $image.GetPixel(3, 5)
                    $ink = $image.GetPixel(7, 7)
                    Assert-Icon ($body.A -eq 255 -and ($body.G - $body.R) -gt 42 -and
                                 ($body.B - $body.R) -gt 42 -and
                                 $ink.A -eq 255 -and $ink.R -gt 180 -and $ink.G -gt 190 -and
                                 $image.GetPixel(13, 2).A -eq 0 -and
                                 $image.GetPixel(13, 7).A -eq 255) '16 px：蓝青纸面、折角外轮廓、亮色字线'
                }
            } finally { $image.Dispose() }
        } finally { $stream.Dispose() }
    }
    "overall: PASS (exe sha256=$((Get-FileHash -LiteralPath $ExePath -Algorithm SHA256).Hash))"
} finally {
    [void][QcIconResources]::FreeLibrary($module)
}
