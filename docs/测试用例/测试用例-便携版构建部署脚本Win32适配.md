# 测试用例：便携版构建部署脚本 Win32 适配

## 测试范围

`tools/build-portable.ps1`（新建）与 `tools/deploy-portable.ps1`（恢复）两个 PowerShell 脚本的功能与安全行为。脚本为构建编排类，无 Catch2 单测挂载点；验证以**实际执行 + 行为断言**为主，配合静态语法检查。

## 用例列表

### TC-001: build-portable 全流程成功
- 前置条件：MSVC/CMake/Ninja 环境可用；项目源码可构建；无其他任务占用 `build-win/`
- 操作步骤：`pwsh -NoProfile -ExecutionPolicy Bypass -File tools/build-portable.ps1`
- 预期结果：exit 0；全新 Release 构建成功；生成 `dist/qcnote-<版本>-win64-portable/`（只含 qcnote.exe 与 qcnote.portable，无 qcnote.ini、无 drafts/）与同名 `.zip`；摘要输出版本号/zip 路径/大小
- 优先级：P0

### TC-002: 冒烟验证链路（随 TC-001 执行内嵌断言）
- 前置条件：TC-001 构建产物就绪
- 操作步骤：观察 TC-001 冒烟段输出（或脚本失败时定位冒烟步骤）
- 预期结果：`--headless` 启动存活 ≥3s；WM_CLOSE 后 ≤5s 退出且退出码 0；exe 旁 qcnote.ini 生成断言通过；期间无可见窗口、无任务栏项、不抢前台焦点；验证后 ini 与 drafts/ 被清理
- 优先级：P0

### TC-003: 冒烟不污染真实用户数据
- 前置条件：TC-001 执行前后可对比 `%LOCALAPPDATA%\qcnote` 状态
- 操作步骤：记录执行前后 `%LOCALAPPDATA%\qcnote\qcnote.ini` 的时间戳/内容
- 预期结果：前后无变化（便携标记命中时 ini 落 exe 旁）
- 优先级：P1

### TC-004: build-portable 版本号提取
- 前置条件：CMakeLists.txt 含 `project(qcnote VERSION 1.0.0 LANGUAGES C CXX)`
- 操作步骤：执行 TC-001，检查摘要版本号
- 预期结果：版本号 1.0.0 与 CMakeLists.txt 一致
- 优先级：P1

### TC-005: deploy-portable 镜像部署成功
- 前置条件：TC-001 产物存在；目标目录 `D:\Program\qcnote`（或测试替身目录）中预置 `qcnote.ini`（模拟用户数据）与一个残留多余文件（模拟旧版本残留）
- 操作步骤：`pwsh -NoProfile -ExecutionPolicy Bypass -File tools/deploy-portable.ps1`
- 预期结果：exit 0；目标目录与便携产物镜像一致（多余文件被 /MIR 清理）；`qcnote.ini` 原内容保留未覆盖；`qcnote.exe` 与 `qcnote.portable` 就位；摘要含版本号/目标目录/文件数/ini 状态
- 优先级：P0

### TC-006: deploy-portable 结束目标目录内运行中的进程
- 前置条件：从目标目录启动一个 qcnote 实例（真实运行）；另在项目 `build-win\` 启动一个开发实例
- 操作步骤：执行 deploy-portable.ps1
- 预期结果：目标目录内实例被按 PID 定向结束；开发实例不受影响继续运行；部署成功
- 优先级：P1

### TC-007: deploy-portable 危险目标防御
- 前置条件：脚本就绪
- 操作步骤：分别以 `-TargetDir ''`、`-TargetDir 'D:'`、`-TargetDir 'D:\'`、`-TargetDir 'D:\path '`、`-TargetDir <便携目录自身>`、`-TargetDir <便携目录子目录>` 执行
- 预期结果：全部被拒绝 exit 1，不执行任何 robocopy
- 优先级：P1

### TC-008: deploy-portable 产物缺失防御
- 前置条件：构造一个缺少 `qcnote.portable` 的目录，`-PortableDir` 指向它
- 操作步骤：执行 deploy-portable.ps1
- 预期结果：exit 1，报产物缺失，不部署
- 优先级：P2

### TC-009: deploy-portable 自动选取最新产物
- 前置条件：dist 下存在多个 `qcnote-*-win64-portable` 目录（或仅一个）
- 操作步骤：不带 `-PortableDir` 执行
- 预期结果：选取 LastWriteTime 最新的目录并在摘要中显示
- 优先级：P2

### TC-010: 脚本语法静态检查
- 前置条件：两脚本就绪
- 操作步骤：`[System.Management.Automation.Language.Parser]::ParseFile` 或 pwsh `-NoProfile -Command` 语法解析两脚本
- 预期结果：无语法错误
- 优先级：P0

### TC-011: build-portable 失败即停（构建失败路径）
- 前置条件：临时注入编译错误（如临时改一个源文件）或以无效工具链环境执行
- 操作步骤：执行 build-portable.ps1
- 预期结果：exit 1，失败步骤明确报告，不组装便携目录、不打包 zip
- 优先级：P2
- 备注：允许以只读方式验证（如临时环境变量破坏），不强制破坏源码树；如执行成本高可降级为代码路径审查

## 测试命令

```powershell
# 语法检查
pwsh -NoProfile -Command "$null = [System.Management.Automation.Language.Parser]::ParseFile('D:\works\qc\qcnote\tools\build-portable.ps1', [ref]$null, [ref]$err1); $err1.Count; $null = [System.Management.Automation.Language.Parser]::ParseFile('D:\works\qc\qcnote\tools\deploy-portable.ps1', [ref]$null, [ref]$err2); $err2.Count"

# 构建（TC-001/002/003/004）
pwsh -NoProfile -ExecutionPolicy Bypass -File tools/build-portable.ps1

# 部署（TC-005/006/009；TC-005 首轮可用临时目录替身，最终轮执行真实目标）
pwsh -NoProfile -ExecutionPolicy Bypass -File tools/deploy-portable.ps1
```

单元测试（项目 8 套 Catch2，确认脚本改动未破坏既有功能时运行）：

```powershell
ctest --test-dir build-win --output-on-failure
```

## 测试场景分类

- **通用**（构建/部署脚本，PowerShell 编排；不涉及框架/业务 C++ 代码改动）
- 冒烟与部署执行属真实环境操作，遵守项目测试防扰约定（`--headless`、不抢前台）；**禁止**在 `D:\Program\qcnote` 就地启动 qcnote 验证；**禁止**运行 verify-portable.ps1（不存在）
