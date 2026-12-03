# 测试用例：Tab拖拽跟随移动

## 测试范围

`src/ui/tabs.*`（拖拽视觉跟随 + 邻居让位动画）、`src/main.cpp` selftest 拖拽场景断言、`tests/test_tabs.cpp` 拖拽用例重写与新纯函数用例。

## 用例列表

### TC-001: 插入槽位判定纯函数矩阵
- 前置条件：构造已知宽度/间距的 TabStripGeometry（含滚动偏移）
- 操作步骤：调用 `TabDragInsertIndex(geo, dragIndex, clientX)`，覆盖：同位未越过、严格越过左/右压缩中点、首下标向左、末下标向右、dragIndex 越界、空几何、变宽 Tab、含滚动偏移
- 预期结果：insert = 严格越过的压缩中点个数，边界与文档规则一致；越界/空返回 dragIndex（无变化）
- 优先级：P0

### TC-002: 让位偏移纯函数矩阵
- 前置条件：同 TC-001 几何
- 操作步骤：调用 `ComputeTabDragOffsets(geo, from, insert, followDx)`，覆盖：insert>from、insert<from、insert==from、单邻居、多邻居、首/末边界
- 预期结果：被拖 Tab 偏移 = followDx；(from, insert] 左移 / [insert, from) 右移恰好 (被拖宽+间距)；区间外为 0
- 优先级：P0

### TC-003: 缓动步进纯函数
- 前置条件：—
- 操作步骤：`ApproachPx(cur, target, ratio)` 反复步进；ratio∈(0,1)
- 预期结果：单调收敛不越目标；|Δ|<1px 时精确等于 target（终止性）；cur==target 恒不变
- 优先级：P0

### TC-004: 越阈值进入拖拽 + 数据零改动
- 前置条件：TabStrip 组件挂 mock 数据（合成驱动）
- 操作步骤：down 于 tab0 → move 越阈值 → move 跨过 tab1 压缩中点
- 预期结果：`dragging()` 为真；`item(0..n)` 显示名/modified/activeIndex/focusIndex 全程不变；`dragInsertIndex()` 变为 1
- 优先级：P0

### TC-005: 松手一次提交
- 前置条件：TC-004 状态
- 操作步骤：跨线后 up
- 预期结果：`onTabReordered(0, 1)` 恰一次；dragging 复位；动画表已停；from==to（未跨线松手）不回调
- 优先级：P0

### TC-006: 纯点击不重排
- 前置条件：—
- 操作步骤：down → 1px 微动 → up
- 预期结果：不进入拖拽、无回调、无计时器
- 优先级：P1

### TC-007: Esc 取消
- 前置条件：已跨线（insertIndex=1）
- 操作步骤：`onKeyDown(VK_ESCAPE)`
- 预期结果：消费并返回 true；dragging 复位；items 恒未变（无回滚必要）；不回调；动画表已停
- 优先级：P0

### TC-008: 捕获丢失取消（同 Esc 语义）
- 前置条件：已跨线
- 操作步骤：`onCaptureChanged()`
- 预期结果：同 TC-007
- 优先级：P0

### TC-009: 邻居动画收敛
- 前置条件：TC-004 跨线后
- 操作步骤：反复调用 `onTimer(kDragAnimTimerId)` 合成节拍
- 预期结果：邻居当前偏移逐帧向目标收敛，有限帧内精确落位；收敛后续帧无变化；非本 id 的 onTimer 无副作用
- 优先级：P0

### TC-010: 溢出边缘步进滚动 + 跟随
- 前置条件：21+ Tab 溢出
- 操作步骤：拖起 tab0 → move 至右边缘带反复步进 → 回左边缘带
- 预期结果：滚动步进/钳制语义照旧；拖拽期间 items 恒不变；up 后至多一次提交
- 优先级：P1

### TC-011: 拖拽跟随钳制与竖直不变
- 前置条件：拖拽态
- 操作步骤：move 光标至条区极左/极右及条外（捕获坐标）；move 带竖直位移
- 预期结果：被拖 Tab 视觉矩形钳制在 [area.left, area.right-w]；竖直位置不变（仅 x 跟随）
- 优先级：P1

### TC-012: selftest 集成（headless）
- 前置条件：`build-win\qcnote.exe --headless` 各 selftest stage
- 操作步骤：运行 verify-tabs-selftest.ps1
- 预期结果：全部场景通过（TC-005/007/008 按新语义断言 dragInsertIndex/回调/数据不变）
- 优先级：P0

### TC-013: 主题与指标回归
- 前置条件：构建产物就绪
- 操作步骤：verify-theme-selftest.ps1、verify-metrics.ps1、verify-smoke.ps1
- 预期结果：双主题拖拽描边正常；重绘耗时在既有阈值内（200ms）；冒烟通过
- 优先级：P1

## 测试命令

```powershell
# 构建（Release）
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-win
# 单元测试（8 套 Catch2）
ctest --test-dir build-win --output-on-failure
# selftest / e2e
pwsh -NoProfile -File tests\verify-tabs-selftest.ps1
pwsh -NoProfile -File tests\verify-theme-selftest.ps1
pwsh -NoProfile -File tools\verify-smoke.ps1
pwsh -NoProfile -File tools\verify-metrics.ps1 -ExePath build-win\qcnote.exe
```

## 测试场景分类

框架代码（纯 Win32/GDI UI 组件与纯函数单测）+ 通用（selftest 集成）
