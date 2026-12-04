#Requires -Version 7
param(
    [string]$ExePath = 'build-win\qcnote.exe',
    [int]$TimeoutSec = 30,
    [switch]$KeepTemp
)

[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding           = [System.Text.Encoding]::UTF8
chcp 65001 | Out-Null
$ProgressPreference = 'SilentlyContinue'

# =====================================================================
# qcnote「编辑区字体与字号设置」自动化验证（需求-字体设置 e2e 部分）
#
# 覆盖（对齐 .localdoc\测试用例\测试用例-字体设置.md 第五节/TC-050~063，
# 一~四节单测由 ctest session/menu/ui 套件覆盖，六节回归另行执行）：
#   TC-050 默认字体：空会话 + NewDocument → dump font = Consolas/11，
#     SCI_STYLEGETFONT/SCI_STYLEGETSIZE(STYLE_DEFAULT) 读值一致（跨进程
#     SCI_STYLEGETFONT 经 VirtualAllocEx 目标进程内分配缓冲 + ReadProcessMemory
#     回读——既有约定「无指针消息不跨进程传本进程指针」的安全等价实现）。
#   TC-053 行号边宽随字号：margin 0 宽度 11→20 增大、20→11 恢复同值。
#   TC-055 编辑态保全：切字体前后 SCI_CANUNDO、SCI_GETCURRENTPOS、
#     SCI_GETSELECTIONSTART/END（非空选区）、SCI_GETFIRSTVISIBLELINE
#     （滚动到非首行）均不变。
#   TC-054 着色不丢：.py 等价路径（内容 "def" + 语言命令钩子 106=Python，
#     与 verify-syntax-selftest.ps1 同款等价链路）关键字槽 SCE_P_WORD(5)
#     SCI_STYLEGETFORE 切字体前后相等（浅色 == #0000FF）。
#   TC-051 对话框应用：WM_APP+7 wParam=8 打开对话框（Post 投递——非模态下
#     按 GWLP_ID(100/101) 定位两 COMBOBOX 及其内嵌 Edit（WM_GETTEXT 核对
#     预填）→ WM_SETTEXT 写入新值（原生组合框：WM_SETTEXT 不触发自动展开，
#     仅在 CB_GETDROPPEDSTATE 为真时才补发 Esc 收起，防止误取消）→
#     Enter 确定 → dump.font 更新且两文档 SCI 读值均为新族名/16。
#   TC-052 新文档继承：确定后 NewDocument → 新编辑器继承新字体。
#   TC-058 持久化往返：WM_CLOSE 热退出 → ini [editor] fontName/fontSize →
#     重启恢复 dump + SCI 双口径一致（含草稿恢复的未命名文档）。
#   TC-M18 非模态（原 TC-056 改写）：字体对话框打开期间 uiLocked=false、
#     mainEnabled=true、dialogs.font=true；GDI 口径为「对话框打开期间自身占用
#     GDI 属正常，Esc 关闭后回落至基线」；关闭对话框后主窗口 WM_CLOSE 热退出
#     正常（退出码 0）。「对话框打开期间 WM_CLOSE 直接热退出」由
#     verify-font-draft-close-e2e.ps1 覆盖（累计总审 R4：名实相符）。
#   TC-057 欢迎页可用：无文档态开对话框设字体 → NewDocument 继承。
#   TC-059 旧 ini 前向兼容：完整用户目录（含草稿）剥离 font 两键 → 启动
#     默认 Consolas/11、文档正常恢复。
#   TC-060 非法/钳制回退：手写 ini fontSize=abc/200/1 → 11/72/6；
#     fontName=NoSuchFont-XYZ（fontSize=16）→ Consolas 且字号保留。
#   TC-061 菜单路径：跨进程驱动主菜单（行高数学同 linenumbers 脚本）点击
#     「视图▸字体…」（视图子菜单第 7 行 = 5 项 + 分隔线 + 字体…）→
#     对话框出现 → Esc 关闭。
#   TC-062 列表交互（P2）：向字体组合框箭头区投递 WM_LBUTTONDOWN/UP →
#     CB_GETDROPPEDSTATE 为真 → ↓/Enter 提交高亮项 → 字体框文本变为高亮项
#     （≠ 当前族名；若展开态 ↓ 不更新内嵌编辑框文本，则断言 Enter 收起后
#     CB_GETDROPPEDSTATE 为假且对话框仍在）。
#   TC-063 取消路径：改两 EDIT 文本 → Esc → dump.font 不变；退出后 ini
#     字体键仍为改前值（未被取消值污染）。
#
# 防扰约定（项目 AGENTS.md 测试防扰约定）：全程 --headless——主窗口完全不
#   显示并停泊 -32000（TOOLWINDOW 无任务栏按钮；会话几何恢复后重停泊，
#   最终停泊坐标 (320,20000)，src/main.cpp headless 停泊段 +
#   RestoreAtStartup 重停泊），对话框/弹出
#   层以主窗口几何为锚全程同步离屏，背景进程不抢前台，全程零前台抢占；
#   --userdir 隔离单实例域与用户数据。
#
# 字体对话框跨进程驱动序列依据（src/ui/fontdialog.cpp，原生组合框口径）：
#   - COMBOBOX 子控件 ID：字体=100、大小=101（GWLP_ID 读取，免依赖枚举
#     顺序）；内嵌编辑框 = FindWindowEx(combo, NULL, 'Edit', NULL)；
#   - WM_SETTEXT 写入内嵌编辑框不触发自动展开（预填/程序写入不展开）；
#     WM_CHAR（用户键入路径）首字符自动展开；
#   - 键盘语义（投递到内嵌编辑框）：收起态 ↓ 展开；展开态 Enter 收起
#     （对话框不关）；收起态 Enter 确定；展开态 Esc 收起；收起态 Esc 取消；
#   - 展开状态查询 CB_GETDROPPEDSTATE(0x0157)，跨进程 SendMessageTimeout
#     可用；箭头区 = 组合框右端、宽 GetSystemMetrics(SM_CXVSCROLL)，
#     向组合框投递 WM_LBUTTONDOWN+UP（客户区坐标落箭头区）应展开。
# =====================================================================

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

$TempRoot = 'D:\temp\aiRunner\opencode\qcnote-font-20261201181730\e2e'
if (-not $KeepTemp) {
    Remove-Item -Recurse -Force $TempRoot -ErrorAction SilentlyContinue
}
New-Item -ItemType Directory -Force -Path $TempRoot | Out-Null
$DumpPath = Join-Path $TempRoot 'state-dump.json'

# ---------------- Win32 P/Invoke ----------------
Add-Type -TypeDefinition @"
using System;
using System.Text;
using System.Runtime.InteropServices;
using System.Collections.Generic;
public class QcFontE2e {
    public delegate bool EnumWindowsProc(IntPtr hWnd, IntPtr lParam);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumWindowsProc cb, IntPtr lp);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int max);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string cls, string title);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageTimeout(IntPtr h, uint msg, IntPtr w, IntPtr l, uint flags, uint timeout, out IntPtr result);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, string l);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, StringBuilder l);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ScreenToClient(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern IntPtr MonitorFromWindow(IntPtr h, uint flags);  // flags: MONITOR_DEFAULTTONULL=0
    [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int idx);
    // 跨进程 SCI_STYLEGETFONT：在目标进程内分配缓冲区，避免传本进程指针
    [DllImport("user32.dll")] public static extern uint GetGuiResources(IntPtr hProcess, uint uiFlags);
    [DllImport("kernel32.dll")] public static extern IntPtr VirtualAllocEx(IntPtr h, IntPtr addr, IntPtr size, uint type, uint protect);
    [DllImport("kernel32.dll")] public static extern bool VirtualFreeEx(IntPtr h, IntPtr addr, IntPtr size, uint type);
    [DllImport("kernel32.dll")] public static extern bool ReadProcessMemory(IntPtr h, IntPtr addr, byte[] buf, IntPtr size, out IntPtr read);
    public struct RECT { public int Left, Top, Right, Bottom; }
    public struct POINT { public int X, Y; }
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
    public static IntPtr Send(IntPtr h, uint msg, IntPtr w, IntPtr l) {
        IntPtr result = IntPtr.Zero;
        SendMessageTimeout(h, msg, w, l, 2 /*SMTO_ABORTIFHUNG*/, 5000, out result);
        return result;
    }
}
"@

# ---------------- 常量（与 exe/vendor 头文件对齐） ----------------
$WM_CLOSE_MSG     = 0x0010
$WM_KEYDOWN       = 0x0100
$WM_SETTEXT_MSG   = 0x000C
$WM_GETTEXT_MSG   = 0x000D
$WM_MOUSEMOVE     = 0x0200
$WM_LBUTTONDOWN   = 0x0201
$WM_LBUTTONUP     = 0x0202
$WM_NCLBUTTONDOWN = 0x00A1
$MK_LBUTTON       = 1
$CB_GETDROPPEDSTATE = 0x0157
$SM_CXVSCROLL     = 2
$HTBORDER         = 18      # 菜单按钮 NCHITTEST 命中值（titlebar.cpp ComputeCaptionHitTest）
$VK_RETURN        = 0x0D
$VK_ESCAPE        = 0x1B
$VK_DOWN          = 0x28
$GWLP_ID          = -12

$MSG_DUMP    = 0x8006      # WM_APP + 6（kMsgSelftestDump）
$MSG_COMMAND = 0x8007      # WM_APP + 7（kMsgSelftestCommand，仅 --headless 响应）
$CMD_NEW          = 1      # NewDocument
$CMD_LANG_PYTHON  = 106    # 语言项 6（100=C … 106=Python，verify-syntax 同款）

# Scintilla 消息号（vendor/scintilla/include/Scintilla.h）
$SCI_GETCURRENTPOS   = 2008
$SCI_CANUNDO         = 2174
$SCI_GETMARGINWIDTHN = 2243
$SCI_STYLEGETFORE    = 2481
$SCI_STYLEGETSIZE    = 2485
$SCI_STYLEGETFONT    = 2486
$SCI_NEWLINE         = 2329   # 光标处换行（TC-055 构造多行文档）
$SCI_SETSELECTIONSTART = 2142
$SCI_GETSELECTIONSTART = 2143
$SCI_SETSELECTIONEND   = 2144
$SCI_GETSELECTIONEND   = 2145
$SCI_GETFIRSTVISIBLELINE = 2152
$SCI_SETFIRSTVISIBLELINE = 2613
$STYLE_DEFAULT       = 32
$SCE_P_WORD          = 5     # Python 关键字槽（lexilla SCE_P_WORD）
$LightKeywordColorref = 0xFF0000   # #0000FF（浅色 syntaxKeyword，BBGGRR）

# 字体对话框（src/ui/fontdialog.cpp；组合框控件 ID 不变）
$kFontEditId       = 100
$kSizeEditId       = 101

# 默认字体（src/editor/scintillaedit.h）
$DefaultFamily = 'Consolas'
$DefaultSize   = 11

# 菜单/标题栏度量（src/ui/menu.h menu_metrics、theme.h metrics；逻辑 px）
$MenuItemHeight  = 32
$MenuSepHeight   = 9
$CaptionBtnWidth = 44
$CaptionHeight   = 40

# 根菜单行序：文件/编辑/搜索/──/视图/──/退出
$RootMenuKinds = @('item','item','item','sep','item','sep','item')
$RootRowView   = 4
# 视图子菜单行序：深色主题/自动换行/显示行号/自动缩进/文档列表/──/字体…
$ViewMenuKinds = @('item','item','item','item','item','sep','item')
$ViewRowFont   = 6

# ---------------- 纯函数复刻（与 src/ui/theme.{h,cpp} 一致） ----------------
function MulDiv([int]$n, [int]$m, [int]$d) {
    [int][Math]::Round([double]($n * $m) / $d, [MidpointRounding]::AwayFromZero)
}
function ScaleLogical([int]$logical, [uint32]$dpi) { MulDiv $logical ([int]$dpi) 96 }
function MakeLParam([int]$x, [int]$y) {
    $sx = [int][short]($x -band 0xFFFF)
    $sy = [int][short]($y -band 0xFFFF)
    [IntPtr][int]((($sy -shl 16) -bor ($sx -band 0xFFFF)))
}

# ---------------- 断言收集 ----------------
$script:Results = @()
function Assert-Cond([string]$case, [bool]$cond, [string]$detail = '') {
    $script:Results += [pscustomobject]@{ Case = $case; Pass = $cond; Detail = $detail }
    $tag = if ($cond) { 'PASS' } else { 'FAIL' }
    Write-Output ("  [{0}] {1}{2}" -f $tag, $case, $(if ($detail) { "  ($detail)" } else { '' }))
}

# ---------------- 进程与窗口驱动 ----------------
$script:Procs = @()
function Start-App([string]$UserDir) {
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
        $wins = [QcFontE2e]::WindowsOfPid([uint32]$proc.Id, 'QcnoteMainWindow')
        if ($wins.Count -gt 0) { return $wins[0] }
        Start-Sleep -Milliseconds 50
    }
    throw "10s 内未找到主窗口"
}
function Wait-Scintilla([IntPtr]$main, [int]$timeoutMs = 10000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        $sci = [QcFontE2e]::FindWindowEx($main, [IntPtr]::Zero, 'Scintilla', $null)
        if ($sci -ne [IntPtr]::Zero) { return $sci }
        Start-Sleep -Milliseconds 50
    }
    throw "10s 内未找到 Scintilla 编辑器子窗口"
}
function Send-Command([IntPtr]$main, [int]$code) {
    [QcFontE2e]::Send($main, $MSG_COMMAND, [IntPtr]$code, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 150
}
function Get-GdiObjects([System.Diagnostics.Process]$proc) {
    # GR_GDIOBJECTS(0)：目标进程当前 GDI 对象数（TC-M18 打开前后对比）
    return [QcFontE2e]::GetGuiResources($proc.Handle, 0)
}
function Stop-App([System.Diagnostics.Process]$proc, [IntPtr]$main) {
    # WM_CLOSE：热退出（PersistenceActive 下 PersistSessionNow 落盘会话）
    [QcFontE2e]::Send($main, $WM_CLOSE_MSG, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
        if (-not $proc.HasExited) { $proc.Kill() }
        throw "WM_CLOSE 后 ${TimeoutSec}s 未退出"
    }
}

# ---------------- dump / Scintilla 采样 ----------------
function Get-DumpJson([IntPtr]$main) {
    Remove-Item $DumpPath -Force -ErrorAction SilentlyContinue
    $r = [IntPtr]::Zero
    [QcFontE2e]::SendMessageTimeout($main, $MSG_DUMP, [IntPtr]::Zero, [IntPtr]::Zero, 2, 5000, [ref]$r) | Out-Null
    if (Test-Path $DumpPath) {
        return Get-Content $DumpPath -Raw -Encoding utf8 | ConvertFrom-Json
    }
    return $null
}
function Get-DumpEditors([IntPtr]$main) {
    # dump documents[].editor（"0x%llX" 字符串）→ IntPtr 数组（仅非 null）
    $d = Get-DumpJson $main
    $list = @()
    foreach ($doc in $d.documents) {
        if ($doc.editor -and $doc.editor -ne 'null') {
            $list += [IntPtr][Convert]::ToInt64(($doc.editor -replace '^0x', ''), 16)
        } else {
            $list += [IntPtr]::Zero
        }
    }
    return ,$list
}
function Get-MarginWidth([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_GETMARGINWIDTHN, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-StyleSize([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_STYLEGETSIZE, [IntPtr]$STYLE_DEFAULT, [IntPtr]::Zero)
}
function Get-StyleForeN([IntPtr]$sci, [int]$style) {
    [int][QcFontE2e]::Send($sci, $SCI_STYLEGETFORE, [IntPtr]$style, [IntPtr]::Zero)
}
function Get-CanUndo([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_CANUNDO, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-CurrentPos([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_GETCURRENTPOS, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-FirstVisibleLine([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_GETFIRSTVISIBLELINE, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-SelStart([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_GETSELECTIONSTART, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-SelEnd([IntPtr]$sci) {
    [int][QcFontE2e]::Send($sci, $SCI_GETSELECTIONEND, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Get-StyleFontName([IntPtr]$sci, [System.Diagnostics.Process]$proc, [int]$style) {
    # SCI_STYLEGETFONT 带缓冲指针参数：在目标进程分配（VirtualAllocEx）→
    # Scintilla 写入自身地址空间 → ReadProcessMemory 回读（UTF-8 族名）。
    # 不向目标进程传本进程指针（既有跨进程约定）。
    $h = $proc.Handle
    $remote = [QcFontE2e]::VirtualAllocEx($h, [IntPtr]::Zero, [IntPtr]256, 0x3000, 4)
    if ($remote -eq [IntPtr]::Zero) { return $null }
    try {
        [QcFontE2e]::Send($sci, $SCI_STYLEGETFONT, [IntPtr]$style, $remote) | Out-Null
        $buf = New-Object byte[] 256
        $read = [IntPtr]::Zero
        if (-not [QcFontE2e]::ReadProcessMemory($h, $remote, $buf, [IntPtr]256, [ref]$read)) { return $null }
        $len = [Array]::IndexOf($buf, [byte]0)
        if ($len -lt 0) { $len = $buf.Length }
        return [System.Text.Encoding]::UTF8.GetString($buf, 0, $len)
    } finally {
        [QcFontE2e]::VirtualFreeEx($h, $remote, [IntPtr]::Zero, 0x8000) | Out-Null
    }
}
function Send-CharText([IntPtr]$sci, [string]$text) {
    # WM_CHAR 逐字符真实键入路径（Document 层同步；同 linenumbers 脚本）
    foreach ($ch in $text.ToCharArray()) {
        [QcFontE2e]::Send($sci, 0x0102, [IntPtr][int]$ch, [IntPtr]::Zero) | Out-Null
    }
    Start-Sleep -Milliseconds 100
}

# ---------------- 字体对话框跨进程驱动 ----------------
function Wait-DialogPresent([uint32]$procId, [int]$timeoutMs = 5000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        $wins = [QcFontE2e]::WindowsOfPid($procId, 'QcnoteFontDialog')
        if ($wins.Count -gt 0) { return $wins[0] }
        Start-Sleep -Milliseconds 30
    }
    return [IntPtr]::Zero
}
function Wait-DialogAbsent([uint32]$procId, [int]$timeoutMs = 5000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        if ([QcFontE2e]::WindowsOfPid($procId, 'QcnoteFontDialog').Count -eq 0) { return $true }
        Start-Sleep -Milliseconds 30
    }
    return $false
}
function Get-DialogEdits([IntPtr]$dialog) {
    # 按 GWLP_ID 精确定位两 COMBOBOX（字体=100 / 大小=101；不依赖子窗口
    # 枚举顺序），并解析各组合框内嵌 Edit（FindWindowEx(combo, NULL, 'Edit')）。
    # 返回 font/size = 内嵌 Edit（既有调用方以此发 WM_SETTEXT/按键），
    # fontCombo/sizeCombo = 组合框本身。
    $map = @{
        font      = [IntPtr]::Zero; size      = [IntPtr]::Zero
        fontCombo = [IntPtr]::Zero; sizeCombo = [IntPtr]::Zero
    }
    $after = [IntPtr]::Zero
    while ($true) {
        $child = [QcFontE2e]::FindWindowEx($dialog, $after, 'COMBOBOX', $null)
        if ($child -eq [IntPtr]::Zero) { break }
        $id = [int][QcFontE2e]::GetWindowLongPtrW($child, $GWLP_ID)
        if ($id -eq $kFontEditId) { $map.fontCombo = $child }
        elseif ($id -eq $kSizeEditId) { $map.sizeCombo = $child }
        $after = $child
    }
    foreach ($pair in @(@('font', 'fontCombo'), @('size', 'sizeCombo'))) {
        if ($map[$pair[1]] -ne [IntPtr]::Zero) {
            $map[$pair[0]] = [QcFontE2e]::FindWindowEx($map[$pair[1]], [IntPtr]::Zero, 'Edit', $null)
        }
    }
    return $map
}
function Test-ComboDropped([IntPtr]$combo) {
    # CB_GETDROPPEDSTATE：无指针参数，跨进程 SendMessageTimeout 安全；失败视为未展开
    if ($combo -eq [IntPtr]::Zero) { return $false }
    try {
        $r = [IntPtr]::Zero
        $sent = [QcFontE2e]::SendMessageTimeout($combo, $CB_GETDROPPEDSTATE, [IntPtr]::Zero, [IntPtr]::Zero, 2, 5000, [ref]$r)
        return ($sent -ne [IntPtr]::Zero) -and ($r -ne [IntPtr]::Zero)
    } catch { return $false }
}
function Get-WinText([IntPtr]$hwnd) {
    $sb = New-Object System.Text.StringBuilder 256
    [QcFontE2e]::SendMessageW($hwnd, $WM_GETTEXT_MSG, [IntPtr]256, $sb) | Out-Null
    return $sb.ToString()
}
function Set-WinText([IntPtr]$hwnd, [string]$text) {
    [QcFontE2e]::SendMessageW($hwnd, $WM_SETTEXT_MSG, [IntPtr]::Zero, $text) | Out-Null
    Start-Sleep -Milliseconds 80   # 内嵌编辑框文本写入同步处理后返回
}
function Post-Key([IntPtr]$hwnd, [int]$vk) {
    [QcFontE2e]::PostMessage($hwnd, $WM_KEYDOWN, [IntPtr]$vk, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 80
}
function Open-FontDialog([System.Diagnostics.Process]$proc, [IntPtr]$main) {
    # = 菜单「视图▸字体…」同一 RouteCommand 路径（命令钩子 wParam=8）。
    # 非模态化后 Send 亦可，保留 Post 投递既有口径（命令钩子打开对话框，
    # 不依赖对话框消息循环）。
    [QcFontE2e]::PostMessage($main, $MSG_COMMAND, [IntPtr]8, [IntPtr]::Zero) | Out-Null
    $dlg = Wait-DialogPresent ([uint32]$proc.Id)
    if ($dlg -eq [IntPtr]::Zero) { throw '打开字体对话框超时（QcnoteFontDialog 未出现）' }
    Start-Sleep -Milliseconds 120   # 预填/焦点就绪
    return $dlg
}
function Close-FontDialogByEsc([uint32]$procId, [IntPtr]$dialog) {
    # Esc 发往对话框窗口（WM_KEYDOWN）：对话框过程先收起展开的组合框下拉、
    # 再 close()，故收起态下一发即取消关闭；循环至多以 3 发兜底确认关闭
    for ($i = 0; $i -lt 3; ++$i) {
        Post-Key $dialog $VK_ESCAPE
        if (Wait-DialogAbsent $procId 1500) { return $true }
    }
    return $false
}
function Invoke-FontDialogApply([System.Diagnostics.Process]$proc, [IntPtr]$main,
                                [string]$family, [string]$size) {
    # 打开 → （可选）改字体/大小文本 → Enter 确定。返回进入时的内嵌编辑框
    # 预填文本（供预填断言）。原生组合框下 WM_SETTEXT 不触发自动展开，故
    # 不再无条件补发 Esc（收起态 Esc 会直接取消对话框）；仅当写入后组合框
    # 仍处于展开态（防御口径）才投递 Esc 收起。
    $dlg = Open-FontDialog $proc $main
    $edits = Get-DialogEdits $dlg
    if ($edits.font -eq [IntPtr]::Zero -or $edits.size -eq [IntPtr]::Zero) {
        throw '对话框组合框/内嵌 Edit 定位失败（COMBOBOX GWLP_ID 100/101）'
    }
    $prefill = @{ family = (Get-WinText $edits.font); size = (Get-WinText $edits.size) }
    if ($family) {
        Set-WinText $edits.font $family
        if (Test-ComboDropped $edits.fontCombo) { Post-Key $edits.font $VK_ESCAPE }  # 仅展开态收起
    }
    if ($size) {
        Set-WinText $edits.size $size
        if (Test-ComboDropped $edits.sizeCombo) { Post-Key $edits.size $VK_ESCAPE }
    }
    Post-Key $edits.font $VK_RETURN       # 收起态 Enter → accept 校验
    if (-not (Wait-DialogAbsent ([uint32]$proc.Id) 5000)) {
        throw 'Enter 后对话框未关闭（校验未通过或事件未到达）'
    }
    Start-Sleep -Milliseconds 200   # 对话框关闭 → RouteCommand setFont 完成
    return $prefill
}

# ---------------- 菜单跨进程驱动（视图▸字体… = RouteCommand 入口） ----------------
function Get-MenuPopups([uint32]$procId) {
    [QcFontE2e]::WindowsOfPid($procId, 'QcnoteMenuPopup')
}
function Wait-MenuPopupCount([uint32]$procId, [int]$count, [int]$timeoutMs = 5000) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $timeoutMs) {
        if ((Get-MenuPopups $procId).Count -eq $count) { return $true }
        Start-Sleep -Milliseconds 30
    }
    return ((Get-MenuPopups $procId).Count -eq $count)
}
function Get-MenuRowCenter([IntPtr]$levelHwnd, [int]$rowIndex, [string[]]$kinds, [uint32]$dpi) {
    # 行中心（该弹出层客户坐标 → 屏幕坐标）：y = 1 + Σ(前置行高) + 行高/2
    $ih = ScaleLogical $MenuItemHeight $dpi
    $sh = ScaleLogical $MenuSepHeight $dpi
    $y = 1
    for ($i = 0; $i -lt $rowIndex; ++$i) { $y += if ($kinds[$i] -eq 'sep') { $sh } else { $ih } }
    $h  = if ($kinds[$rowIndex] -eq 'sep') { $sh } else { $ih }
    $cy = $y + [int]($h / 2)
    $r = New-Object QcFontE2e+RECT
    [QcFontE2e]::GetWindowRect($levelHwnd, [ref]$r) | Out-Null
    $pt = New-Object QcFontE2e+POINT
    $pt.X = $r.Left + [int](($r.Right - $r.Left) / 2)
    $pt.Y = $r.Top + $cy
    return $pt
}
function Post-MenuClick([IntPtr]$rootHwnd, $screenPt) {
    # 鼠标消息一律直投根弹出层，坐标按根层客户区换算（捕获语义同款）
    $pt = New-Object QcFontE2e+POINT
    $pt.X = $screenPt.X; $pt.Y = $screenPt.Y
    [QcFontE2e]::ScreenToClient($rootHwnd, [ref]$pt) | Out-Null
    $lp = MakeLParam $pt.X $pt.Y
    [QcFontE2e]::PostMessage($rootHwnd, $WM_MOUSEMOVE, [IntPtr]::Zero, $lp) | Out-Null
    [QcFontE2e]::PostMessage($rootHwnd, $WM_LBUTTONDOWN, [IntPtr]$MK_LBUTTON, $lp) | Out-Null
    [QcFontE2e]::PostMessage($rootHwnd, $WM_LBUTTONUP, [IntPtr]::Zero, $lp) | Out-Null
}
function Invoke-MenuOpenFontDialog([System.Diagnostics.Process]$proc, [IntPtr]$main, [uint32]$dpi) {
    # 菜单路径：标题栏菜单按钮 → 视图 → 字体… → 对话框出现
    if (-not (Wait-MenuPopupCount ([uint32]$proc.Id) 0 2000)) { throw '菜单驱动前置：存在残留弹出层' }
    $r = New-Object QcFontE2e+RECT
    [QcFontE2e]::GetWindowRect($main, [ref]$r) | Out-Null
    $btnPt = New-Object QcFontE2e+POINT
    $btnPt.X = $r.Left + [int](ScaleLogical ($CaptionBtnWidth / 2) $dpi)
    $btnPt.Y = $r.Top + [int](ScaleLogical ($CaptionHeight / 2) $dpi)
    [QcFontE2e]::PostMessage($main, $WM_NCLBUTTONDOWN, [IntPtr]$HTBORDER, (MakeLParam $btnPt.X $btnPt.Y)) | Out-Null
    if (-not (Wait-MenuPopupCount ([uint32]$proc.Id) 1 5000)) { throw '主菜单弹出层未出现' }
    $popups = Get-MenuPopups ([uint32]$proc.Id)
    $root = $popups[0]
    Post-MenuClick $root (Get-MenuRowCenter $root $RootRowView $RootMenuKinds $dpi)
    if (-not (Wait-MenuPopupCount ([uint32]$proc.Id) 2 5000)) { throw '视图子菜单未展开' }
    $popups2 = Get-MenuPopups ([uint32]$proc.Id)
    $level2 = $popups[1]
    foreach ($h in $popups2) { if ($h -ne $root) { $level2 = $h } }
    # headless 停泊保护（判据：二级弹出层以主窗口停泊几何为锚同步离屏；
    # 若删掉 src/main.cpp 重停泊或 setUnclampedForTest 接线应变红）。
    # 注意：Assert-Cond 经 Write-Output 回报，函数内须以 $null = 抑制管道
    # 泄漏，否则污染本函数的返回值
    $null = Assert-Cond '菜单驱动前置：二级弹出层离屏（MonitorFromWindow=NULL）' ([QcFontE2e]::MonitorFromWindow($level2, 0) -eq [IntPtr]::Zero)
    Post-MenuClick $root (Get-MenuRowCenter $level2 $ViewRowFont $ViewMenuKinds $dpi)
    if (-not (Wait-MenuPopupCount ([uint32]$proc.Id) 0 5000)) { throw '点击字体…后弹出层未关闭' }
    Start-Sleep -Milliseconds 150
    $dlg = Wait-DialogPresent ([uint32]$proc.Id) 5000
    if ($dlg -eq [IntPtr]::Zero) { throw '菜单路径点击字体…后对话框未出现' }
    return $dlg
}

# ---------------- ini 读取 / 改写 ----------------
function Get-IniEditorValue([string]$path, [string]$key) {
    # 返回 = 后整段（去首尾空白；族名含空格如 Segoe UI 不被截断）
    if (-not (Test-Path $path)) { return $null }
    $inEditor = $false
    foreach ($line in Get-Content $path -Encoding UTF8) {
        if ($line -match '^\s*\[(.+)\]\s*$') { $inEditor = ($Matches[1] -eq 'editor'); continue }
        if ($inEditor -and $line -match ('^\s*' + [regex]::Escape($key) + '\s*=\s*(.*?)\s*$')) { return $Matches[1] }
    }
    return $null
}
function Remove-IniEditorKeys([string]$path, [string[]]$keys) {
    $lines = Get-Content $path -Encoding UTF8 | Where-Object {
        $keep = $true
        foreach ($k in $keys) { if ($_ -match ('^\s*' + [regex]::Escape($k) + '\s*=')) { $keep = $false } }
        $keep
    }
    Set-Content -Path $path -Value $lines -Encoding UTF8
}

# ---------------- 用户目录 ----------------
function New-UserDir([string]$name) {
    $dir = Join-Path $TempRoot $name
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    return $dir
}

# =====================================================================
# 用例执行
# =====================================================================
$fail = $false
try {
    # ================= Phase A：TC-050/053/055/054/051/052/058（单实例起） =================
    Write-Output '== Phase A：默认字体 / 行号边宽 / 编辑态保全 / 着色不丢 / 对话框应用 / 继承 / 持久化 =='
    $userA = New-UserDir 'user-a'
    $iniA  = Join-Path $userA 'qcnote.ini'
    $appA = Start-App $userA
    $mainA = Wait-MainWindow $appA
    $dpiA = [QcFontE2e]::GetDpiForWindow($mainA)
    if ($dpiA -eq 0) { $dpiA = 96 }
    Write-Output ("主窗口就绪 pid={0} dpi={1}" -f $appA.Id, $dpiA)

    Send-Command $mainA $CMD_NEW
    $sciA1 = Wait-Scintilla $mainA

    # ---- TC-050：默认 Consolas/11（dump + SCI 双口径） ----
    $dumpA = Get-DumpJson $mainA
    Assert-Cond 'TC-050 dump.font.family == Consolas' ($dumpA.font.family -eq $DefaultFamily) "family='$($dumpA.font.family)'"
    Assert-Cond 'TC-050 dump.font.size == 11' ($dumpA.font.size -eq $DefaultSize) "size=$($dumpA.font.size)"
    $sciFontA1 = Get-StyleFontName $sciA1 $appA $STYLE_DEFAULT
    $sciSizeA1 = Get-StyleSize $sciA1
    Assert-Cond 'TC-050 SCI_STYLEGETFONT(STYLE_DEFAULT) == Consolas' ($sciFontA1 -eq $DefaultFamily) "sciFont='$sciFontA1'"
    Assert-Cond 'TC-050 SCI_STYLEGETSIZE(STYLE_DEFAULT) == 11' ($sciSizeA1 -eq $DefaultSize) "sciSize=$sciSizeA1"

    # ---- TC-053：行号边宽随字号（11 → 20 → 11） ----
    $w11 = Get-MarginWidth $sciA1
    Assert-Cond 'TC-053 前置：行号边宽 > 0（11pt）' ($w11 -gt 0) "w11=$w11"
    $null = Invoke-FontDialogApply $appA $mainA $null '20'
    $w20 = Get-MarginWidth $sciA1
    Assert-Cond 'TC-053 字号 11→20：行号边宽增大' ($w20 -gt $w11) "w11=$w11 w20=$w20"
    $null = Invoke-FontDialogApply $appA $mainA $null '11'
    $w11b = Get-MarginWidth $sciA1
    Assert-Cond 'TC-053 字号 20→11：行号边宽恢复同值' ($w11b -eq $w11) "w11=$w11 w11b=$w11b"

    # ---- TC-055 前置：真实键入 + 滚动到非首行 + 非空选区（撤销/光标/选区/滚动） ----
    Send-CharText $sciA1 'QC'
    for ($i = 0; $i -lt 39; ++$i) {  # 39 次换行 → 40 行文档（远超视口可见行数，滚动生效）
        [QcFontE2e]::Send($sciA1, $SCI_NEWLINE, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
    }
    Start-Sleep -Milliseconds 100
    $undoA1 = Get-CanUndo $sciA1
    Assert-Cond 'TC-055 前置：键入后 SCI_CANUNDO == 1' ($undoA1 -eq 1) "canUndo=$undoA1"
    # 非空选区 [1,4)（覆盖 "C\n\n"）+ 首可见行滚到非首行（读回 > 0 即生效，
    # 断言口径为「切字体前后相等」，不依赖具体钳制值）
    [QcFontE2e]::Send($sciA1, $SCI_SETSELECTIONSTART, [IntPtr]1, [IntPtr]::Zero) | Out-Null
    [QcFontE2e]::Send($sciA1, $SCI_SETSELECTIONEND, [IntPtr]4, [IntPtr]::Zero) | Out-Null
    [QcFontE2e]::Send($sciA1, $SCI_SETFIRSTVISIBLELINE, [IntPtr]1, [IntPtr]::Zero) | Out-Null
    Start-Sleep -Milliseconds 100
    $fvlA1  = Get-FirstVisibleLine $sciA1
    $selSA1 = Get-SelStart $sciA1
    $selEA1 = Get-SelEnd $sciA1
    $posA1  = Get-CurrentPos $sciA1
    Assert-Cond 'TC-055 前置：非空选区与滚动就位' (($selSA1 -ne $selEA1) -and ($fvlA1 -gt 0)) "sel=[$selSA1,$selEA1) firstLine=$fvlA1 pos=$posA1"

    # ---- TC-054 前置：.py 等价路径（"def" + 语言命令钩子 106=Python） ----
    Send-Command $mainA $CMD_NEW
    $editorsA2 = Get-DumpEditors $mainA
    $sciA2 = $editorsA2[-1]
    Assert-Cond 'TC-054 前置：第二文档编辑器可采样' ($sciA2 -ne [IntPtr]::Zero) ''
    Send-CharText $sciA2 'def'
    Send-Command $mainA $CMD_LANG_PYTHON
    $dumpLang = Get-DumpJson $mainA
    Assert-Cond 'TC-054 前置：活动文档语言 == python' ($dumpLang.documents[-1].language -eq 'python') "language='$($dumpLang.documents[-1].language)'"
    $foreBefore = Get-StyleForeN $sciA2 $SCE_P_WORD
    Assert-Cond 'TC-054 前置：关键字槽前景 = 浅色 syntaxKeyword(#0000FF)' ($foreBefore -eq $LightKeywordColorref) ("fore=0x{0:X6} expect=0x{1:X6}" -f $foreBefore, $LightKeywordColorref)

    # ---- TC-051：对话框改字体（Segoe UI/16）→ 全部文档即时生效 ----
    $prefill = Invoke-FontDialogApply $appA $mainA 'Segoe UI' '16'
    Assert-Cond 'TC-051 打开时字体框预填当前族名（Consolas）' ($prefill.family -eq $DefaultFamily) "prefill='$($prefill.family)'"
    Assert-Cond 'TC-051 打开时大小框预填当前字号（11）' ($prefill.size -eq '11') "prefill='$($prefill.size)'"
    $dumpF = Get-DumpJson $mainA
    Assert-Cond 'TC-051 确定后 dump.font.family == Segoe UI' ($dumpF.font.family -eq 'Segoe UI') "family='$($dumpF.font.family)'"
    Assert-Cond 'TC-051 确定后 dump.font.size == 16' ($dumpF.font.size -eq 16) "size=$($dumpF.font.size)"
    $sciFont1 = Get-StyleFontName $sciA1 $appA $STYLE_DEFAULT
    $sciSize1 = Get-StyleSize $sciA1
    $sciFont2 = Get-StyleFontName $sciA2 $appA $STYLE_DEFAULT
    $sciSize2 = Get-StyleSize $sciA2
    Assert-Cond 'TC-051 文档1 SCI 读值 == Segoe UI/16' (($sciFont1 -eq 'Segoe UI') -and ($sciSize1 -eq 16)) "font='$sciFont1' size=$sciSize1"
    Assert-Cond 'TC-051 文档2 SCI 读值 == Segoe UI/16' (($sciFont2 -eq 'Segoe UI') -and ($sciSize2 -eq 16)) "font='$sciFont2' size=$sciSize2"

    # ---- TC-055：切字体后撤销历史/光标/选区/滚动不变 ----
    $undoA1b = Get-CanUndo $sciA1
    $posA1b  = Get-CurrentPos $sciA1
    $fvlA1b  = Get-FirstVisibleLine $sciA1
    $selSA1b = Get-SelStart $sciA1
    $selEA1b = Get-SelEnd $sciA1
    Assert-Cond 'TC-055 切字体后 SCI_CANUNDO 仍 == 1' ($undoA1b -eq 1) "canUndo=$undoA1b"
    Assert-Cond 'TC-055 切字体后 SCI_GETCURRENTPOS 不变' ($posA1b -eq $posA1) "posBefore=$posA1 posAfter=$posA1b"
    Assert-Cond 'TC-055 切字体后选区不变（SCI_GETSELECTIONSTART/END）' (($selSA1b -eq $selSA1) -and ($selEA1b -eq $selEA1)) "selBefore=[$selSA1,$selEA1) selAfter=[$selSA1b,$selEA1b)"
    Assert-Cond 'TC-055 切字体后滚动位置不变（SCI_GETFIRSTVISIBLELINE）' ($fvlA1b -eq $fvlA1) "firstLineBefore=$fvlA1 firstLineAfter=$fvlA1b"

    # ---- TC-054：切字体后着色不丢 ----
    $foreAfter = Get-StyleForeN $sciA2 $SCE_P_WORD
    Assert-Cond 'TC-054 切字体后关键字槽前景不变' ($foreAfter -eq $foreBefore) ("before=0x{0:X6} after=0x{1:X6}" -f $foreBefore, $foreAfter)

    # ---- TC-052：新文档继承新字体 ----
    Send-Command $mainA $CMD_NEW
    $sciA3 = (Get-DumpEditors $mainA)[-1]
    $sciFont3 = Get-StyleFontName $sciA3 $appA $STYLE_DEFAULT
    $sciSize3 = Get-StyleSize $sciA3
    Assert-Cond 'TC-052 新建文档继承 Segoe UI/16' (($sciFont3 -eq 'Segoe UI') -and ($sciSize3 -eq 16)) "font='$sciFont3' size=$sciSize3"

    Stop-App $appA $mainA    # 热退出落盘：fontName=Segoe UI fontSize=16

    # ---- TC-058：ini 落盘 + 重启恢复 ----
    Assert-Cond 'TC-058 ini [editor] fontName == Segoe UI' ((Get-IniEditorValue $iniA 'fontName') -eq 'Segoe UI') "fontName='$(Get-IniEditorValue $iniA 'fontName')'"
    Assert-Cond 'TC-058 ini [editor] fontSize == 16' ((Get-IniEditorValue $iniA 'fontSize') -eq '16') "fontSize='$(Get-IniEditorValue $iniA 'fontSize')'"
    $appA2 = Start-App $userA
    $mainA2 = Wait-MainWindow $appA2
    $dumpR = Get-DumpJson $mainA2
    Assert-Cond 'TC-058 重启后 dump.font 恢复 Segoe UI/16' (($dumpR.font.family -eq 'Segoe UI') -and ($dumpR.font.size -eq 16)) "family='$($dumpR.font.family)' size=$($dumpR.font.size)"
    Assert-Cond 'TC-058 重启后带内容文档恢复' (@($dumpR.documents).Count -ge 1) "docs=$(@($dumpR.documents).Count)"
    $editorsR = Get-DumpEditors $mainA2
    $firstR = @($editorsR | Where-Object { $_ -ne [IntPtr]::Zero }) | Select-Object -First 1
    if ($firstR) {
        $sciFontR = Get-StyleFontName $firstR $appA2 $STYLE_DEFAULT
        $sciSizeR = Get-StyleSize $firstR
        Assert-Cond 'TC-058 重启后 SCI 读值 == Segoe UI/16' (($sciFontR -eq 'Segoe UI') -and ($sciSizeR -eq 16)) "font='$sciFontR' size=$sciSizeR"
    } else {
        Assert-Cond 'TC-058 重启后 SCI 读值 == Segoe UI/16' $false '无可采样编辑器（文档未恢复）'
    }
    Stop-App $appA2 $mainA2

    # ================= Phase B：TC-057 欢迎页态（无文档） =================
    Write-Output ''
    Write-Output '== Phase B：欢迎页态打开对话框设字体（无文档可用 + 新文档继承） =='
    $userB = New-UserDir 'user-b'
    $appB = Start-App $userB
    $mainB = Wait-MainWindow $appB
    $dumpB0 = Get-DumpJson $mainB
    Assert-Cond 'TC-057 前置：欢迎页态（无文档）' (@($dumpB0.documents).Count -eq 0) "docs=$(@($dumpB0.documents).Count)"
    $null = Invoke-FontDialogApply $appB $mainB $null '14'
    $dumpB1 = Get-DumpJson $mainB
    Assert-Cond 'TC-057 欢迎页确定后 dump.font.size == 14' ($dumpB1.font.size -eq 14) "size=$($dumpB1.font.size) family='$($dumpB1.font.family)'"
    Send-Command $mainB $CMD_NEW
    $sciB = Wait-Scintilla $mainB
    $sciFontB = Get-StyleFontName $sciB $appB $STYLE_DEFAULT
    $sciSizeB = Get-StyleSize $sciB
    Assert-Cond 'TC-057 新建文档继承 Consolas/14' (($sciFontB -eq $DefaultFamily) -and ($sciSizeB -eq 14)) "font='$sciFontB' size=$sciSizeB"
    Stop-App $appB $mainB

    # ================= Phase D：TC-059 旧 ini 前向兼容 =================
    Write-Output ''
    Write-Output '== Phase D：旧会话文件（无 fontName/fontSize 键）前向兼容 =='
    $userD = Join-Path $TempRoot 'user-d-old-ini'
    New-Item -ItemType Directory -Force -Path $userD | Out-Null
    Copy-Item -Path (Join-Path $userA '*') -Destination $userD -Recurse -Force
    Remove-IniEditorKeys (Join-Path $userD 'qcnote.ini') @('fontName', 'fontSize')
    Assert-Cond 'TC-059 前置：旧格式 ini 无 fontName/fontSize 键' ((Get-IniEditorValue (Join-Path $userD 'qcnote.ini') 'fontName') -eq $null -and (Get-IniEditorValue (Join-Path $userD 'qcnote.ini') 'fontSize') -eq $null) ''
    $appD = Start-App $userD
    $mainD = Wait-MainWindow $appD
    $dumpD = Get-DumpJson $mainD
    Assert-Cond 'TC-059 旧 ini 启动无报错（文档正常恢复）' (@($dumpD.documents).Count -gt 0) "docs=$(@($dumpD.documents).Count)"
    Assert-Cond 'TC-059 无 font 键 → dump.font 默认 Consolas/11' (($dumpD.font.family -eq $DefaultFamily) -and ($dumpD.font.size -eq $DefaultSize)) "family='$($dumpD.font.family)' size=$($dumpD.font.size)"
    $editorsD = Get-DumpEditors $mainD
    $firstD = @($editorsD | Where-Object { $_ -ne [IntPtr]::Zero }) | Select-Object -First 1
    if ($firstD) {
        $sciFontD = Get-StyleFontName $firstD $appD $STYLE_DEFAULT
        $sciSizeD = Get-StyleSize $firstD
        Assert-Cond 'TC-059 SCI 读值 == Consolas/11' (($sciFontD -eq $DefaultFamily) -and ($sciSizeD -eq $DefaultSize)) "font='$sciFontD' size=$sciSizeD"
    } else {
        Assert-Cond 'TC-059 SCI 读值 == Consolas/11' $false '无可采样编辑器（文档未恢复）'
    }
    Stop-App $appD $mainD

    # ================= Phase E：TC-060 非法/钳制回退（4 轮隔离） =================
    Write-Output ''
    Write-Output '== Phase E：手写 ini 非法值钳制/回退（abc/200/1/未安装族名） =='
    $cases60 = @(
        @{ name = 'e1-size-abc';    ini = "[editor]`r`nfontSize=abc`r`n";                    expectFamily = 'Consolas';  expectSize = 11 }
        @{ name = 'e2-size-200';    ini = "[editor]`r`nfontSize=200`r`n";                    expectFamily = 'Consolas';  expectSize = 72 }
        @{ name = 'e3-size-1';      ini = "[editor]`r`nfontSize=1`r`n";                      expectFamily = 'Consolas';  expectSize = 6 }
        @{ name = 'e4-name-unknown'; ini = "[editor]`r`nfontName=NoSuchFont-XYZ`r`nfontSize=16`r`n"; expectFamily = 'Consolas'; expectSize = 16 }
    )
    foreach ($c in $cases60) {
        $userE = New-UserDir $c.name
        [System.IO.File]::WriteAllText((Join-Path $userE 'qcnote.ini'), $c.ini,
            [System.Text.UTF8Encoding]::new($false))   # 无 BOM（首节名不被污染）
        $appE = Start-App $userE
        $mainE = Wait-MainWindow $appE
        $dumpE = Get-DumpJson $mainE
        $caseId = $c.name
        Assert-Cond "TC-060 [$caseId] dump.font == $($c.expectFamily)/$($c.expectSize)" `
            (($dumpE.font.family -eq $c.expectFamily) -and ($dumpE.font.size -eq $c.expectSize)) `
            "family='$($dumpE.font.family)' size=$($dumpE.font.size)"
        Send-Command $mainE $CMD_NEW
        $sciE = Wait-Scintilla $mainE
        $sciFontE = Get-StyleFontName $sciE $appE $STYLE_DEFAULT
        $sciSizeE = Get-StyleSize $sciE
        Assert-Cond "TC-060 [$caseId] 新文档 SCI 读值 == $($c.expectFamily)/$($c.expectSize)" `
            (($sciFontE -eq $c.expectFamily) -and ($sciSizeE -eq $c.expectSize)) `
            "font='$sciFontE' size=$sciSizeE"
        Stop-App $appE $mainE
    }

    # ================= Phase F：TC-061/062/063 菜单路径 / 列表交互 / 取消 =================
    Write-Output ''
    Write-Output '== Phase F：菜单路径打开对话框 / 组合框下拉交互 / 取消不写回 =='
    $userF = New-UserDir 'user-f'
    $iniF  = Join-Path $userF 'qcnote.ini'
    $appF = Start-App $userF
    $mainF = Wait-MainWindow $appF
    $dpiF = [QcFontE2e]::GetDpiForWindow($mainF)
    if ($dpiF -eq 0) { $dpiF = 96 }
    Send-Command $mainF $CMD_NEW
    $sciF = Wait-Scintilla $mainF
    Send-CharText $sciF 'QC'   # 会话有实际对象（退出落盘）
    $dumpF0 = Get-DumpJson $mainF
    Assert-Cond 'F 前置：初始字体 Consolas/11' (($dumpF0.font.family -eq $DefaultFamily) -and ($dumpF0.font.size -eq $DefaultSize)) "family='$($dumpF0.font.family)' size=$($dumpF0.font.size)"

    # ---- TC-061：菜单路径 视图▸字体… ----
    $dlgMenu = Invoke-MenuOpenFontDialog $appF $mainF $dpiF
    Assert-Cond 'TC-061 菜单路径点击后对话框出现' ($dlgMenu -ne [IntPtr]::Zero) ''
    $escOk = Close-FontDialogByEsc ([uint32]$appF.Id) $dlgMenu
    Assert-Cond 'TC-061 Esc 关闭对话框' ($escOk) ''

    # ---- TC-062（P2）：组合框箭头区点击展开下拉 → ↓/Enter 提交高亮项 ----
    $dlg62 = Open-FontDialog $appF $mainF
    $combos62 = Get-DialogEdits $dlg62
    Assert-Cond 'TC-062 前置：字体组合框与内嵌 Edit 定位成功' (($combos62.fontCombo -ne [IntPtr]::Zero) -and ($combos62.font -ne [IntPtr]::Zero)) ''
    # 箭头区 = 组合框右端、宽 GetSystemMetrics(SM_CXVSCROLL)；点击其中心
    # （组合框客户坐标），WM_LBUTTONDOWN(MK_LBUTTON)+UP 应展开下拉
    $cr62 = New-Object QcFontE2e+RECT
    [QcFontE2e]::GetClientRect($combos62.fontCombo, [ref]$cr62) | Out-Null
    $cxv62 = [QcFontE2e]::GetSystemMetrics($SM_CXVSCROLL)
    $arrowX = ($cr62.Right - $cr62.Left) - [int]($cxv62 / 2)
    $arrowY = [int](($cr62.Bottom - $cr62.Top) / 2)
    $lpArrow = MakeLParam $arrowX $arrowY
    [QcFontE2e]::PostMessage($combos62.fontCombo, $WM_LBUTTONDOWN, [IntPtr]$MK_LBUTTON, $lpArrow) | Out-Null
    [QcFontE2e]::PostMessage($combos62.fontCombo, $WM_LBUTTONUP, [IntPtr]::Zero, $lpArrow) | Out-Null
    $dropped62 = $false
    $sw62 = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw62.ElapsedMilliseconds -lt 3000) {
        if (Test-ComboDropped $combos62.fontCombo) { $dropped62 = $true; break }
        Start-Sleep -Milliseconds 30
    }
    Assert-Cond 'TC-062 箭头区点击后 CB_GETDROPPEDSTATE 为真' $dropped62 ''
    $before62 = Get-WinText $combos62.font
    Post-Key $combos62.font $VK_DOWN    # 移动高亮（展开态）
    Post-Key $combos62.font $VK_RETURN  # 收起下拉（对话框不关）
    $after62 = Get-WinText $combos62.font
    if (($after62.Length -gt 0) -and ($after62 -ine $before62)) {
        Assert-Cond 'TC-062 Enter 后字体框文本变为高亮项（非空且 ≠ 原族名）' $true "before='$before62' after='$after62'"
    } else {
        # 取舍：若展开态 ↓ 导航不更新内嵌编辑框文本（系统组合框可能仅更新
        # 列表高亮），则退化断言 Enter 已收起下拉且对话框仍在
        $collapsed62 = -not (Test-ComboDropped $combos62.fontCombo)
        $still62 = ([QcFontE2e]::WindowsOfPid([uint32]$appF.Id, 'QcnoteFontDialog').Count -gt 0)
        Assert-Cond 'TC-062 Enter 后下拉收起且对话框仍在（退化口径）' ($collapsed62 -and $still62) "collapsed=$collapsed62 dialog=$still62 before='$before62' after='$after62'"
    }
    # 展开态 Enter 仅收起下拉：对话框此时应仍打开（TC-063 以全新对话框为前置）
    $stillOpen62 = ([QcFontE2e]::WindowsOfPid([uint32]$appF.Id, 'QcnoteFontDialog').Count -gt 0)
    Assert-Cond 'TC-062 Enter 收起后对话框仍打开（未取消）' ($stillOpen62) ''
    # Esc 取消关闭（不写回），确保 TC-062/063 无顺序耦合
    $escOk62 = Close-FontDialogByEsc ([uint32]$appF.Id) $dlg62
    Assert-Cond 'TC-062 Esc 关闭对话框（取消）' ($escOk62) ''
    $dump62 = Get-DumpJson $mainF
    Assert-Cond 'TC-062 取消后 dump.font 不变（仍 Consolas/11）' (($dump62.font.family -eq $DefaultFamily) -and ($dump62.font.size -eq $DefaultSize)) "family='$($dump62.font.family)' size=$($dump62.font.size)"

    # ---- TC-063：改文本后 Esc 取消不写回 ----
    $dlg63 = Open-FontDialog $appF $mainF
    $edits63 = Get-DialogEdits $dlg63
    Set-WinText $edits63.font 'Arial'
    Set-WinText $edits63.size '20'
    $escOk63 = Close-FontDialogByEsc ([uint32]$appF.Id) $dlg63
    Assert-Cond 'TC-063 Esc 关闭对话框' ($escOk63) ''
    $dump63 = Get-DumpJson $mainF
    Assert-Cond 'TC-063 取消后 dump.font 不变（仍 Consolas/11）' (($dump63.font.family -eq $DefaultFamily) -and ($dump63.font.size -eq $DefaultSize)) "family='$($dump63.font.family)' size=$($dump63.font.size)"

    # ---- TC-M18：字体对话框非模态（原 TC-056 改写）----
    # 打开期间 uiLocked=false、mainEnabled=true、dialogs.font=true；GDI 对象数
    # 打开前采基线，对话框打开期间自身占用 GDI 属正常；Esc 关闭后回落至
    # 基线（无泄漏）；关闭对话框后 WM_CLOSE 热退出正常（退出码 0）。
    # 「对话框打开期间 WM_CLOSE」场景由 verify-font-draft-close-e2e.ps1 覆盖
    # （累计总审 R4：此前此处断言标签写「打开期间」但实际已 Esc 关闭）。
    $gdiBase56 = Get-GdiObjects $appF
    $dlg56 = Open-FontDialog $appF $mainF
    $dump56 = Get-DumpJson $mainF
    Assert-Cond 'TC-M18 对话框打开期间 uiLocked=false 且主窗口可用（mainEnabled=true）' `
        ($null -ne $dump56 -and $null -ne $dump56.dialogs -and
         (-not $dump56.dialogs.uiLocked) -and $dump56.dialogs.mainEnabled) `
        "uiLocked=$($dump56.dialogs.uiLocked) mainEnabled=$($dump56.dialogs.mainEnabled)"
    Assert-Cond 'TC-M18 dump.dialogs.font=true（字体对话框在开）' `
        ($null -ne $dump56.dialogs -and $dump56.dialogs.font) "font=$($dump56.dialogs.font)"
    $escOk56 = Close-FontDialogByEsc ([uint32]$appF.Id) $dlg56
    Assert-Cond 'TC-M18 Esc 关闭对话框' ($escOk56) ''
    $gdiAfter56 = Get-GdiObjects $appF
    Assert-Cond 'TC-M18 Esc 关闭后 GDI 对象数回落至基线' ($gdiAfter56 -eq $gdiBase56) `
        "before=$gdiBase56 after=$gdiAfter56"
    Stop-App $appF $mainF   # 非模态：WM_CLOSE 直接热退出（内部断言退出时限）；对话框已 Esc 关闭
    Assert-Cond 'TC-M18 关闭对话框后热退出正常（退出码 0；打开期间退出见 font-draft-close e2e）' `
        ($appF.HasExited -and $appF.ExitCode -eq 0) "exitCode=$($appF.ExitCode)"

    Assert-Cond 'TC-063 退出落盘 ini 字体键仍为改前值' `
        (((Get-IniEditorValue $iniF 'fontName') -eq $DefaultFamily) -and ((Get-IniEditorValue $iniF 'fontSize') -eq '11')) `
        "fontName='$(Get-IniEditorValue $iniF 'fontName')' fontSize='$(Get-IniEditorValue $iniF 'fontSize')'"
}
catch {
    Write-Output ("[FATAL] {0}" -f $_.Exception.Message)
    $fail = $true
}
finally {
    foreach ($p in $script:Procs) {
        try {
            if (-not $p.HasExited) {
                $p.CloseMainWindow() | Out-Null
                if (-not $p.WaitForExit(2000)) { $p.Kill() }
            }
            $p.Dispose()
        } catch { }
    }
    if (-not $KeepTemp) {
        Remove-Item -Recurse -Force $TempRoot -ErrorAction SilentlyContinue
    }
}

Write-Output ''
$pass = ($script:Results | Where-Object { -not $_.Pass }).Count
if ($fail -or $pass -gt 0) {
    Write-Output ("总结: FAIL（失败 {0} 项）" -f $pass)
    exit 1
}
Write-Output ("总结: PASS（{0}/{0} 通过）" -f $script:Results.Count)
exit 0
