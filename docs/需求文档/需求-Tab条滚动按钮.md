# 需求：Tab条滚动按钮

## 原始确认依据

- 初始需求原文（用户）：「tab数量超出标签栏时，需要能左右滚动标签页」
- 澄清答复（用户，逐次追加）：
  - 问「本次范围怎么定？」→ 答：「滚轮当前是正常的。加上滚动按钮就可以了」
    （→ 范围收敛为仅加滚动按钮，滚轮路由零改动，不动 DEC-013）
  - 问「滚动按钮放哪里？」→ 答：「Chrome 式：并排在 Tab 区右端（推荐）」
  - 问「文档列表面板有同款滚轮焦点限制，是否顺带接上？」→ 答：「没看出有这问题」
    （→ 面板不纳入本次范围，不改）
- 方案确认（用户）：对对话中呈现的完整方案选择「确认方案并使用 Auto 模式」。
  确认时方案的忠实要点：
  - 需求要点：全部 Tab 已压到最小宽 100px 仍放不下时，Tab 区右端出现 `‹ ›`
    两个按钮，点击可左右滚动；放得下时按钮消失，几何与现状逐像素一致。
  - 非目标：不改滚轮路由、不改宽度自适应算法、不做平滑动画/滚动条、不动文档列表面板。
  - 关键设计：布局 `[菜单][Tab 视图 …][‹][›][窗口控制]`，按钮 ≈24×标题栏高并排贴
    tabArea 右缘，不侵蚀右侧 8px 间距；显隐判定 `n·minW + gap·(n−1) > 完整 tabArea 宽`
    （纯函数，与当前是否显示无关 → 不抖动）；显示时 Tab 视图宽 = 完整区宽 − 2×按钮宽，
    `g.area` 即视图（裁剪/拖拽钳制/scrollIntoView 自动生效）；每格 = `WheelStep` 60px
    直接步进无动画；按住 300ms 后每 60ms 步进，到边界停，松手/捕获丢失/失焦/外部
    重建数据均收口；新计时器 id 9；可用态 `‹ ⟺ offset>0`、`› ⟺ offset<maxScroll`，
    到边界置灰（颜色淡化 + 线宽 2→1px 形状线索）且点击 no-op；按钮在 tabArea 内，
    溢出时整区已 HTCLIENT → NCHITTEST 零改动；`ComputeTabStripGeometry` 签名不变，
    新增 `TabScrollButtonsNeeded` 纯函数 + `TabStripGeometry` 增
    `scrollLeftBtn/scrollRightBtn/scrollLeftEnabled/scrollRightEnabled`。
  - 组装层 main.cpp：`WM_LBUTTONUP` 转发条件加 `g_tabs.scrollButtonPressed()`；
    timer id 分配表注释补 `9 = Tab 滚动按钮连发`；其余现有转发已覆盖。
  - 验收标准：①溢出时按钮出现在 Tab 区右端并排；关闭 Tab 到放得下时消失；临界反复
    增删无闪烁。②点 `›` 向右滚一格、点 `‹` 向左滚一格；按住连发；到边界钳制且对应
    按钮置灰。③松手（含拖出标题栏松手）/捕获丢失/失焦后连发停止，无残留计时器与
    捕获。④未溢出时所有既有 Tab 行为（点击/右键/键盘/拖拽/滚轮/tooltip）与几何无
    变化。⑤DPI 缩放下按钮尺寸/命中/绘制一致。
  - 风险档：常规；执行项：构建 → 8 套 ctest + selftest → 独立测试（test-workflow）→
    独立审查（code-review），无豁免。
- 实施指令（用户，切换出 Plan 模式后）：「do」
- 后续变更（用户）：无
- AI 决策细化（非用户确认，单列见决策记录）：DEC-001~006。其中 DEC-006 在审查后
  新增「禁用态按钮不显示悬停/按下高亮」的绘制细化，属已批准「置灰 + 点击 no-op」
  意图内的实现细节。

## 背景与目标

Tab 条溢出时目前只有滚轮一条滚动通道（`TabStrip::onMouseWheel`），没有可见控件。
本需求补上 Chrome 式左右滚动按钮：溢出时可见、点击步进、按住连发，不依赖窗口焦点。

- 执行模式：Auto 模式（用户已于阶段 2 确认）
- 构建：执行（默认）
- 独立测试：执行（默认）
- 独立审查：执行（默认）
- 用户明确跳过项：无

## 功能和边界

### 核心功能

1. **显隐判定（纯函数 `TabScrollButtonsNeeded`）**
   - `n·Scale(MinWidth) + Scale(Spacing)·(n−1) > areaWidth` 时需要按钮；否则不需要。
   - 只依赖 Tab 数、最小宽、完整 tabArea 宽，与当前是否显示/滚动偏移无关。
   - 空表恒 false。

2. **几何**
   - 显示按钮：Tab 视图 = tabArea 右缘左移 `2·Scale(ScrollButtonWidth)`；
     `scrollLeftBtn = [full.right−2w, full.top, full.right−w, full.bottom]`，
     `scrollRightBtn = [full.right−w, …, full.right, …]`（高 = 标题栏高，与窗口控制
     按钮同高；`TabAreaRightGap` 8px 不被侵蚀）。
   - 不显示：`g.area == tabArea`，按钮 RECT 为空矩形——与现状逐像素一致。
   - 新 token：`tab_metrics::ScrollButtonWidth = 24`、`ScrollRepeatDelayMs = 300`、
     `ScrollRepeatMs = 60`；步进复用 `WheelStep = 60`。
   - 新计时器 id：`kScrollRepeatTimerId = 9`（main.cpp 分配表互斥，公开供单测/selftest
     合成节拍直驱 `onTimer`）。

3. **交互**
   - 左键按下按钮：有 hwnd 时 `SetCapture`；立即步进一格（clamp 到 `[0, maxScroll]`）；
     记录按下态；起连发计时器（300ms 首延 → 每 tick 步进后重设 60ms）。
   - `onTimer(9)`：按下态有效则再步进；到边界停表（保持按下态，松手收口）。
   - 收口（停表 + 清按下态 + 仅释放自己持有的捕获）：`onLButtonUp`（任意坐标）、
     `onCaptureChanged`、`onWindowKillFocus`、`setItems`/`removeRange`（并入
     `resetPressAndDragState`）。
   - 到边界的按钮按下 no-op（仍可按下，不步进、不起表或起表后立即到边界停表）。
   - 右键按钮：no-op。拖拽中按钮不响应（拖拽路由优先，现状不变）。
   - 悬停：按钮 hover 高亮（仅启用态；禁用态不响应，DEC-006）；进入按钮清 Tab
     hover/tooltip；按钮不弹 tooltip。
   - 键盘：按钮不参与 Tab 焦点环（键盘导航已有 scrollIntoView）。

4. **绘制**
   - 在 `paint()` 裁剪（Tab 视图）RestoreDC 之后画按钮（不被视图裁剪）。
   - hover：与 Tab 悬停同款半透明预合成高亮（HoverRadius 圆角；仅启用态，禁用态
     不响应——DEC-006）。
   - 字形：GDI 折线 `‹ ›`，启用 textSecondary 2px；禁用 textDisabled 1px（形状线索，
     非仅颜色）。
   - 颜色一律经 `CurrentPalette()` 取语义 token。

### 边界与约束

- **不做**：滚轮路由改造；文档列表面板改动；宽度自适应算法改动；平滑滚动动画；
  滚动条；按钮 tooltip/快捷键；UIA provider（名称常量按 titlebar `kName*` 方式承载，
  供后续接入）。
- `ComputeTabStripGeometry` / `DistributeTabWidths` 签名不变，既有单测零改动。
- 不新增每标签关闭按钮（A2 维持）。
- 测试防扰：selftest/冒烟一律 `--headless`，不打开可见窗口。

## 输入输出

- 输入：主窗口转发的鼠标（移动/按下/松开）、`WM_TIMER` id 9、捕获变更/失焦通知；
  `geometry()` 产出的按钮矩形与可用态。
- 输出：`scrollOffset_` 变化 + tabArea 局部重绘；无新增回调。
- 只读测试缝（沿用 DEC-004 模式）：`hitScrollButton(POINT)`、
  `scrollButtonPressed() const`、（可选）`hoveredScrollButton() const`。

## 非功能约束

- DPI：尺寸经 `Scale(dpi)`；200% 下几何/命中/绘制一致。
- 资源：计时器仅自己持有才杀；捕获仅自己持有才释放；无残留。
- 性能：`geometry()` 惰性测量路径不变。
- 兼容：未溢出路径行为与几何零变化（回归基线 = 既有 8 套单测 + selftest）。

## 依赖

- `src/ui/tabs.{h,cpp}`（主改动）、`src/ui/theme.h`（不改，仅引用 `metrics`）、
  `src/main.cpp`（WM_LBUTTONUP 条件 + timer 表注释）、`tests/test_tabs.cpp`、
  `tests/verify-tabs-selftest.ps1`。

## 验收标准

见「原始确认依据」中的验收标准 ①–⑤，逐条对应测试用例
`.localdoc/测试用例/测试用例-Tab条滚动按钮.md`。

## 已批准方案、风险档、执行模式与豁免

- 方案：见「原始确认依据」（Chrome 式并排右端；显隐纯函数；WheelStep 步进；
  300/60ms 连发；id 9；形状线索禁用态；main.cpp 两处小改）。
- 风险档：**常规**。理由：多文件（tabs + main.cpp）+ 新增计时器/捕获交互状态机，
  需独立测试与独立审查；但无公共接口契约、并发或数据兼容问题，`ui` 内部签名保持
  兼容，可逆。
- 执行模式：Auto。
- 豁免：无（构建、独立测试、独立审查均执行）。
