# 需求：Windows便携版打包

## 背景与目标

qcnote 当前仅有源码构建（开发/测试用），无发布产物。需要产出 Windows x64 免安装便携版：解压即用、无需安装 Qt 环境；同时便携版运行时的会话数据应落在程序目录旁（可随目录整体迁移/删除），而不是散落在系统用户目录。

目标：

1. 提供 `tools/build-portable.ps1` 一键打包脚本（Release 构建 + Qt 运行时部署 + 冒烟验证 + zip 产出），固化进仓库可复用。
2. qcnote 支持便携数据模式：exe 旁存在标记文件 `qcnote.portable` 时，会话 ini 落在 exe 旁；无标记时行为与现状完全一致（`%APPDATA%\qcnote\qcnote.ini`）。
3. 打包产物内置 `qcnote.portable` 标记，默认启用数据跟随 exe。

## 功能描述

### 核心功能

**F1 便携数据模式（SessionManager）**

- 新增静态纯函数 `SessionManager::resolvePortableIniPath(const QString &appDir)`：
  - `appDir` 下存在标记文件 `qcnote.portable` → 返回 `appDir/qcnote.ini`；
  - 否则返回空串。
- `SessionManager` 构造函数中，当注入 `filePath` 为空时：调用上述函数（传 `QCoreApplication::applicationDirPath()`）；返回非空 → 会话写到该本地文件；返回空 → 维持现状 `QSettings(IniFormat, UserScope, "qcnote", "qcnote")`。
- 注入 `filePath` 非空（测试路径）时行为不变。

**F2 打包脚本（tools/build-portable.ps1）**

1. 设置构建环境 PATH（CMake_64、Ninja、Qt 6.11.2 mingw_64、mingw1310_64）。
2. 清理并配置 Release 构建（Ninja、MinGW 编译器、Qt PREFIX_PATH），完整构建。
3. 组装 `dist/qcnote-<ver>-win64-portable/` 目录：拷贝 `build/qcnote.exe`。
4. `windeployqt.exe --release --qmldir src/qml --compiler-runtime <便携目录>/qcnote.exe` 部署 Qt DLL、QML 插件与 MinGW 运行时（应用自身 QML 已静态嵌入资源，无需拷贝）。
5. 写入 `qcnote.portable` 标记文件。
6. offscreen 冒烟：`QT_QPA_PLATFORM=offscreen` 从便携目录启动 exe，存活数秒判定启动成功后结束进程。
7. `Compress-Archive` 产出 `dist/qcnote-<ver>-win64-portable.zip`；`<ver>` 从根 `CMakeLists.txt` 的 `project(qcnote VERSION x.y.z)` 提取。
8. 脚本按全局规范设置 UTF-8 输出编码。

### 边界与约束

- 仅 Windows x64 + Qt 6.11.2 MinGW 工具链，不做 MSVC / 32 位。
- 便携模式仅影响会话 ini 落点，不改变 ini 格式与内容结构。
- 开发构建、单元测试（无标记文件）行为必须与现状完全一致，现有测试不得回归。
- 不做安装器（NSIS/MSI）、不做代码签名、不做 i18n 资源裁剪。
- 冒烟验证仅 offscreen 平台，不产生可见窗口。

## 输入输出

- 输入：源码仓库、本机 Qt 6.11.2 MinGW 工具链。
- 输出：
  - `dist/qcnote-<ver>-win64-portable/`（exe + Qt 运行时 + `qcnote.portable`）
  - `dist/qcnote-<ver>-win64-portable.zip`
- 运行期输出：便携模式下 `qcnote.ini` 生成于 exe 同目录；非便携模式仍写 `%APPDATA%\qcnote\qcnote.ini`。

## 非功能需求（性能/安全/兼容性）

- 便携路径检测开销：一次 `QFileInfo` 存在性判断，可忽略。
- 兼容性：默认路径行为不变；现有 `tests/test_core` 全部通过。
- 脚本幂等：重复运行产出一致；`dist/` 旧产物先清理。

## 依赖

- Qt 6.11.2（Quick、QuickControls2、QuickDialogs2、Svg、Test）官方 MinGW 动态库版本。
- `windeployqt.exe`（随 Qt 安装）。
- pwsh（PowerShell 7+）。

## 验收标准

1. `ctest --test-dir build --output-on-failure` 全部通过（含新增便携模式单元测试）。
2. 运行 `tools/build-portable.ps1` 成功产出 `dist/qcnote-<ver>-win64-portable.zip`。
3. 便携目录解压后独立可用（offscreen 冒烟启动成功，不依赖系统 Qt PATH）。
4. 带 `qcnote.portable` 启动后，`qcnote.ini` 生成于 exe 旁；删除标记文件后，新会话数据写回 `%APPDATA%\qcnote\qcnote.ini`。
5. 无标记文件时（开发/测试场景）行为与改动前一致，无回归。
