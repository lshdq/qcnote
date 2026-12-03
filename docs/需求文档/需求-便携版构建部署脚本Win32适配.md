# 需求：便携版构建部署脚本 Win32 适配

## 背景与目标

qcnote 已由 Qt 6 Quick/QML 版全量重写为纯 Win32 + Scintilla 5.6.9 静态链接 + C++23（MSVC `/MT`）的单 exe 编辑器。旧便携版脚本 `tools/build-portable.ps1` 与 `tools/deploy-portable.ps1` 随 Qt 源码在提交 `b50ddb7` 中删除，导致便携版构建部署流程缺失。

目标：恢复这两个脚本，语义对齐旧版（全新 Release 构建 → 便携组装 → 无扰冒烟验证 → zip 打包 → robocopy 镜像部署），并适配 Win32 版现实：

- 移除 windeployqt / Qt 运行库部署 / qoffscreen.dll 等全部 Qt 环节（`/MT` 静态 CRT 单 exe 无外部 DLL 依赖）；
- 冒烟验证改用 exe 内置 `--headless` 测试钩子（替代 Qt offscreen 平台插件）；
- 构建工具链由 MinGW/gcc 改为 MSVC（vcvars64）+ CMake + Ninja，构建目录由 `build/` 改为 `build-win/`（项目当前约定）。

## 功能描述

### 核心功能

#### tools/build-portable.ps1（新建）

1. **环境准备**：设置 UTF-8 输出编码；导入 MSVC 环境（vcvars64 环境变量导入当前 pwsh 会话）；PATH 前置 CMake/Ninja。
2. **版本提取**：从 `CMakeLists.txt` 的 `project(qcnote VERSION x.y.z)` 提取版本号。
3. **全新 Release 构建**：清理 `build-win/` 后 `cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release` 配置并完整构建；产物缺失即失败。
4. **组装便携目录**：`dist/qcnote-<版本>-win64-portable/`，内容为 `qcnote.exe` + `qcnote.portable` 标记文件（便携模式 ini/drafts 落 exe 旁的开关）。
5. **无扰冒烟验证**（遵守项目测试防扰约定，全程不可见窗口、不抢前台）：
   - 以 `--headless` 在便携目录内启动产物（不参与单实例互斥，与同机真实实例零干扰）；
   - 断言存活 ≥3s；
   - 枚举 `QcnoteMainWindow` 类名窗口取 HWND，发送 `WM_CLOSE` 优雅关闭，断言 ≤5s 退出且退出码 0；
   - 断言 exe 旁 `qcnote.ini` 已生成（`--headless` 形态持久化激活，WM_CLOSE 同步落盘——端到端证明便携数据模式生效、静态链接 exe 独立可运行）；
   - finally 清理：按 PID 定向结束残留进程、删除冒烟产生的 `qcnote.ini` 与 `drafts/`，保证便携目录不残留测试数据。
6. **打包**：Compress-Archive 压缩便携目录为 `dist/qcnote-<版本>-win64-portable.zip`。
7. **摘要**：输出版本号、zip 路径、zip 大小、便携目录、目录条目文件数。

#### tools/deploy-portable.ps1（恢复）

从 git 历史原样恢复（逻辑与 Qt 无关），保留全部既有行为：

1. **定位产物**：默认自动选取 `dist/` 下 LastWriteTime 最新的 `qcnote-*-win64-portable` 目录；支持 `-PortableDir` 指定。
2. **产物校验**：`qcnote.exe` 与 `qcnote.portable` 必须存在；从目录名提取版本号。
3. **目标目录解析与防御**（默认 `D:\Program\qcnote`，支持 `-TargetDir`）：拒绝空目标/裸盘符/卷根/尾随空格点；拒绝产物与目标互为祖先后代或相同。
4. **结束目标目录内运行中的 qcnote 进程**：仅结束可执行文件路径位于目标目录内的实例（路径前缀匹配 + PID 定向 + 限时等待）；路径不可读的实例安全跳过。
5. **robocopy 镜像部署**：`robocopy <产物> <目标> /MIR /XF qcnote.ini /R:2 /W:2`——`/MIR` 自动清理旧版本残留，`/XF qcnote.ini` 保留用户会话数据；退出码 ≥8 判失败。
6. **部署后校验**：目标目录存在 `qcnote.exe` 与 `qcnote.portable`；原有 `qcnote.ini` 不丢失。
7. **摘要**：产物目录、版本号、目标目录、部署文件数、qcnote.ini 保留状态。

### 边界与约束

- **禁止**恢复/运行 `verify-portable.ps1`（已随 Qt 版删除，本需求不含）。
- 部署后**禁止**在目标目录 `D:\Program\qcnote` 就地启动 qcnote 做冒烟验证。
- 冒烟验证一律 `--headless` 启动，任何自动化路径不得可见启动真实窗口、不得抢占用户焦点（项目测试防扰约定）。
- 冒烟不污染真实用户数据：便携标记命中时 ini/drafts 落 exe 旁，不碰 `%LOCALAPPDATA%\qcnote`。
- 两脚本各自失败即 `exit 1` 立即停止，构建/部署不级联执行半成品。
- 不修改任何 C++ 生产代码；不动 `build/`（旧 Qt 版历史构建产物，保留不动）。

## 输入输出

- **输入**：项目源码树（CMakeLists.txt、src/、vendor/）；`CMakeLists.txt` 中的版本号。
- **输出**：
  - `build-win/qcnote.exe`（构建中间产物）；
  - `dist/qcnote-<版本>-win64-portable/`（便携目录：qcnote.exe + qcnote.portable）；
  - `dist/qcnote-<版本>-win64-portable.zip`（分发产物）；
  - `D:\Program\qcnote/`（部署目标，robocopy /MIR 镜像，保留 qcnote.ini）。
- **退出码**：0 成功；1 失败（任何一步）；robocopy 退出码 0-7 视为成功。

## 非功能需求（性能/安全/兼容性）

- **安全**：deploy 的 /MIR 目标必须经路径防御（拒卷根/裸盘符/尾随空格点/嵌套）；结束进程仅限目标目录内实例，不误杀开发版或其他目录实例；不触碰 `%APPDATA%`/`%LOCALAPPDATA%`。
- **防扰**：冒烟全程 `--headless`，窗口不显示、无任务栏项、不激活、不抢前台焦点。
- **确定性**：每次全新构建（清理 build-win/），便携目录组装前清理旧产物，zip 覆盖旧文件。
- **编码**：脚本输出 UTF-8（Console.OutputEncoding + chcp 65001），防中文乱码。
- **产物纯净**：冒烟临时件（qcnote.ini、drafts/）在打包前清理干净。

## 依赖

- MSVC Build Tools 18（`vcvars64.bat`：`d:\Program Files\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat`）；
- CMake/Ninja（`D:\Program\Qt\Tools\CMake_64\bin`、`D:\Program\Qt\Tools\Ninja`——路径复用，工具本身与 Qt 无关）；
- pwsh 7+；robocopy（系统自带）；
- exe 侧支撑（已存在，勿动）：`--headless` 测试钩子、`qcnote.portable` 便携标记、`QcnoteMainWindow` 窗口类名、WM_CLOSE 优雅退出。

## 验收标准

1. `pwsh -NoProfile -ExecutionPolicy Bypass -File tools/build-portable.ps1` 一次通过：全新 Release 构建成功；便携目录只含 `qcnote.exe` + `qcnote.portable`（无冒烟残留）；zip 生成且摘要含版本号/路径/大小。
2. 冒烟验证链路完整生效：存活断言、WM_CLOSE 优雅退出、退出码 0、exe 旁 qcnote.ini 生成断言全部通过；验证期间无可见窗口/无前台抢占。
3. `pwsh -NoProfile -ExecutionPolicy Bypass -File tools/deploy-portable.ps1` 一次通过：dist 最新产物镜像部署到 `D:\Program\qcnote`；部署前目标内运行中的 qcnote 进程被结束；目标既有 `qcnote.ini` 被保留不覆盖；部署后校验通过。
4. 两脚本失败路径正确：任一步失败即 `exit 1` 并停止，不产生半成品级联。
5. 通过独立测试与独立代码审查，无阻塞/应改项遗留。
6. 全部通过后实际执行构建部署，汇报版本号、zip 路径与大小、部署目标与结果。
