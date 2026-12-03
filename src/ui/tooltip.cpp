// 手动 TRACK tooltip 实现（对齐 TabStrip 既有行为：TTM_SETMAXTIPWIDTH 限宽换行、
// TTF_TRACK|TTF_ABSOLUTE 手动定位、TTM_UPDATETIPTEXT 热更新）。
// 屏幕内定位：PlaceTooltip 纯函数 + ShowTrackTooltip 共享助手（本组件与
// TabStrip / DocListPanel 自建 TRACK tooltip 共用，决策 A5）。
#include "tooltip.h"

#include <algorithm>

#include "theme.h"

namespace ui {

// ---------------------------------------------------------------------------
// TRACK tooltip 屏幕内定位
// ---------------------------------------------------------------------------

POINT PlaceTooltip(POINT anchor, POINT offset, SIZE tip, const RECT& work) {
    // ① 期望原点 = 锚点 + 偏移
    POINT origin{anchor.x + offset.x, anchor.y + offset.y};
    // ④ work 退化（空矩形）：不钳制，返回期望原点
    if (work.right <= work.left || work.bottom <= work.top) {
        return origin;
    }
    // ② 下方放不下且上方放得下 → 翻到锚点上方（决策 A4）
    const int offsetDown = offset.y < 0 ? -offset.y : offset.y;
    if (origin.y + tip.cy > work.bottom &&
        anchor.y - offsetDown - tip.cy >= work.top) {
        origin.y = anchor.y - offsetDown - tip.cy;
    }
    // ③ 逐轴钳制到工作区内（浮层大于工作区时 max() 保证贴左/上缘）
    origin.x = std::clamp(origin.x, work.left,
                          static_cast<LONG>(std::max<LONG>(work.left, work.right - tip.cx)));
    origin.y = std::clamp(origin.y, work.top,
                          static_cast<LONG>(std::max<LONG>(work.top, work.bottom - tip.cy)));
    return origin;
}

POINT ShowTrackTooltip(HWND tooltipWnd, const TOOLINFO& ti, POINT anchor, POINT offset) {
    // 锚点所在显示器工作区（取不到 = 锚点离屏——headless/私有桌面——则只做
    // 「期望原点定位 + 激活」，不钳制，保持离屏原位行为）
    const HMONITOR monitor = MonitorFromPoint(anchor, MONITOR_DEFAULTTONULL);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const bool hasWork = monitor && GetMonitorInfoW(monitor, &mi);
    // 期望原点（anchor + offset）定位 + 激活。不发 TTM_GETBUBBLESIZE：实测
    // 未激活时恒返回 14×6 占位尺寸，不能用于显示前定位；尺寸在激活后经
    // GetWindowRect 取得（见下）。
    POINT origin{anchor.x + offset.x, anchor.y + offset.y};
    SendMessageW(tooltipWnd, TTM_TRACKPOSITION, 0, MAKELPARAM(origin.x, origin.y));
    SendMessageW(tooltipWnd, TTM_TRACKACTIVATE, TRUE,
                 reinterpret_cast<LPARAM>(const_cast<TOOLINFO*>(&ti)));
    if (hasWork) {
        // 激活后取实际窗口尺寸（空矩形/失败则跳过）→ PlaceTooltip（屏幕内
        // 钳制/上方翻转）→ 与当前原点不同才重定位一次。重定位仍用
        // TTM_TRACKPOSITION（与首次定位同手段，保持控件内部位置同步）。全程
        // 同步 SendMessageW 序列，不让出消息循环。
        // 注意：hide 走系统淡出动画，窗口在约 250ms 后才真正不可见——测试
        // 断言隐藏须带泵轮询，不能立即判定（轮次 3 父流程探针结论）。
        RECT wr{};
        if (GetWindowRect(tooltipWnd, &wr) && wr.right > wr.left && wr.bottom > wr.top) {
            const SIZE real{wr.right - wr.left, wr.bottom - wr.top};
            const POINT placed = PlaceTooltip(anchor, offset, real, mi.rcWork);
            if (placed.x != origin.x || placed.y != origin.y) {
                origin = placed;
                SendMessageW(tooltipWnd, TTM_TRACKPOSITION, 0,
                             MAKELPARAM(origin.x, origin.y));
            }
        }
    }
    return origin;
}

ManualTooltip::~ManualTooltip() {
    destroy();
}

void ManualTooltip::applyThemeColors() {
    if (!tooltip_) return;
    const ThemePalette& pal = CurrentPalette();
    // tip 面板取工具栏表面色（与宿主条带同族的「浮层」语义；浅 #f2f4f8 /
    // 深 #232833），文字 textPrimary；边框为系统 1px 亮边（不可定制，两主题
    // 下均可辨）。
    // 已知限制（DEC-001 伴随）：进程绑定 comctl32 v6（Common-Controls 6.0
    // manifest，tooltip 根因修复的前提）后，视觉样式开启时系统忽略
    // TTM_SETTIPBKCOLOR/TTM_SETTIPTEXTCOLOR（MSDN 确定行为），E5 tooltip
    // 换肤为死路径——深/浅主题下 tooltip 均呈系统标准样式（视觉样式服务保证
    // 对比度，可读性无损）。消息保留：未来回退 v5 或系统放开限制时无需改代码。
    // TabStrip 自建 tooltip（tabs.cpp）同源同限制
    SendMessageW(tooltip_, TTM_SETTIPBKCOLOR,
                 static_cast<WPARAM>(ToColorRef(pal.toolbarBackground)), 0);
    SendMessageW(tooltip_, TTM_SETTIPTEXTCOLOR,
                 static_cast<WPARAM>(ToColorRef(pal.textPrimary)), 0);
}

void ManualTooltip::create(HWND hostWindow) {
    if (tooltip_ || !hostWindow) return;
    host_ = hostWindow;
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                               TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                               CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                               hostWindow, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tooltip_) return;
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, 600);
    TOOLINFO ti = makeToolInfo();
    SendMessageW(tooltip_, TTM_ADDTOOL, 0, reinterpret_cast<LPARAM>(&ti));
    applyThemeColors();  // E5：创建即按当前主题着色
    SetWindowPos(tooltip_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void ManualTooltip::destroy() {
    if (tooltip_) {
        DestroyWindow(tooltip_);
        tooltip_ = nullptr;
    }
    host_ = nullptr;
}

void ManualTooltip::show(const std::wstring& text, POINT anchor, POINT offset) {
    if (!tooltip_ || text.empty()) return;
    text_ = text;
    TOOLINFO ti = makeToolInfo();
    SendMessageW(tooltip_, TTM_UPDATETIPTEXT, 0, reinterpret_cast<LPARAM>(&ti));
    ShowTrackTooltip(tooltip_, ti, anchor, offset);  // 屏幕内钳制 + 定位 + 激活
}

void ManualTooltip::hide() {
    if (!tooltip_) return;
    TOOLINFO ti = makeToolInfo();
    SendMessageW(tooltip_, TTM_TRACKACTIVATE, FALSE, reinterpret_cast<LPARAM>(&ti));
}

TOOLINFO ManualTooltip::makeToolInfo() const {
    TOOLINFO ti{};
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_TRACK | TTF_ABSOLUTE;
    ti.hwnd = host_;
    ti.uId = 1;  // 单工具实例（手动 TRACK 不需要多工具）
    ti.lpszText = text_.empty() ? const_cast<LPWSTR>(L"")
                                : const_cast<LPWSTR>(text_.c_str());
    return ti;
}

}  // namespace ui
