#Requires -Version 7
param([string]$ExePath = 'build-win\qcnote.exe')

# 清单 RouteCommand 后台验收：固定本地夹具，不发送真实输入或访问网络。
# 取消/关闭测试在已观察到部分 UI 提交后操作，确定性覆盖剩余条目与旧 timer。
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding = [System.Text.Encoding]::UTF8
chcp 65001 | Out-Null
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [IO.Path]::IsPathRooted($ExePath)) { $ExePath = Join-Path $root $ExePath }
$ExePath = (Resolve-Path -LiteralPath $ExePath).Path
$work = Join-Path ($env:QCNOTE_TEST_RUN_ROOT ?? 'D:\temp\aiRunner\opencode') "qcnote-list-io-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $work | Out-Null
$utf8 = [Text.UTF8Encoding]::new($false)

Add-Type -TypeDefinition @'
using System;
using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

public static class QcListIoDriver {
    delegate bool EnumProc(IntPtr hwnd, IntPtr arg);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr arg);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    static extern int GetClassName(IntPtr hwnd, StringBuilder output, int size);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr MonitorFromWindow(IntPtr hwnd, uint flags);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW", SetLastError=true)]
    static extern IntPtr SendTimeout(IntPtr hwnd, uint msg, UIntPtr wp, IntPtr lp,
        uint flags, uint timeoutMs, out UIntPtr reply);
    [DllImport("user32.dll", EntryPoint="SendMessageTimeoutW", SetLastError=true)]
    static extern IntPtr SendCopyTimeout(IntPtr hwnd, uint msg, UIntPtr wp, ref Frame lp,
        uint flags, uint timeoutMs, out UIntPtr reply);
    [DllImport("user32.dll", EntryPoint="PostMessageW", SetLastError=true)]
    static extern bool Post(IntPtr hwnd, uint msg, UIntPtr wp, IntPtr lp);
    [StructLayout(LayoutKind.Sequential)]
    struct Frame { public UIntPtr tag; public int bytes; public IntPtr data; }

    public static IntPtr FindMain(uint pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((hwnd, arg) => {
            GetWindowThreadProcessId(hwnd, out uint actual);
            var cls = new StringBuilder(40);
            if (actual != pid || GetClassName(hwnd, cls, cls.Capacity) == 0 ||
                cls.ToString() != "QcnoteMainWindow") return true;
            found = hwnd; return false;
        }, IntPtr.Zero);
        return found;
    }
    public static ulong Send(IntPtr hwnd, uint msg, uint wp, int lp = 0) {
        if (SendTimeout(hwnd, msg, (UIntPtr)wp, new IntPtr(lp), 2, 2000, out var reply) == IntPtr.Zero)
            throw new Win32Exception(Marshal.GetLastWin32Error(), $"message 0x{msg:X} 未响应");
        return reply.ToUInt64();
    }
    public static void QueueSaveAndCancel(IntPtr hwnd) {
        if (!Post(hwnd, 0x800f, (UIntPtr)3, IntPtr.Zero) ||
            !Post(hwnd, 0x800f, (UIntPtr)4, IntPtr.Zero))
            throw new Win32Exception(Marshal.GetLastWin32Error());
    }
    public static void OrdinaryOpen(IntPtr hwnd, string path) {
        // 窗口已按 PID、class 精确选中；WM_COPYDATA 走真实的普通打开队列。
        using var memory = new MemoryStream();
        using var writer = new BinaryWriter(memory);
        writer.Write(1);
        writer.Write(path.Length);
        writer.Write(Encoding.Unicode.GetBytes(path));
        var bytes = memory.ToArray();
        IntPtr data = Marshal.AllocHGlobal(bytes.Length);
        try {
            Marshal.Copy(bytes, 0, data, bytes.Length);
            var frame = new Frame {tag = (UIntPtr)0x314e4351, bytes = bytes.Length, data = data};
            if (SendCopyTimeout(hwnd, 0x004a, UIntPtr.Zero, ref frame, 2, 2000, out var reply) ==
                IntPtr.Zero || reply == UIntPtr.Zero)
                throw new Win32Exception(Marshal.GetLastWin32Error(), "普通打开消息未接收");
        } finally { Marshal.FreeHGlobal(data); }
    }
}
'@

$script:checks = 0
$script:failures = 0
$script:children = [Collections.Generic.List[System.Diagnostics.Process]]::new()
$foreground = [QcListIoDriver]::GetForegroundWindow()
function Confirm-Test([bool]$ok, [string]$name) {
    if (-not $ok) { throw "断言失败：$name" }
    $script:checks++
    "[PASS] $name" | Write-Host
}
function Scenario([string]$name, [scriptblock]$body) {
    try { & $body; "scenario=$($name): PASS" | Write-Output }
    catch { $script:failures++; "scenario=$($name): FAIL $($_.Exception.Message) $($_.ScriptStackTrace)" | Write-Output }
}
function Open-Fixture([string]$name, [string]$path = '', [switch]$Persist, [switch]$HoldRestore,
    [int]$WatchIntervalMs = 100) {
    $dir = Join-Path $work $name
    New-Item -ItemType Directory -Path $dir -Force | Out-Null
    $dump = Join-Path $dir 'state.json'
    $profile = Join-Path $dir 'profile'
    $launch = @('--headless', '--no-shell-prompt', "--watch-interval-ms=$WatchIntervalMs",
        ('--userdir="{0}"' -f $profile), ('--selftest-list-io="{0}"' -f $dir),
        ('--selftest-dump="{0}"' -f $dump))
    if ($Persist) { $launch += '--selftest-list-persist' }
    if ($HoldRestore) { $launch += '--selftest-list-hold-restore' }
    if ($path) { $launch += '"{0}"' -f $path }
    $process = Start-Process -FilePath $ExePath -ArgumentList $launch -PassThru -WorkingDirectory $dir
    $script:children.Add($process)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        if ($process.HasExited) { throw "启动即退出：$($process.ExitCode)" }
        $main = [QcListIoDriver]::FindMain($process.Id)
        if ($main -ne [IntPtr]::Zero) {
            # 应用的 selftest 模式使用可见但离屏的 TOOLWINDOW；以显示器交集而非 WS_VISIBLE 断言。
            if ([QcListIoDriver]::IsWindowVisible($main) -and
                [QcListIoDriver]::MonitorFromWindow($main, 0) -ne [IntPtr]::Zero) { throw '测试宿主进入显示器' }
            if ([QcListIoDriver]::GetForegroundWindow() -eq $main) { throw '测试宿主异常进入前台' }
            return @{ Main = $main; Process = $process; Dir = $dir; Dump = $dump
                      Input = (Join-Path $dir 'input.qcnote-list'); Saved = (Join-Path $dir 'saved.qcnote-list') }
        }
        Start-Sleep -Milliseconds 20
    } while ($clock.ElapsedMilliseconds -lt 8000)
    throw '无主窗口'
}
function Set-Input($Fixture, [string[]]$Paths) {
    $json = @{format = 'qcnote-document-list'; version = 1; paths = @($Paths)} | ConvertTo-Json -Compress
    [IO.File]::WriteAllText($Fixture.Input, $json, $utf8)
}
function Get-State($Fixture) {
    if ([IO.File]::Exists($Fixture.Dump)) { [IO.File]::Delete($Fixture.Dump) }
    [void][QcListIoDriver]::Send($Fixture.Main, 0x8006, 0)
    $data = [IO.File]::ReadAllText($Fixture.Dump, $utf8) | ConvertFrom-Json
    if ($null -eq $data.listIo) { throw '无 listIo 状态（制品缺少测试接缝）' }
    return $data
}
function Wait-State($Fixture, [scriptblock]$accept, [string]$label, [int]$ms = 8000) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        $d = Get-State $Fixture
        if (& $accept $d) { return $d }
        Start-Sleep -Milliseconds 35
    } while ($clock.ElapsedMilliseconds -lt $ms)
    throw "$label 超时：docs=$($d.documents.Count); active=$($d.activeIndex); listIo=$($d.listIo | ConvertTo-Json -Compress)"
}
function Send-List($Fixture, [uint32]$op, [int]$choice = 0) {
    if ([QcListIoDriver]::Send($Fixture.Main, 0x800f, $op, $choice) -ne 1) {
        throw "清单命令 $op 未被实际接缝消费"
    }
}
function Send-KeyToEditor($doc, [char]$key) {
    if (-not $doc.editor) { throw '无真实编辑器 HWND' }
    $sci = [IntPtr]::new([Convert]::ToInt64($doc.editor.Substring(2),16))
    [void][QcListIoDriver]::Send($sci, 0x0102, [uint32]$key)
}
function New-Bulk($Fixture, [string]$label, [int]$count) {
    for ($i = 0; $i -lt $count; ++$i) {
        $p = Join-Path $Fixture.Dir ('{0}-{1:d3}.txt' -f $label, $i)
        [IO.File]::WriteAllText($p, "bulk-$i", $utf8)
        $p
    }
}
function Close-Fixture($Fixture) {
    if (-not $Fixture.Process.HasExited) { [void][QcListIoDriver]::Send($Fixture.Main, 0x0010, 0) }
    return $Fixture.Process.WaitForExit(3000) -and $Fixture.Process.ExitCode -eq 0
}
function Tick-Watch($Fixture) {
    [void][QcListIoDriver]::Send($Fixture.Main, 0x0113, 7)
}
function Draft-Path($Fixture, $doc) {
    Join-Path $Fixture.Dir "profile/drafts/$($doc.uid).json"
}
function Read-Draft([string]$path) {
    [IO.File]::ReadAllText($path, $utf8) | ConvertFrom-Json
}
function New-ImportedDraft([string]$name, [switch]$Empty, [switch]$Crlf) {
    $initial = Open-Fixture $name -Persist
    $source = Join-Path $initial.Dir 'B 原文件 with spaces.txt'
    $baseline = 'unchanged disk baseline'
    if ($Crlf) {
        $baseline += "`n第二行"
        [IO.File]::WriteAllText($source, $baseline.Replace("`n","`r`n"), [Text.UTF8Encoding]::new($true))
    } else {
        [IO.File]::WriteAllText($source, $baseline, $utf8)
    }
    Set-Input $initial @($source)
    Send-List $initial 2
    $imported = Wait-State $initial {!$args[0].listIo.pending -and $args[0].documents.Count -eq 1} '建立 B 的清单来源'
    Confirm-Test ($imported.documents[0].url -ceq $source -and $imported.documents[0].fromDocumentList) '真实导入待恢复文件'
    if ($Empty) {
        $sci = [IntPtr]::new([Convert]::ToInt64($imported.documents[0].editor.Substring(2),16))
        [void][QcListIoDriver]::Send($sci, 2013, 0)  # SCI_SELECTALL
        [void][QcListIoDriver]::Send($sci, 2180, 0)  # SCI_CLEAR，真实编辑并传播 SCN_MODIFIED
    } else {
        Send-KeyToEditor $imported.documents[0] '!'
    }
    $edited = (Get-State $initial).documents[0]
    Confirm-Test ($edited.modified -and $edited.content -cne $baseline -and (Close-Fixture $initial)) '脏 B 正常热退出'
    $old = Draft-Path $initial $edited
    Confirm-Test ((Read-Draft $old).content -ceq $edited.content) '旧 UID 的缓存确实记录 B 正文'
    return @{ Source = $source; Baseline = $baseline; Content = $edited.content; Old = $old }
}
function New-PersistedNewerDraft([string]$name) {
    $seed = New-ImportedDraft $name -Crlf
    $p = Open-Fixture $name $seed.Source -Persist -HoldRestore
    $null = Wait-State $p {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 1} '位置参数已打开原页'
    Send-List $p 9
    $restored = Wait-State $p {!$args[0].listIo.restoreRunning -and $args[0].documents.Count -eq 1} '旧 B 进入原标签'
    $b = $restored.documents[0]
    $newCache = Draft-Path $p $b
    Confirm-Test ($b.modified -and $b.url -ceq $seed.Source -and $b.content -ceq $seed.Content -and
        $restored.listIo.restoreDraftHandoffs -eq 1 -and [IO.File]::Exists($seed.Old) -and
        ![IO.File]::Exists($newCache)) '旧 B 已恢复但尚未续写'
    Send-KeyToEditor $b '?'
    $c = (Get-State $p).documents[0]
    Confirm-Test ($c.uid -ceq $b.uid -and $c.modified -and $c.content -cne $b.content) '在原标签把 B 编辑成不同的 C'
    $null = Wait-State $p {[IO.File]::Exists($newCache) -and (Read-Draft $newCache).content -ceq $c.content} '等待真实防抖把 C 写入新 UID JSON'
    $newEntry = Read-Draft $newCache
    $oldEntry = Read-Draft $seed.Old
    Confirm-Test ($newEntry.uid -ceq $c.uid -and $oldEntry.uid -cne $newEntry.uid -and
        $newEntry.url -ceq $oldEntry.url -and $oldEntry.content -ceq $seed.Content) 'C 已写入同 URL 的新 UID，旧 B JSON 仍可读'
    Copy-Item -LiteralPath $seed.Old -Destination (Join-Path $p.Dir 'cached-B.json')
    Copy-Item -LiteralPath $newCache -Destination (Join-Path $p.Dir 'cached-C.json')
    return @{ Seed = $seed; Fixture = $p; C = $c; CCache = $newCache }
}

try {
    Scenario '本地确认、错误摘要、保存/不覆盖' {
        $seed = Join-Path $work 'existing.txt'
        [IO.File]::WriteAllText($seed, 'seed', $utf8)
        $f = Open-Fixture 'confirmation' $seed
        $d = Wait-State $f {$args[0].documents.Count -eq 1} '普通启动打开'
        Send-KeyToEditor $d.documents[0] '!'
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 1)
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        $before = Get-State $f
        Confirm-Test ($before.activeIndex -eq 0 -and $before.documents[0].modified) '准备活动脏文档及未保存新页'
        $first = Join-Path $f.Dir '中文 space.md'
        $second = Join-Path $f.Dir 'another.txt'
        [IO.File]::WriteAllText($first, 'FIRST BODY', $utf8)
        [IO.File]::WriteAllText($second, 'SECOND BODY', $utf8)
        $missing = Join-Path $f.Dir 'missing.txt'
        Set-Input $f @($seed, $first, $missing, $second)
        Send-List $f 1
        $rejected = Wait-State $f {!$args[0].listIo.pending -and $args[0].listIo.confirmedPrompts -eq 1} '本地拒绝'
        Confirm-Test ($rejected.documents.Count -eq 2 -and $rejected.activeIndex -eq 0 -and
            $rejected.documents[0].content -ceq $before.documents[0].content) '本地非空触发确认；拒绝不加页不动现有编辑'
        Set-Input $f @()
        Send-List $f 2
        $empty = Wait-State $f {!$args[0].listIo.pending} '空清单'
        Confirm-Test ($empty.listIo.confirmedPrompts -eq 1 -and $empty.documents.Count -eq 2) '空清单不确认也不改标签'
        [IO.File]::WriteAllText($f.Input, '{"format":"qcnote-document-list","version":1,"paths":[17]}', $utf8)
        Send-List $f 2
        $invalid = Wait-State $f {!$args[0].listIo.pending} '无效清单'
        Confirm-Test ($invalid.listIo.confirmedPrompts -eq 1 -and $invalid.documents.Count -eq 2 -and
            $invalid.listIo.notice -match '失败') '无效清单校验先于确认'
        Set-Input $f @($seed, $first, $missing, $second)
        Send-List $f 2
        $done = Wait-State $f {!$args[0].listIo.pending -and $args[0].listIo.confirmedPrompts -eq 2} '确认后导入'
        Confirm-Test ($done.documents.Count -eq 4 -and $done.documents[2].url -ceq $first -and
            $done.documents[3].url -ceq $second -and $done.activeIndex -eq 0 -and $done.documents[0].modified -and
            $done.documents[0].content -ceq $before.documents[0].content) '同意后有序追加并保留原活动脏文档'
        Confirm-Test ($done.listIo.notice -match '1 个文件未能打开' -and $done.listIo.notice -match 'missing.txt') '一次报告缺失项'
        Send-List $f 3
        $savedState = Wait-State $f {!$args[0].listIo.pending} '保存'
        $bytes = [IO.File]::ReadAllText($f.Saved, $utf8)
        $saved = $bytes | ConvertFrom-Json
        Confirm-Test ($saved.format -ceq 'qcnote-document-list' -and $saved.version -eq 1 -and
            ($saved.paths -join '|') -ceq (@($seed,$first,$second) -join '|') -and
            $bytes -cnotmatch 'FIRST BODY|SECOND BODY' -and $savedState.listIo.notice -match '已跳过 1') '只写路径、顺序与跳过提示'
        Send-List $f 3
        $conflict = Wait-State $f {!$args[0].listIo.pending} '同名发布'
        Confirm-Test ($conflict.listIo.notice -match '已存在' -and [IO.File]::ReadAllText($f.Saved, $utf8) -ceq $bytes -and
            [IO.File]::ReadAllText($seed, $utf8) -ceq 'seed') '不覆盖清单也不触发正文保存'
        Confirm-Test (Close-Fixture $f) '成功关闭'
    }

    Scenario '分批导入期间普通打开、晚到大小写别名去重' {
        $f = Open-Fixture 'concurrent-open'
        $paths = @(New-Bulk $f 'bulk' 74)
        $normal = Join-Path $f.Dir 'same-file.txt'
        [IO.File]::WriteAllText($normal, 'normal file', $utf8)
        Set-Input $f ($paths + (Join-Path $f.Dir 'SAME-FILE.TXT'))
        Send-List $f 2
        $null = Wait-State $f {$args[0].listIo.pending -and $args[0].documents.Count -ge 1 -and $args[0].documents.Count -lt 74} '分批提交已开始'
        [QcListIoDriver]::OrdinaryOpen($f.Main, $normal)
        $ordinary = Wait-State $f {$args[0].listIo.pending -and $args[0].activeIndex -ge 0 -and
            $args[0].documents[$args[0].activeIndex].url -ceq $normal} '忙态普通打开并激活'
        Confirm-Test ($ordinary.documents[$ordinary.activeIndex].content -ceq 'normal file') '普通打开未被清单忙态锁住'
        $end = Wait-State $f {!$args[0].listIo.pending} '晚到身份确认及提交'
        $aliases = @($end.documents | Where-Object url -ieq $normal)
        Confirm-Test ($end.documents.Count -eq 75 -and $aliases.Count -eq 1 -and $aliases[0].url -ceq $normal -and
            $end.documents[$end.activeIndex].url -ceq $normal) '晚开普通别名不重复、不抢活动项'
        Confirm-Test (Close-Fixture $f) '忙态普通过程结束可退出'
    }

    Scenario '取消部分提交、保存原子点竞争、关闭在途导入' {
        $f = Open-Fixture 'cancel'
        $paths = @(New-Bulk $f 'cancel' 85)
        Set-Input $f $paths
        Send-List $f 2
        $mid = Wait-State $f {$args[0].listIo.pending -and $args[0].documents.Count -ge 1 -and $args[0].documents.Count -lt 85} '准备取消'
        Send-List $f 4
        $now = Get-State $f
        for ($i = 0; $i -lt 4; ++$i) { [void][QcListIoDriver]::Send($f.Main, 0x0113, 11) }
        Start-Sleep -Milliseconds 160
        $after = Get-State $f
        Confirm-Test (!$after.listIo.pending -and $after.listIo.notice -match '已取消打开' -and
            $now.documents.Count -ge $mid.documents.Count -and $now.documents.Count -lt 85 -and
            $after.documents.Count -eq $now.documents.Count) '取消保留已完成页；迟到 WM_TIMER 不采用未提交结果'
        [QcListIoDriver]::QueueSaveAndCancel($f.Main)
        $cancelled = Wait-State $f {!$args[0].listIo.pending -and $args[0].listIo.notice -match '已请求取消保存'} '保存取消'
        Start-Sleep -Milliseconds 180
        $published = [IO.File]::Exists($f.Saved)
        if ($published) {
            $data = [IO.File]::ReadAllText($f.Saved, $utf8) | ConvertFrom-Json
            Confirm-Test ($data.format -ceq 'qcnote-document-list' -and
                ($data.paths -join '|') -ceq ($cancelled.documents.url -join '|')) '发布赢得竞争时整份有效，不留下半写'
        } else {
            Confirm-Test (!$published) '保存先取消时无目标'
        }
        Confirm-Test (@(Get-ChildItem -LiteralPath $f.Dir -Filter '.qcnote-list-*.tmp').Count -eq 0) '保存取消无本次临时文件'
        Confirm-Test (Close-Fixture $f) '取消后关闭'

        $g = Open-Fixture 'close-pending'
        Set-Input $g @(New-Bulk $g 'close' 85)
        Send-List $g 2
        $null = Wait-State $g {$args[0].listIo.pending -and $args[0].documents.Count -ge 1 -and $args[0].documents.Count -lt 85} '确认关闭前仍有未提交结果'
        Confirm-Test (Close-Fixture $g) '关闭在途任务不等待提交完，进程正常退出'
    }

    Scenario '已导入文档的后台监测初始采样、自动重载、脏页与删除' {
        $f = Open-Fixture 'watch'
        $path = Join-Path $f.Dir 'watch.txt'
        [IO.File]::WriteAllText($path, 'first', $utf8)
        Set-Input $f @($path)
        Send-List $f 2
        $d = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 1} '监测初始导入'
        Confirm-Test ($d.listIo.activeWatchInitialized -and $d.activeIndex -eq 0 -and $d.documents[0].content -ceq 'first') '读 worker 初始样本已登记；空标签时激活首项'
        [IO.File]::WriteAllText($path, 'replacement on disk', $utf8)
        $d = Wait-State $f {$args[0].documents[0].content -ceq 'replacement on disk'} '干净页外部重载'
        Confirm-Test (!$d.documents[0].modified) '干净页后台自动重载仍为干净'
        Send-KeyToEditor $d.documents[0] '!'
        $edited = Get-State $f
        [IO.File]::WriteAllText($path, 'another longer external replacement', $utf8)
        $d = Wait-State $f {$args[0].listIo.notice -match '文件已被外部修改'} '脏页外部修改'
        Confirm-Test ($d.documents[0].modified -and $d.documents[0].content -ceq $edited.documents[0].content) '脏页保持内存内容并产生提示'
        [IO.File]::Delete($path)
        $d = Wait-State $f {$args[0].listIo.notice -match '文件已被删除或移动'} '外部删除'
        Confirm-Test ($d.documents.Count -eq 1 -and $d.documents[0].content -ceq $edited.documents[0].content) '删除后标签和内存仍保留'
        Confirm-Test (Close-Fixture $f) '后台文件监测进程正常关闭'
    }

    $exerciseRestore = {
        param([bool]$withDraft)
        $kind = if ($withDraft) { 'restore' } else { 'restore-clean' }
        $seed = Join-Path $work 'first-ordinary.txt'
        $last = Join-Path $work 'last-ordinary.txt'
        [IO.File]::WriteAllText($seed, 'first ordinary', $utf8)
        [IO.File]::WriteAllText($last, 'last ordinary', $utf8)
        $f = Open-Fixture $kind $seed -Persist
        $a = Join-Path $f.Dir 'import-A.txt'
        $b = Join-Path $f.Dir 'import-B.txt'
        [IO.File]::WriteAllText($a, 'first imported', $utf8)
        [IO.File]::WriteAllText($b, 'second imported', $utf8)
        Set-Input $f @($a,$b)
        Send-List $f 2
        $null = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 3} '恢复夹具初次导入'
        [QcListIoDriver]::OrdinaryOpen($f.Main, $last)
        $null = Wait-State $f {$args[0].documents.Count -eq 4 -and $args[0].activeIndex -eq 3} '尾部普通页'
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        $before = Get-State $f
        Confirm-Test ($before.activeIndex -eq 1 -and $before.documents[1].url -ceq $a) '会话中活动页是导入项'
        if ($withDraft) { Send-KeyToEditor $before.documents[1] '!' }
        $before = Get-State $f
        Confirm-Test (($before.documents[1].modified -eq $withDraft) -and $before.documents[1].fromDocumentList -and
            !$before.documents[0].fromDocumentList -and !$before.documents[3].fromDocumentList) '清单和普通来源混合，草稿状态符合预期'
        Confirm-Test (Close-Fixture $f) '初次热退出保存会话和草稿'

        $hold = Open-Fixture $kind -Persist -HoldRestore
        $waiting = Wait-State $hold {$args[0].listIo.restoreRunning -and $args[0].listIo.restoreInFlight} '第一次启动正在等待延期读取'
        $names = ($waiting.documents | ForEach-Object { "$($_.name)(url=$($_.url),dirty=$($_.modified))" }) -join ', '
        Confirm-Test ($waiting.listIo.restoreReferences -eq 2 -and $waiting.listIo.confirmedPrompts -eq 0 -and
            ($waiting.documents.url -join '|') -ceq (@($seed,$last) -join '|')) "延期读取被阻塞时仅有两个普通页；实际：$names"
        Send-List $hold 4
        Send-List $hold 9
        Start-Sleep -Milliseconds 110
        $cancel = Get-State $hold
        Confirm-Test (!$cancel.listIo.restoreRunning -and !$cancel.listIo.restoreInFlight -and
            $cancel.listIo.restoreReferences -eq 2 -and $cancel.documents.Count -eq 2 -and
            $cancel.listIo.notice -match '已暂停文档列表恢复') '取消不采用首项迟到结果并保留未恢复引用'
        Confirm-Test (Close-Fixture $hold) '取消后仍可正常退出'

        $again = Open-Fixture $kind -Persist -HoldRestore
        $null = Wait-State $again {$args[0].listIo.restoreRunning -and $args[0].listIo.restoreInFlight -and
            $args[0].listIo.restoreReferences -eq 2} '未恢复的引用在再次启动时重现'
        Send-List $again 9
        $restored = Wait-State $again {!$args[0].listIo.restoreRunning -and $args[0].documents.Count -eq 4} '放行恢复'
        Confirm-Test ($restored.listIo.restoreReferences -eq 0 -and
            ($restored.documents.url -join '|') -ceq (@($seed,$a,$b,$last) -join '|') -and
            $restored.activeIndex -eq 1 -and $restored.documents[1].fromDocumentList -and
            $restored.documents[2].fromDocumentList) '全量恢复原标签顺序、来源及活动项'
        Confirm-Test (($restored.documents[1].modified -eq $withDraft) -and
            $restored.documents[1].content -ceq $before.documents[1].content -and
            [IO.File]::ReadAllText($a,$utf8) -ceq 'first imported') '导入项草稿匹配磁盘基线时延期恢复，不触发保存'
        Confirm-Test (Close-Fixture $again) '恢复后正常退出'
    }
    Scenario '干净会话后台恢复可先响应、取消再重启保留顺序和活动项' { & $exerciseRestore $false }
    Scenario '导入项有未保存草稿时仍必须延期保持文件关联' { & $exerciseRestore $true }
    Scenario '保存后首采样不吞外改、慢旧监测不挡当前页、增长后可重载' {
        $f = Open-Fixture 'watch-race' -WatchIntervalMs 60000
        $a = Join-Path $f.Dir 'watch-old.txt'
        $b = Join-Path $f.Dir 'watch-current.txt'
        [IO.File]::WriteAllText($a, 'A original', $utf8)
        [IO.File]::WriteAllText($b, 'B original', $utf8)
        Set-Input $f @($a,$b)
        Send-List $f 2
        $d = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 2} '监测夹具导入'
        Send-KeyToEditor $d.documents[0] '!'
        $edited = Get-State $f
        Confirm-Test ($edited.documents[0].modified) '保存前先有真实编辑'
        Send-List $f 7
        $saved = Get-State $f
        Confirm-Test (!$saved.documents[0].modified -and !$saved.listIo.activeWatchInitialized -and
            [IO.File]::ReadAllText($a,$utf8) -ceq $edited.documents[0].content) '实际保存成功，尚无保存后第一个采样'
        Send-List $f 5
        Tick-Watch $f
        $aUid = $saved.documents[0].uid
        $null = Wait-State $f {!$args[0].listIo.watchGateArmed -and $args[0].listIo.watchInFlight -ge 1 -and
            $args[0].listIo.watchUid -ceq $aUid} '保存后的首次采样已被挂起'
        [IO.File]::WriteAllText($a, 'external version before first sample', $utf8)
        Send-List $f 6
        $afterSave = Wait-State $f {Tick-Watch $f; $args[0].documents[0].content -ceq 'external version before first sample'} '保存后外改自动重载'
        Confirm-Test (!$afterSave.documents[0].modified) '保存后首轮采样没有把不同正文吸收进基线'
        $null = Wait-State $f {if ($args[0].listIo.watchInFlight -eq 0) {return $true}; Tick-Watch $f; return $false} '排空前一笔监测'

        Send-List $f 5
        Tick-Watch $f
        $null = Wait-State $f {!$args[0].listIo.watchGateArmed -and $args[0].listIo.watchInFlight -ge 1 -and
            $args[0].listIo.watchUid -ceq $aUid} '再次挂起 A 的监测'
        [IO.File]::WriteAllText($b, 'B external while A is stuck', $utf8)
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        $bChange = Wait-State $f {Tick-Watch $f; $args[0].activeIndex -eq 1 -and
            $args[0].documents[1].content -ceq 'B external while A is stuck'} 'B 在 A 未释放时仍能重载' 3000
        Confirm-Test ($bChange.listIo.watchInFlight -ge 1 -and $bChange.listIo.watchUid -ceq $bChange.documents[1].uid) '慢旧监测仍占后台槽，当前页独立工作'
        Send-List $f 6
        $big = ('x' * (2 * 1024 * 1024)) + 'old-limit-exceeded'
        [IO.File]::WriteAllText($b, $big, $utf8)
        $grown = Wait-State $f {Tick-Watch $f; $args[0].documents[1].content.Length -gt (2 * 1024 * 1024)} '导入项后台监听可读超过旧限额'
        Confirm-Test ($grown.documents[1].content -ceq $big -and !$grown.documents[1].modified) '增长超过 2 MiB 可后台重载、不置脏'
        $manual = $big + ' UTF-8 重载'
        [IO.File]::WriteAllText($b, $manual, $utf8)
        Send-List $f 8
        $reloaded = Get-State $f
        Confirm-Test ($reloaded.documents[1].content -ceq $manual -and !$reloaded.documents[1].modified) '真实 UTF-8 重载命令可读增长后的导入页'
        Confirm-Test (Close-Fixture $f) '监测隔离场景正常退出'
    }

    Scenario '后台恢复源暂时不可读稍后处理，保留 URL 来源和顺序供下次恢复' {
        $seed = Join-Path $work 'postpone-first.txt'
        $tail = Join-Path $work 'postpone-last.txt'
        [IO.File]::WriteAllText($seed, 'ordinary before', $utf8)
        [IO.File]::WriteAllText($tail, 'ordinary after', $utf8)
        $f = Open-Fixture 'postpone' $seed -Persist
        $a = Join-Path $f.Dir 'locked-source.txt'
        $b = Join-Path $f.Dir 'other-import.txt'
        [IO.File]::WriteAllText($a, 'same disk baseline', $utf8)
        [IO.File]::WriteAllText($b, 'readable import', $utf8)
        Set-Input $f @($a,$b)
        Send-List $f 2
        $null = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 3} '建立清单来源会话'
        [QcListIoDriver]::OrdinaryOpen($f.Main, $tail)
        $null = Wait-State $f {$args[0].documents.Count -eq 4 -and $args[0].activeIndex -eq 3} '追加末尾普通页'
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        [void][QcListIoDriver]::Send($f.Main, 0x8007, 2)
        $d = Get-State $f
        Confirm-Test ($d.activeIndex -eq 1 -and $d.documents[1].url -ceq $a) '准备活动导入页'
        Send-KeyToEditor $d.documents[1] '!'
        $draft = (Get-State $f).documents[1].content
        Confirm-Test ($draft -cne 'same disk baseline' -and (Close-Fixture $f)) '热退出保留真实改动草稿'
        $held = [IO.File]::Open($a, [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        try {
            $later = Open-Fixture 'postpone' -Persist
            $postponed = Wait-State $later {!$args[0].listIo.restoreRunning -and
                $args[0].listIo.restorePostponed -eq 1} '锁住支持的源文件，默认选择稍后处理'
            Confirm-Test (!$postponed.listIo.restoreInFlight -and $postponed.listIo.restoreReferences -eq 1 -and
                ($postponed.documents.url -join '|') -ceq (@($seed,$b,$tail) -join '|')) '只将失败的草稿引用留待下次，其余页正常打开'
        } finally { $held.Dispose() }
        for ($i = 0; $i -lt 4; ++$i) { [void][QcListIoDriver]::Send($later.Main, 0x0113, 12) }
        Start-Sleep -Milliseconds 150
        $still = Get-State $later
        Confirm-Test (!$still.listIo.restoreRunning -and !$still.listIo.restoreInFlight -and
            $still.listIo.restorePostponed -eq 1 -and $still.documents.Count -eq 3) '源已解锁，迟到 timer 也不在本次重试'
        Confirm-Test (Close-Fixture $later) '稍后处理后正常退出'
        $ini = Get-Content -LiteralPath (Join-Path $later.Dir 'profile/qcnote.ini') -Encoding utf8
        Confirm-Test (($ini -ccontains ('2\url=' + $a.Replace('\','/'))) -and
            ($ini -ccontains '2\fromDocumentList=true') -and
            ($ini -ccontains ('3\url=' + $b.Replace('\','/')))) '会话落盘保留原 URL、清单来源和序号'

        $again = Open-Fixture 'postpone' -Persist -HoldRestore
        $waiting = Wait-State $again {$args[0].listIo.restoreRunning -and $args[0].listIo.restoreInFlight} '下一次启动仍从后台读取'
        Confirm-Test ($waiting.listIo.restorePostponed -eq 0 -and $waiting.listIo.restoreReferences -eq 2 -and
            ($waiting.documents.url -join '|') -ceq (@($seed,$tail) -join '|')) '可读后仍未同步打开清单来源'
        Send-List $again 9
        $loaded = Wait-State $again {!$args[0].listIo.restoreRunning -and $args[0].documents.Count -eq 4} '放行后原位恢复'
        Confirm-Test ($loaded.listIo.restoreReferences -eq 0 -and
            ($loaded.documents.url -join '|') -ceq (@($seed,$a,$b,$tail) -join '|') -and
            $loaded.documents[1].fromDocumentList -and $loaded.documents[1].modified -and
            $loaded.documents[1].content -ceq $draft -and [IO.File]::ReadAllText($a,$utf8) -ceq 'same disk baseline') '恢复源可读后保留原路径、位置、来源和脏草稿'
        Confirm-Test (Close-Fixture $again) '延期成功恢复后正常关闭'
    }

    Scenario '元数据已变但正文读失败时保护脏页，恢复可读后重新检测' {
        $f = Open-Fixture 'watch-unreadable' -WatchIntervalMs 60000
        $a = Join-Path $f.Dir 'unreadable.txt'
        [IO.File]::WriteAllText($a, 'base', $utf8)
        Set-Input $f @($a)
        Send-List $f 2
        $d = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 1} '导入有初始采样'
        Confirm-Test ($d.listIo.activeWatchInitialized) '新导入页有读取句柄采样'
        Send-KeyToEditor $d.documents[0] '!'
        $edited = Get-State $f
        Confirm-Test ($edited.documents[0].modified) '保留一份与磁盘不同的内存修改'
        Send-List $f 10
        $external = 'longer external version, metadata definitely changed'
        [IO.File]::WriteAllText($a, $external, $utf8)
        $blocked = Wait-State $f {Tick-Watch $f; $args[0].listIo.notice -match '磁盘状态已变化，但无法读取'} '真实采样后正文读取失败'
        Confirm-Test ($blocked.listIo.notice -match '未保存的修改仍保留' -and
            $blocked.documents[0].modified -and $blocked.documents[0].content -ceq $edited.documents[0].content) '报告读取失败，不清脏也不覆盖旧正文'
        Send-List $f 11
        $recovered = Wait-State $f {Tick-Watch $f; $args[0].listIo.notice -match '文件已被外部修改'} '不再次改动磁盘即重新报告可读的外改'
        Confirm-Test ($recovered.documents[0].modified -and $recovered.documents[0].content -ceq $edited.documents[0].content -and
            [IO.File]::ReadAllText($a,$utf8) -ceq $external) '失败样本未推进版本基线；保留脏页与外部文件'
        Confirm-Test (Close-Fixture $f) '读取失败与恢复后能正常关闭'
    }

    Scenario '真实清单导入超长正文后原位保存并手动 UTF-8 重载' {
        $f = Open-Fixture 'long-body' -WatchIntervalMs 60000
        $parent = $f.Dir + '\' + ('p' * (249 - $f.Dir.Length))
        $plain = $parent + '\长正文文件-name-crosses-the-classic-Win32-limit.txt'
        Confirm-Test ($parent.Length -gt 246 -and $plain.Length -gt 259 -and
            !$plain.StartsWith('\\?\')) '长路径夹具不把 Win32 前缀传入清单'
        $parentIo = '\\?\' + $parent
        [void][IO.Directory]::CreateDirectory($parentIo)
        $extended = '\\?\' + $plain
        $crlf = [string][char]13 + [char]10
        [IO.File]::WriteAllText($extended, ('seed' + $crlf), $utf8)
        Set-Input $f @($plain)
        Send-List $f 2
        $d = Wait-State $f {!$args[0].listIo.pending -and $args[0].documents.Count -eq 1} '超长正文导入'
        Confirm-Test ($d.documents[0].url -ceq $plain -and $d.documents[0].fromDocumentList) '导入 URL 保留原无前缀形式'
        Send-KeyToEditor $d.documents[0] '!'
        $edit = Get-State $f
        Send-List $f 7
        $write = Get-State $f
        $expected = [Convert]::ToHexString($utf8.GetBytes($edit.documents[0].content.Replace([string][char]10,$crlf)))
        Confirm-Test ($edit.documents[0].modified -and !$write.documents[0].modified -and
            $write.documents[0].url -ceq $plain -and
            [Convert]::ToHexString([IO.File]::ReadAllBytes($extended)) -ceq $expected) '长正文原位保存，BOM/CRLF 口径与磁盘字节正确'
        Confirm-Test (@([IO.Directory]::EnumerateFileSystemEntries($parentIo)).Count -eq 1) '无遗留临时文件'
        $manual = '在原超长路径写入 UTF-8'
        [IO.File]::WriteAllText($extended, ($manual + $crlf), $utf8)
        Send-List $f 8
        $reloaded = Get-State $f
        Confirm-Test ($reloaded.documents[0].url -ceq $plain -and $reloaded.documents[0].fromDocumentList -and
            !$reloaded.documents[0].modified -and $reloaded.documents[0].content -ceq ($manual + [char]10)) '长路径原位保存后由手动重载重新读盘，URL 无前缀'
        Confirm-Test (Close-Fixture $f) '长正文场景关闭正常'
        [IO.File]::Delete($extended)
        [IO.Directory]::Delete($parentIo)
    }
    Scenario '实际位置参数打开 B 原标签，立即再编辑也能在下次启动找回两版' {
        $name = 'position-draft'
        $seed = New-ImportedDraft $name
        # 特意传真实命令行位置参数（带中文和空格）；不使用普通打开消息模拟它。
        $p = Open-Fixture $name $seed.Source -Persist -HoldRestore
        $before = Wait-State $p {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 1} '位置参数先建原页'
        $original = $before.documents[0]
        Confirm-Test ($original.url -ceq $seed.Source -and !$original.modified -and
            $original.content -ceq $seed.Baseline) '原路径由实际位置参数先打开，后台还在等待'
        $newCache = Draft-Path $p $original
        Send-List $p 9
        $applied = Wait-State $p {!$args[0].listIo.restoreRunning} '原标签匹配恢复 B'
        Confirm-Test ($applied.documents.Count -eq 1 -and $applied.activeIndex -eq 0 -and
            $applied.documents[0].uid -ceq $original.uid -and $applied.documents[0].editor -ceq $original.editor -and
            $applied.documents[0].url -ceq $seed.Source -and $applied.documents[0].fromDocumentList -and
            $applied.documents[0].modified -and $applied.documents[0].content -ceq $seed.Content -and
            $applied.listIo.restoreDraftConflicts -eq 0) '没有重建编辑器，匹配的 B 进入原来的标签'
        Confirm-Test ($applied.listIo.restoreDraftHandoffs -eq 1 -and [IO.File]::Exists($seed.Old) -and
            ![IO.File]::Exists($newCache)) '同正文尚未安全写入新 UID，交接标记和旧 B 文件都仍在'
        Send-KeyToEditor $applied.documents[0] '?'
        $new = (Get-State $p).documents[0].content
        Confirm-Test ($new -cne $seed.Content -and $new.Contains('?') -and (Close-Fixture $p)) '直接再编辑至 C 后热退出'
        Confirm-Test ((Read-Draft $newCache).content -ceq $new -and (Read-Draft $seed.Old).content -ceq $seed.Content -and
            [IO.File]::ReadAllText($seed.Source,$utf8) -ceq $seed.Baseline) '首次落盘的是 C 时，旧 UID 的 B 并未被清理'

        $again = Open-Fixture $name $seed.Source -Persist -HoldRestore
        $null = Wait-State $again {$args[0].listIo.restoreInFlight} '两版缓存均在时重启'
        Send-List $again 12 1
        Send-List $again 9
        $two = Wait-State $again {!$args[0].listIo.restoreRunning -and $args[0].listIo.restoreDraftConflicts -eq 1} '显式取回旧 B'
        $originalAgain = @($two.documents | Where-Object url -CEQ $seed.Source)
        $copy = @($two.documents | Where-Object { !$_.url })
        Confirm-Test ($two.documents.Count -eq 2 -and $originalAgain.Count -eq 1 -and $copy.Count -eq 1 -and
            $originalAgain[0].modified -and $originalAgain[0].content -ceq $new -and
            $copy[0].modified -and $copy[0].content -ceq $seed.Content) '最新 C 留原路径，旧 B 可选择为独立副本'
        Confirm-Test (Close-Fixture $again) '两版本热退出'
        Confirm-Test (![IO.File]::Exists($seed.Old) -and
            (Read-Draft (Draft-Path $again $copy[0])).content -ceq $seed.Content -and
            (Read-Draft (Draft-Path $again $originalAgain[0])).content -ceq $new) '旧源在副本正文已安全写入后才移除'
    }

    foreach ($choice in 0,1,2) {
        Scenario ("真实普通打开先编辑后的草稿冲突选择 {0}（0稍后/1副本/2丢弃）" -f $choice) {
            $name = "ordinary-draft-choice-$choice"
            $seed = New-ImportedDraft $name
            $p = Open-Fixture $name -Persist -HoldRestore
            $null = Wait-State $p {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 0} '等待后台但不先开文件'
            Send-List $p 13
            $d = Get-State $p
            Confirm-Test ($d.listIo.restoreInFlight -and $d.documents.Count -eq 1 -and
                $d.documents[0].url -ceq $seed.Source -and $d.documents[0].content -ceq $seed.Baseline) '通过实际 Ctrl+O 命令路由先打开对应页'
            Send-KeyToEditor $d.documents[0] '?'
            $editor = (Get-State $p).documents[0]
            $new = $editor.content
            Confirm-Test ($editor.modified -and $new -cne $seed.Content) '后台释放前已经有不同的新稿'
            Send-List $p 12 $choice
            Send-List $p 9
            $done = Wait-State $p {!$args[0].listIo.restoreRunning -and $args[0].listIo.restoreDraftConflicts -eq 1} '释放并应用选定的冲突策略'
            $sameTab = @($done.documents | Where-Object url -CEQ $seed.Source)
            Confirm-Test ($sameTab.Count -eq 1 -and $sameTab[0].uid -ceq $editor.uid -and
                $sameTab[0].modified -and $sameTab[0].content -ceq $new -and
                [IO.File]::ReadAllText($seed.Source,$utf8) -ceq $seed.Baseline) '未覆盖原路径标签的新稿和磁盘正文'
            if ($choice -eq 0) {
                Confirm-Test ($done.documents.Count -eq 1 -and $done.listIo.restorePostponed -eq 1 -and
                    $done.listIo.restoreDraftHandoffs -eq 0 -and (Read-Draft $seed.Old).content -ceq $seed.Content) '稍后只保留独立前稿引用，不创建或覆盖标签'
            } elseif ($choice -eq 1) {
                $copies = @($done.documents | Where-Object { !$_.url })
                Confirm-Test ($done.documents.Count -eq 2 -and $copies.Count -eq 1 -and $copies[0].modified -and
                    $copies[0].content -ceq $seed.Content -and $done.listIo.restorePostponed -eq 0) '恢复副本是可独立保存的旧 B'
            } else {
                Confirm-Test ($done.documents.Count -eq 1 -and $done.listIo.restorePostponed -eq 0 -and
                    $done.listIo.restoreDraftHandoffs -eq 0 -and ![IO.File]::Exists($seed.Old)) '丢弃只清理被选择的旧草稿'
            }
            Confirm-Test (Close-Fixture $p) '冲突处理后热退出'
            Confirm-Test ((Read-Draft (Draft-Path $p $sameTab[0])).content -ceq $new) '新稿正常落在自己的 UID'
            if ($choice -eq 0) {
                Confirm-Test ((Read-Draft $seed.Old).content -ceq $seed.Content) '稍后退出后旧 B 仍独立可读'
            } elseif ($choice -eq 1) {
                Confirm-Test (![IO.File]::Exists($seed.Old) -and
                    (Read-Draft (Draft-Path $p $copies[0])).content -ceq $seed.Content) '退出先续写相同副本，旧源才清理'
            }
            $reopen = Open-Fixture $name -Persist -HoldRestore
            $null = Wait-State $reopen {$args[0].listIo.restoreInFlight} '冲突处理后再启动'
            Send-List $reopen 12 1
            Send-List $reopen 9
            $restored = Wait-State $reopen {!$args[0].listIo.restoreRunning} '按会话恢复最终各版本'
            $atPath = @($restored.documents | Where-Object url -CEQ $seed.Source)
            $other = @($restored.documents | Where-Object { !$_.url })
            Confirm-Test ($atPath.Count -eq 1 -and $atPath[0].modified -and
                $atPath[0].content -ceq $new) '重启后新稿仍进入原文件标签'
            if ($choice -ne 2) {
                Confirm-Test ($restored.documents.Count -eq 2 -and $other.Count -eq 1 -and $other[0].modified -and
                    $other[0].content -ceq $seed.Content) '未丢弃的旧 B 重启后仍能恢复为副本'
            } else {
                Confirm-Test ($restored.documents.Count -eq 1 -and $other.Count -eq 0 -and
                    $restored.listIo.restoreDraftConflicts -eq 0) '显式丢弃后旧稿不重现，不影响新稿'
            }
            Confirm-Test (Close-Fixture $reopen) '重启恢复后正常关闭'
        }
    }
    Scenario '交接仍待完成时真实 Ctrl+S，原位保存同正文立即收口且重启不冲突' {
        $name = 'immediate-save-handoff'
        $seed = New-ImportedDraft $name
        $p = Open-Fixture $name $seed.Source -Persist -HoldRestore
        $null = Wait-State $p {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 1} '原标签已按位置参数打开'
        Send-List $p 9
        $ready = Wait-State $p {!$args[0].listIo.restoreRunning -and $args[0].documents.Count -eq 1} '真实恢复 B'
        $doc = $ready.documents[0]
        $newCache = Draft-Path $p $doc
        Confirm-Test ($ready.listIo.restoreDraftHandoffs -eq 1 -and $doc.modified -and
            $doc.url -ceq $seed.Source -and $doc.content -ceq $seed.Content -and
            [IO.File]::Exists($seed.Old) -and ![IO.File]::Exists($newCache)) 'Ctrl+S 前旧源还在且同正文尚未缓存到新 UID'
        Send-List $p 7
        $saved = Get-State $p
        Confirm-Test ($saved.documents.Count -eq 1 -and $saved.documents[0].uid -ceq $doc.uid -and
            !$saved.documents[0].modified -and $saved.documents[0].content -ceq $seed.Content -and
            $saved.listIo.restoreDraftHandoffs -eq 0 -and ![IO.File]::Exists($seed.Old) -and
            ![IO.File]::Exists($newCache) -and [IO.File]::ReadAllText($seed.Source,$utf8) -ceq $seed.Content) '真实 Ctrl+S 写对原文件并在草稿续写前完成交接'
        Confirm-Test (Close-Fixture $p) '保存后正常退出'
        # 清理成功后没有旧草稿。此轮不靠位置参数预开页，才会实际调度后台正文读取。
        $reopen = Open-Fixture $name -Persist -HoldRestore
        $null = Wait-State $reopen {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 0} '再次启动从会话恢复清单页'
        Send-List $reopen 9
        $final = Wait-State $reopen {!$args[0].listIo.restoreRunning -and $args[0].documents.Count -eq 1} '重启完成'
        Confirm-Test ($final.listIo.restoreDraftConflicts -eq 0 -and $final.listIo.restoreDraftHandoffs -eq 0 -and
            !$final.documents[0].modified -and $final.documents[0].url -ceq $seed.Source -and
            $final.documents[0].fromDocumentList -and
            $final.documents[0].content -ceq $seed.Content -and ![IO.File]::Exists($seed.Old)) '重启只见已保存 B，不重报旧缓存冲突'
        Confirm-Test (Close-Fixture $reopen) '重启后正常关闭'
    }

    Scenario '清空非空文件的旧稿以空副本恢复，热退出再启动仍保持脏' {
        $name = 'empty-restored-copy'
        $seed = New-ImportedDraft $name -Empty
        Confirm-Test ($seed.Baseline.Length -gt 0 -and $seed.Content -ceq '' -and
            (Read-Draft $seed.Old).content -ceq '') '删除全部产生的是合法空草稿，非同值新建白页'
        $p = Open-Fixture $name -Persist -HoldRestore
        $null = Wait-State $p {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 0} '后台恢复等待'
        Send-List $p 13
        $before = Get-State $p
        Confirm-Test ($before.documents.Count -eq 1 -and $before.documents[0].url -ceq $seed.Source -and
            $before.documents[0].content -ceq $seed.Baseline) '先正常打开非空原文件'
        Send-KeyToEditor $before.documents[0] '?'
        $new = (Get-State $p).documents[0]
        Confirm-Test ($new.modified -and $new.content.Contains('?')) '新编辑非空并已置脏'
        Send-List $p 12 1
        Send-List $p 9
        $conflict = Wait-State $p {!$args[0].listIo.restoreRunning -and $args[0].listIo.restoreDraftConflicts -eq 1} '选择恢复空副本'
        $copy = @($conflict.documents | Where-Object { !$_.url })
        Confirm-Test ($conflict.documents.Count -eq 2 -and $copy.Count -eq 1 -and
            $copy[0].url -ceq '' -and $copy[0].content -ceq '' -and $copy[0].modified -and
            $conflict.documents[0].url -ceq $seed.Source -and $conflict.documents[0].content -ceq $new.content -and
            $conflict.documents[0].modified) '真正的空副本独立置脏，不覆盖原路径非空新稿'
        $copyPath = Draft-Path $p $copy[0]
        Confirm-Test ($conflict.listIo.restoreDraftHandoffs -eq 1 -and [IO.File]::Exists($seed.Old) -and
            ![IO.File]::Exists($copyPath)) '副本缓存尚未落稳，旧源仍保留'
        [void][QcListIoDriver]::Send($p.Main, 0x8007, 1)
        $blank = (Get-State $p).documents[-1]
        Confirm-Test ($blank.uid -cne $copy[0].uid -and $blank.url -ceq '' -and $blank.content -ceq '' -and
            !$blank.modified) '普通新建空白不置脏'
        $blankPath = Draft-Path $p $blank
        Confirm-Test (Close-Fixture $p) '含空副本和原路径脏稿一同热退出'
        $persisted = Read-Draft $copyPath
        Confirm-Test ($persisted.url -ceq '' -and $persisted.content -ceq '' -and
            ![IO.File]::Exists($seed.Old) -and ![IO.File]::Exists($blankPath) -and
            (Read-Draft (Draft-Path $p $new)).content -ceq $new.content) '空副本确实缓存后旧源清理，普通空白未缓存'

        $reopen = Open-Fixture $name -Persist -HoldRestore
        $null = Wait-State $reopen {$args[0].listIo.restoreInFlight} '含两个脏稿重新启动'
        Send-List $reopen 9
        $final = Wait-State $reopen {!$args[0].listIo.restoreRunning} '等待重启恢复'
        $byPath = @($final.documents | Where-Object url -CEQ $seed.Source)
        $byCopy = @($final.documents | Where-Object { !$_.url })
        Confirm-Test ($final.documents.Count -eq 2 -and $byPath.Count -eq 1 -and $byCopy.Count -eq 1 -and
            $byPath[0].modified -and $byPath[0].content -ceq $new.content -and
            $byCopy[0].url -ceq '' -and $byCopy[0].content -ceq '' -and $byCopy[0].modified -and
            [IO.File]::ReadAllText($seed.Source,$utf8) -ceq $seed.Baseline) '重启仍取回原路径脏稿与无路径空脏副本，磁盘无覆盖'
        Confirm-Test (Close-Fixture $reopen) '空副本重启后正常关闭'
    }
    Scenario 'B 恢复后先缓存 C，再原位保存精确 B，重启清掉已保存的旧 B' {
        $name = 'save-b-after-c-cache'
        $run = New-PersistedNewerDraft $name
        $seed = $run.Seed
        $p = $run.Fixture
        $sci = [IntPtr]::new([Convert]::ToInt64($run.C.editor.Substring(2),16))
        [void][QcListIoDriver]::Send($sci, 2176, 0) # SCI_UNDO：撤销 C 的单次字符输入
        $b = (Get-State $p).documents[0]
        Confirm-Test ($b.uid -ceq $run.C.uid -and $b.modified -and $b.content -ceq $seed.Content -and
            (Read-Draft $seed.Old).content -ceq $seed.Content) '撤销 C 后原标签恢复为精确 B，旧 B 仍在'
        Send-List $p 7
        $saved = Get-State $p
        $bomUtf8 = [Text.UTF8Encoding]::new($true)
        $expected = [byte[]]($bomUtf8.GetPreamble() + $bomUtf8.GetBytes($seed.Content.Replace("`n","`r`n")))
        Confirm-Test ($saved.documents.Count -eq 1 -and $saved.documents[0].uid -ceq $b.uid -and
            !$saved.documents[0].modified -and $saved.documents[0].content -ceq $seed.Content -and
            [Convert]::ToHexString([IO.File]::ReadAllBytes($seed.Source)) -ceq [Convert]::ToHexString($expected)) '真实 Ctrl+S 将精确 B 以原 BOM/CRLF 格式写入原路径'
        Confirm-Test ((Close-Fixture $p) -and [IO.File]::Exists($seed.Old) -and
            ![IO.File]::Exists($run.CCache)) '热退出后只剩待后台对照的旧 B JSON'

        $reopen = Open-Fixture $name -Persist -HoldRestore
        $null = Wait-State $reopen {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 0} '后台尚待读盘和旧 B'
        Confirm-Test ([IO.File]::Exists($seed.Old)) '放行前旧 B 仍在，确保实际覆盖后台清理分支'
        Send-List $reopen 12 1 # 只要错误报告冲突，就会出现实际副本
        Send-List $reopen 9
        $final = Wait-State $reopen {!$args[0].listIo.restoreRunning} '后台完成规范化正文比较'
        Confirm-Test ($final.documents.Count -eq 1 -and $final.documents[0].url -ceq $seed.Source -and
            $final.documents[0].fromDocumentList -and !$final.documents[0].modified -and
            $final.documents[0].content -ceq $seed.Content -and $final.listIo.restoreDraftConflicts -eq 0 -and
            $final.listIo.restoreDraftHandoffs -eq 0 -and $final.listIo.restoreReferences -eq 0 -and
            ![IO.File]::Exists($seed.Old)) '重启只保留干净的已保存 B，不报冲突、不建副本、清理旧 B'
        Confirm-Test (Close-Fixture $reopen) '原位保存回归正常关闭'
    }

    Scenario '同 URL 多版本：读失败保留全部，读成功只清与磁盘匹配的旧 B' {
        $name = 'retire-only-matching'
        $run = New-PersistedNewerDraft $name
        $seed = $run.Seed
        Confirm-Test (Close-Fixture $run.Fixture) '保留同 URL 的 B 与 C 两个独立版本后退出'
        [IO.File]::WriteAllText($seed.Source, $seed.Content.Replace("`n","`r`n"), [Text.UTF8Encoding]::new($true))
        $held = [IO.File]::Open($seed.Source, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)
        try {
            $locked = Open-Fixture $name -Persist -HoldRestore
            $null = Wait-State $locked {$args[0].listIo.restoreInFlight} '真实独占共享锁下等待后台读取'
            Send-List $locked 12 0
            Send-List $locked 9
            $failed = Wait-State $locked {!$args[0].listIo.restoreRunning} '磁盘不可读，两稿分别处理'
            Confirm-Test ($failed.documents.Count -eq 0 -and $failed.listIo.restoreDraftConflicts -eq 2 -and
                $failed.listIo.restorePostponed -eq 2 -and (Read-Draft $seed.Old).content -ceq $seed.Content -and
                (Read-Draft $run.CCache).content -ceq $run.C.content) '即使盘上实际是 B，无法读取时也不清理 B 或 C'
            Copy-Item -LiteralPath $locked.Dump -Destination (Join-Path $locked.Dir 'locked-state.json')
            Confirm-Test (Close-Fixture $locked) '稍后退出保留两份引用'
        } finally { $held.Dispose() }

        $reopen = Open-Fixture $name $seed.Source -Persist -HoldRestore
        $before = Wait-State $reopen {$args[0].listIo.restoreInFlight -and $args[0].documents.Count -eq 1} '锁释放后原路径先由位置参数打开'
        Confirm-Test ($before.documents[0].content -ceq $seed.Content -and !$before.documents[0].modified) '已打开的原标签装载磁盘 B'
        Send-KeyToEditor $before.documents[0] '#'
        $live = (Get-State $reopen).documents[0]
        Confirm-Test ($live.modified -and $live.content.Contains('#') -and $live.content -cne $run.C.content) '后台放行前新增独立的当前脏稿'
        Send-List $reopen 12 0
        Send-List $reopen 9
        $final = Wait-State $reopen {!$args[0].listIo.restoreRunning} '两份同 URL 缓存分别匹配和保留'
        Confirm-Test ($final.listIo.restoreDraftConflicts -eq 1 -and $final.listIo.restorePostponed -eq 1 -and
            $final.listIo.restoreDraftHandoffs -eq 0 -and ![IO.File]::Exists($seed.Old) -and
            (Read-Draft $run.CCache).content -ceq $run.C.content) '只清已持久化的 B；不同的 C 独立保留且恰好一次冲突'
        Confirm-Test ($final.documents.Count -eq 1 -and $final.documents[0].uid -ceq $live.uid -and
            $final.documents[0].editor -ceq $live.editor -and $final.documents[0].url -ceq $seed.Source -and
            $final.documents[0].modified -and $final.documents[0].content -ceq $live.content) '清除匹配旧稿不覆盖或重建当前脏标签，也不创建副本'
        Confirm-Test ((Close-Fixture $reopen) -and (Read-Draft $run.CCache).content -ceq $run.C.content -and
            (Read-Draft (Draft-Path $reopen $live)).content -ceq $live.content -and ![IO.File]::Exists($seed.Old)) '热退出后旧 C 与当前脏稿均可从各自缓存读取'
    }
} finally {
    foreach ($process in $script:children) {
        if (-not $process.HasExited) {
            $process.Kill()
            [void]$process.WaitForExit(3000)
        }
        $process.Dispose()
    }
}
"foreground-stable: $($foreground -eq [QcListIoDriver]::GetForegroundWindow())"
"fixtures: $work"
"checks=$script:checks; failure-scenarios=$script:failures"
if ($script:failures) { exit 1 }
"overall: PASS"
