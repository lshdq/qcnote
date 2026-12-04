param(
    [string]$ExePath = 'build-win\qcnote.exe',
    [int]$TimeoutSec = 20
)

[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding           = [System.Text.Encoding]::UTF8
chcp 65001 | Out-Null
$ProgressPreference = 'SilentlyContinue'

# =====================================================================
# qcnote 菜单系统自动化验证（M1-2）
# 驱动 exe 的 --selftest-menu 模式：程序内打开主菜单，向弹出层窗口直投
# 键盘消息（三级级联选择 / Escape 逐级关闭），结果写入文件后自动退出。
# 脚本读取结果文件并输出 PASS/FAIL。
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

$workDir = Join-Path ($env:QCNOTE_TEST_RUN_ROOT ?? 'D:\temp\aiRunner\opencode') "qcnote-menu-selftest-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Path $workDir | Out-Null
$result = Join-Path $workDir 'menu-selftest-result.txt'
if (Test-Path $result) { Remove-Item $result -Force }

$fail = $false
$proc = $null
try {
    $proc = Start-Process -FilePath $ExePath -ArgumentList @('--headless', ('--selftest-menu="{0}"' -f $result)) -PassThru
    if (-not $proc.WaitForExit($TimeoutSec * 1000)) {
        Write-Output "[FAIL] selftest 超时（${TimeoutSec}s 未退出），强制 Kill"
        if (-not $proc.HasExited) { $proc.Kill() }
        $fail = $true
    }
    else {
        if (-not (Test-Path $result)) {
            Write-Output ("[FAIL] 结果文件未生成（进程退出码 {0}）" -f $proc.ExitCode)
            $fail = $true
        }
        else {
            foreach ($line in Get-Content $result) { Write-Output $line }
            $last = (Get-Content $result | Select-Object -Last 1)
            if ($last -notmatch 'overall: PASS') { $fail = $true }
            # 崩溃退出不漏判：结果文件写齐后仍须正常退出（退出码 0）
            if ($proc.ExitCode -ne 0) {
                Write-Output ("[FAIL] selftest 异常退出（退出码 {0}）" -f $proc.ExitCode)
                $fail = $true
            }
        }
    }
}
finally {
    if ($proc -and -not $proc.HasExited) {
        $proc.CloseMainWindow() | Out-Null
        if (-not $proc.WaitForExit(2000)) { $proc.Kill() }
        $proc.Dispose()
    }
}

Write-Output ""
if ($fail) { Write-Output '总结: FAIL'; exit 1 } else { Write-Output '总结: PASS'; exit 0 }
