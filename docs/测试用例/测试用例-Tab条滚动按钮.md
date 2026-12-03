# 测试用例：Tab条滚动按钮

- 需求：`.localdoc/需求文档/需求-Tab条滚动按钮.md`
- 测试范围：`src/ui/tabs.{h,cpp}` 几何纯函数 + 状态机 + 绘制；`src/main.cpp` 路由；
  `tests/test_tabs.cpp`；`tests/verify-tabs-selftest.ps1`；8 套 ctest 回归。
- 场景分类：框架代码（Catch2 单测）/ 业务代码（TabStrip、main.cpp 组装）/
  通用（selftest 脚本）。
- 全部自动化验证 `--headless`，不打开可见窗口（项目测试防扰约定）。

## 测试命令

```powershell
# 构建（导入 MSVC 环境后，见 .opencode/AGENTS.md）
cmake --build build-win
# 8 套单测
ctest --test-dir build-win --output-on-failure
# Tab 条 selftest（含溢出按钮断言）
pwsh -NoProfile -File tests\verify-tabs-selftest.ps1
# 回归（独立测试阶段）
pwsh -NoProfile -File tests\verify-menu-selftest.ps1
pwsh -NoProfile -File tests\verify-doc-selftest.ps1
pwsh -NoProfile -File tests\verify-search-selftest.ps1
pwsh -NoProfile -File tests\verify-theme-selftest.ps1
pwsh -NoProfile -File tests\verify-instance-shell-e2e.ps1
pwsh -NoProfile -File tests\verify-session-draft-e2e.ps1
pwsh -NoProfile -File tests\verify-doclist-selftest.ps1
pwsh -NoProfile -File tools\verify-smoke.ps1
```

## 用例

### 单元测试（tests/test_tabs.cpp，无窗口夹具，坐标从 geometry() 推导，DPI 无关）

| 编号 | 名称 | 前置条件 | 步骤 | 预期 | 优先级 |
| --- | --- | --- | --- | --- | --- |
| TC-001 | 显隐判定纯函数 `TabScrollButtonsNeeded` | 96 DPI 基准 | ① 不饱和（n·100+2(n−1) < W）② 恰好等于 W ③ 比 W 多 1px ④ 空表 ⑤ 200% DPI | ① false ② false ③ true ④ false ⑤ 按 Scale 换算后同样成立 | P0 |
| TC-002 | 按钮几何 | 构造溢出 Tab 集 | 查 `geometry()` | `scrollLeftBtn`/`scrollRightBtn` 并排贴 tabArea 右缘、高 = capH、宽 = Scale(24)；`g.area.right == full.right − 2·Scale(24)`；`g.overflow==true` | P0 |
| TC-003 | 未溢出几何零变化 | 不饱和 Tab 集 | 查 `geometry()` | 两按钮 RECT 为空矩形；`g.area == tabArea`；`overflow==false`（与既有几何用例断言一致） | P0 |
| TC-004 | 显隐稳定性 | 饱和态 | removeTab 至不饱和 → 再 addTab 回饱和 | 按钮消失/出现与 `overflow` 同相；`scrollOffset` 钳制到 0 | P0 |
| TC-005 | 可用态三态 | 溢出态 | ① offset=0 ② 滚到 maxScroll ③ 中间值 | ① left 禁/right 启 ② left 启/right 禁 ③ 双启 | P0 |
| TC-006 | 命中 | 溢出态 | `hitScrollButton` 取左/右按钮中心、Tab 视图空白、tabArea 外 | 左/右/None；按钮区 `hitTab()==-1`；按钮区 `hitInteractive()==true` | P0 |
| TC-007 | 单击步进 | 溢出态 offset=0 | `onLButtonDown(右按钮中心)` → `onLButtonUp` | offset == Scale(60)；left 变为启用 | P0 |
| TC-008 | 连发 | 溢出态 | down 右按钮 → 合成 `onTimer(kScrollRepeatTimerId)` N 次 | 每 tick +Scale(60)；到 maxScroll 钳制；后续 tick 不动 | P0 |
| TC-009 | 左按钮回滚 | offset=maxScroll | down 左按钮 + 合成 tick | 递减至 0 钳制 | P0 |
| TC-010 | 边界按钮 no-op | offset=0 | down 左按钮 + 合成 tick | offset 恒 0 | P1 |
| TC-011 | 收口矩阵 | 按下态 | 分别：`onLButtonUp`(条外坐标) / `onCaptureChanged` / `onWindowKillFocus` / `setItems` / `removeRange` | 每次 `scrollButtonPressed()==false`；之后 tick 不再滚动 | P0 |
| TC-012 | 拖拽互斥 | 按下态 | 拖拽路径 down/move | 按钮不响应（拖拽路由优先）；`dragVisualOffsets` 语义不变 | P1 |
| TC-013 | 悬停 | 溢出态 | `onMouseMove` 进按钮 → 出按钮 | `hoveredScrollButton()`（若提供）相应变化；`hitTab` 结果不变 | P2 |
| TC-014 | 200% DPI 几何 | 溢出态 | 以 200% 换算复核 TC-002 | 按钮宽/视图收缩均随 DPI 放大 | P1 |

### selftest（exe `--selftest-tabs`，verify-tabs-selftest.ps1）

| 编号 | 场景 | 预期 | 优先级 |
| --- | --- | --- | --- |
| ST-001 | 场景 6（21 Tab 溢出）扩展：按钮可见 + 可用态 + 点击步进 + 合成节拍钳制 + 左按钮回 0 | 全部断言通过，脚本 PASS | P0 |
| ST-002 | 场景 7（清空）扩展：按钮消失（空矩形） | 断言通过 | P1 |

### 回归

| 编号 | 范围 | 预期 |
| --- | --- | --- |
| RG-001 | ctest 9 套（smoke/core/ui/menu/tabs/doclist/search/session/platform；独立测试纠正：AGENTS.md 所述「8 套」已过时，doclist 为第 9 套） | 全部 PASS |
| RG-002 | verify-menu / doc / search / theme / instance-shell-e2e / session-draft-e2e / doclist selftest + verify-smoke | 全部 PASS |

## 预期说明

- 以上为**预期**条件；实测结果由首轮验证与独立测试记录，不以预期冒充实测。
- 无窗口夹具下 `SetCapture`/`SetTimer` 为 no-op（既有约定），计时器经 `onTimer`
  合成节拍直驱。
