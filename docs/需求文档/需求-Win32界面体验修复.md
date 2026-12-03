# 需求：Win32界面体验修复

## 背景与目标

qcnote 从 Qt/QML 全量重写为纯 Win32 + Scintilla 后，用户实测反馈 7 项界面体验问题。本需求逐项修复，恢复与旧版相当（或更好）的视觉与交互质量：

1. 菜单文字太小
2. 工具栏图标太简陋，需要美化
3. 选区后看不见文字
4. 标签的中文字体太大
5. 工具栏图标需要提示（tooltip）
6. 窗口无法单独调整宽度，鼠标移到边上不出现调整宽度的鼠标形状
7. 工具栏缺少自动换行图标

## 功能描述

### 核心功能

#### F1 菜单字体修正（#1）
- 根因：`menu.cpp` 用 `-Scale(FontPt=9, dpi)` 创建字体，pt 被当像素，96 DPI 下实际渲染 9px（≈6.75pt）。
- 修复：菜单字体改用系统菜单字体（`SPI_GETNONCLIENTMETRICS` → `NONCLIENTMETRICS.lfMenuFont`，中文环境为 Microsoft YaHei 9pt≈12px，跟随用户系统设置）；取不到时回退 Segoe UI 并按正确 pt→px 换算 `−MulDiv(9, dpi, 72)`。
- 用户已确认字号取向：**系统菜单标准 9pt**。

#### F2 工具栏图标美化 + 自动换行按钮（#2 #7）
- 图标绘制从 GDI 1px 线稿改为 **GDI+ 抗锯齿双色扁平描边**（用户已确认风格）：描边轮廓（textPrimary）+ accent 蓝点缀 + 淡填充面；深浅两主题、禁用态（textDisabled）均适配。
- 图标语义：新建=页面+折角+accent「+」角标；打开=双色文件夹；保存=软盘+标签点缀；**自动换行=折行箭头符号（新增）**。
- 工具栏从 3 按钮扩为 4 按钮（新建/打开/保存/自动换行），换行为 toggle：激活态有明显激活视觉（accent 描边图标 + 淡 accent 底，非仅颜色线索）。
- 命令复用既有 `Command::ToggleWordWrap` 路由；状态与菜单勾选态、会话恢复（启动时 wordWrap 值）同步（`Toolbar::setWrapEnabled`）。

#### F3 选区可见性修正（#3）
- 根因：选区底色为 16% 透明度 accent 预合成（浅色主题 ≈ `#DFE6F8`，与白底几乎无差别），且未显式处理选区文字色。
- 修复：新增 palette token `selectionBackground`（用户已确认风格：浅色主题 `#ADD6FF`、深色主题 `#264F78`，VS Code 同款，**文字保持原字色**）；`SCI_SETSELBACK` 设实底不透明色；多光标附加选区 `SCI_SETADDITIONALSELBACK` 同色；失焦非活动选区经 `SCI_SETELEMENTCOLOUR(SC_ELEMENT_SELECTION_INACTIVE_BACK)` 设淡一档。

#### F4 Tab 标签字号修正（#4）
- `tab_metrics::LabelPixelSize` 13→12（=系统 9pt 标准，中文字形观感与系统一致）；自然宽度测量与渲染共用该常量，自动重算。

#### F5 工具栏 tooltip 保障（#5）
- 既有 ManualTooltip 链路（600ms 延迟）运行验证；不可靠则修复；换行按钮补 tooltip 文案「自动换行」。

#### F6 窗口边缘缩放修正（#6）
- 根因：Scintilla 子窗口横跨整个客户区宽度，左/右边缘 `WM_NCHITTEST` 先命中子窗口返回 `HTCLIENT`，主窗口的自定义 resize 命中收不到消息。
- 修复：`EditorHost::createEditor` 创建子窗口后子类化（独立 subclass id，与多光标子类化并存），`WM_NCHITTEST` 中坐标换算到父窗口客户区 → 复用 `ui::ComputeCaptionHitTest` → 命中 8 向 resize 值（HTLEFT/HTRIGHT/HTTOP/HTBOTTOM/四角）返回 `HTTRANSPARENT` 交还父窗口；其余消息全部透传 `DefSubclassProc`。
- 效果：边缘出现系统 resize 光标，可拖拽调整宽度/高度/角。

### 边界与约束

- 纯 Win32 + GDI/GDI+；不引入 Qt/D2D 等重依赖（GDI+ 为系统组件，静态链接 `gdiplus.lib` 导入库）。
- vendor/ 目录只读。
- 测试防扰约定：自动化一律 headless / 不抢焦点。
- C++23（`/std:c++latest`）沿用；类名 PascalCase、成员函数 camelCase；颜色一律经 `CurrentPalette()` 语义 token。
- 编辑区左/右边缘 5 逻辑像素带内点击让位窗口缩放（与系统窗口行为一致），属预期行为。

## 输入输出

- 输入：无外部输入变化（UI 行为修正）。
- 输出：qcnote.exe 视觉与交互行为变化（菜单字号、图标、选区色、Tab 字号、tooltip、边缘缩放、换行按钮）。

## 非功能需求（性能/安全/兼容性）

- 工具栏绘制路径引入 GDI+ 不得引入可感知卡顿（绘制量极小；无缓存方案需论证）。
- GDI+ 初始化失败（极端环境）时图标回退可辨识（可退化旧线稿或空白不崩溃）。
- DPI 变化（WM_DPICHANGED）后菜单/Tab/图标几何随动（既有 Scale 机制不变）。
- 深/浅主题切换后全部修复项随动（token 化）。
- Win10/Win11 均可用（`SPI_GETNONCLIENTMETRICS`、`SetWindowSubclass`、GDI+ 均为 XP+ API）。

## 依赖

- vendor/scintilla（只读）：`SCI_SETSELBACK/SCI_SETADDITIONALSELBACK/SCI_SETELEMENTCOLOUR`、`SC_ELEMENT_SELECTION_INACTIVE_BACK` 常量已确认存在（Scintilla.h 305-319 行）。
- 系统库：gdiplus.dll（`gdiplus.lib` 导入库）、comctl32（`SetWindowSubclass`，已链接）、user32（`SystemParametersInfoW`）。

## 验收标准

1. 菜单弹出文字与系统菜单字号一致（中文环境 YaHei 9pt≈12px@96dpi），高 DPI 不失真。
2. 工具栏 4 图标抗锯齿、双色扁平、深浅主题与禁用/悬停态正确渲染；观感明显优于旧线稿（人工验收）。
3. 选区文字在浅/深主题下均清晰可读；失焦后选区仍可辨（淡一档）。
4. Tab 标签中文字号与系统 9pt 标准一致。
5. 鼠标悬停工具栏按钮 600ms 出现 tooltip；换行按钮 tooltip 为「自动换行」。
6. 窗口左/右/下边缘与四角出现 resize 光标且可拖拽缩放；最大化时无 resize 命中（既有语义）。
7. 点击换行按钮：编辑器换行模式即时切换、按钮激活态正确、菜单「视图▸自动换行」勾选态同步；重启后会话恢复换行状态且按钮态一致。
8. 既有 8 套 Catch2 单测与 verify selftest/e2e 脚本全过；新增单测覆盖 4 按钮几何/命中/toggle 与边缘透传命中。
