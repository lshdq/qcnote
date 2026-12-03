# 测试用例：Win32界面体验修复

## 测试范围

覆盖 7 项修复：菜单字体（F1）、工具栏图标与换行按钮（F2）、选区可见性（F3）、Tab 字号（F4）、tooltip（F5）、边缘缩放（F6）。包含新增单元测试、headless selftest 断言、构建回归与人工验收项。

## 用例列表

### TC-001: 菜单字体为系统菜单字体（F1）
- 前置条件：Windows 中文环境（lfMenuFont 为 YaHei 9pt）
- 操作步骤：触发 `MenuHost::ensureSessionFont` 路径（弹出菜单或直接单测构造）；采样 `GetTextExtentPoint32` 或字体高度
- 预期结果：字体高度 = 系统菜单字体高度（96 DPI 下字符高 12px 级别，不再是 9px）；取不到 lfMenuFont 的环境回退 Segoe UI `−MulDiv(9,dpi,72)`
- 优先级：P0

### TC-002: Tab 标签字号 12px（F4）
- 前置条件：test_tabs 构建通过
- 操作步骤：断言 `tab_metrics::LabelPixelSize == 12`；运行既有 GDI 测量一致性用例
- 预期结果：常量为 12；测量/渲染一致性用例通过
- 优先级：P0

### TC-003: 选区实底高对比（F3）
- 前置条件：打开文档并选中文字
- 操作步骤：浅色主题下 `SCI_SETSELBACK` 后采样选区底色；深色主题重复
- 预期结果：浅色选区底 `#ADD6FF`、深色 `#264F78`（实底不透明），文字保持原字色，肉眼清晰可读；多光标附加选区同色；失焦后选区为淡一档仍可辨
- 优先级：P0

### TC-004: 编辑器子窗口边缘命中透传（F6）
- 前置条件：应用 headless 启动并打开文档（存在编辑器子窗口）
- 操作步骤：对编辑器子窗口发送 `WM_NCHITTEST`（父窗口客户区左/右边缘带内坐标）；对父窗口同坐标发送 `WM_NCHITTEST`
- 预期结果：子窗口返回 `HTTRANSPARENT`；父窗口返回 `HTLEFT`/`HTRIGHT`；编辑器内部区域（非边缘带）不受影响（子窗口正常处理）；最大化时无 resize 命中
- 优先级：P0

### TC-005: 工具栏 4 按钮几何与命中（F2/F7）
- 前置条件：test_ui 构建通过（含 toolbar.cpp）
- 操作步骤：构造 Toolbar，断言 4 个按钮矩形互不重叠、间距一致、命中下标正确；保存禁用态点击无命令
- 预期结果：buttonRects 输出 4 矩形；hitButton 各下标正确；空白返回 -1
- 优先级：P0

### TC-006: 换行按钮 toggle 行为与状态同步（F2）
- 前置条件：应用启动（无文档亦可，换行按钮恒可用）
- 操作步骤：点击换行按钮 → 采样按钮激活态、`SCI_GETWRAPMODE`、主菜单勾选态；再次点击；重启恢复 wordWrap=true 会话
- 预期结果：每次点击编辑器换行即时切换；按钮激活态与菜单勾选态一致；会话恢复后按钮态一致
- 优先级：P0

### TC-007: 工具栏 tooltip（F5）
- 前置条件：应用运行
- 操作步骤：鼠标移入按钮（注入 WM_MOUSEMOVE）→ 触发 tooltip 计时器（注入 WM_TIMER id=3）→ 采样 tooltip 可见性与文本；移出后采样隐藏
- 预期结果：600ms 后显示对应文案（新建文档/打开文件/保存文档/自动换行）；保存禁用态文案「保存文档（当前没有文档）」；移出隐藏
- 优先级：P1

### TC-008: GDI+ 图标渲染稳健性（F2）
- 前置条件：test_ui 或 exe 运行
- 操作步骤：对工具栏矩形执行完整 paint（内存 DC）；切换深浅主题、悬停/按下/禁用态重复；DPI 96/192 重复
- 预期结果：不崩溃、不泄漏（GDI+ 对象 RAII/释放完整）；深浅主题图标主色随 token
- 优先级：P1

### TC-009: 构建与既有回归
- 前置条件：CMake 配置有效
- 操作步骤：`cmake --build build-win` + `ctest --test-dir build-win --output-on-failure`（8 套）+ `verify-menu/tabs/doc/search/theme selftest` + `verify-smoke` + `verify-metrics`
- 预期结果：全部通过；新增/修改单测随目标运行
- 优先级：P0

### TC-010: 人工视觉验收（P0 汇总项）
- 操作步骤：肉眼核对验收标准 1-8（菜单字号、图标观感、选区可读性、Tab 字号、tooltip、边缘光标、换行按钮）
- 预期结果：用户确认 7 项问题全部消除
- 优先级：P0（人工）

## 测试命令

```powershell
# 构建（pwsh，MSVC 环境导入见项目 .opencode/AGENTS.md）
cmake --build build-win

# 单元测试（8 套 Catch2）
ctest --test-dir build-win --output-on-failure

# selftest / e2e / 冒烟 / 指标
pwsh -NoProfile -File tests\verify-menu-selftest.ps1
pwsh -NoProfile -File tests\verify-tabs-selftest.ps1
pwsh -NoProfile -File tests\verify-doc-selftest.ps1
pwsh -NoProfile -File tests\verify-search-selftest.ps1
pwsh -NoProfile -File tests\verify-theme-selftest.ps1
pwsh -NoProfile -File tools\verify-smoke.ps1
pwsh -NoProfile -File tools\verify-metrics.ps1 -ExePath build-win\qcnote.exe
```

## 测试场景分类

- 框架代码 / 业务代码：本项目为单仓库桌面应用，TC-001~TC-009 均属**业务代码**场景（UI 层与编辑器层）。
- 文档验证：无独立文档验证场景。
- TC-010 为人工验收，由主流程汇报后交用户确认。
