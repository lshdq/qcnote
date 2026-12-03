# 测试用例：对话框居中与按钮Windows化

## 测试范围

- `src/qml/Main.qml` 三个对话框（unsavedDialog / errorDialog / ctxMenuPromptDialog）
  的定位、closePolicy、footer 按钮布局/命名/角色接线；
- 新增 `src/qml/DialogButton.qml`（样式与 token 使用）；
- `src/qml/AppTheme.qml` 新增 token；
- `src/CMakeLists.txt` QML 模块注册；
- 回归：现有 tests/test_window 三套 offscreen 集成测试（关闭/退出流程、会话恢复、
  启动参数打开）不受影响。

## 用例列表

### TC-001: 未保存确认框居中显示
- 前置条件：打开一个有未保存修改的文档；窗口处于 Windowed（如 1000x640）
- 操作步骤：触发关闭（Ctrl+W 或关闭标签页）弹出未保存确认框
- 预期结果：对话框中心 ≈ 窗口中心，`|dlg.x - (win.width-dlg.width)/2| ≤ 1` 且
  `|dlg.y - (win.height-dlg.height)/2| ≤ 1`；窗口 resize 后仍保持居中
- 优先级：P0

### TC-002: 按钮顺序、命名与对齐符合 Windows 惯例
- 前置条件：未保存确认框已弹出
- 操作步骤：读取 footer DialogButtonBox 内按钮自左向右的文本
- 预期结果：依次为 保存 / 不保存 / 取消；按钮组右对齐（alignment=Qt.AlignRight）；
  "放弃" 不再出现
- 优先级：P0

### TC-003: 三按钮角色接线不变（保存/不保存/取消）
- 前置条件：存在带路径的脏文档
- 操作步骤：分别驱动 accept()/discarded()/reject()（与点击三按钮等价）
- 预期结果：保存→写盘后关闭/继续退出；不保存→直接关闭/继续退出；取消→中止流程内容保留
  （现有 tst_windowclose TC-005/006/007/008 回归）
- 优先级：P0

### TC-004: 点击对话框外部不关闭
- 前置条件：未保存确认框已弹出
- 操作步骤：点击对话框外遮罩区域
- 预期结果：对话框不关闭、流程未中止；closePolicy 为 Popup.CloseOnEscape
- 优先级：P1

### TC-005: Esc 取消 / Enter 保存
- 前置条件：未保存确认框已弹出且"保存"按钮持有焦点
- 操作步骤：按 Esc；再次弹出后按 Enter
- 预期结果：Esc=取消中止；Enter=触发保存分支
- 优先级：P1

### TC-006: 正文文案更新且包含文档名
- 前置条件：弹出未保存确认框
- 操作步骤：读取 contentItem 文本
- 预期结果：文本为"是否要将更改保存到 <displayName>"形式且包含 displayName
- 优先级：P1

### TC-007: 错误提示框居中与"确定"按钮
- 前置条件：触发一次打开失败（如不存在文件）
- 操作步骤：观察错误提示框
- 预期结果：居中；单个"确定"primary 按钮；点击后如队列有下一个错误则继续展示
- 优先级：P1

### TC-008: 右键菜单首启提示居中与按钮
- 前置条件：首启（ShellIntegration.contextMenuPromptNeeded() 为 true）
- 操作步骤：启动应用观察提示框
- 预期结果：居中；"添加"（primary）/"不添加"按钮；点击外部不关闭
- 优先级：P2

### TC-009: 构建与全量测试
- 前置条件：无
- 操作步骤：执行完整构建 + ctest
- 预期结果：构建零错误；全部测试通过（含 test_window 三套集成测试）
- 优先级：P0

### TC-010: 视觉验收（人工）
- 前置条件：真实窗口（需用户肉眼验收，offscreen 无法覆盖）
- 操作步骤：浅色/深色主题下分别弹出三个对话框
- 预期结果：居中；Win11 风格按钮观感（4px 圆角、描边次级、accent 默认按钮、
  hover/pressed 反馈、焦点边框加粗）；无硬编码色值
- 优先级：P1

## 测试命令

```powershell
$env:PATH = "D:\Program\Qt\Tools\CMake_64\bin;D:\Program\Qt\Tools\Ninja;" + $env:PATH
cmake --build build
ctest --test-dir build --output-on-failure
```

（如 build 目录未配置，先按项目 AGENTS.md 的 configure 命令生成。）

## 测试场景分类

业务代码（qcnote 应用 QML 界面层，非框架代码）
