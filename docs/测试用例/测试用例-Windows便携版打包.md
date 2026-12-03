# 测试用例：Windows便携版打包

## 测试范围

- `SessionManager` 便携模式路径解析（单元测试，tests/test_core）
- 便携数据模式端到端行为（offscreen 冒烟 + 文件落点检查）
- `tools/build-portable.ps1` 打包产物完整性与可运行性

## 用例列表

### TC-001: 便携路径解析——标记文件存在
- 前置条件：临时目录 `appDir` 下创建空文件 `qcnote.portable`
- 操作步骤：调用 `SessionManager::resolvePortableIniPath(appDir)`
- 预期结果：返回 `appDir/qcnote.ini`（含路径分隔符，`QFileInfo::isAbsolute` 为真）
- 优先级：P0

### TC-002: 便携路径解析——标记文件不存在
- 前置条件：临时目录 `appDir` 存在但无 `qcnote.portable`
- 操作步骤：调用 `SessionManager::resolvePortableIniPath(appDir)`
- 预期结果：返回空串
- 优先级：P0

### TC-003: 便携路径解析——目录不存在
- 前置条件：`appDir` 指向不存在路径
- 操作步骤：调用 `SessionManager::resolvePortableIniPath(appDir)`
- 预期结果：返回空串，不崩溃
- 优先级：P1

### TC-004: 注入路径优先——构造行为不变
- 前置条件：`SessionManager` 构造时显式传入 filePath（现有测试做法）
- 操作步骤：构造并触发保存
- 预期结果：会话写入注入路径，与现状一致（现有测试全部通过）
- 优先级：P0

### TC-005: 无标记默认行为——UserScope 不回归
- 前置条件：进程 exe 目录无 `qcnote.portable`（开发/测试构建默认场景）
- 操作步骤：运行 `tests/test_core` 全量测试
- 预期结果：全部通过，无回归
- 优先级：P0

### TC-006: 打包脚本产物完整
- 前置条件：源码仓库 + 本机 Qt 工具链
- 操作步骤：运行 `pwsh tools/build-portable.ps1`
- 预期结果：退出码 0；产出 `dist/qcnote-<ver>-win64-portable/`（含 qcnote.exe、qcnote.portable、Qt6*.dll、MinGW 运行时 DLL libgcc_s_seh-1/libstdc++-6/libwinpthread-1、qml/ 或相关插件目录）与同名 `.zip`
- 优先级：P0

### TC-007: 便携目录独立启动（offscreen 冒烟）
- 前置条件：TC-006 产物目录；清除 PATH 中 Qt 依赖路径干扰
- 操作步骤：`QT_QPA_PLATFORM=offscreen` 从便携目录启动 qcnote.exe，等待数秒
- 预期结果：进程存活无崩溃（无错误弹窗/僵尸进程）；随后结束进程
- 优先级：P0

### TC-008: 便携数据落 exe 旁
- 前置条件：TC-007 场景，便携目录含 `qcnote.portable`
- 操作步骤：offscreen 启动存活数秒后结束进程
- 预期结果：exe 旁生成 `qcnote.ini`；删除 `qcnote.portable` 与 exe 旁 ini 后再次启动，数据写回 `%APPDATA%\qcnote\qcnote.ini`
- 优先级：P1

## 测试命令

```powershell
# 单元测试（阶段 5 基本验证）
$env:PATH = "D:\Program\Qt\Tools\CMake_64\bin;D:\Program\Qt\Tools\Ninja;" + $env:PATH
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=D:/Program/Qt/6.11.2/mingw_64 -DCMAKE_C_COMPILER=D:/Program/Qt/Tools/mingw1310_64/bin/gcc.exe -DCMAKE_CXX_COMPILER=D:/Program/Qt/Tools/mingw1310_64/bin/g++.exe
cmake --build build
ctest --test-dir build --output-on-failure

# 打包 + 冒烟（脚本内含）
pwsh -NoProfile -ExecutionPolicy Bypass -File tools/build-portable.ps1
```

## 测试场景分类

- 业务代码（C++ 核心：SessionManager 便携模式）
- 通用（打包脚本、冒烟验证）
