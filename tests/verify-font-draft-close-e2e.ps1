#Requires -Version 7
param(
    [string]$ExePath = 'build-win\qcnote.exe',
    [int]$TimeoutSec = 30,
    [switch]$KeepTemp
)

# =====================================================================
# qcnote TC-M23 补测（需求-弹窗非模态化，P2）：字体对话框打开期间置脏文档
# WM_CLOSE —— 正常热退出且草稿落盘、下次启动可恢复。
#
# 组合既有钩子（不改生产代码）：
#   --userdir=<path>       用户目录隔离（不触碰 %LOCALAPPDATA%\qcnote）
#   --selftest-dump=<path> WM_APP+6 同步采样 JSON（documents/content/modified
#                          与 dialogs.font/uiLocked/mainEnabled）
#   WM_APP+7 wParam=8      RouteCommand(SetFont) 打开字体对话框（仅 --headless
#                          响应；= 菜单「视图▸字体…」同一命令路径）
#   WM_CHAR 直投           真实键入路径置脏（草稿 1s 防抖 + timer 落盘）
#
# 断言链：
#   A1 键入后打开字体对话框（QcnoteFontDialog 窗口出现）
#   A2 dump.dialogs.font=true 且 uiLocked=false 且 mainEnabled=true（非模态）
#   A3 防抖 1.6s 后 <userdir>\drafts\*.json 已落盘（对话框打开期间草稿照常写）
#   A4 WM_CLOSE 正常退出（退出码 0；owned 字体对话框由系统先行销毁）
#   A5 退出后草稿文件仍在，内容含键入文本
#   A6 同 userdir 重启：documents=1、content 恢复、modified=true（●标记）
#
# 防扰：全程 --headless——主窗口与弹层（字体对话框等 owner 锚定弹层）全程
# 离屏停泊（启动期 -32000，会话几何恢复后重新停泊到 (320,20000)；
# src/main.cpp headless 停泊段 +
# RestoreAtStartup 重停泊），屏幕上不显示、不抢前台焦点。进程清理 try/finally
# 按 PID 对象，绝不误杀本机其他 qcnote 实例。
# 用法：pwsh.exe -NoProfile -ExecutionPolicy Bypass -File tests\verify-font-draft-close-e2e.ps1
# 退出码：0 = 通过；1 = 失败；2 = 前置缺失
# =====================================================================

[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding           = [System.Text.Encoding]::UTF8
chcp 65001 | Out-Null
$ProgressPreference = 'SilentlyContinue'

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [System.IO.Path]::IsPathRooted($ExePath)) {
    $ExePath = Join-Path $root $ExePath
}
if (-not (Test-Path $ExePath)) {
    Write-Output "[FATAL] exe not found: $ExePath"
    exit 2
}
$ExePath = (Resolve-Path $ExePath).Path

$TempRoot = Join-Path ($env:QCNOTE_TEST_RUN_ROOT ?? 'D:\temp\aiRunner\opencode') "qcnote-font-draft-close-e2e-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Force -Path $TempRoot | Out-Null
if ($KeepTemp) { Write-Output "temp-root: $TempRoot" }

# ---------------- Win32 P/Invoke ----------------
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Collections.Generic;
public class QcFdcE2e {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lp);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int max);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    // CharSet=Unicode 必须显式：ANSI 变体的 WM_CHAR 会按 CP_ACP 转换 wParam，
    // 中文（>0xFF）必乱码（verify-session-draft-e2e 同款约定）
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr MonitorFromWindow(IntPtr h, uint flags);  // flags: MONITOR_DEFAULTTONULL=0
    [DllImport("user32.dll")] public static extern bool SendMessageTimeout(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    public static IntPtr Send(IntPtr h, uint msg, IntPtr w, IntPtr l) {
        IntPtr result = IntPtr.Zero;
        SendMessageTimeout(h, msg, w, l, 2 /*SMTO_ABORTIFHUNG*/, 5000, out result);
        return result;
    }
    public static List<IntPtr> WindowsOfPid(uint target, string cls) {
        var list = new List<IntPtr>();
        EnumWindows((h, lp) => {
            uint pid; GetWindowThreadProcessId(h, out pid);
            if (pid == target) {
                // 不过滤 IsWindowVisible：--headless 下窗口不可见仍可收消息
                var sb = new StringBuilder(256);
                GetClassName(h, sb, 256);
                if (sb.ToString() == cls) list.Add(h);
            }
            return true;
        }, IntPtr.Zero);
        return list;
    }
}
"@

# ---------------- 常量（与 exe 钩子对齐，见 verify-font-selftest.ps1） ----------------
$WM_CLOSE_MSG   = 0x0010
$WM_CHAR        = 0x0102
$MSG_DUMP       = 0x8006      # WM_APP+6（kMsgSelftestDump）
$MSG_COMMAND    = 0x8007      # WM_APP+7（kMsgSelftestCommand，仅 --headless 响应）
$CMD_NEW        = 1           # = Ctrl+N
$CMD_SETFONT    = 8           # = 菜单「视图▸字体…」
$kMainClass     = 'QcnoteMainWindow'
$kFontDlgClass  = 'QcnoteFontDialog'
$DraftText      = 'font-draft-close-TCM23-内容-123'   # 键入文本（含中文）

$DumpPath = Join-Path $TempRoot 'dump.json'
$UserDir  = Join-Path $TempRoot 'user'

# ---------------- 断言收集 ----------------
$script:Results = @()
function Assert-Cond([string]$case, [bool]$cond, [string]$detail = '') {
    $script:Results += [pscustomobject]@{ Case = $case; Pass = $cond; Detail = $detail }
    $tag = if ($cond) { 'PASS' } else { 'FAIL' }
    Write-Output ("  [{0}] {1}{2}" -f $tag, $case, $(if ($detail) { "  ($detail)" } else { '' }))
}

$script:Procs = @()
function Start-App {
    $p = Start-Process -FilePath $ExePath `
        -ArgumentList @('--headless', "--userdir=$UserDir", "--selftest-dump=$DumpPath") `
        -PassThru -WorkingDirectory $TempRoot
    $script:Procs += $p
    return $p
}
function Wait-MainWindow([System.Diagnostics.Process]$proc, [int]$timeoutMs = 10000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        if ($proc.HasExited) { throw "进程提前退出（ExitCode=$($proc.ExitCode)）" }
        $wins = [QcFdcE2e]::WindowsOfPid([uint32]$proc.Id, $kMainClass)
        if ($wins.Count -gt 0) { return $wins[0] }
        Start-Sleep -Milliseconds 50
    }
    throw "10s 内未找到主窗口"
}
function Wait-ClassWindow([System.Diagnostics.Process]$proc, [string]$cls, [int]$timeoutMs = 10000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        if ($proc.HasExited) { throw "进程提前退出（ExitCode=$($proc.ExitCode)）" }
        $wins = [QcFdcE2e]::WindowsOfPid([uint32]$proc.Id, $cls)
        if ($wins.Count -gt 0) { return $wins[0] }
        Start-Sleep -Milliseconds 50
    }
    return [IntPtr]::Zero
}
function Get-DumpJson([IntPtr]$main) {
    Remove-Item $DumpPath -Force -ErrorAction SilentlyContinue
    $r = [IntPtr]::Zero
    [QcFdcE2e]::SendMessageTimeout($main, $MSG_DUMP, [IntPtr]::Zero, [IntPtr]::Zero, 2, 5000, [ref]$r) | Out-Null
    if (Test-Path $DumpPath) {
        return Get-Content $DumpPath -Raw -Encoding utf8 | ConvertFrom-Json
    }
    return $null
}
function Stop-App([System.Diagnostics.Process]$proc, [IntPtr]$main) {
    [QcFdcE2e]::Send($main, $WM_CLOSE_MSG, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
        if (-not $proc.HasExited) { $proc.Kill() }
        throw "WM_CLOSE 后 $TimeoutSec s 未退出"
    }
}

# ---------------- 用例 ----------------
$script:Fatal = $false
try {
    Write-Output '== TC-M23 字体对话框打开期间置脏文档 WM_CLOSE：热退出 + 草稿落盘 + 重启恢复 =='

    # —— 进程 1：新建 + 键入置脏 + 打开字体对话框 + WM_CLOSE ——
    $p1 = Start-App
    $main1 = Wait-MainWindow $p1
    # 欢迎页无编辑器：先新建文档，Scintilla 子窗口随后创建（重试等待）
    [QcFdcE2e]::Send($main1, $MSG_COMMAND, [IntPtr]$CMD_NEW, [IntPtr]::Zero) | Out-Null
    $sci = [IntPtr]::Zero
    $swSci = [System.Diagnostics.Stopwatch]::StartNew()
    while ($swSci.ElapsedMilliseconds -lt 10000) {
        $sci = [QcFdcE2e]::FindWindowEx($main1, [IntPtr]::Zero, 'Scintilla', $null)
        if ($sci -ne [IntPtr]::Zero) { break }
        Start-Sleep -Milliseconds 50
    }
    if ($sci -eq [IntPtr]::Zero) { throw '未找到 Scintilla 编辑器子窗口' }
    Start-Sleep -Milliseconds 150
    foreach ($ch in $DraftText.ToCharArray()) {
        [QcFdcE2e]::PostMessage($sci, $WM_CHAR, [IntPtr][int]$ch, [IntPtr]::Zero) | Out-Null
    }
    Start-Sleep -Milliseconds 200

    # A1：打开字体对话框（非模态，窗口类 QcnoteFontDialog）
    [QcFdcE2e]::Send($main1, $MSG_COMMAND, [IntPtr]$CMD_SETFONT, [IntPtr]::Zero) | Out-Null
    $fontDlg = Wait-ClassWindow $p1 $kFontDlgClass 5000
    Assert-Cond 'A1 字体对话框打开（QcnoteFontDialog 窗口出现）' ($fontDlg -ne [IntPtr]::Zero)

    # A1a：headless 停泊保护（判据：主窗口持久化形态为几何恢复后重停泊
    # (320,20000)、从不 ShowWindow；字体对话框以主窗口几何为锚同步离屏。
    # 若删掉 src/main.cpp 的重停泊或 setUnclampedForTest 接线，主窗口/字体
    # 对话框将回到可见区域并挂上监视器，本组断言应变红）
    Assert-Cond 'A1a headless 主窗口不可见（IsWindowVisible=false）' (-not [QcFdcE2e]::IsWindowVisible($main1))
    Assert-Cond 'A1a headless 主窗口不挂监视器（MonitorFromWindow=NULL）' ([QcFdcE2e]::MonitorFromWindow($main1, 0) -eq [IntPtr]::Zero)
    Assert-Cond 'A1a headless 字体对话框不挂监视器（MonitorFromWindow=NULL）' ([QcFdcE2e]::MonitorFromWindow($fontDlg, 0) -eq [IntPtr]::Zero)

    # A2：dump dialogs 段（font=true、uiLocked=false、mainEnabled=true）
    $dump1 = Get-DumpJson $main1
    $a2Ok = ($null -ne $dump1 -and $dump1.dialogs.font -eq $true -and $dump1.dialogs.uiLocked -eq $false -and $dump1.dialogs.mainEnabled -eq $true)
    $a2Detail = ''
    if ($null -ne $dump1) { $a2Detail = 'font={0} uiLocked={1} mainEnabled={2}' -f $dump1.dialogs.font, $dump1.dialogs.uiLocked, $dump1.dialogs.mainEnabled }
    Assert-Cond 'A2 dump.dialogs.font=true 且 uiLocked=false 且 mainEnabled=true（非模态不锁窗）' $a2Ok $a2Detail

    # A3：草稿 1s 防抖 + 200ms timer + 余量 → drafts\*.json 落盘（对话框打开期间）
    Start-Sleep -Milliseconds 1600
    $draftsDir = Join-Path $UserDir 'drafts'
    $draftFiles = @(Get-ChildItem $draftsDir -Filter '*.json' -File -ErrorAction SilentlyContinue)
    Assert-Cond 'A3 字体对话框打开期间草稿落盘（drafts\*.json 出现）' ($draftFiles.Count -ge 1) ('drafts={0}' -f $draftFiles.Count)
    $draftRaw1 = ''
    if ($draftFiles.Count -ge 1) { $draftRaw1 = Get-Content $draftFiles[0].FullName -Raw -Encoding utf8 }
    Assert-Cond 'A3b 草稿内容含键入文本' ($draftRaw1.Contains($DraftText))

    # A4：WM_CLOSE 正常热退出（字体对话框打开期间；退出码 0）
    Stop-App $p1 $main1
    Assert-Cond 'A4 对话框打开期间 WM_CLOSE 正常退出（退出码 0）' ($p1.ExitCode -eq 0) ('ExitCode={0}' -f $p1.ExitCode)

    # A5：退出后草稿文件仍在、内容正确
    $draftFiles2 = @(Get-ChildItem $draftsDir -Filter '*.json' -File -ErrorAction SilentlyContinue)
    $draftRaw2 = ''
    if ($draftFiles2.Count -ge 1) { $draftRaw2 = Get-Content $draftFiles2[0].FullName -Raw -Encoding utf8 }
    Assert-Cond 'A5 退出后草稿仍在且内容含键入文本' ($draftFiles2.Count -ge 1 -and $draftRaw2.Contains($DraftText)) ('drafts={0}' -f $draftFiles2.Count)

    # —— 进程 2：同 userdir 重启 → 草稿恢复 ——
    $p2 = Start-App
    $main2 = Wait-MainWindow $p2
    Start-Sleep -Milliseconds 600   # 草稿恢复异步完成后采样
    $dump2 = Get-DumpJson $main2
    $a6Ok = $false
    $a6Detail = ''
    if ($null -ne $dump2 -and $dump2.documents.Count -ge 1) {
        $content2 = $dump2.documents[0].content.Replace([char]13 + [string][char]10, [string][char]10)
        $a6Ok = ($dump2.documents.Count -eq 1 -and $dump2.documents[0].modified -eq $true -and $content2.Contains($DraftText))
        $a6Detail = 'docs={0} modified={1}' -f $dump2.documents.Count, $dump2.documents[0].modified
    }
    Assert-Cond 'A6 重启恢复：documents=1、modified=true、content 含键入文本' $a6Ok $a6Detail
    Stop-App $p2 $main2
    Assert-Cond 'A7 恢复进程正常退出（退出码 0）' ($p2.ExitCode -eq 0)
}
catch {
    Write-Output ('[FATAL] ' + $_.Exception.Message)
    $script:Fatal = $true
}
finally {
    foreach ($p in $script:Procs) {
        try {
            if (-not $p.HasExited) {
                $p.Kill()
                $p.WaitForExit(3000) | Out-Null
            }
            $p.Dispose()
        } catch { }
    }
}

$failed = $script:Fatal -or ($script:Results | Where-Object { -not $_.Pass }).Count -gt 0
foreach ($r in $script:Results) { if (-not $r.Pass) { Write-Output ('  FAIL detail: ' + $r.Case + ' ' + $r.Detail) } }
Write-Output ''
if ($failed) { Write-Output '总结: FAIL'; exit 1 } else { Write-Output '总结: PASS'; exit 0 }
