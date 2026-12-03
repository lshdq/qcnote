#include <catch2/catch_test_macros.hpp>

#include <windows.h>
#include <windowsx.h>

#include <iterator>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "Scintilla.h"
#include "editor/scintillaedit.h"
#include "ui/doclist.h"

namespace {
using namespace ui;

struct PrivateDesktop {
    const std::wstring name = L"qcnote-tooltip-test-" + std::to_wstring(GetCurrentProcessId()) +
                              L"-" + std::to_wstring(GetTickCount64());
    HDESK handle = CreateDesktopW(name.c_str(), nullptr, nullptr, 0,
                                  DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_CREATEWINDOW,
                                  nullptr);
    ~PrivateDesktop() { if (handle) CloseDesktop(handle); }
};

// 测试宿主只复现 DocListPanel 的三条父窗路由。编辑器是实际 Scintilla 窗口，
// 它的消息由生产 EditorHost 子类转发给组件；此夹具不替代应用主窗过程。
LRESULT CALLBACK TooltipHostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* panel = reinterpret_cast<DocListPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (panel) {
        switch (msg) {
        case WM_MOUSEMOVE:
            panel->onMouseMove({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        case WM_MOUSELEAVE:
            panel->onMouseLeave();
            return 0;
        case WM_TIMER:
            panel->onTimer(wp);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

struct Host {
    static constexpr wchar_t className[] = L"qcnote-doclist-tooltip-test";
    inline static thread_local Host* route = nullptr;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    ATOM hostClass = 0;
    bool registeredEditor = false;
    HWND root = nullptr;
    core::Document doc{L"new-1"};
    DocListPanel panel;
    editor::EditorHost editors;
    int editorMoves = 0;
    ~Host() {
        route = nullptr;
        editors.onMouseMove = nullptr;
        editors.detach();
        panel.detach();
        if (root) DestroyWindow(root);
        if (hostClass) UnregisterClassW(className, instance);
        if (registeredEditor) Scintilla_ReleaseResources();
    }
};

HWND FindOwnedTooltip(HWND owner) {
    HWND found = nullptr;
    struct Lookup { HWND owner; HWND& found; } lookup{owner, found};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM data) -> BOOL {
        auto& info = *reinterpret_cast<Lookup*>(data);
        wchar_t name[64]{};
        if (GetWindow(candidate, GW_OWNER) == info.owner &&
            GetClassNameW(candidate, name, static_cast<int>(std::size(name))) &&
            std::wstring_view(name) == TOOLTIPS_CLASSW) {
            info.found = candidate;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&lookup));
    return found;
}
} // namespace

TEST_CASE("文档列表 tooltip：编辑器 client/NC 移入收口与陈旧 8 号节拍",
          "[doclist][tooltip]") {
    // 独立桌面从未调用 SwitchDesktop，也不注入真实输入；即使公共控件调整
    // tooltip 位置或置顶，它也不会在用户的输入/显示桌面出现。
    PrivateDesktop desktop;
    REQUIRE(desktop.handle != nullptr);
    std::vector<std::pair<const char*, bool>> checks;
    std::jthread worker([&] {
        auto record = [&](const char* label, bool ok) { checks.emplace_back(label, ok); return ok; };
        if (!record("worker attached to private desktop", SetThreadDesktop(desktop.handle) != FALSE))
            return;
        Host host;
        WNDCLASSW spec{};
        spec.lpfnWndProc = TooltipHostProc;
        spec.hInstance = host.instance;
        spec.lpszClassName = Host::className;
        host.hostClass = RegisterClassW(&spec);
        if (!record("host class registered", host.hostClass != 0)) return;
        host.root = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, Host::className, nullptr,
                                    WS_POPUP, 32, 32, 900, 240, nullptr, nullptr,
                                    host.instance, &host.panel);
        if (!record("host window created", host.root != nullptr)) return;
        host.registeredEditor = Scintilla_RegisterClasses(host.instance) != 0;
        if (!record("Scintilla classes registered", host.registeredEditor)) return;
        host.panel.attach(host.root, nullptr);
        const HWND tooltip = FindOwnedTooltip(host.root);
        if (!record("real comctl32 tooltip tool registered",
                    tooltip && SendMessageW(tooltip, TTM_GETTOOLCOUNT, 0, 0) == 1)) return;
        host.panel.setVisible(true);
        host.panel.layout({0, 40, 900, 120}, 96);
        host.panel.setItems({{L"首行.md", true}, {L"next.json"}, {L"third.log"},
                             {L"overflow.txt"}, {L"final.ini"}});
        host.editors.attach(host.root);
        Host::route = &host;
        host.editors.onMouseMove = []() noexcept {
            ++Host::route->editorMoves;
            Host::route->panel.onMouseLeave();
        };
        host.editors.addDocument(&host.doc);
        HWND sci = host.editors.windowForTest(&host.doc);
        if (!record("real Scintilla HWND", sci != nullptr)) return;
        ShowWindow(host.root, SW_SHOWNOACTIVATE);
        if (!record("host visible only on private desktop", IsWindowVisible(host.root) != FALSE))
            return;

        const auto hover = [&] { SendMessageW(host.root, WM_MOUSEMOVE, 0, MAKELPARAM(20, 54)); };
        const auto leave = [&] { SendMessageW(host.root, WM_MOUSELEAVE, 0, 0); };
        const auto tick = [&] { SendMessageW(host.root, WM_TIMER, kDocListTooltipTimerId, 0); };
        const auto waitForDelay = [&] { Sleep(doclist_metrics::TooltipDelayMs + 40); };
        const auto cleared = [&] {
            return host.panel.hoverIndexForTest() == -1 && !host.panel.tooltipPendingForTest() &&
                   !host.panel.tooltipVisibleForTest();
        };

        hover();
        record("list hover pending", host.panel.hoverIndexForTest() == 0 &&
               host.panel.tooltipPendingForTest() && !host.panel.tooltipVisibleForTest());
        SendMessageW(sci, WM_MOUSEMOVE, 0, MAKELPARAM(12, 12)); // 无父窗 leave
        record("editor client move cancels pending", host.editorMoves == 1 && cleared());
        tick(); // 模拟 KillTimer 后仍入队的旧消息
        record("cancelled 8 stays cleared", cleared());
        hover();
        tick(); // 旧消息不能提前消费刚重设的截止时间
        record("stale 8 cannot consume rehover", host.panel.tooltipPendingForTest() &&
               !host.panel.tooltipVisibleForTest());
        waitForDelay();
        tick();
        record("rehover reaches visible", host.panel.tooltipVisibleForTest() && IsWindowVisible(tooltip) &&
               !host.panel.tooltipPendingForTest());
        SendMessageW(sci, WM_NCMOUSEMOVE, HTVSCROLL, MAKELPARAM(250, 80)); // 无父窗 leave
        record("editor NC move dismisses visible", host.editorMoves == 2 && cleared() &&
               !IsWindowVisible(tooltip));
        tick();
        record("old 8 cannot redisplay", cleared());

        hover();
        leave();
        record("parent leave dismisses pending", cleared());
        hover();
        waitForDelay();
        tick();
        record("second hover displays", host.panel.tooltipVisibleForTest());
        const bool scrolled = host.panel.onMouseWheel(-WHEEL_DELTA);
        record("wheel dismisses visible", scrolled && host.panel.scrollOffsetForTest() > 0 &&
               !host.panel.tooltipPendingForTest() && !host.panel.tooltipVisibleForTest());
        hover();
        record("after scrolling a different row can arm tooltip", host.panel.tooltipPendingForTest());
        host.panel.setVisible(false);
        tick();
        record("panel hide clears pending and stale timer is safe", cleared());
    });
    worker.join();
    REQUIRE_FALSE(checks.empty());
    for (const auto& [label, ok] : checks) {
        INFO(label);
        CHECK(ok);
    }
}
