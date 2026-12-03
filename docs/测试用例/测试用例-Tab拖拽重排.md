# 测试用例：Tab 拖拽重排

## 测试范围

- `core::DocumentManager::moveDocument`（纯逻辑，单元测试）
- `ui::TabStrip` 拖拽状态机与中点交换纯函数（单元测试 + `--selftest-tabs` 进程内自驱）
- 组装层消息路由与回调接线（selftest 回调断言 + 代码审查）
- 会话顺序持久化（单元测试：moveDocument 后 buildSessionData 顺序）
- 既有功能回归（全量 ctest + verify 脚本）

## 用例列表

### TC-001: moveDocument 基本重排
- 前置条件：DocumentManager 已打开 3 个文档 A/B/C
- 操作步骤：`moveDocument(0, 2)`；另实例 `moveDocument(2, 0)`
- 预期结果：documents() 顺序分别为 B/C/A 与 A/C/B（或对应语义），文档指针与内容不变
- 优先级：P0

### TC-002: moveDocument 边界与 no-op
- 前置条件：DocumentManager 有 3 个文档
- 操作步骤：`from == to`；`from`/`to` 越界（≥3、巨大值）；单文档表；空表
- 预期结果：均为 no-op，不触发 `documentsChanged`
- 优先级：P0

### TC-003: moveDocument 活动文档与事件语义
- 前置条件：3 个文档，激活任一非移动位文档
- 操作步骤：`moveDocument` 移动另一文档，订阅 `documentsChanged`/`activeDocumentChanged` 计数
- 预期结果：活动文档指针不变；`documentsChanged` 恰发一次；`activeDocumentChanged` 不发
- 优先级：P0

### TC-004: 中点交换判定纯函数矩阵
- 前置条件：构造已知几何（TabStripGeometry，含滚动偏移）
- 操作步骤：光标 x 位于被拖 Tab 左邻中点以左/以右、右邻中点以左/以右、首位向左、末位向右、同位
- 预期结果：返回的目标交换下标符合「越过相邻 Tab 中点才交换」语义；首/尾越界方向不交换
- 优先级：P0

### TC-005: selftest 拖拽全链路（提交）
- 前置条件：`--selftest-tabs` 模式 3 个 mock Tab
- 操作步骤：`onLButtonDown`(tab0) → `onMouseMove` 超阈值（断言 `dragging()`）→ `onMouseMove` 越过 tab1 中点（断言预览交换）→ `onLButtonUp`
- 预期结果：`onTabReordered(0, 1)` 回调触发；本地顺序已交换；active/drag 状态复位
- 优先级：P0

### TC-006: 纯点击不触发重排
- 前置条件：同 TC-005
- 操作步骤：`onLButtonDown` → `onMouseMove` 未超阈值 → `onLButtonUp`
- 预期结果：仅激活，`onTabReordered` 不触发
- 优先级：P0

### TC-007: Esc 取消回滚
- 前置条件：拖拽中已发生一次预览交换
- 操作步骤：`onKeyDown(VK_ESCAPE)` → 断言顺序回滚、`dragging()` 为 false、无回调
- 预期结果：Tab 条恢复按下时顺序，数据层无变化
- 优先级：P1

### TC-008: 捕获丢失取消
- 前置条件：拖拽中
- 操作步骤：`onCaptureChanged()`
- 预期结果：同 TC-007 回滚语义
- 优先级：P1

### TC-009: 溢出边缘步进滚动
- 前置条件：mock 21 个 Tab（溢出态）
- 操作步骤：拖拽中 `onMouseMove` 到条区左/右边缘带内
- 预期结果：`scrollOffset` 向对应方向步进且钳制 `[0, maxScroll]`
- 优先级：P1

### TC-010: 会话顺序持久化
- 前置条件：3 个磁盘文档，moveDocument 重排后
- 操作步骤：`SessionManager::buildSessionData`
- 预期结果：documents 条目顺序与重排后一致
- 优先级：P1

### TC-011: 既有交互回归
- 前置条件：全量构建通过
- 操作步骤：`ctest --test-dir build-win --output-on-failure` + 全部 verify-*.ps1 + 冒烟/指标
- 预期结果：全部通过，无回归
- 优先级：P0

### TC-012: 拖动手感人工验收
- 前置条件：可见启动（用户明确要求的肉眼验证场景）
- 操作步骤：真实鼠标拖动多个 Tab、溢出态边缘拖动
- 预期结果：交换跟手、描边可见、无闪烁
- 优先级：P2（人工，归 TC-M 类）

## 测试命令

```powershell
# 构建（详见 .opencode/AGENTS.md）
cmake --build build-win
# 单元测试
ctest --test-dir build-win --output-on-failure
# Tab 条 selftest
pwsh -NoProfile -File tests\verify-tabs-selftest.ps1
# 相关回归
pwsh -NoProfile -File tests\verify-doc-selftest.ps1
pwsh -NoProfile -File tests\verify-session-draft-e2e.ps1
pwsh -NoProfile -File tests\verify-theme-selftest.ps1
pwsh -NoProfile -File tests\verify-instance-shell-e2e.ps1
pwsh -NoProfile -File tools\verify-smoke.ps1
pwsh -NoProfile -File tools\verify-metrics.ps1 -ExePath build-win\qcnote.exe
```

## 测试场景分类

- 框架代码：无
- 业务代码：TC-001~011（C++ 桌面应用功能代码，Catch2 单测 + 进程内 selftest）
- 通用：TC-012（人工验收）
- 文档验证：无
