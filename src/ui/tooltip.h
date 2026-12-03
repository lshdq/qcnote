// qcnote 手动 TRACK 模式 tooltip（M2-B）：comctl32 tooltip 控件封装。
//
// 与 TabStrip（M1-3）相同的做法抽出的共享实现：悬停延迟由宿主计时（WM_TIMER），
// 到时经 show() 激活 TRACK tooltip；文本/位置随时可更新。WS_EX_NOACTIVATE
// 不夺焦点。toolbar（按钮 tooltip）与 statusbar（路径完整名 tooltip）复用。
//
// 屏幕内定位（需求-路径显示与提示定位优化）：PlaceTooltip 纯函数 + 共享助手
// ShowTrackTooltip 统一「期望原点定位并激活 → 锚点所在显示器工作区 → 激活后
// GetWindowRect 实际尺寸 → PlaceTooltip 钳制/翻转同步重定位」。本组件
// 与 TabStrip / DocListPanel 各自的自建 TRACK tooltip 均接入（决策 A5：保留
// 各自 tooltip 窗口，仅共享定位）；锚点不在任何显示器上（headless/私有桌面）
// 时不钳制，保持离屏原位。
#pragma once

#include <windows.h>
#include <commctrl.h>

#include <string>

namespace ui {

// ---------------------------------------------------------------------------
// TRACK tooltip 屏幕内定位（需求-路径显示与提示定位优化；ManualTooltip /
// TabStrip / DocListPanel 的同构单工具 TRACK 模式共用）
// ---------------------------------------------------------------------------

// 浮层定位纯函数（屏幕坐标，无 HWND 依赖，Catch2 直接单测）：
//   ① 期望原点 = anchor + offset；
//   ② 下方放不下（origin.y + tip.cy > work.bottom）且锚点上方放得下
//     （anchor.y − |offset.y| − tip.cy >= work.top）→ 翻到锚点上方
//     （origin.y = anchor.y − |offset.y| − tip.cy，决策 A4：对齐系统 tooltip
//     「下方不够则上方」惯例，不遮挡光标所在行）；
//   ③ 逐轴钳制到 work 内：x ∈ [work.left, max(work.left, work.right − tip.cx)]，
//     y ∈ [work.top, max(work.top, work.bottom − tip.cy)]（浮层大于工作区时
//     贴左/上缘）；
//   ④ work 退化（right <= left 或 bottom <= top）→ 不钳制，直接返回 ① 的期望
//     原点（② 依赖 work 上下缘，退化时跳过）。
POINT PlaceTooltip(POINT anchor, POINT offset, SIZE tip, const RECT& work);

// 定位并激活（单工具 TRACK 模式共用）：MonitorFromPoint(anchor,
// MONITOR_DEFAULTTONULL) 取锚点所在显示器工作区（取不到 = 锚点不在任何显示器
// 上——headless/私有桌面——则只做「期望原点定位 + 激活」，不钳制，保持离屏
// 原位行为）→ TTM_TRACKPOSITION(期望原点 = anchor + offset) →
// TTM_TRACKACTIVATE(TRUE) → GetWindowRect 取实际窗口尺寸（空矩形/失败则跳过）
// → PlaceTooltip(anchor, offset, 实际尺寸, rcWork) → 与当前原点不同才再发一次
// TTM_TRACKPOSITION 重定位（与首次定位同手段，保持控件内部位置同步）。全程
// 同步，不让出消息循环。返回最终原点（屏幕坐标）。
// （不发 TTM_GETBUBBLESIZE：实测未激活时恒返回 14×6 占位尺寸，不能用于显示
// 前定位；尺寸在激活后经 GetWindowRect 取得。）
// （注意：hide 走系统淡出动画，窗口在约 250ms 后才真正不可见——测试断言
// 隐藏须带泵轮询，不能立即判定。）
POINT ShowTrackTooltip(HWND tooltipWnd, const TOOLINFO& ti, POINT anchor, POINT offset);

class ManualTooltip {
public:
    ManualTooltip() = default;
    ~ManualTooltip();

    ManualTooltip(const ManualTooltip&) = delete;
    ManualTooltip& operator=(const ManualTooltip&) = delete;

    void create(HWND hostWindow);  // hostWindow：tooltip 归属窗口（销毁上下文）
    void destroy();
    bool valid() const { return tooltip_ != nullptr; }

    // 显示/更新 tooltip：anchor 为屏幕坐标锚点（通常为光标位置），offset 为
    // 锚点右下偏移（物理像素，调用方按宿主 DPI 经 Scale 换算，决策 A10）。
    // 定位经 ShowTrackTooltip 钳制到锚点所在显示器工作区内（屏幕内显示）。
    void show(const std::wstring& text, POINT anchor, POINT offset);
    void hide();

    // 测试钩子：tooltip 控件窗口句柄（未创建时 nullptr）。回归钉用：外部据此发
    // TTM_GETTOOLCOUNT 断言工具注册成功、IsWindowVisible 断言真实系统级可见性
    // （内部 tipVisible 类标志无法发现 v5 拒绝注册一类静默失败）
    HWND tooltipWindowForTest() const { return tooltip_; }

    // 按当前主题设置 tip 底色/文字色（E5：系统 tooltip 控件本身无 token 概念，
    // 显式经 TTM_SETTIPBKCOLOR/TTM_SETTIPTEXTCOLOR 接入；边框仍系统绘制）。
    // create() 时与主题切换时（组装层转发）调用；未创建时为空操作
    void applyThemeColors();

private:
    TOOLINFO makeToolInfo() const;

    HWND host_ = nullptr;
    HWND tooltip_ = nullptr;
    std::wstring text_;  // 控件持有指针期间须存活的文本缓冲
};

}  // namespace ui
