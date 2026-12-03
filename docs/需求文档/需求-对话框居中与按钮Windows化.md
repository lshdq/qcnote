# 需求：对话框居中与按钮Windows化

## 背景与目标

qcnote 主窗口（无边框）中的三个 Qt Quick Controls 2 对话框（未保存确认框、错误提示框、
右键菜单首启提示框）当前打开时落在窗口左上角，按钮为 Material Android 风格（flat 蓝色
文本按钮、"放弃"命名），不符合 Windows 桌面惯例。

根因（已核实 Qt 6.11.2 源码 `src/quicktemplates/qquickpopuppositioner.cpp`）：
`Dialog` 不设 `anchors.centerIn` / `x` / `y` 时按 `(0,0)` 相对父项定位，即窗口左上角；
`QQuickDialog` 无任何默认居中逻辑。

目标：
1. 三个对话框打开时位于窗口中央，窗口缩放时保持居中；
2. 对话框按钮按 Windows 惯例布局与命名（[保存] [不保存] [取消] 右对齐）；
3. 按钮美化为 Win11 风格（4px 圆角、描边次级按钮、accent 填充默认按钮），颜色全部
   走 AppTheme 语义 token。

## 功能描述

### 核心功能

1. **对话框居中**：`unsavedDialog` / `errorDialog` / `ctxMenuPromptDialog`（均在
   `src/qml/Main.qml`）增加 `anchors.centerIn: parent`。Dialog 直接作为
   ApplicationWindow 子项时 parent 解析为窗口 contentItem，等效居中于整个窗口。
2. **点击外部不关闭**：三个对话框 `closePolicy: Popup.CloseOnEscape`（Windows 模态
   对话框惯例；当前默认 `CloseOnEscape | CloseOnPressOutside` 会把点击遮罩当作取消）。
3. **新增 Win11 风格按钮组件 `src/qml/DialogButton.qml`**：
   - 基于 `Button` 派生，`property bool primary`；
   - primary：`AppTheme.accent` 填充 + `AppTheme.onAccentForeground` 白字（默认按钮）；
   - 次级：透明底 + 1px `AppTheme.border` 边框 + `AppTheme.textPrimary` 文字；
   - 4px 圆角；hover/pressed 叠 `AppTheme.hover` / `AppTheme.pressed` 半透明层；
   - 键盘焦点（visualFocus）时边框加粗为 `AppTheme.focus`（非颜色线索）；
   - 统一尺寸：最小宽 96、高 32；禁用态 `AppTheme.textDisabled`。
4. **未保存确认框（unsavedDialog）**：
   - footer `DialogButtonBox` 显式 `buttonLayout: DialogButtonBox.WinLayout`（覆盖
     Material 默认 AndroidLayout），按角色自动排序为 [保存] [不保存] [取消]；
   - 按钮改用 DialogButton：保存（primary）｜不保存（次级）｜取消（次级）；
   - "放弃" 更名 "不保存"；
   - 正文 "是否保存对“xxx”的修改？" → "是否要将更改保存到 xxx？"；
   - 标题 "未保存的修改" 不变（tests/test_window 按 title 定位该对话框）；
   - Accept/Destructive/Reject 角色与 `onAccepted`/`onDiscarded`/`onRejected` 接线不变。
5. **错误提示框（errorDialog）**：`standardButtons: Dialog.Ok` 改为单个 DialogButton
   "确定"（primary，AcceptRole）；showNextError 排队逻辑不变。
6. **右键菜单首启提示（ctxMenuPromptDialog）**：按钮改 DialogButton："添加"（primary）/
   "不添加"（次级）；接线不变。
7. **AppTheme 新增 token `onAccentForeground`**（强调底色上的前景字色，两主题同白，
   与 closeGlyphForeground 同值但语义通用）。
8. **`src/CMakeLists.txt`**：`qt_add_qml_module` 的 `QML_FILES` 注册 `qml/DialogButton.qml`。

### 边界与约束

- Enter=保存、Esc=取消、uiLocked 判定、关闭/退出流程逻辑**零改动**；
- 对话框宽度 380 不变；
- 不加按钮助记键（用户明确不加 (&S) 式助记符）；标题不改；
- QML 颜色一律取自 AppTheme token，禁止散落硬编码色值；
- 状态表达不得仅依赖颜色（焦点用边框加粗线索）；
- C++20；QML 用户可见字符串直接写中文。

## 输入输出

- 输入：用户关闭/退出带未保存修改文档、打开/保存失败、首启右键菜单提示等既有触发路径；
- 输出：居中显示的对话框 + Windows 惯例按钮（布局、命名、样式）；分支行为与现状一致。

## 非功能需求（性能/安全/兼容性）

- 不引入新依赖、不改 C++ 代码；仅 QML + CMake；
- 现有 `tests/test_window` 三套 offscreen 集成测试必须保持全绿（测试按 title 定位对话框、
  按 displayName 断言正文，与本次改动兼容）；
- 窗口任意尺寸/最大化下对话框保持居中。

## 依赖

- Qt 6.11.2 Quick Controls 2（Material 风格）；
- `DialogButtonBox.buttonLayout`（含 `WinLayout` 枚举）与 `Popup.anchors.centerIn`
  已随 Qt 6.11 提供。

## 验收标准

1. 三个对话框均居中于窗口（自动断言 x/y 居中，误差 ≤ 1px；人工肉眼验收）；
2. 未保存确认框按钮自左向右为 保存 / 不保存 / 取消，右对齐；保存为 accent 填充默认按钮；
3. 点击对话框外部不关闭；Esc 关闭（取消）；
4. "放弃"不再出现于界面；
5. 正文为 "是否要将更改保存到 xxx"；
6. 全量 `ctest` 通过；
7. 浅色/深色主题下按钮颜色均来自 token 且对比度正常（非颜色线索：焦点边框加粗）。
