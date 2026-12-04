// M1 UI 基建单测：主题 token 数学（Scale/BlendOver）、标题栏三段式布局、
// WM_NCHITTEST 核心（按钮/8 向缩放边缘命中，含 DPI 200% 换算正确性——
// 把「静态审查级自查」升级为可回归的代码级验证）。
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <functional>
#include <windows.h>
#include <commctrl.h>  // TTM_GETTEXT/TOOLINFO（tooltip 链路）

#include "ui/dialog.h"
#include "ui/fontdialog.h"
#include "ui/numberingdialog.h"
#include "ui/searchdialog.h"
#include "ui/statusbar.h"
#include "ui/theme.h"
#include "ui/titlebar.h"
#include "ui/toolbar.h"

using namespace ui;

namespace {
// RECT 相等辅助（Win32 RECT 无 operator==）
bool RectEq(RECT const& r, LONG left, LONG top, LONG right, LONG bottom) {
    return r.left == left && r.top == top && r.right == right && r.bottom == bottom;
}
}  // namespace

// ---------------------------------------------------------------------------
// Scale：逻辑像素 → 物理像素
// ---------------------------------------------------------------------------

TEST_CASE("Scale 按窗口 DPI 换算逻辑像素", "[ui]") {
    CHECK(Scale(44, 96) == 44);      // 100%：1:1
    CHECK(Scale(44, 192) == 88);     // 200%：按钮宽 44→88
    CHECK(Scale(40, 192) == 80);     // 200%：按钮高/标题栏高 40→80
    CHECK(Scale(800, 192) == 1600);  // 200%：最小宽度
    CHECK(Scale(500, 192) == 1000);  // 200%：最小高度
    CHECK(Scale(5, 192) == 10);      // 200%：边缘命中宽 5→10
    CHECK(Scale(12, 192) == 24);     // 200%：四角命中宽 12→24
    CHECK(Scale(500, 150) == 781);   // MulDiv 就近舍入：781.25 → 781
}

// ---------------------------------------------------------------------------
// BlendOver：半透明叠加 token 预合成
// ---------------------------------------------------------------------------

TEST_CASE("BlendOver 半透明叠加换算", "[ui]") {
    // hover #16000000（alpha=22）叠浅色标题栏底 #dde2ec：
    //   r = 221*233/255 = 201.93 → 202 (0xCA)
    //   g = 226*233/255 = 206.50 → 207 (0xCF)
    //   b = 236*233/255 = 215.64 → 216 (0xD8)
    CHECK(BlendOver(0xFFDDE2ECu, 0x16000000u) == 0xFFCACFD8u);
    // pressed #26000000（alpha=38）：
    //   r = 221*217/255 = 188.07 → 188 (0xBC)
    //   g = 226*217/255 = 192.32 → 192 (0xC0)
    //   b = 236*217/255 = 200.83 → 201 (0xC9)
    CHECK(BlendOver(0xFFDDE2ECu, 0x26000000u) == 0xFFBCC0C9u);
    // 不透明叠加：直接返回（关闭按钮红底路径）
    CHECK(BlendOver(0xFFDDE2ECu, 0xFFC42B1Cu) == 0xFFC42B1Cu);
    // 全透明：返回底色（补 alpha）
    CHECK(BlendOver(0xFFDDE2ECu, 0x00C42B1Cu) == 0xFFDDE2ECu);
}

// ---------------------------------------------------------------------------
// 深色色板（E5/M6）：值逐条照抄 AppTheme.qml 深色分支 + 主题切换分发
// ---------------------------------------------------------------------------

TEST_CASE("DarkPalette 值照抄 AppTheme.qml 深色分支", "[ui][theme]") {
    const ThemePalette& d = DarkPalette();
    // 表面（DEC-102：状态栏不随标题栏联动，两套独立 token）
    CHECK(d.titleBarBackground == 0xFF171C24u);
    CHECK(d.toolbarBackground == 0xFF232833u);
    CHECK(d.contentBackground == 0xFF262B34u);
    CHECK(d.statusBarBackground == 0xFF1D222Bu);
    CHECK(d.activeTab == d.toolbarBackground);       // 连通式约束
    // 文本
    CHECK(d.textPrimary == 0xFFE8EAF0u);
    CHECK(d.textSecondary == 0xFF9AA3B5u);
    CHECK(d.textDisabled == 0xFF5D6472u);
    // 语义
    CHECK(d.accent == 0xFF6F9BFFu);
    CHECK(d.focus == d.accent);
    CHECK(d.error == 0xFFFF7A68u);
    CHECK(d.hover == 0x22FFFFFFu);
    CHECK(d.pressed == 0x33FFFFFFu);
    CHECK(d.closeHover == 0xFFC42B1Cu);              // 红，两主题同值
    CHECK(d.closePressed == 0xFFA12316u);
    CHECK(d.closeGlyphForeground == 0xFFFFFFFFu);
    CHECK(d.onAccentForeground == 0xFFFFFFFFu);
    // 边框
    CHECK(d.border == 0xFF3A4150u);
    CHECK(d.windowBorder == 0xFF4A5364u);
    CHECK(d.windowBorderInactive == 0xFF333947u);
    CHECK(d.unsavedMark == 0xFFFFB454u);
    // 选区/搜索
    CHECK(d.multiCursor == d.accent);
    CHECK(d.selection == 0x336F9BFFu);
    CHECK(d.multiSelection == 0x336F9BFFu);
    CHECK(d.searchMatch == 0x4DFFB454u);
    CHECK(d.searchMatchBorder == 0xFFFFB454u);
    // 两套色板确实不同（防「深色=浅色占位」回归——M1 曾以浅色占位）
    CHECK(DarkPalette().titleBarBackground != LightPalette().titleBarBackground);
    CHECK(DarkPalette().contentBackground != LightPalette().contentBackground);
    CHECK(DarkPalette().textPrimary != LightPalette().textPrimary);
}

TEST_CASE("SetTheme 切换 CurrentPalette 分发与深色叠加换算", "[ui][theme]") {
    REQUIRE_FALSE(IsDarkTheme());  // 默认浅色（进程初始）
    CHECK(&CurrentPalette() == &LightPalette());

    SetTheme(true);
    CHECK(IsDarkTheme());
    CHECK(&CurrentPalette() == &DarkPalette());
    // 深色 hover #22ffffff（alpha=34，a≈0.1333）叠标题栏底 #171c24：
    //   r = 23*0.8667 + 255*0.1333 = 53.93 → 54 (0x36)
    //   g = 28*0.8667 + 255*0.1333 = 58.27 → 58 (0x3A)
    //   b = 36*0.8667 + 255*0.1333 = 65.20 → 65 (0x41)
    CHECK(BlendOver(0xFF171C24u, 0x22FFFFFFu) == 0xFF363A41u);
    // 深色选区 #336f9bff（alpha=51，a=0.2）叠内容底 #262b34：
    //   r = 38*0.8 + 111*0.2 = 52.6 → 53 (0x35)
    //   g = 43*0.8 + 155*0.2 = 65.4 → 65 (0x41)
    //   b = 52*0.8 + 255*0.2 = 92.6 → 93 (0x5D)
    CHECK(BlendOver(0xFF262B34u, 0x336F9BFFu) == 0xFF35415Du);

    SetTheme(false);  // 恢复浅色（避免影响同进程其他用例）
    CHECK_FALSE(IsDarkTheme());
    CHECK(&CurrentPalette() == &LightPalette());
}

// ---------------------------------------------------------------------------
// 行号区底色 token（需求-行号区底色 / TC-G07）：整块行号区（行号边 + 间隙边）与
// 正文区形成色差，且行号数字（textSecondary，比正文淡一档）在该底色上可读。
// ---------------------------------------------------------------------------

namespace {
// WCAG 相对亮度 / 对比度（0xAARRGGBB 不透明色）
double RelativeLuminance(uint32_t argb) {
    const auto channel = [argb](int shift) {
        const double c = static_cast<double>((argb >> shift) & 0xFFu) / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(16) + 0.7152 * channel(8) + 0.0722 * channel(0);
}
double ContrastRatio(uint32_t a, uint32_t b) {
    const double la = RelativeLuminance(a) + 0.05;
    const double lb = RelativeLuminance(b) + 0.05;
    return (std::max)(la, lb) / (std::min)(la, lb);
}
}  // namespace

TEST_CASE("gutterBackground 行号区底色：两主题取值、与正文色差、行号字可读", "[ui][theme]") {
    const ThemePalette& l = LightPalette();
    const ThemePalette& d = DarkPalette();
    // 用户选定「最淡档」（2026-12-01 预设 1）；此前 #A8B3C4/#4A5364 被用户判定偏重
    CHECK(l.gutterBackground == 0xFFECEFF4u);
    CHECK(d.gutterBackground == 0xFF2B303Au);
    // 纯色填充路径（Scintilla STYLESETBACK / SETMARGINBACKN 均 COLORREF，无 alpha 合成）
    CHECK((l.gutterBackground >> 24) == 0xFFu);
    CHECK((d.gutterBackground >> 24) == 0xFFu);
    // 核心：与正文区底色可辨识（浅 #ECEFF4 vs #FFFFFF ≈ 1.15:1；深 #2B303A vs #262B34 ≈ 1.07:1）
    CHECK(l.gutterBackground != l.contentBackground);
    CHECK(d.gutterBackground != d.contentBackground);
    CHECK(ContrastRatio(l.gutterBackground, l.contentBackground) >= 1.05);
    CHECK(ContrastRatio(d.gutterBackground, d.contentBackground) >= 1.05);
    // 行号数字 textSecondary（比正文淡一档）在行号区底色上可读（浅 ≈ 5.0:1；深 ≈ 5.2:1）
    CHECK(ContrastRatio(l.textSecondary, l.gutterBackground) >= 4.5);
    CHECK(ContrastRatio(d.textSecondary, d.gutterBackground) >= 4.5);
}

// ---------------------------------------------------------------------------
// 选区实底 token（Win32界面体验修复 F3 / TC-003）
// ---------------------------------------------------------------------------

TEST_CASE("selectionBackground 选区实底：两主题取值与失焦淡一档预合成", "[ui][theme]") {
    const ThemePalette& l = LightPalette();
    const ThemePalette& d = DarkPalette();
    // 用户确认值（VS Code 同款）：浅 #ADD6FF、深 #264F78，实底不透明
    CHECK(l.selectionBackground == 0xFFADD6FFu);
    CHECK(d.selectionBackground == 0xFF264F78u);
    CHECK((l.selectionBackground >> 24) == 0xFFu);
    CHECK((d.selectionBackground >> 24) == 0xFFu);
    // 与旧 16% 透明 token（选中后看不见文字的根因）明显区分，防回退
    CHECK(l.selectionBackground != l.selection);
    CHECK(d.selectionBackground != d.selection);

    // 失焦非活动选区：内容底上按 overlay alpha=0x55 预合成「淡一档」——
    // 与 EditorHost::applyThemeColors 喂 SCI_SETELEMENTCOLOUR 的色值同公式。
    // 浅：#ffffff 底叠 #ADD6FF@1/3 → R=228 G=241 B=255；深：#262b34 底叠
    // #264F78@1/3 → R=38 G=55 B=75（BlendOver 为 lround 就近取整）
    const uint32_t lInactive = BlendOver(l.contentBackground,
        0x55000000u | (l.selectionBackground & 0xFFFFFFu));
    const uint32_t dInactive = BlendOver(d.contentBackground,
        0x55000000u | (d.selectionBackground & 0xFFFFFFu));
    CHECK(lInactive == 0xFFE4F1FFu);
    CHECK(dInactive == 0xFF26374Bu);
}

// ---------------------------------------------------------------------------
// 标题栏三段式布局
// ---------------------------------------------------------------------------

TEST_CASE("标题栏布局 100%", "[ui]") {
    const TitleBarLayout L = ComputeTitleBarLayout(1000, 96);
    CHECK(L.captionHeight == 40);
    CHECK(RectEq(L.caption, 0, 0, 1000, 40));
    CHECK(RectEq(L.menuButton, 0, 0, 44, 40));            // 左：菜单按钮
    CHECK(RectEq(L.closeButton, 956, 0, 1000, 40));       // 右起第 1：关闭
    CHECK(RectEq(L.maxRestoreButton, 912, 0, 956, 40));   // 右起第 2：最大化/还原
    CHECK(RectEq(L.minimizeButton, 868, 0, 912, 40));     // 右起第 3：最小化
    CHECK(RectEq(L.tabArea, 48, 0, 860, 40));  // Tab 占位：44+4 左、1000-132-8 右
}

TEST_CASE("标题栏布局 200%（DPI 换算正确性）", "[ui]") {
    const TitleBarLayout L = ComputeTitleBarLayout(2000, 192);
    CHECK(L.captionHeight == 80);
    CHECK(RectEq(L.menuButton, 0, 0, 88, 80));
    CHECK(RectEq(L.closeButton, 1912, 0, 2000, 80));
    CHECK(RectEq(L.maxRestoreButton, 1824, 0, 1912, 80));
    CHECK(RectEq(L.minimizeButton, 1736, 0, 1824, 80));
    CHECK(RectEq(L.tabArea, 96, 0, 1720, 80));  // 88+8 左、2000-264-16 右
}

TEST_CASE("标题栏布局退化窗口宽不产生负尺寸", "[ui]") {
    const TitleBarLayout L = ComputeTitleBarLayout(10, 96);
    CHECK(L.tabArea.left <= L.tabArea.right);  // 收缩为空矩形（左右相等），无负宽
    CHECK(L.closeButton.right == 10);
}

// ---------------------------------------------------------------------------
// WM_NCHITTEST 核心：按钮与 8 向缩放命中
// ---------------------------------------------------------------------------

TEST_CASE("NCHITTEST 命中 100%", "[ui]") {
    const SIZE size{1000, 640};
    // 8 向边缘（edge=5, corner=12）
    CHECK(ComputeCaptionHitTest({2, 30}, size, 96, false) == HTLEFT);
    CHECK(ComputeCaptionHitTest({997, 30}, size, 96, false) == HTRIGHT);
    CHECK(ComputeCaptionHitTest({500, 2}, size, 96, false) == HTTOP);
    CHECK(ComputeCaptionHitTest({500, 637}, size, 96, false) == HTBOTTOM);
    CHECK(ComputeCaptionHitTest({2, 2}, size, 96, false) == HTTOPLEFT);
    CHECK(ComputeCaptionHitTest({997, 2}, size, 96, false) == HTTOPRIGHT);
    CHECK(ComputeCaptionHitTest({2, 637}, size, 96, false) == HTBOTTOMLEFT);
    CHECK(ComputeCaptionHitTest({997, 637}, size, 96, false) == HTBOTTOMRIGHT);
    // 标题栏空白区 → HTCAPTION（拖动/双击最大化由系统接管）
    CHECK(ComputeCaptionHitTest({500, 20}, size, 96, false) == HTCAPTION);
    // Tab 占位区也属 caption（需求：空白区含 Tab 条无 Tab 覆盖处可拖动）
    CHECK(ComputeCaptionHitTest({100, 30}, size, 96, false) == HTCAPTION);
    // 按钮精确命中（不落入 HTCAPTION）
    CHECK(ComputeCaptionHitTest({978, 20}, size, 96, false) == HTCLOSE);
    CHECK(ComputeCaptionHitTest({930, 20}, size, 96, false) == HTMAXBUTTON);
    CHECK(ComputeCaptionHitTest({885, 20}, size, 96, false) == HTMINBUTTON);
    CHECK(ComputeCaptionHitTest({20, 20}, size, 96, false) == HTBORDER);  // 菜单按钮
    // 四角命中优先于按钮（左上角盖住菜单按钮一角，对齐系统惯例）
    CHECK(ComputeCaptionHitTest({10, 10}, size, 96, false) == HTTOPLEFT);
    CHECK(ComputeCaptionHitTest({995, 10}, size, 96, false) == HTTOPRIGHT);  // 盖关闭按钮右上角
    // 标题栏以下 → 客户区
    CHECK(ComputeCaptionHitTest({500, 60}, size, 96, false) == HTCLIENT);
    // 最大化：无 resize 命中，顶部归 HTCAPTION（支持最大化态拖拽还原）；
    // 按钮命中不受影响（菜单/控制按钮在最大化态仍可点击）
    CHECK(ComputeCaptionHitTest({500, 30}, size, 96, true) == HTCAPTION);
    CHECK(ComputeCaptionHitTest({997, 637}, size, 96, true) == HTCLIENT);
    CHECK(ComputeCaptionHitTest({978, 20}, size, 96, true) == HTCLOSE);  // 按钮命中不受影响
}

TEST_CASE("NCHITTEST 命中 200%（DPI 换算正确性）", "[ui]") {
    const SIZE size{2000, 1280};
    // edge=10 / corner=24：命中宽随 DPI 翻倍
    CHECK(ComputeCaptionHitTest({5, 60}, size, 192, false) == HTLEFT);     // 5<10
    CHECK(ComputeCaptionHitTest({1995, 60}, size, 192, false) == HTRIGHT);
    CHECK(ComputeCaptionHitTest({5, 5}, size, 192, false) == HTTOPLEFT);
    CHECK(ComputeCaptionHitTest({1980, 1275}, size, 192, false) == HTBOTTOMRIGHT);
    // 标题栏高 80：y=79 属 caption、y=80 属客户区
    CHECK(ComputeCaptionHitTest({500, 79}, size, 192, false) == HTCAPTION);
    CHECK(ComputeCaptionHitTest({500, 80}, size, 192, false) == HTCLIENT);
    // 按钮按 88px 宽换算
    CHECK(ComputeCaptionHitTest({1960, 40}, size, 192, false) == HTCLOSE);
    CHECK(ComputeCaptionHitTest({1860, 40}, size, 192, false) == HTMAXBUTTON);
    CHECK(ComputeCaptionHitTest({1780, 40}, size, 192, false) == HTMINBUTTON);
    CHECK(ComputeCaptionHitTest({40, 40}, size, 192, false) == HTBORDER);  // menu 0..88
    // 最大化：顶部归 caption（拖拽还原入口）；菜单按钮命中不受影响
    CHECK(ComputeCaptionHitTest({500, 40}, size, 192, true) == HTCAPTION);
    CHECK(ComputeCaptionHitTest({5, 60}, size, 192, true) == HTBORDER);
}

// ---------------------------------------------------------------------------
// CaptionPressSession：窗口控制按钮按下会话纯逻辑（防点击穿透，方案 A）
// 语义：按下只记录（组装层 SetCapture），松开时光标仍在原按钮上才执行——
// TC-001（测试用例-标题栏按钮点击穿透修复.md）
// ---------------------------------------------------------------------------

TEST_CASE("CaptionPressSession 基础：按下记录、命中保持、同按钮松开触发", "[ui][caption]") {
    CaptionPressSession s;
    CHECK_FALSE(s.active());
    CHECK(s.button() == CaptionButton::None);
    CHECK(s.visualButton() == CaptionButton::None);

    s.begin(CaptionButton::Close);
    CHECK(s.active());
    CHECK(s.button() == CaptionButton::Close);
    CHECK(s.visualButton() == CaptionButton::Close);  // 按下即进入按下视觉

    s.update(CaptionButton::Close);                    // 移动仍在原按钮上
    CHECK(s.visualButton() == CaptionButton::Close);

    CHECK(s.complete(CaptionButton::Close) == CaptionButton::Close);  // 同按钮松开 → 触发
    CHECK_FALSE(s.active());                           // 会话结束
    CHECK(s.button() == CaptionButton::None);
    CHECK(s.visualButton() == CaptionButton::None);    // 按下视觉清除
}

TEST_CASE("CaptionPressSession 拖离取消视觉/拖回恢复", "[ui][caption]") {
    CaptionPressSession s;
    s.begin(CaptionButton::Minimize);
    CHECK(s.visualButton() == CaptionButton::Minimize);

    s.update(CaptionButton::None);                     // 拖离到按钮外（标题栏空白）
    CHECK(s.active());                                 // 会话仍在（未松开未取消）
    CHECK(s.visualButton() == CaptionButton::None);    // 按下视觉撤销

    s.update(CaptionButton::MaximizeRestore);          // 拖到相邻按钮上：非原按钮
    CHECK(s.visualButton() == CaptionButton::None);    // 仍无按下视觉

    s.update(CaptionButton::Minimize);                 // 拖回原按钮
    CHECK(s.visualButton() == CaptionButton::Minimize);  // 视觉恢复

    CHECK(s.complete(CaptionButton::Minimize) == CaptionButton::Minimize);  // 拖回原位松开 → 触发
}

TEST_CASE("CaptionPressSession 同按钮校验：松开在其他按钮/按钮外不触发", "[ui][caption]") {
    // 按下关闭、松开在最小化按钮：不触发任何动作
    CaptionPressSession s;
    s.begin(CaptionButton::Close);
    CHECK(s.complete(CaptionButton::Minimize) == CaptionButton::None);
    CHECK_FALSE(s.active());

    // 松开在按钮外（标题栏空白）：不触发
    s.begin(CaptionButton::MaximizeRestore);
    CHECK(s.complete(CaptionButton::None) == CaptionButton::None);
    CHECK_FALSE(s.active());

    // 松开在菜单按钮：同样不触发
    s.begin(CaptionButton::Close);
    CHECK(s.complete(CaptionButton::Menu) == CaptionButton::None);
    CHECK_FALSE(s.active());
}

TEST_CASE("CaptionPressSession 取消路径（捕获被夺）与 None 边界", "[ui][caption]") {
    CaptionPressSession s;
    s.begin(CaptionButton::None);                      // 无目标按钮：不开会话
    CHECK_FALSE(s.active());
    CHECK(s.complete(CaptionButton::Close) == CaptionButton::None);  // 无会话松开 no-op
    s.update(CaptionButton::Close);                    // 无会话移动 no-op
    CHECK_FALSE(s.active());

    s.begin(CaptionButton::Close);
    s.update(CaptionButton::None);                     // 已拖离（视觉已撤销）
    s.cancel();                                        // WM_CAPTURECHANGED：取消不执行
    CHECK_FALSE(s.active());
    CHECK(s.button() == CaptionButton::None);
    CHECK(s.visualButton() == CaptionButton::None);
    CHECK(s.complete(CaptionButton::Close) == CaptionButton::None);  // 取消后松开不再触发
    s.begin(CaptionButton::Minimize);                  // 取消后可重新开始新会话
    CHECK(s.active());
    CHECK(s.button() == CaptionButton::Minimize);
}

TEST_CASE("CaptionPressSession 与命中函数联动：按钮内/外坐标判定", "[ui][caption]") {
    // 1000×640 客户区 96dpi：min=[868,912) max=[912,956) close=[956,1000)×[0,40)
    const TitleBarLayout L = ComputeTitleBarLayout(1000, 96);
    CaptionPressSession s;
    s.begin(CaptionButton::Close);

    s.update(CaptionButtonAt(L, {978, 20}));           // 关闭按钮中心：命中原按钮
    CHECK(s.visualButton() == CaptionButton::Close);
    s.update(CaptionButtonAt(L, {500, 20}));           // 标题栏中部（Tab 区）：按钮外
    CHECK(s.visualButton() == CaptionButton::None);
    s.update(CaptionButtonAt(L, {960, 1}));            // 按钮左上角内：恢复
    CHECK(s.visualButton() == CaptionButton::Close);
    s.update(CaptionButtonAt(L, {934, 20}));           // 相邻最大化按钮中心：非原按钮
    CHECK(s.visualButton() == CaptionButton::None);
    s.update(CaptionButtonAt(L, {995, 39}));           // 按钮右下角内：恢复
    CHECK(s.visualButton() == CaptionButton::Close);

    CHECK(s.complete(CaptionButtonAt(L, {978, 20})) == CaptionButton::Close);
    // 再按下、松开在相邻最大化按钮中心 → 不触发
    s.begin(CaptionButton::Close);
    CHECK(s.complete(CaptionButtonAt(L, {934, 20})) == CaptionButton::None);
}

// ---------------------------------------------------------------------------
// M2-B：状态栏字段文本（纯函数）
// ---------------------------------------------------------------------------

TEST_CASE("状态栏字段文本（有文档）", "[ui][statusbar]") {
    StatusData d;
    d.hasDoc = true;
    d.cursorLine = 3;
    d.cursorColumn = 7;
    d.selectedChars = 0;
    d.totalChars = 123;
    d.encoding = L"UTF-8";
    d.lineEnding = L"LF";
    CHECK(StatusLineColText(d) == L"行 3，列 7");
    CHECK(StatusSelectionText(d).empty());   // 无选区隐藏
    CHECK(StatusCursorCountText(d).empty()); // 单光标隐藏
    CHECK(StatusTotalText(d) == L"共 123 字符");
    CHECK(StatusEncodingText(d) == L"UTF-8");
    CHECK(StatusLineEndingText(d) == L"LF");
    // 代码着色（TC-003/005/011 状态栏层）：语言名显示。字段内容由 main 组装层
    // 注入（有语言 = displayName，纯文本/未命名 = L"纯文本"），纯函数只做
    // hasDoc 门控原样返回
    d.language = L"Python";
    CHECK(StatusLanguageText(d) == L"Python");
    d.language = L"纯文本";
    CHECK(StatusLanguageText(d) == L"纯文本");
    d.language = L"JSON";
    CHECK(StatusLanguageText(d) == L"JSON");
}

TEST_CASE("状态栏字段文本（无文档/边界）", "[ui][statusbar]") {
    StatusData d;  // hasDoc=false
    CHECK(StatusLineColText(d) == L"行 —，列 —");
    CHECK(StatusSelectionText(d).empty());
    CHECK(StatusTotalText(d).empty());
    CHECK(StatusEncodingText(d).empty());
    CHECK(StatusLineEndingText(d).empty());
    // 无文档：语言段隐藏（字段非空也不显示——有文档恒显示语言名的语义
    // 由 main 组装层保证，TC-011 状态栏层）
    StatusData g;
    g.hasDoc = false;
    g.language = L"Python";
    CHECK(StatusLanguageText(g).empty());
    // 有文档但字段为空：同样隐藏（空 = 隐藏约定）
    StatusData h;
    h.hasDoc = true;
    CHECK(StatusLanguageText(h).empty());
    // 有选区/多光标/带 BOM/CRLF
    StatusData e;
    e.hasDoc = true;
    e.cursorLine = 1;
    e.cursorColumn = 1;
    e.selectedChars = 42;
    e.cursorCount = 3;
    e.totalChars = 100;
    e.encoding = L"UTF-8 BOM";
    e.lineEnding = L"CRLF";
    CHECK(StatusSelectionText(e) == L"已选 42 字符");
    CHECK(StatusCursorCountText(e) == L"光标 ×3");
    CHECK(StatusEncodingText(e) == L"UTF-8 BOM");
    CHECK(StatusLineEndingText(e) == L"CRLF");
    // 多光标但无文档：隐藏
    StatusData f;
    f.cursorCount = 2;
    CHECK(StatusCursorCountText(f).empty());
}

// ---------------------------------------------------------------------------
// TC-006（列选修复）：StatusData 全值等值比较——StatusBar::update 等值跳过
// 的判定谓词。defaulted operator== 必须覆盖全部字段：拖拽中每次 mouse move
// 触发一次 update，任一字段漏比较会导致「数据已变但不重绘」（显示陈旧）
// 或「数据未变仍失效」（闪烁修复失效）。
// 说明：update() 跳过行为本身（不置脏/不失效重绘）依赖私有 layoutDirty_ 与
// 宿主窗口 InvalidateRect，无公开观测钩子，纯单测不可直接断言；此处锁定
// 谓词语义，行为层由 search selftest 状态栏数据断言与 verify-theme 像素
// 采样覆盖。
// ---------------------------------------------------------------------------

TEST_CASE("StatusData 等值比较覆盖全部字段（update 等值跳过谓词）", "[ui][statusbar]") {
    StatusData base;
    base.hasDoc = true;
    base.cursorLine = 3;
    base.cursorColumn = 7;
    base.selectedChars = 42;
    base.totalChars = 123;
    base.cursorCount = 2;
    base.encoding = L"UTF-8";
    base.lineEnding = L"LF";
    base.path = L"C:\\a.txt";
    CHECK(base == base);      // 自反
    StatusData same = base;
    CHECK(base == same);      // 全字段相同 → 相等
    // 逐字段扰动必不等（defaulted == 不得遗漏任何字段）
    StatusData d = base;
    d.hasDoc = false;             CHECK(base != d);
    d = base; d.cursorLine = 4;      CHECK(base != d);
    d = base; d.cursorColumn = 1;    CHECK(base != d);
    d = base; d.selectedChars = 0;   CHECK(base != d);
    d = base; d.totalChars = 999;    CHECK(base != d);
    d = base; d.cursorCount = 3;     CHECK(base != d);
    d = base; d.encoding = L"GBK";   CHECK(base != d);
    d = base; d.lineEnding = L"CRLF";CHECK(base != d);
    d = base; d.path = L"D:\\b.txt"; CHECK(base != d);
    d = base; d.language = L"Python"; CHECK(base != d);  // 代码着色 T3：language 字段入等值判定（差分失效依赖）
    // 默认构造的两实例相等（等值跳过在无文档/初始态同样成立）
    CHECK(StatusData{} == StatusData{});
}

// ---------------------------------------------------------------------------
// R2-A：段级差分失效纯函数（StatusDiffInvalidRects）——用户真机复验闪烁仍在
// 的根因是 update() 任何数据变化都整条失效+整条重绘；改为只失效变化段的
// 旧∪新并集。此处直接构造布局段向量锁定差分语义（无 HWND 依赖）。
// ---------------------------------------------------------------------------

namespace {
// 段向量便捷构造：7 段对齐 SegId，全部相同可见段（差分基准形态）
std::vector<StatusSegment> MakeSegments() {
    std::vector<StatusSegment> segs(static_cast<size_t>(7));
    for (size_t i = 0; i < segs.size(); ++i) {
        segs[i] = {L"seg" + std::to_wstring(i),
                   {static_cast<LONG>(10 + i * 100), 500,
                    static_cast<LONG>(90 + i * 100), 528},
                   true};
    }
    return segs;
}
bool ContainsRect(const std::vector<RECT>& rects, LONG l, LONG t, LONG r, LONG b) {
    for (const RECT& x : rects) {
        if (RectEq(x, l, t, r, b)) return true;
    }
    return false;
}
}  // namespace

TEST_CASE("StatusDiffInvalidRects：仅列数文本变化 → 恰该段一个矩形", "[ui][statusbar]") {
    std::vector<StatusSegment> oldSegs = MakeSegments();
    std::vector<StatusSegment> newSegs = oldSegs;
    // 纯文本变化（数字 1→12 恰好等宽）：bounds 不变，仅 LineCol(下标 0) 文本变
    oldSegs[0].text = L"行 1，列 1";
    newSegs[0].text = L"行 1，列 12";
    const std::vector<RECT> rects = StatusDiffInvalidRects(oldSegs, newSegs);
    REQUIRE(rects.size() == 1);
    CHECK(RectEq(rects[0], 10, 500, 90, 528));  // 旧∪新（同 bounds）= 该段本身
}

TEST_CASE("StatusDiffInvalidRects：宽度变化位移后续段 → 位移段矩形也在集合",
          "[ui][statusbar]") {
    std::vector<StatusSegment> oldSegs = MakeSegments();
    std::vector<StatusSegment> newSegs = oldSegs;
    // 列数变长 20px：LineCol 段变宽，其后 Total 段（下标 3）整体右移 20px
    oldSegs[0].text = L"行 1，列 1";
    oldSegs[0].bounds = {10, 500, 90, 528};
    newSegs[0].text = L"行 1，列 12";
    newSegs[0].bounds = {10, 500, 110, 528};
    oldSegs[3].bounds = {106, 500, 186, 528};  // Total 旧位
    newSegs[3].bounds = {126, 500, 206, 528};  // Total 新位（右移 20）
    const std::vector<RECT> rects = StatusDiffInvalidRects(oldSegs, newSegs);
    REQUIRE(rects.size() == 2);
    CHECK(ContainsRect(rects, 10, 500, 110, 528));   // LineCol 旧[10,90]∪新[10,110]
    CHECK(ContainsRect(rects, 106, 500, 206, 528));  // Total 旧[106,186]∪新[126,206]
}

TEST_CASE("StatusDiffInvalidRects：数据完全相同 → 空集合（零失效）", "[ui][statusbar]") {
    const std::vector<StatusSegment> segs = MakeSegments();
    CHECK(StatusDiffInvalidRects(segs, segs).empty());
    // 与 update() 等值跳过组合：同数据二次 update 先被 !layoutDirty_&&data_==data
    // 拦截；即便到达差分（布局脏等场景）也是空集 → 不产生任何失效
    CHECK(StatusDiffInvalidRects({}, {}).empty());  // 空向量（未附着/首次前）
    // 双侧均不可见、仅 text 变化 → 不产生任何矩形（不可见段无需重绘）
    std::vector<StatusSegment> oHidden = MakeSegments(), nHidden = oHidden;
    oHidden[2] = {L"old", {}, false};
    nHidden[2] = {L"new", {}, false};
    CHECK(StatusDiffInvalidRects(oHidden, nHidden).empty());
}

TEST_CASE("StatusDiffInvalidRects：旧不可见→新可见（选区从无到有）→ 新 bounds 在集合",
          "[ui][statusbar]") {
    std::vector<StatusSegment> oldSegs = MakeSegments();
    std::vector<StatusSegment> newSegs = oldSegs;
    oldSegs[1] = {};  // Selection 段旧不可见（默认构造）
    newSegs[1] = {L"已选 3 字符", {106, 500, 190, 528}, true};
    const std::vector<RECT> rects = StatusDiffInvalidRects(oldSegs, newSegs);
    REQUIRE(rects.size() == 1);
    CHECK(RectEq(rects[0], 106, 500, 190, 528));  // 旧无矩形 → 仅新 bounds
    // 反向（选区清除）：新不可见 → 仅旧 bounds（重画清掉旧字）
    std::vector<RECT> back = StatusDiffInvalidRects(newSegs, oldSegs);
    REQUIRE(back.size() == 1);
    CHECK(RectEq(back[0], 106, 500, 190, 528));
}

TEST_CASE("StatusDiffInvalidRects：旧段全空（首次 update）→ 全部新可见段各自失效",
          "[ui][statusbar]") {
    const std::vector<StatusSegment> newSegs = MakeSegments();
    const std::vector<RECT> rects = StatusDiffInvalidRects({}, newSegs);
    REQUIRE(rects.size() == newSegs.size());
    for (size_t i = 0; i < newSegs.size(); ++i) {
        CHECK(ContainsRect(rects, newSegs[i].bounds.left, newSegs[i].bounds.top,
                           newSegs[i].bounds.right, newSegs[i].bounds.bottom));
    }
}

TEST_CASE("StatusDiffInvalidRects：长度不齐（新旧段数不同）→ 越界下标按不可见空段",
          "[ui][statusbar]") {
    // 扩张：旧 3 段 vs 新 5 段——下标 3/4 旧侧越界按不可见 → 仅新 bounds
    std::vector<StatusSegment> grown = MakeSegments();
    grown.resize(5);
    std::vector<StatusSegment> shrunk = grown;
    shrunk.resize(3);
    const std::vector<RECT> rects = StatusDiffInvalidRects(shrunk, grown);
    REQUIRE(rects.size() == 2);                       // 前 3 段相同不失效
    CHECK(RectEq(rects[0], 310, 500, 390, 528));      // 段 3 仅新 bounds
    CHECK(RectEq(rects[1], 410, 500, 490, 528));      // 段 4 仅新 bounds
    // 收缩：旧 5 段 vs 新 3 段——下标 3/4 新侧越界按不可见 → 仅旧 bounds
    const std::vector<RECT> back = StatusDiffInvalidRects(grown, shrunk);
    REQUIRE(back.size() == 2);
    CHECK(RectEq(back[0], 310, 500, 390, 528));       // 段 3 仅旧 bounds（清残影）
    CHECK(RectEq(back[1], 410, 500, 490, 528));       // 段 4 仅旧 bounds
}

TEST_CASE("StatusDiffInvalidRects：负坐标与交错新旧 → 逐边 min/max 并集",
          "[ui][statusbar]") {
    std::vector<StatusSegment> oldSegs = MakeSegments();
    std::vector<StatusSegment> newSegs = oldSegs;
    // 段 0：旧含负坐标且新旧交错（旧{-20,-5,30,10} 新{10,0,50,20}）——
    // 并集须逐边 min/max = {-20,-5,50,20}（负值防御，如 DPI 变换中间态）
    oldSegs[0].text = L"a";
    oldSegs[0].bounds = {-20, -5, 30, 10};
    newSegs[0].text = L"b";
    newSegs[0].bounds = {10, 0, 50, 20};
    // 段 1：完全分离两块（旧左新右，中间隔 gap）——并集为横跨 gap 的单一
    // 矩形（并集语义，非两个独立矩形；gap 区域一并重画无损正确性）
    oldSegs[1].text = L"c";
    oldSegs[1].bounds = {0, 500, 40, 528};
    newSegs[1].text = L"d";
    newSegs[1].bounds = {100, 500, 160, 528};
    const std::vector<RECT> rects = StatusDiffInvalidRects(oldSegs, newSegs);
    REQUIRE(rects.size() == 2);
    CHECK(RectEq(rects[0], -20, -5, 50, 20));         // 交错并集
    CHECK(RectEq(rects[1], 0, 500, 160, 528));        // 分离并集横跨 gap
}

// ---------------------------------------------------------------------------
// 路径头部省略纯函数（TC-04，需求-路径显示与提示定位优化）：假测量
// measure = 7×字符数（宽随长度线性、可手算）；真实 GDI 测量用例随后
// ---------------------------------------------------------------------------

TEST_CASE("StatusElidePathHead：头部省略纯函数（假测量）", "[ui][statusbar]") {
    const auto measure = [](const std::wstring& s) {
        return 7 * static_cast<int>(s.size());
    };
    // D:\dir1\dir2\dir3\file.txt = 26 字符 = 182px
    const std::wstring path = L"D:\\dir1\\dir2\\dir3\\file.txt";
    REQUIRE(measure(path) == 182);
    // 放得下：原样返回
    CHECK(StatusElidePathHead(path, 182, measure) == path);
    // 依次省略前面的目录，后缀以分隔符开头（不显示半个目录名，决策 A2）
    CHECK(StatusElidePathHead(path, 160, measure) == L"...\\dir2\\dir3\\file.txt");
    CHECK(StatusElidePathHead(path, 150, measure) == L"...\\dir3\\file.txt");
    CHECK(StatusElidePathHead(path, 100, measure) == L"...\\file.txt");
    // 无候选放得下：保留 "...\<完整文件名>"（可超宽，绘制端 DT_END_ELLIPSIS
    // 安全网截断）——文件名完整保留
    CHECK(StatusElidePathHead(path, 80, measure) == L"...\\file.txt");
    CHECK(StatusElidePathHead(path, 21, measure) == L"...\\file.txt");
    // 省略号 "..." 本身放不下（3×7=21 > 20）：空串
    CHECK(StatusElidePathHead(path, 20, measure).empty());
    // maxWidth <= 0：空串
    CHECK(StatusElidePathHead(path, 0, measure).empty());
    CHECK(StatusElidePathHead(path, -5, measure).empty());
    // 空路径：空串
    CHECK(StatusElidePathHead(L"", 100, measure).empty());
    // 无分隔符路径：放不下也原样返回（无从省略目录）
    CHECK(StatusElidePathHead(L"file.txt", 20, measure) == L"file.txt");
    // 性质断言：maxWidth 0..200 枚举——结果 == 原路径 / 空 / "..." 前缀 +
    // 分隔符开头 + 完整文件名结尾
    for (int w = 0; w <= 200; ++w) {
        const std::wstring r = StatusElidePathHead(path, w, measure);
        if (r == path || r.empty()) continue;
        CAPTURE(w, r);
        REQUIRE(r.size() > 3);
        CHECK(r.compare(0, 3, L"...") == 0);
        CHECK(r[3] == L'\\');
        REQUIRE(r.size() >= 3 + 9);
        CHECK(r.compare(r.size() - 8, 8, L"file.txt") == 0);  // 完整文件名结尾
        // 后缀以分隔符开头：不出现半个目录名（第一个分隔符之后不接字母数字目录残段）
    }
}

// ---------------------------------------------------------------------------
// 路径头部省略：真实 GDI 测量（TC-05）——与状态栏同字体（Segoe UI，-12px，
// CreateFontW 参数同 StatusBar::ensureFont）+ 屏幕 DC。
// 字体锚定 96 DPI 为本用例协议约定：测量与断言在同一字体下自洽（纯函数不依赖
// 宿主 DPI），不随运行机器 DPI 变化。
// ---------------------------------------------------------------------------

TEST_CASE("StatusElidePathHead：真实 GDI 测量", "[ui][statusbar]") {
    HFONT font = CreateFontW(-Scale(statusbar_metrics::FontPixelSize, 96), 0, 0, 0,
                             FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    REQUIRE(font != nullptr);
    HDC dc = GetDC(nullptr);
    REQUIRE(dc != nullptr);
    const HGDIOBJ old = SelectObject(dc, font);
    const auto measure = [&](const std::wstring& s) -> int {
        SIZE sz{};
        if (!GetTextExtentPoint32W(dc, s.c_str(), static_cast<int>(s.size()), &sz)) {
            return 0;
        }
        return static_cast<int>(sz.cx);
    };
    const std::wstring path = L"D:\\works\\qc\\qcnote\\src\\ui\\statusbar.cpp";
    for (int w : {60, 80, 100, 140, 200, 300, 480}) {
        const std::wstring r = StatusElidePathHead(path, w, measure);
        CAPTURE(w, r);
        const int rw = measure(r);
        bool endsWithFile = r.size() >= 13 &&
                            r.compare(r.size() - 13, 13, L"statusbar.cpp") == 0;
        CHECK(endsWithFile);
        // 结果宽 <= 上限，或为 "...\<完整文件名>" 兜底（可超宽，安全网截断）
        if (rw > w) {
            CHECK(r == L"...\\statusbar.cpp");
        } else {
            CHECK(rw <= w);
            // 最大后缀性质（TC-05 补测，独立测试轮）：放得下的省略结果再保留
            // 一个前导目录必须超宽——「优先省略前面、保留尽可能多的尾部目录」
            // 在真实 GDI 测量（非线性字宽）下的显式验证（假测量侧由固定值
            // 断言覆盖；此处防回退为最短后缀或任意字符截断的改坏不被发现）
            if (r != path) {
                REQUIRE(r.size() > 3);
                REQUIRE(r.compare(0, 3, L"...") == 0);
                const std::wstring suffix = r.substr(3);
                REQUIRE(path.size() >= suffix.size());
                const size_t s0 = path.size() - suffix.size();
                REQUIRE(path.substr(s0) == suffix);
                size_t sPrev = std::wstring::npos;
                for (size_t i = 1; i < s0; ++i) {
                    if (path[i] == L'\\') sPrev = i;  // < s0 的最大分隔符位置
                }
                if (sPrev != std::wstring::npos) {
                    CAPTURE(w, sPrev);
                    CHECK(measure(L"..." + path.substr(sPrev)) > w);
                }
            }
        }
    }
    // 充足宽度：原样返回
    CHECK(StatusElidePathHead(path, 2000, measure) == path);
    // 结果恒以完整文件名结尾
    for (int w : {60, 100, 200, 480}) {
        const std::wstring r = StatusElidePathHead(path, w, measure);
        REQUIRE(r.size() >= 13);
        CHECK(r.compare(r.size() - 13, 13, L"statusbar.cpp") == 0);
    }
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    DeleteObject(font);
}

// ---------------------------------------------------------------------------
// M2-B：对话框高度计算（纯函数；随 DPI 换算、行数下限 1）
// ---------------------------------------------------------------------------

TEST_CASE("ComputeDialogHeight 随行数与 DPI 单调增长", "[ui][dialog]") {
    const UINT dpi = 96;
    const int h1 = ComputeDialogHeight(1, dpi);
    const int h3 = ComputeDialogHeight(3, dpi);
    CHECK(h1 > 0);
    CHECK(h3 > h1);
    CHECK(h3 - h1 == 2 * Scale(dialog_metrics::MessagePixelSize + 8, dpi));  // 每行增量
    // 200% DPI：缩放部分 ×2（边框 2 物理像素不随 DPI——同菜单 1px 边框惯例）
    CHECK(ComputeDialogHeight(1, 192) == 2 * h1 - 2);
    // 行数下限 1（0/负数防御）
    CHECK(ComputeDialogHeight(0, dpi) == h1);
    CHECK(ComputeDialogHeight(-5, dpi) == h1);
}

// ---------------------------------------------------------------------------
// M3-B：查找对话框状态行文本（BuildSearchStatusText 纯函数；优先级与旧
// SearchDialog.qml 状态 Label 一致：错误 → 已替换 N 处 → 无匹配 → >10000 →
// 第 N 个 / 共 M 个 → 共 M 个）
// ---------------------------------------------------------------------------

TEST_CASE("BuildSearchStatusText 计数与无匹配", "[ui][search]") {
    SearchDialogState st;
    st.matchCount = 5;
    st.currentIndex = 0;
    CHECK(BuildSearchStatusText(st, -1) == L"第 1 个 / 共 5 个");
    st.currentIndex = 4;
    CHECK(BuildSearchStatusText(st, -1) == L"第 5 个 / 共 5 个");
    st.currentIndex = -1;
    CHECK(BuildSearchStatusText(st, -1) == L"共 5 个");  // 有匹配无当前
    st.matchCount = 0;
    CHECK(BuildSearchStatusText(st, -1) == L"无匹配");
}

TEST_CASE("BuildSearchStatusText 溢出与已替换与错误优先级", "[ui][search]") {
    SearchDialogState st;
    st.matchCount = 10000;
    st.currentIndex = 0;
    st.overflowed = true;
    CHECK(BuildSearchStatusText(st, -1) == L">10000");   // 溢出优先于计数
    CHECK(BuildSearchStatusText(st, 7) == L"已替换 7 处");  // 已替换优先于溢出
    st.errorMessage = L"无效的正则表达式";
    CHECK(BuildSearchStatusText(st, 7) == L"无效的正则表达式");  // 错误最优先
    CHECK(BuildSearchStatusText(st, -1) == L"无效的正则表达式");
}

// ---------------------------------------------------------------------------
// F2/F5：工具栏 4 按钮（新建/打开/保存/自动换行）
// 几何/命中用未 attach 的 Toolbar（hwnd_ 空 → DPI 兜底 96，断言值确定）；
// 交互（点击/tooltip/绘制）经真实弹出窗口宿主驱动（test_ui 链接 user32）。
// 防扰：宿主离屏、不可见（无 WS_VISIBLE）、WS_EX_NOACTIVATE 不抢焦点。
// ---------------------------------------------------------------------------

namespace {

struct ToolbarHost {
    HWND hwnd = nullptr;
    ToolbarHost() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"qcnote_test_toolbar_host";
        RegisterClassW(&wc);  // 重复注册（ERROR_CLASS_ALREADY_EXISTS）可忽略
        hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName,
                               L"", WS_POPUP, -2000, -2000, 600, 400, nullptr,
                               nullptr, wc.hInstance, nullptr);
    }
    ~ToolbarHost() {
        if (hwnd) DestroyWindow(hwnd);
    }
    ToolbarHost(const ToolbarHost&) = delete;
    ToolbarHost& operator=(const ToolbarHost&) = delete;
};

POINT centerOf(const RECT& r) {
    return {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
}

// hide 走系统淡出动画（约 250ms 后窗口才真正不可见，父流程探针结论）：
// 泵消息轮询直到窗口不可见（上限 500ms），返回是否最终不可见。测试断言隐藏
// 不能在 hide() 后立即判定，须带泵轮询。（独立测试轮自 TC-11 前的局部
// namespace 上移：既有工具栏 tooltip 用例的隐藏断言同样需要，加固时序竞态）
bool PumpUntilHidden(HWND tip) {
    const ULONGLONG deadline = GetTickCount64() + 500;
    while (IsWindowVisible(tip) != FALSE && GetTickCount64() < deadline) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
    return IsWindowVisible(tip) == FALSE;
}
}  // namespace

// ---------------------------------------------------------------------------
// R3-A：StatusBar::update 行为级——差分矩形同步直绘的像素级验证。
//
// 宿主选型依据（探针实证，Win11/DWM）：完全离屏的可见窗口中，WM_PAINT
//（BeginPaint）路径绘制可落地且可读回（theme selftest 的 PrintWindow 采样
// 即此路径），但 GetDC 直写（BitBlt）被 GDI 按「可见区域为空」整批裁剪
// 丢弃、永不落地——本用例要观测的恰是 update() 的 GetDC 直绘，离屏窗口
// 物理不可行。故宿主为「在屏 + 近零感知」分层窗口（PixelHost）：
// WS_EX_LAYERED alpha=1（0.4% 不透明度叠加，视觉阈下：8bit 通道叠加量
// 1/255，低于大面积均匀场 ~1-2% 的人类对比阈）+ WS_EX_TRANSPARENT 点击
// 穿透（零输入干扰）+ WS_EX_TOOLWINDOW（无任务栏项）+ SW_SHOWNOACTIVATE
//（不抢焦点）+ TOPMOST（不被遮挡——遮挡同样导致写入被裁剪）→ 满足
// 「零可见元素、零输入干扰、零前台抢占」防扰铁律。
//
// 断言体系（标记色存活法，比朴素双快照更强；布局为需求-状态栏路径居左
// 布局：路径居左、行/列等全部居右——变化区在右组，不变区在左侧路径区）：
//   1) update(B)（列号 1→12：右组最左段 LineCol 变宽，右锚布置下右组其余
//      段位置不动）后：
//      - 右组变化区（行/列段差分矩形所在）标记色被新内容覆写（直绘落地
//        的证明）且与 A 态快照存在像素差异（新内容确实不同）；
//      - 左侧路径区（路径段 + 组间空档 + 左边距）标记色逐像素存活 → 直绘
//        写且只写差分矩形（整条重绘回归即红：路径区标记色会被同内容重写
//        抹掉）；
//      - 状态栏最底行（窗口底缘 1px 边界线位置）标记色全宽存活 →
//        R3-A 底缘钳制（bar.bottom-1）的直证（去钳制回归即红）；
//      - GetUpdateRect==0：无失效排队（直绘特征）。
//   2) 等值二次 update(B) 后整条快照逐字节一致（标记色与右组内容均原样
//      → 等值跳过零绘制）。
//
// 可失败性论证（回退为失效路径即红）：失效路径下无直绘，本宿主为纯
// DefWindowProc 窗口、测试无消息循环，WM_PAINT 永不派发 → 右组变化区标记
// 色存活不被覆写 → 断言「右组变化区标记色被覆写」红；同时失效区非空 →
// GetUpdateRect 断言红。整条失效（invalidateBar）与整条直绘重刷同理
// 分别经 ③ / 左侧路径区存活断言变红。
// ---------------------------------------------------------------------------

namespace {

// R3-B 近零感知像素宿主（选型依据见上断言体系注释块）
struct PixelHost {
    HWND hwnd = nullptr;
    PixelHost() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"qcnote_test_statusbar_pixel_host";
        RegisterClassW(&wc);  // 重复注册（ERROR_CLASS_ALREADY_EXISTS）可忽略
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);  // 主屏工作区左上角
        hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                                   WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                               wc.lpszClassName, L"", WS_POPUP, wa.left + 8, wa.top + 8,
                               600, 400, nullptr, nullptr, wc.hInstance, nullptr);
        SetLayeredWindowAttributes(hwnd, 0, 1, LWA_ALPHA);  // 1/255 ≈ 0.4% 不透明
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    ~PixelHost() {
        if (hwnd) {
            ShowWindow(hwnd, SW_HIDE);
            DestroyWindow(hwnd);
        }
    }
    PixelHost(const PixelHost&) = delete;
    PixelHost& operator=(const PixelHost&) = delete;
};

}  // namespace

TEST_CASE("StatusBar::update 行为级：差分直绘像素断言与等值零绘制", "[ui][statusbar]") {
    PixelHost host;
    StatusBar sb;
    sb.attach(host.hwnd);
    StatusData a;
    a.hasDoc = true;
    a.cursorLine = 1;
    a.cursorColumn = 1;  // 一位数列号
    a.totalChars = 123;
    a.encoding = L"UTF-8";
    a.lineEnding = L"CRLF";
    a.path = L"C:\\very\\long\\dir\\structure\\some\\user\\documents\\note.txt";
    StatusData a2 = a;
    a2.cursorColumn = 2;  // 首帧竞态重试时强制差分重绘用

    Sleep(150);  // DWM 分层面建立留裕量（对齐 theme selftest 首帧竞态防御）
    sb.update(a);  // 首次：全段不可见→可见，直绘各段 bounds

    RECT client{};
    GetClientRect(host.hwnd, &client);
    const RECT bar = sb.rect(client);
    const int barW = static_cast<int>(bar.right - bar.left);
    const int barH = static_cast<int>(bar.bottom - bar.top);
    REQUIRE(barW > 0);
    REQUIRE(barH > 1);

    // 条带像素快照：GetDC + 兼容位图 BitBlt SRCCOPY + GetDIBits 读回
    //（32bpp top-down，DWORD 序 0x00RRGGBB；分层 alpha 不参与——读到的是
    // 合成前表面全色值，探针已证）。防御性 REQUIRE：GDI 基础设施缺失即终止
    struct Snap {
        std::vector<DWORD> px;  // 行优先，px[row * w + col]
        int w = 0, h = 0;
    };
    const auto snap = [&]() {
        Snap s;
        s.w = barW;
        s.h = barH;
        HDC dc = GetDC(host.hwnd);
        REQUIRE(dc != nullptr);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, s.w, s.h);
        REQUIRE(mem != nullptr);
        REQUIRE(bmp != nullptr);
        const HGDIOBJ old = SelectObject(mem, bmp);
        BitBlt(mem, 0, 0, s.w, s.h, dc, bar.left, bar.top, SRCCOPY);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = s.w;
        bi.bmiHeader.biHeight = -s.h;  // 负高 = top-down，首行即条带顶行
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        s.px.resize(static_cast<size_t>(s.w) * static_cast<size_t>(s.h));
        REQUIRE(GetDIBits(mem, bmp, 0, s.h, s.px.data(), &bi, DIB_RGB_COLORS) == s.h);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        ReleaseDC(host.hwnd, dc);
        return s;
    };
    // 条带内相对坐标 [l,t,r,b) 的像素差计数
    const auto diffCount = [](const Snap& x, const Snap& y, int l, int t, int r, int b) {
        int n = 0;
        for (int row = t; row < b; ++row) {
            for (int col = l; col < r; ++col) {
                if (x.px[static_cast<size_t>(row) * x.w + col] !=
                    y.px[static_cast<size_t>(row) * y.w + col]) {
                    ++n;
                }
            }
        }
        return n;
    };

    // 首帧就绪金丝雀（带界重试，重试以 a↔a2 差分强制重绘——等值 update
    // 会被跳过不重画）：路径段 bounds 顶行应为状态栏顶部分隔线颜色
    //（pal.border）。表面未就绪/直绘未落地时此处先红，避免后续误判。
    // 字节序注意：快照 DWORD 为 GetDIBits 序 0x00RRGGBB，COLORREF 为
    // 0x00BBGGRR，须换序比较（对齐 main.cpp CaptureClientPixel 的转换）
    const ThemePalette& pal = CurrentPalette();
    const COLORREF borderCref = ToColorRef(pal.border);
    const DWORD borderColor = ((borderCref & 0xFFu) << 16) | (borderCref & 0xFF00u) |
                              ((borderCref >> 16) & 0xFFu);
    {
        bool ready = false;
        for (int attempt = 0; attempt < 20 && !ready; ++attempt) {
            GdiFlush();
            const Snap s = snap();
            const RECT pathB = sb.pathRect(client);
            REQUIRE(!IsRectEmpty(&pathB));
            const int sepRowX = static_cast<int>(pathB.left) - static_cast<int>(bar.left) + 2;
            ready = s.px[static_cast<size_t>(sepRowX)] == borderColor;
            if (!ready) {
                sb.update(attempt % 2 == 0 ? a2 : a);
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    DispatchMessageW(&m);
                }
                Sleep(10);
            }
        }
        REQUIRE(ready);
    }

    // ShowWindow 产生的初始失效区与直绘无关，清空后进入干净观测态
    REQUIRE(ValidateRect(host.hwnd, nullptr));
    sb.update(a);  // 归一化到 A 态（就绪重试可能停在 a2）
    GdiFlush();
    const Snap s1 = snap();  // A 态（列 1）

    // 标记色涂抹整条（洋红：两主题任何 token/文字抗锯齿色都不可能合成；
    // 且 RR/BB 对称，COLORREF 与快照序数值相同，免换序）
    const DWORD kMarker = 0x00FF00FF;  // RGB(255,0,255)
    {
        HDC dc = GetDC(host.hwnd);
        HBRUSH brush = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(dc, &bar, brush);
        DeleteObject(brush);
        ReleaseDC(host.hwnd, dc);
        GdiFlush();
    }
    const Snap sMark = snap();
    // 涂抹落地金丝雀：整条全为标记色（写入被裁剪/表面丢失时此处先红）
    {
        int nonMarker = 0;
        for (DWORD p : sMark.px) {
            if (p != kMarker) ++nonMarker;
        }
        REQUIRE(nonMarker == 0);
    }

    // —— 1) update(B)：列号 1→12 → 右组最左段 LineCol 变宽（右锚组其余段不动）——
    StatusData b = a;
    b.cursorColumn = 12;
    sb.update(b);
    GdiFlush();
    // 直绘特征：无失效排队（回退失效路径时此处非 0 → 红）
    CHECK(GetUpdateRect(host.hwnd, nullptr, FALSE) == 0);
    const Snap s2 = snap();

    // 组间分界 = 路径段右缘（路径为左组唯一成员，其左侧全部属于「不变区」；
    // 经组件公开测试钩子取得，不依赖布局常量推算）
    const int leftRegionRight = static_cast<int>(sb.pathRect(client).right) -
                                static_cast<int>(bar.left);
    // ① 直绘落地：右组变化区（LineCol 差分矩形所在，最底行除外）标记色
    //    被新内容覆写（回退失效路径 → 无人覆写 → 红）
    CHECK(diffCount(sMark, s2, leftRegionRight, 0, barW, barH - 1) > 0);
    // ② 新内容确实不同：右组变化区与 A 态快照存在像素差异（新列号多一位
    //    数字、行/列段左缘左移，旧文字像素 ↔ 底色必然互变）
    CHECK(diffCount(s1, s2, leftRegionRight, 0, barW, barH - 1) > 0);
    // ③ 写且只写差分矩形：左侧路径区（路径段 + 组间空档 + 左边距）标记色
    //    逐像素存活（整条直绘重刷回归 → 同内容重写抹掉标记 → 红；行/列段
    //    变宽只向左扩、与路径段之间仍有 ≥ GroupGap 空白，差分矩形不落入
    //    本区——TC-B07 行为级反转：仅右侧文字变化时左侧路径区零像素差）
    CHECK(diffCount(sMark, s2, 0, 0, leftRegionRight, barH) == 0);
    // ④ 底缘钳制直证：最底行（窗口底缘 1px 边界线所在）全宽标记色存活
    //    （去钳制回归 → 差分矩形含最底行 → 被重写 → 红）
    CHECK(diffCount(sMark, s2, 0, barH - 1, barW, barH) == 0);

    // —— 2) 等值二次 update(B) → 零绘制，整条逐字节一致 ——
    sb.update(b);
    GdiFlush();
    const Snap s3 = snap();
    CHECK(s3.px.size() == s2.px.size());
    CHECK(diffCount(s2, s3, 0, 0, barW, barH) == 0);
    CHECK(GetUpdateRect(host.hwnd, nullptr, FALSE) == 0);

    sb.detach();
}

// ---------------------------------------------------------------------------
// 路径段布局（TC-B01~B05，需求-状态栏路径居左布局）：路径为左组唯一成员，
// 吃右组之外的剩余宽度且无上限（PathMaxWidth 已删除）；可用宽 = 右组最左段
//（行列）左缘 − GroupGap − 左边距起点，超宽经 StatusElidePathHead 头部省略，
// 段宽贴合省略后的显示文本（决策 A3）；右组各段永远按自然宽完整显示，不被
// 路径挤压（TC-B04）；无文档左侧空（TC-B05）。宿主用 PixelHost（WS_POPUP，
// 客户区 == 窗口尺寸），SetWindowPos 调整客户区宽；右组自然宽与路径可用宽
// 经字体测量、按与布局同源的文本纯函数独立复算（不读取被测实现内部）。
// 注：TC-B06 的 100%/200% DPI 维度依赖宿主窗口所在显示器的每监视器 DPI
//（Scale 按 WindowDpi 动态换算），单测环境无法注入双档，属受限项（e2e/
// 人工补充）。
// ---------------------------------------------------------------------------

namespace {

// 与 StatusBar::ensureFont 同参数的字体测量（自然宽数据来源，同 test_tabs 手法）
int MeasureWithStatusFont(HWND hwnd, const std::wstring& text) {
    const UINT dpi = WindowDpi(hwnd);
    HFONT f = CreateFontW(-Scale(statusbar_metrics::FontPixelSize, dpi), 0, 0, 0,
                          FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    HDC dc = GetDC(hwnd);
    const HGDIOBJ old = SelectObject(dc, f);
    SIZE sz{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &sz);
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    DeleteObject(f);
    return sz.cx;
}

}  // namespace

TEST_CASE("状态栏路径段布局：路径居左吃剩余宽度与右组不挤压（TC-B01~B05）",
          "[ui][statusbar]") {
    PixelHost host;
    StatusBar sb;
    sb.attach(host.hwnd);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    // 调整客户区宽并保持在屏内（PixelHost 为 WS_POPUP，客户区 == 窗口尺寸）。
    // 宿主宽为逻辑像素（随 DPI 换算为物理宽）：高 DPI 下窗口可能超出屏幕，
    // 几何断言不读像素，不受影响；高 400 为物理像素约定（状态栏贴 client 底缘，
    // 宿主高不参与断言）。
    const auto resizeHost = [&](int widthLogical) {
        const int widthPx = Scale(widthLogical, WindowDpi(host.hwnd));
        SetWindowPos(host.hwnd, nullptr, wa.left, wa.top, widthPx, 400,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        RECT c{};
        GetClientRect(host.hwnd, &c);
        return c;
    };
    const UINT dpi = WindowDpi(host.hwnd);
    const auto measure = [&](const std::wstring& s) {
        return MeasureWithStatusFont(host.hwnd, s);
    };
    const int margin = static_cast<int>(Scale(statusbar_metrics::MarginH, dpi));
    const int spacing = static_cast<int>(Scale(statusbar_metrics::Spacing, dpi));
    const int groupGap = static_cast<int>(Scale(statusbar_metrics::GroupGap, dpi));
    const int cap480 = static_cast<int>(Scale(480, dpi));  // 旧上限（回归钉：已删除）
    StatusData base;
    base.hasDoc = true;
    base.cursorLine = 1;
    base.cursorColumn = 1;
    base.selectedChars = 42;
    base.totalChars = 100;
    base.encoding = L"UTF-8";
    base.lineEnding = L"LF";
    base.language = L"Python";

    // 右组自然宽独立复算（与布局同源：可见文本 = 各文本纯函数非空者；宽 =
    // 自然宽之和 + spacing × (可见段数 − 1)）
    const auto rightGroupWidth = [&](const StatusData& d) {
        const std::wstring texts[] = {
            StatusLineColText(d),    StatusSelectionText(d), StatusCursorCountText(d),
            StatusTotalText(d),      StatusLanguageText(d),  StatusEncodingText(d),
            StatusLineEndingText(d)};
        int total = 0;
        int count = 0;
        for (const std::wstring& t : texts) {
            if (t.empty()) continue;
            total += measure(t);
            ++count;
        }
        return total + spacing * std::max(0, count - 1);
    };
    // 路径可用宽独立复算（与布局同公式）：右组最左段左缘 − GroupGap − 左边距
    // 起点
    const auto pathAvailOf = [&](const RECT& client, const StatusData& d) {
        return client.right - margin - rightGroupWidth(d) - groupGap -
               (client.left + margin);
    };

    // —— TC-B03a（上限移除回归钉）：构造自然宽 > Scale(480) 的路径（P1 =
    // D:\ + dirNN\ 逐个增加目录 + file.txt，单目录约 40px 不会一步跨过可用宽；
    // 极端字体度量下超出则改用更短目录名重试）。1200 宽下完整显示：段宽 ==
    // 自然宽、段左缘 == 左边距起点（旧 480 上限下会被省略，此即上限移除）
    const auto buildPath = [](const wchar_t* stem, int dirs) {
        std::wstring p = L"D:\\";
        for (int i = 0; i < dirs; ++i) {
            p += stem;
            p += std::to_wstring(10 + i);
            p += L"\\";
        }
        return p + L"file.txt";
    };
    RECT client = resizeHost(1200);
    const int avail1200 = pathAvailOf(client, base);
    REQUIRE(avail1200 > cap480);  // 1200 宽下剩余空间容纳得下超 480 的路径
    std::wstring p1;
    int p1W = 0;
    for (const wchar_t* stem : {L"dir", L"d"}) {  // 超出可用宽时用更短目录名重试
        for (int dirs = 1; dirs <= 64; ++dirs) {
            p1 = buildPath(stem, dirs);
            p1W = measure(p1);
            if (p1W > cap480) break;
        }
        if (p1W < avail1200) break;
    }
    REQUIRE(p1W > cap480);
    REQUIRE(p1W < avail1200);
    StatusData d1 = base;
    d1.path = p1;
    sb.update(d1);
    {
        const RECT p = sb.pathRect(client);
        CHECK(p.left == client.left + margin);
        CHECK(p.right - p.left == p1W);  // 完整显示（不省略、不补白）
    }

    // —— TC-B03b（省略 + 贴合 + 组间空白）：超长路径 P2（自然宽 > 可用宽）→
    // 显示文本 == StatusElidePathHead(P2, 可用宽)（头部省略形态），段宽 ==
    // measure(显示文本) ≤ 可用宽；路径段与右组最左段（行列）之间 ≥ GroupGap
    //（TC-B02），行列段宽 == 自然宽（TC-B04 不挤压）
    std::wstring p2 =
        L"C:\\very\\long\\directory\\structure\\that\\exceeds\\four\\"
        L"hundred\\pixels\\in\\width\\for\\sure\\because\\it\\is\\"
        L"quite\\a\\long\\path\\nested\\deeply\\module\\main.cpp";
    while (measure(p2) <= avail1200) {
        p2 = L"C:\\a\\very\\much\\longer\\directory\\chain\\than\\before\\"
             + p2.substr(3);  // 仍不足则继续加长目录链
    }
    REQUIRE(measure(p2) > avail1200);
    const std::wstring expected = StatusElidePathHead(p2, avail1200, measure);
    REQUIRE_FALSE(expected.empty());
    REQUIRE(expected.compare(0, 3, L"...") == 0);  // 头部省略形态
    StatusData d2 = base;
    d2.path = p2;
    sb.update(d2);
    {
        const RECT p = sb.pathRect(client);
        CHECK(p.left == client.left + margin);
        CHECK(p.right - p.left == measure(expected));  // 段宽贴合显示文本
        CHECK(p.right - p.left <= avail1200);
        const RECT lc = sb.segmentRectForTest(StatusBar::SegId::LineCol, client);
        REQUIRE(!IsRectEmpty(&lc));
        CHECK(lc.left - p.right >= groupGap);  // TC-B02：组间空白 ≥ GroupGap
        CHECK(lc.right - lc.left ==
              measure(StatusLineColText(d2)));  // TC-B04：右组不挤压
    }

    // —— TC-B02/TC-B04：最小窗宽（metrics::MinWindowWidth = 800 逻辑像素）+
    // 超长路径 → 路径省略到剩余宽（0 < 宽 ≤ 可用宽、组间 ≥ GroupGap），右组
    // 各可见段宽 == 自然宽（一个不挤）
    client = resizeHost(metrics::MinWindowWidth);
    const int avail800 = pathAvailOf(client, base);
    REQUIRE(avail800 > 0);
    sb.update(d2);
    {
        const RECT lc = sb.segmentRectForTest(StatusBar::SegId::LineCol, client);
        const RECT sel = sb.segmentRectForTest(StatusBar::SegId::Selection, client);
        const RECT tot = sb.segmentRectForTest(StatusBar::SegId::Total, client);
        const RECT lang = sb.segmentRectForTest(StatusBar::SegId::Language, client);
        const RECT enc = sb.segmentRectForTest(StatusBar::SegId::Encoding, client);
        const RECT le = sb.segmentRectForTest(StatusBar::SegId::LineEnd, client);
        CHECK(lc.right - lc.left == measure(StatusLineColText(base)));
        CHECK(sel.right - sel.left == measure(StatusSelectionText(base)));
        CHECK(tot.right - tot.left == measure(StatusTotalText(base)));
        CHECK(lang.right - lang.left == measure(StatusLanguageText(base)));
        CHECK(enc.right - enc.left == measure(StatusEncodingText(base)));
        CHECK(le.right - le.left == measure(StatusLineEndingText(base)));
        const RECT p = sb.pathRect(client);
        const int pw = static_cast<int>(p.right - p.left);
        CHECK(pw > 0);
        CHECK(pw <= avail800);
        CHECK(lc.left - p.right >= groupGap);
    }

    // —— TC-B05：无文档 → 左侧空（无路径段），右侧仅「行 —，列 —」
    {
        const StatusData nodoc;
        sb.update(nodoc);
        const RECT p = sb.pathRect(client);
        const RECT sel = sb.segmentRectForTest(StatusBar::SegId::Selection, client);
        const RECT cur = sb.segmentRectForTest(StatusBar::SegId::CursorCount, client);
        const RECT tot = sb.segmentRectForTest(StatusBar::SegId::Total, client);
        const RECT lang = sb.segmentRectForTest(StatusBar::SegId::Language, client);
        const RECT enc = sb.segmentRectForTest(StatusBar::SegId::Encoding, client);
        const RECT le = sb.segmentRectForTest(StatusBar::SegId::LineEnd, client);
        CHECK(IsRectEmpty(&p));
        const RECT lc = sb.segmentRectForTest(StatusBar::SegId::LineCol, client);
        CHECK(lc.right - lc.left == measure(StatusLineColText(nodoc)));
        CHECK(IsRectEmpty(&sel));
        CHECK(IsRectEmpty(&cur));
        CHECK(IsRectEmpty(&tot));
        CHECK(IsRectEmpty(&lang));
        CHECK(IsRectEmpty(&enc));
        CHECK(IsRectEmpty(&le));
    }

    sb.detach();
}

// TC-B01/TC-19（右组段序回归，需求-状态栏路径居左布局）：右组自右向左
// 语言（最右，VS Code 同位）→ 编码 → 换行 → 共 → 光标 → 已选 → 行列（组内
// 最左）——段间以 spacing 相接、语言段贴客户区右缘；路径为左组唯一成员，
// 左缘 == 左边距起点，与行列段之间 ≥ GroupGap（组间空白不贴块）。宽窗口
//（1200 逻辑像素）与最小窗宽（metrics::MinWindowWidth）下同样成立。
TEST_CASE("状态栏右组段序回归：行列→已选→光标→共→换行→编码→语言（语言贴右边距）（TC-B01/TC-19）",
          "[ui][statusbar]") {
    PixelHost host;
    StatusBar sb;
    sb.attach(host.hwnd);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    // 宿主宽为逻辑像素（随 DPI 换算为物理宽，同 TC-B01~B05 用例）；高 400 为
    // 物理像素约定（宿主高不参与断言）。
    const auto resizeHost = [&](int widthLogical) {
        const int widthPx = Scale(widthLogical, WindowDpi(host.hwnd));
        SetWindowPos(host.hwnd, nullptr, wa.left, wa.top, widthPx, 400,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        RECT c{};
        GetClientRect(host.hwnd, &c);
        return c;
    };
    StatusData d;
    d.hasDoc = true;
    d.cursorLine = 1;
    d.cursorColumn = 1;
    d.selectedChars = 42;
    d.cursorCount = 3;
    d.totalChars = 100;
    d.encoding = L"UTF-8";
    d.lineEnding = L"CRLF";
    d.language = L"Python";
    d.path = L"C:\\dir1\\dir2\\dir3\\dir4\\dir5\\some\\file.txt";
    // spacing/margin/groupGap 按宿主实际 DPI 换算（与布局同源，不写死 96）
    const UINT dpi = WindowDpi(host.hwnd);
    const int spacing = static_cast<int>(Scale(statusbar_metrics::Spacing, dpi));
    const int margin = static_cast<int>(Scale(statusbar_metrics::MarginH, dpi));
    const int groupGap = static_cast<int>(Scale(statusbar_metrics::GroupGap, dpi));

    for (int width : {1200, metrics::MinWindowWidth}) {
        const RECT client = resizeHost(width);
        sb.update(d);
        INFO("host width=" << width);
        const RECT lc = sb.segmentRectForTest(StatusBar::SegId::LineCol, client);
        const RECT sel = sb.segmentRectForTest(StatusBar::SegId::Selection, client);
        const RECT cur = sb.segmentRectForTest(StatusBar::SegId::CursorCount, client);
        const RECT tot = sb.segmentRectForTest(StatusBar::SegId::Total, client);
        const RECT lang = sb.segmentRectForTest(StatusBar::SegId::Language, client);
        const RECT enc = sb.segmentRectForTest(StatusBar::SegId::Encoding, client);
        const RECT le = sb.segmentRectForTest(StatusBar::SegId::LineEnd, client);
        const RECT pa = sb.pathRect(client);
        REQUIRE(!IsRectEmpty(&lc));
        REQUIRE(!IsRectEmpty(&sel));
        REQUIRE(!IsRectEmpty(&cur));
        REQUIRE(!IsRectEmpty(&tot));
        REQUIRE(!IsRectEmpty(&lang));
        REQUIRE(!IsRectEmpty(&enc));
        REQUIRE(!IsRectEmpty(&le));
        REQUIRE(!IsRectEmpty(&pa));
        CHECK(lang.right == client.right - margin);         // 语言贴右缘（VS Code 同位）
        CHECK(enc.right + spacing == lang.left);            // 编码在语言左侧
        CHECK(le.right + spacing == enc.left);              // 换行在编码左侧
        CHECK(tot.right + spacing == le.left);              // 共在换行左侧
        CHECK(cur.right + spacing == tot.left);             // 光标在共左侧
        CHECK(sel.right + spacing == cur.left);             // 已选在光标左侧
        CHECK(lc.right + spacing == sel.left);              // 行列在已选左侧（组内最左）
        CHECK(pa.left == client.left + margin);             // 路径居左（左边距起点）
        CHECK(lc.left - pa.right >= groupGap);              // 组间空白 ≥ GroupGap（不贴块）
    }

    sb.detach();
}

// ---------------------------------------------------------------------------
// 独立测试轮补测（测试用例-状态栏路径居左布局 覆盖缺口）：
//  1) TC-B04 补充：光标 ×N 段（cursorCount>1 才可见）此前仅在段序链中间接
//     约束位置，自然宽无显式断言——补齐右组全部 7 段类型在最小窗宽下的
//     「自然宽完整显示、不挤压」。
//  2) TC-B08 补充（见下个用例）：路径段悬停 tooltip 显示完整路径（测试用例
//     文档标注「原用例保留」，但 test_ui.cpp 从无该单测）。StatusBar 未暴露
//     tooltip 测试钩子（toolbar 有 tooltipHwndForTest，statusbar 无），故经
//     宿主 owned tooltips_class32 窗口枚举定位。
//     防扰（累计总审 R1）：不移动物理光标、不做 TRACK 显示——StatusBar::onTimer
//     以物理光标为锚点，自动化中不得在用户光标处弹出真实 tooltip；用例只断言
//     悬停 arm（WM_TIMER 可数）与文本口径（TTM_GETTEXT 经独立 ManualTooltip
//     离屏锚点写入读回）；全程 WS_EX_NOACTIVATE / SW_SHOWNOACTIVATE 不抢焦点。
// ---------------------------------------------------------------------------

namespace {

// 宿主唯一 owned tooltips_class32 窗口（ManualTooltip::create(host) 所建；
// StatusBar 未暴露钩子时的 TC-B08 观测入口）。未找到返回 nullptr。
BOOL CALLBACK FindOwnedTooltipProc(HWND hwnd, LPARAM lParam) {
    wchar_t cls[64] = {};
    if (!GetClassNameW(hwnd, cls, 64)) return TRUE;
    if (wcscmp(cls, TOOLTIPS_CLASSW) != 0) return TRUE;
    HWND* slot = reinterpret_cast<HWND*>(lParam);
    if (GetWindow(hwnd, GW_OWNER) != *slot) return TRUE;
    *slot = hwnd;  // 入参槽复用：宿主 → 命中的 tooltip 窗口
    return FALSE;  // 找到即停
}

HWND FindOwnedTooltip(HWND host) {
    HWND h = host;
    EnumWindows(FindOwnedTooltipProc, reinterpret_cast<LPARAM>(&h));
    return h == host ? nullptr : h;
}

// 泵消息并统计到达宿主的 WM_TIMER 数（PeekMessage 层可见即可，不依赖
// DefWindowProc 派发）。waitMs 内见到即提前返回 1，否则等满窗口期返回 0。
int PumpCountHostTimers(HWND host, ULONGLONG waitMs) {
    const ULONGLONG deadline = GetTickCount64() + waitMs;
    while (GetTickCount64() < deadline) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_TIMER && m.hwnd == host) {
                return 1;  // 接通即确认，不等满窗口期
            }
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        Sleep(5);
    }
    return 0;
}

}  // namespace

TEST_CASE("状态栏右组自然宽完整显示：含光标 ×N 段（TC-B04 补充）", "[ui][statusbar]") {
    PixelHost host;
    StatusBar sb;
    sb.attach(host.hwnd);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const UINT dpi = WindowDpi(host.hwnd);
    const int widthPx = Scale(metrics::MinWindowWidth, dpi);
    SetWindowPos(host.hwnd, nullptr, wa.left, wa.top, widthPx, 400,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    RECT client{};
    GetClientRect(host.hwnd, &client);

    const auto measure = [&](const std::wstring& s) {
        return MeasureWithStatusFont(host.hwnd, s);
    };
    StatusData d;
    d.hasDoc = true;
    d.cursorLine = 1;
    d.cursorColumn = 1;
    d.selectedChars = 42;
    d.cursorCount = 3;  // 光标段可见（TC-B04 缺口：唯一无显式自然宽断言的段型）
    d.totalChars = 100;
    d.encoding = L"UTF-8";
    d.lineEnding = L"LF";
    d.language = L"Python";
    d.path = L"C:\\dir\\file.txt";  // 短路径：左组吃剩余宽，不参与右组挤压
    sb.update(d);

    struct SegCheck {
        const wchar_t* name;
        StatusBar::SegId id;
        std::wstring text;
    };
    const SegCheck segs[] = {
        {L"行列", StatusBar::SegId::LineCol, StatusLineColText(d)},
        {L"已选", StatusBar::SegId::Selection, StatusSelectionText(d)},
        {L"光标", StatusBar::SegId::CursorCount, StatusCursorCountText(d)},
        {L"共", StatusBar::SegId::Total, StatusTotalText(d)},
        {L"语言", StatusBar::SegId::Language, StatusLanguageText(d)},
        {L"编码", StatusBar::SegId::Encoding, StatusEncodingText(d)},
        {L"换行", StatusBar::SegId::LineEnd, StatusLineEndingText(d)},
    };
    for (const SegCheck& s : segs) {
        CAPTURE(s.name, s.text);
        const RECT r = sb.segmentRectForTest(s.id, client);
        REQUIRE_FALSE(IsRectEmpty(&r));              // 全部可见（含光标 ×3）
        CHECK(r.right - r.left == measure(s.text));  // 自然宽完整显示（不挤压）
    }

    sb.detach();
}

TEST_CASE("状态栏路径 tooltip：悬停 arm 与完整路径文本口径（TC-B08 补充）",
          "[ui][statusbar]") {
    PixelHost host;
    StatusBar sb;
    sb.attach(host.hwnd);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    RECT client{};
    GetClientRect(host.hwnd, &client);

    const std::wstring fullPath =
        L"C:\\very\\long\\directory\\structure\\that\\will\\be\\elided\\on\\"
        L"the\\status\\bar\\but\\shown\\full\\in\\the\\tooltip\\nested\\"
        L"deeply\\module\\main.cpp";
    StatusData d;
    d.hasDoc = true;
    d.cursorLine = 1;
    d.cursorColumn = 1;
    d.totalChars = 10;
    d.language = L"纯文本";
    d.encoding = L"UTF-8";
    d.lineEnding = L"LF";
    d.path = fullPath;
    sb.update(d);

    const RECT pa = sb.pathRect(client);
    REQUIRE_FALSE(IsRectEmpty(&pa));
    const auto measure = [&](const std::wstring& s) {
        return MeasureWithStatusFont(host.hwnd, s);
    };
    // 前提：完整路径放不下路径段（条上必然头部省略）→ tooltip 显示完整路径
    // 才成为有效断言（tooltip 文本若被改成省略文本则此处后红）
    REQUIRE(measure(fullPath) > static_cast<int>(pa.right - pa.left));

    // 防扰约定（项目 AGENTS.md 测试防扰约定；累计总审 R1）：StatusBar::onTimer 以
    // 物理光标（GetCursorPos）为 tooltip 锚点，自动化中不得移动物理光标、也不得
    // 在用户光标处弹出真实 tooltip——本用例不调用 onTimer / 不做 TRACK 显示，不
    // 断言 IsWindowVisible；只断言 (1) 悬停 arm 的 SetTimer/KillTimer 接通性
    //（WM_TIMER 经消息队列可数）与 (2) 文本口径（完整路径）。
    const HWND tip = FindOwnedTooltip(host.hwnd);
    REQUIRE(tip != nullptr);                     // ManualTooltip 已为宿主建唯一工具
    CHECK(SendMessageW(tip, TTM_GETTOOLCOUNT, 0, 0) == 1);  // 单工具 TRACK 注册

    // —— 1) 命中区贴合路径段矩形（决策 A3）：组间空白点位不 arm 计时，路径段
    //      点位 arm（PixelHost 为 DefWindowProc 不派发 onTimer，WM_TIMER 到达
    //      与否经消息队列可数）——
    const RECT lc = sb.segmentRectForTest(StatusBar::SegId::LineCol, client);
    REQUIRE(!IsRectEmpty(&lc));
    const POINT gapPt{(pa.right + lc.left) / 2, (pa.top + pa.bottom) / 2};
    REQUIRE(gapPt.x > pa.right);                 // 采样点确在路径段矩形之外
    sb.onMouseMove(gapPt);
    CHECK(PumpCountHostTimers(host.hwnd, 600) == 0);  // 未命中不 arm（旧「命中区
                                                       // 拉伸到可用宽」回归即红）
    const POINT pathCenter{(pa.left + pa.right) / 2, (pa.top + pa.bottom) / 2};
    sb.onMouseMove(pathCenter);
    CHECK(PumpCountHostTimers(host.hwnd, 600) >= 1);  // 命中 arm 端到端接通
    sb.onMouseMove(gapPt);                       // 离开路径段：KillTimer（下方 600ms 无 WM_TIMER）
    CHECK(PumpCountHostTimers(host.hwnd, 600) == 0);
    sb.onMouseLeave();

    // —— 2) 文本口径（不 TRACK 显示）：StatusBar 交给 tooltip 的文本源 = StatusData::
    //      path 完整路径（onTimer 直接透传 data_.path 给 ManualTooltip::show，非
    //      省略文本）；ManualTooltip 的文本写入用独立实例以**离屏锚点** show
    //      （锚点不在任何显示器 → 不钳制、窗口离屏不可见）后 TTM_GETTEXT 读回。
    //      注（A13）：文本链路仅代码核对——statusbar.cpp onTimer 传 data_.path
    //      由代码核对保证；下方独立实例写的是同一数据源（sb.data().path），本
    //      断言（sb.data().path == fullPath）不具辨别力，仅作数据口径快照
    CHECK(sb.data().path == fullPath);
    {
        ManualTooltip tt;  // 独立实例（StatusBar 私有 tooltip 仅经 onTimer 写入文本）
        tt.create(host.hwnd);
        REQUIRE(tt.valid());
        tt.show(sb.data().path, POINT{-32000, -32000}, POINT{0, 0});  // 离屏：对用户不可见
        RECT wr{};
        GetWindowRect(tt.tooltipWindowForTest(), &wr);
        CHECK((wr.right <= 0 && wr.bottom <= 0));  // 确在屏幕外
        wchar_t buf[512] = {};
        TOOLINFO ti{};
        ti.cbSize = sizeof(ti);
        ti.hwnd = host.hwnd;
        ti.uId = 1;  // ManualTooltip::makeToolInfo 单工具口径
        ti.lpszText = buf;
        SendMessageW(tt.tooltipWindowForTest(), TTM_GETTEXT, static_cast<WPARAM>(512),
                     reinterpret_cast<LPARAM>(&ti));
        CHECK(std::wstring(buf) == fullPath);    // 完整路径（非省略文本）
        tt.destroy();
    }

    sb.detach();
}

TEST_CASE("工具栏几何：3+1 分组布局等宽互不重叠且落在条带内", "[ui][toolbar]") {
    Toolbar tb;  // 未 attach：DPI 兜底 96
    const RECT client{0, 0, 600, 400};
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    const RECT bar = tb.rect(client);
    CHECK(RectEq(bar, 0, 40, 600, 80));  // CaptionHeight 40 + Height 40
    const int bw = toolbar_metrics::ButtonWidth;   // 44
    const int bh = toolbar_metrics::ButtonHeight;  // 32
    const int gap = toolbar_metrics::Spacing;      // 组内间距 2
    // 组间间隔区（DEC-005）：分隔竖线两侧各 SeparatorMargin + 竖线宽 1
    const int sepGap = toolbar_metrics::SeparatorMargin * 2 + toolbar_metrics::SeparatorWidth;
    const int y = 40 + (toolbar_metrics::Height - bh) / 2;  // 垂直居中 = 44
    for (int i = 0; i < 4; ++i) {
        CHECK(btns[i].right == btns[i].left + bw);
        CHECK(btns[i].top == y);
        CHECK(btns[i].bottom == y + bh);  // 同高
        // 均落在工具栏条带内
        CHECK(btns[i].left >= bar.left);
        CHECK(btns[i].right <= bar.right);
        CHECK(btns[i].top >= bar.top);
        CHECK(btns[i].bottom <= bar.bottom);
    }
    // 组内（按钮 0-2：新建/打开/保存）等距递进
    for (int i = 0; i < 3; ++i) {
        CHECK(btns[i].left == toolbar_metrics::LeftMargin + i * (bw + gap));
    }
    // 组间（按钮 2→3：自动换行）跨越分隔间隔区（含组间间距语义）
    CHECK(btns[3].left - btns[2].right == sepGap);
    // 互不重叠
    for (int i = 1; i < 4; ++i) {
        CHECK(btns[i].left >= btns[i - 1].right);
    }
}

TEST_CASE("工具栏命中：4 按钮中心返回下标 0-3，空白返回 -1", "[ui][toolbar]") {
    Toolbar tb;
    const RECT client{0, 0, 600, 400};
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    for (int i = 0; i < 4; ++i) {
        CHECK(tb.hitButton(centerOf(btns[i]), client) == i);
    }
    CHECK(tb.hitButton(POINT{300, 200}, client) == -1);  // 内容区空白
    CHECK(tb.hitButton(POINT{400, 60}, client) == -1);   // 条带内按钮右侧空白
}

TEST_CASE("工具栏换行按钮触发 ToggleWordWrap 命令", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    int count = 0;
    Command got = Command::None;
    tb.onCommand = [&](Command c) { ++count; got = c; };
    tb.onLButtonDown(centerOf(btns[3]));  // 第 4 按钮 = 自动换行（toggle）
    CHECK(count == 1);
    CHECK(got == Command::ToggleWordWrap);
    tb.onLButtonDown(centerOf(btns[0]));  // 回归：第 1 按钮 = 新建
    CHECK(count == 2);
    CHECK(got == Command::NewDocument);
}

TEST_CASE("工具栏保存禁用时吞点击，wrap 按钮不受影响", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    int count = 0;
    tb.onCommand = [&](Command) { ++count; };
    tb.setSaveEnabled(false);
    tb.onLButtonDown(centerOf(btns[2]));  // 保存禁用：点击被吞、无命令
    CHECK(count == 0);
    tb.onLButtonDown(centerOf(btns[3]));  // wrap 不受保存禁用影响
    CHECK(count == 1);
    tb.setSaveEnabled(true);
    tb.onLButtonDown(centerOf(btns[2]));  // 恢复后恢复触发
    CHECK(count == 2);
}

// TTM_GETTOOLCOUNT（WM_USER+13）：现代 commctrl.h 已定义；旧 SDK 缺失时兜底
#ifndef TTM_GETTOOLCOUNT
#define TTM_GETTOOLCOUNT (WM_USER + 13)
#endif

TEST_CASE("工具栏 tooltip：工具注册成功（TTM_GETTOOLCOUNT==1 回归钉）", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    HWND tip = tb.tooltipHwndForTest();
    REQUIRE(tip != nullptr);
    // 回归钉（DEC-001/006）：进程须绑定 comctl32 v6（manifest Common-Controls
    // 6.0）。v5 拒绝现代 72 字节 TOOLINFO、TTM_ADDTOOL 静默失败 → 计数 0；
    // v6 接受 → create() 恰好注册 1 个工具
    LRESULT n = SendMessageW(tip, TTM_GETTOOLCOUNT, 0, 0);
    CHECK(n == 1);
}

TEST_CASE("工具栏 tooltip：悬停 600ms 计时到显示，离开隐藏", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    tb.onMouseMove(centerOf(btns[1]));        // 进入「打开」按钮
    CHECK_FALSE(tb.tooltipVisibleForTest());  // 延迟期内未显示
    tb.onTimer(3);  // tipTimerId_ = 3（宿主 timer id 分配约定见 toolbar.h）
    CHECK(tb.tooltipVisibleForTest());
    // 系统级真实可见（TRACK 激活后 tooltip 窗口显示；v5 拒绝注册类静默失败
    // 时内部标志看似正常而窗口不显示，只有 IsWindowVisible 能发现）
    CHECK(IsWindowVisible(tb.tooltipHwndForTest()));
    tb.onMouseLeave();
    CHECK_FALSE(tb.tooltipVisibleForTest());
    // hide 走系统淡出动画（约 250ms）：立即断言 IsWindowVisible 为时序竞态
    //（负载高时偶发红）——泵消息轮询到不可见（上限 500ms，独立测试轮加固）
    CHECK(PumpUntilHidden(tb.tooltipHwndForTest()));
}

// 回归钉：点击工具栏按钮即收起 tooltip。真实缺陷链路（点击「打开文件」→
// GetOpenFileNameW 模态循环）中 tooltip 为 TTF_TRACK 手动模式只显不隐，且
// 模态期间 WM_MOUSELEAVE 不触发（几何判定），TOPMOST 浮层残留到对话框
// 关闭之后——组件层钉「点击即 hideTooltip」语义；WM_ACTIVATE 失活清理属
// main.cpp 组装层路由，由人工/走查覆盖（见测试用例 TC-002/TC-003）
TEST_CASE("工具栏 tooltip：点击按钮即收起（打开对话框残留回归钉）", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    bool routed = false;
    tb.onCommand = [&](Command) { routed = true; };
    tb.onMouseMove(centerOf(btns[1]));        // 悬停「打开」按钮
    tb.onTimer(3);                            // tipTimerId_ = 3（宿主 id 分配约定）
    REQUIRE(tb.tooltipVisibleForTest());      // tooltip 已显示（系统级）
    REQUIRE(IsWindowVisible(tb.tooltipHwndForTest()));
    tb.onLButtonDown(centerOf(btns[1]));      // 点击 → 命令触发（真实链路为模态入口）
    CHECK(routed);
    CHECK_FALSE(tb.tooltipVisibleForTest());  // 点击即收起（内部标志立即翻转）
    // 系统级窗口经淡出动画消失（约 250ms）——泵轮询判定（同上，加固）
    CHECK(PumpUntilHidden(tb.tooltipHwndForTest()));
}

// 回归钉（测试用例 TC-002 组件层）：失活清理（main.cpp WM_ACTIVATE
// WA_INACTIVE 路由调用 onMouseLeave）后悬停状态机须完整复位——hover_
// 清空、tooltip 隐藏、计时器拆除；之后再次进入按钮时按 600ms 重新计时。
// 若失活只隐藏 tooltip 而不复位 hover_，再次进入同一按钮时 hit==hover_
// 不触发重新计时，tooltip 永不再出现
TEST_CASE("工具栏 tooltip：失活清理后再次进入重新计时（TC-002 组件层钉）", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    tb.onMouseMove(centerOf(btns[1]));        // 悬停「打开」按钮
    tb.onTimer(3);                            // tooltip 已显示（系统级）
    REQUIRE(tb.tooltipVisibleForTest());
    REQUIRE(IsWindowVisible(tb.tooltipHwndForTest()));
    tb.onMouseLeave();                        // 失活路由（组件层）
    CHECK_FALSE(tb.tooltipVisibleForTest());  // tooltip 隐藏（内部标志立即翻转）
    // 系统级窗口经淡出动画消失（约 250ms）——泵轮询判定（同上，加固）
    CHECK(PumpUntilHidden(tb.tooltipHwndForTest()));
    tb.onMouseMove(centerOf(btns[1]));        // 失活后再次进入同一按钮
    CHECK_FALSE(tb.tooltipVisibleForTest());  // onTimer 前不可见（重新计时中）
    tb.onTimer(3);                            // 重新计时到
    CHECK(tb.tooltipVisibleForTest());
    CHECK(IsWindowVisible(tb.tooltipHwndForTest()));
}

// TC-006 禁用态文案链路：保存禁用时悬停 tooltip 显示禁用文案「保存文档
// （当前没有文档）」，启用后恢复「保存文档（Ctrl+S）」。既有用例只断言
// 可见性标志与系统窗口可见，覆盖不到「显示了哪段文案」——此处经真实
// tooltip 控件 TTM_GETTEXT 读回控件当前文本，钉住 showTooltipFor 的
// 三元文案分支（toolbar.cpp，旧 QML enabled 三元文案对等行为）。
TEST_CASE("工具栏 tooltip：保存禁用/启用态文案切换（TTM_GETTEXT 链路）", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    HWND tip = tb.tooltipHwndForTest();
    REQUIRE(tip != nullptr);
    // ManualTooltip 单工具 TRACK 模式：工具 uId 固定 1（见 src/ui/tooltip.cpp
    // makeToolInfo）。TTM_GETTEXT 读回控件当前文本
    auto currentTipText = [&]() -> std::wstring {
        wchar_t buf[128] = {};
        TOOLINFO ti{};
        ti.cbSize = sizeof(ti);
        ti.hwnd = host.hwnd;
        ti.uId = 1;
        ti.lpszText = buf;  // 缓冲区大小经 TTM_GETTEXT 的 wParam 传入
                            // （新 SDK TOOLINFO 已无 cchTextMax 成员）
        SendMessageW(tip, TTM_GETTEXT, 128, reinterpret_cast<LPARAM>(&ti));
        return std::wstring(buf);
    };
    tb.setSaveEnabled(false);
    tb.onMouseMove(centerOf(btns[2]));  // 进入禁用的保存按钮
    tb.onTimer(3);
    REQUIRE(tb.tooltipVisibleForTest());
    CHECK(currentTipText() == L"保存文档（当前没有文档）");
    tb.setSaveEnabled(true);
    tb.onMouseMove(centerOf(btns[0]));  // 移出 → 真实 hideTooltip 链路
    CHECK_FALSE(tb.tooltipVisibleForTest());
    tb.onMouseMove(centerOf(btns[2]));  // 重新进入保存按钮 → 重新计时
    tb.onTimer(3);
    REQUIRE(tb.tooltipVisibleForTest());
    CHECK(currentTipText() == L"保存文档（Ctrl+S）");
    tb.onMouseLeave();
    CHECK_FALSE(tb.tooltipVisibleForTest());
}

// ---------------------------------------------------------------------------
// tooltip 屏幕内定位（TC-10/11/12，需求-路径显示与提示定位优化）：PlaceTooltip
// 纯函数全分支、激活后实际尺寸随文本变化、ManualTooltip::show 真实钳制与
// 停用后再显示。
// ---------------------------------------------------------------------------

TEST_CASE("PlaceTooltip：纯函数全分支（TC-10）", "[ui][tooltip]") {
    const RECT work{0, 0, 1920, 1040};
    // ① 放得下：期望原点 = anchor + offset
    POINT p = PlaceTooltip({100, 100}, {16, 20}, {200, 40}, work);
    CHECK(p.x == 116);
    CHECK(p.y == 120);
    // 右溢：x 钳到 work.right − tip.cx
    p = PlaceTooltip({1900, 100}, {16, 20}, {200, 40}, work);
    CHECK(p.x == 1720);
    CHECK(p.y == 120);
    // ② 下溢且上方可翻：翻到锚点上方（anchor.y − |offset.y| − tip.cy，决策 A4）
    p = PlaceTooltip({100, 1000}, {16, 20}, {200, 40}, work);
    CHECK(p.x == 116);
    CHECK(p.y == 940);
    // 下溢且上方不可翻（锚点近顶缘、偏移极大 → 上方放不下）：y 钳到
    // work.bottom − tip.cy
    p = PlaceTooltip({100, 30}, {16, 1000}, {200, 40}, work);
    CHECK(p.x == 116);
    CHECK(p.y == 1000);
    // ③ 浮层大于工作区：贴左/上缘
    p = PlaceTooltip({100, 100}, {16, 20}, {2000, 2000}, work);
    CHECK(p.x == 0);
    CHECK(p.y == 0);
    // ④ 退化工作区（right <= left）：不钳制，返回期望原点
    p = PlaceTooltip({5000, 5000}, {16, 20}, {200, 40}, {100, 100, 100, 100});
    CHECK(p.x == 5016);
    CHECK(p.y == 5020);
    p = PlaceTooltip({5000, 5000}, {16, 20}, {200, 40}, {0, 0, 100, 0});
    CHECK(p.x == 5016);
    CHECK(p.y == 5020);
    // 负坐标显示器工作区：逐轴正确钳制
    const RECT negWork{-1920, -200, -100, 900};
    p = PlaceTooltip({-150, 100}, {16, 20}, {200, 40}, negWork);
    CHECK(p.x == -300);  // 右溢 → negWork.right − tip.cx
    p = PlaceTooltip({-3000, 100}, {16, 20}, {200, 40}, negWork);
    CHECK(p.x == -1920);  // 左溢 → 贴左缘
    p = PlaceTooltip({-150, 900}, {16, 20}, {200, 40}, negWork);
    CHECK(p.y == 840);  // 下溢且上方可翻（work.top = -200）→ 翻到锚点上方
}

// TC-11：TRACK tooltip 激活后实际窗口尺寸随文本变化（ShowTrackTooltip 定位
// 序列「激活 → GetWindowRect 实际尺寸 → PlaceTooltip 同步重定位」的数据来源
// 回归钉——长文本（> 600px）在 ManualTooltip 限宽 600 处换行成多行，激活后
// GetWindowRect 高于单行短文本）。防扰：ManualTooltip 窗口 WS_EX_NOACTIVATE|
// WS_EX_TOOLWINDOW（毫秒级显示、无焦点无任务栏项，同既有 tooltip 用例）。
// 轮次 3：hide 走系统淡出动画（约 250ms）——第一次 hide 后泵轮询到不可见再
// 第二次 show（对齐真实使用：下一次显示至少隔一个悬停延迟）。
// （PumpUntilHidden 助手已上移至 ToolbarHost 之后的共享匿名 namespace：
// 既有工具栏 tooltip 用例的隐藏断言同样依赖它，独立测试轮加固）

TEST_CASE("TRACK tooltip 激活后实际尺寸：长文本换行成多行（TC-11）", "[ui][tooltip]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    ManualTooltip tt;
    tt.create(host.hwnd);
    REQUIRE(tt.valid());
    RECT rcWork{};
    REQUIRE(SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0) != FALSE);
    // anchor/offset 为物理像素（屏幕坐标协议约定：ManualTooltip::show 的
    // offset 由调用方按 DPI 换算传入，测试直接给定物理值，不随 DPI 缩放）
    const POINT anchor{rcWork.left + 40, rcWork.top + 40};
    const POINT offset{16, 20};
    // 短文本：单行 → h1
    tt.show(L"abc", anchor, offset);
    RECT wr{};
    REQUIRE(GetWindowRect(tt.tooltipWindowForTest(), &wr));
    const int h1 = static_cast<int>(wr.bottom - wr.top);
    CHECK(h1 > 0);
    // 长路径（自然宽 > 600 = ManualTooltip 限宽）：换行成多行 → h2 > h1。
    // 先 hide 并泵到不可见（淡出动画，见 PumpUntilHidden 注释）再第二次 show，
    // 对齐真实使用：下一次显示至少隔一个悬停延迟；停用后再激活时窗口按新文本
    // 重新布局，尺寸可靠
    std::wstring longPath =
        L"C:\\very\\long\\directory\\structure\\that\\exceeds\\six\\"
        L"hundred\\pixels\\in\\width\\for\\sure\\because\\it\\is\\"
        L"quite\\a\\long\\path\\with\\many\\nested\\directories\\"
        L"and\\a\\file.txt";
    tt.hide();
    REQUIRE(PumpUntilHidden(tt.tooltipWindowForTest()));
    tt.show(longPath, anchor, offset);
    REQUIRE(GetWindowRect(tt.tooltipWindowForTest(), &wr));
    const int h2 = static_cast<int>(wr.bottom - wr.top);
    CHECK(h2 > 0);
    CHECK(h2 > h1);
    tt.hide();
    REQUIRE(PumpUntilHidden(tt.tooltipWindowForTest()));
    tt.destroy();
}

// TC-12：ManualTooltip::show 真实定位（加强版）——锚点贴主屏工作区右下角内
// 5px 时：右缘精确钳制（wr.right == 工作区右缘）+ 下方放不下翻到锚点上方
//（wr.bottom == anchor.y − |offset.y|）；hide 后窗口经系统淡出动画真实不可见
//（泵轮询，轮次 3）；停用后可再次显示（左上角锚点：不翻转、不钳制，原点 ==
// anchor + offset）。
TEST_CASE("ManualTooltip::show：屏幕内钳制与停用后再显示（TC-12）", "[ui][tooltip]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    ManualTooltip tt;
    tt.create(host.hwnd);
    REQUIRE(tt.valid());
    RECT rcWork{};
    REQUIRE(SystemParametersInfoW(SPI_GETWORKAREA, 0, &rcWork, 0) != FALSE);
    const std::wstring longPath =
        L"C:\\very\\long\\directory\\structure\\that\\exceeds\\six\\"
        L"hundred\\pixels\\in\\width\\for\\sure\\because\\it\\is\\"
        L"quite\\a\\long\\path\\with\\many\\nested\\directories\\"
        L"and\\a\\file.txt";
    // 锚点贴工作区右下角内 5px：右缘精确钳制 + 下方放不下 → 翻到锚点上方
    //（anchor/offset 为物理像素屏幕坐标约定，不随 DPI 缩放）
    tt.show(longPath, {rcWork.right - 5, rcWork.bottom - 5}, {16, 20});
    RECT wr{};
    REQUIRE(GetWindowRect(tt.tooltipWindowForTest(), &wr));
    CHECK(wr.right > wr.left);   // 非空矩形
    CHECK(wr.bottom > wr.top);
    CHECK(wr.right == rcWork.right);              // 右缘精确钳制
    CHECK(wr.bottom == rcWork.bottom - 5 - 20);   // 翻到锚点上方：bottom = anchor.y − |offset.y|
    CHECK(IsWindowVisible(tt.tooltipWindowForTest()));
    // 停用：TTM_TRACKACTIVATE(FALSE) 触发系统淡出动画（约 250ms 后才真正
    // 不可见）——泵消息轮询直到不可见（上限 500ms），不能立即判定
    tt.hide();
    REQUIRE(PumpUntilHidden(tt.tooltipWindowForTest()));
    CHECK_FALSE(IsWindowVisible(tt.tooltipWindowForTest()));
    // 停用后再显示（左上角锚点，下方空间充足）：原点 == anchor + offset（不翻转、不钳制）
    tt.show(L"abc", {rcWork.left + 5, rcWork.top + 300}, {16, 20});
    REQUIRE(GetWindowRect(tt.tooltipWindowForTest(), &wr));
    CHECK(IsWindowVisible(tt.tooltipWindowForTest()));
    CHECK(wr.left == rcWork.left + 5 + 16);
    CHECK(wr.top == rcWork.top + 300 + 20);
    tt.hide();
    REQUIRE(PumpUntilHidden(tt.tooltipWindowForTest()));
    tt.destroy();
}

TEST_CASE("工具栏 wrap 激活态切换与绘制不崩溃（内存 DC 全流程释放）", "[ui][toolbar]") {
    // DEC-002：图标画布 20×20 逻辑像素（形状坐标仍 16 网格映射）
    CHECK(toolbar_metrics::IconSize == 20);
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    HDC screenDc = GetDC(host.hwnd);
    REQUIRE(screenDc != nullptr);
    HDC mem = CreateCompatibleDC(screenDc);
    REQUIRE(mem != nullptr);
    HBITMAP bmp = CreateCompatibleBitmap(screenDc, client.right, client.bottom);
    REQUIRE(bmp != nullptr);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    // 未激活 → 激活 → 未激活三轮绘制：覆盖 4 图标全部状态组合的实际绘制
    // 路径（GDI+ 或回退，按运行环境分发），仅断言不崩溃
    tb.paint(mem, client);
    tb.setWrapEnabled(true);
    tb.paint(mem, client);
    tb.setWrapEnabled(false);
    tb.paint(mem, client);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(host.hwnd, screenDc);
}

// ---------------------------------------------------------------------------
// GDI+ 图标渲染稳健性（Win32界面体验修复 F2 / TC-008）：深浅主题 × 悬停/
// 禁用/wrap 激活态全组合内存 DC 完整绘制，只断言不崩溃（GDI/GDI+ 对象
// RAII/释放完整由用例自身全流程释放路径验证）。DPI 96/192 维度依赖真实
// attach 窗口的每监视器 DPI，单测环境无法注入，属受限项（e2e/人工补充）。
// ---------------------------------------------------------------------------

TEST_CASE("工具栏绘制稳健性：主题/悬停/禁用态内存 DC 全流程", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    HDC screenDc = GetDC(host.hwnd);
    REQUIRE(screenDc != nullptr);
    HDC mem = CreateCompatibleDC(screenDc);
    REQUIRE(mem != nullptr);
    HBITMAP bmp = CreateCompatibleBitmap(screenDc, client.right, client.bottom);
    REQUIRE(bmp != nullptr);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    tb.onMouseMove(centerOf(btns[1]));  // 悬停态（「打开」按钮）
    tb.setSaveEnabled(false);           // 保存禁用态（textDisabled 图标路径）
    const bool darkBefore = IsDarkTheme();
    for (int round = 0; round < 2; ++round) {
        SetTheme(round == 0);           // 深 → 浅两主题全状态组合绘制
        tb.paint(mem, client);
        tb.setWrapEnabled(true);
        tb.paint(mem, client);
        tb.setWrapEnabled(false);
        tb.paint(mem, client);
    }
    SetTheme(darkBefore);               // 恢复进程初始主题（用例隔离）
    tb.onMouseLeave();
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(host.hwnd, screenDc);
}

// ---------------------------------------------------------------------------
// DEC-003：工具栏图标彩色语义 token（6 个，两主题各一档）
// ---------------------------------------------------------------------------

TEST_CASE("工具栏图标彩色 token：两主题取值不透明且深浅适配", "[ui][theme][toolbar]") {
    const ThemePalette& l = LightPalette();
    const ThemePalette& d = DarkPalette();
    // 全部不透明（alpha=0xFF）且非零——彩色填充面直接实色落笔
    CHECK((l.iconNewBadge >> 24) == 0xFFu);   CHECK(l.iconNewBadge != 0u);
    CHECK((l.iconOpenBack >> 24) == 0xFFu);   CHECK(l.iconOpenBack != 0u);
    CHECK((l.iconOpenFront >> 24) == 0xFFu);  CHECK(l.iconOpenFront != 0u);
    CHECK((l.iconSaveBody >> 24) == 0xFFu);   CHECK(l.iconSaveBody != 0u);
    CHECK((l.iconSaveLabel >> 24) == 0xFFu);  CHECK(l.iconSaveLabel != 0u);
    CHECK((l.iconWrapArrow >> 24) == 0xFFu);  CHECK(l.iconWrapArrow != 0u);
    CHECK((d.iconNewBadge >> 24) == 0xFFu);   CHECK(d.iconNewBadge != 0u);
    CHECK((d.iconOpenBack >> 24) == 0xFFu);   CHECK(d.iconOpenBack != 0u);
    CHECK((d.iconOpenFront >> 24) == 0xFFu);  CHECK(d.iconOpenFront != 0u);
    CHECK((d.iconSaveBody >> 24) == 0xFFu);   CHECK(d.iconSaveBody != 0u);
    CHECK((d.iconSaveLabel >> 24) == 0xFFu);  CHECK(d.iconSaveLabel != 0u);
    CHECK((d.iconWrapArrow >> 24) == 0xFFu);  CHECK(d.iconWrapArrow != 0u);
    // 同 token 浅 != 深（深浅适配，防「深色=浅色占位」回归）
    CHECK(l.iconNewBadge != d.iconNewBadge);
    CHECK(l.iconOpenBack != d.iconOpenBack);
    CHECK(l.iconOpenFront != d.iconOpenFront);
    CHECK(l.iconSaveBody != d.iconSaveBody);
    CHECK(l.iconSaveLabel != d.iconSaveLabel);
    CHECK(l.iconWrapArrow != d.iconWrapArrow);
    // 浅色 6 值互不相同（彩色语义，防退化成单色占位）
    CHECK(l.iconNewBadge != l.iconOpenBack);
    CHECK(l.iconNewBadge != l.iconOpenFront);
    CHECK(l.iconNewBadge != l.iconSaveBody);
    CHECK(l.iconNewBadge != l.iconSaveLabel);
    CHECK(l.iconNewBadge != l.iconWrapArrow);
    CHECK(l.iconOpenBack != l.iconOpenFront);
    CHECK(l.iconOpenBack != l.iconSaveBody);
    CHECK(l.iconOpenBack != l.iconSaveLabel);
    CHECK(l.iconOpenBack != l.iconWrapArrow);
    CHECK(l.iconOpenFront != l.iconSaveBody);
    CHECK(l.iconOpenFront != l.iconSaveLabel);
    CHECK(l.iconOpenFront != l.iconWrapArrow);
    CHECK(l.iconSaveBody != l.iconSaveLabel);
    CHECK(l.iconSaveBody != l.iconWrapArrow);
    CHECK(l.iconSaveLabel != l.iconWrapArrow);
}

// ---------------------------------------------------------------------------
// DEC-005：组间分隔间隔区——不入任何按钮矩形（命中 -1）、点击无命令、
// 悬停不显示 tooltip（现有 hideTooltip 逻辑天然成立，此处防回归钉死）
// ---------------------------------------------------------------------------

TEST_CASE("工具栏分隔间隔区：命中 -1、点击无命令、悬停不显示 tooltip", "[ui][toolbar]") {
    ToolbarHost host;
    REQUIRE(host.hwnd != nullptr);
    Toolbar tb;
    tb.attach(host.hwnd);
    RECT client{};
    GetClientRect(host.hwnd, &client);
    RECT btns[4] = {};
    tb.buttonRects(client, btns);
    // 间隔区中点：按钮 2 右缘与按钮 3 左缘之间、按钮行垂直中心
    const POINT gapPt{(btns[2].right + btns[3].left) / 2, (btns[2].top + btns[2].bottom) / 2};
    CHECK(gapPt.x > btns[2].right);  // 前置校验：取点确在间隔区内
    CHECK(gapPt.x < btns[3].left);
    CHECK(tb.hitButton(gapPt, client) == -1);
    int count = 0;
    tb.onCommand = [&](Command) { ++count; };
    tb.onLButtonDown(gapPt);  // 间隔区点击：无按钮命中 → 无命令
    CHECK(count == 0);
    // 先悬停按钮 2 至 tooltip 显示，再移入间隔区：tooltip 隐藏且不显示
    tb.onMouseMove(centerOf(btns[2]));
    tb.onTimer(3);
    CHECK(tb.tooltipVisibleForTest());
    tb.onMouseMove(gapPt);
    CHECK_FALSE(tb.tooltipVisibleForTest());
}

// ---------------------------------------------------------------------------
// 插入编号对话框（列模式填充编号，任务B）：ParseNumberingParams 纯函数 +
// 真实窗口非模态集成（onOpened 注入驱动 + OpenNumberingAndWait 泵至关闭）。
//
// 防扰：宿主离屏停泊（-32000，对齐 main.cpp --headless 的对话框锚定策略）
// + WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW（不抢前台、无任务栏项）；对话框以
// 宿主几何居中 → 一并离屏，对 Windows 可见（焦点语义成立）、对用户不可见；
// 全部驱动经 SendMessage 同步完成，onOpened 末尾必关闭对话框（open 返回时
// 已关闭、泵谓词立即成立，不派发真实输入）。
//
// 注意：进程内参数记忆（DEC-005）为文件级静态，以下 open 用例依赖 Catch2
// 默认的声明顺序执行（默认值用例在前、记忆用例在后）。
// ---------------------------------------------------------------------------

namespace {

struct NumberingHost {
    HWND hwnd = nullptr;
    NumberingHost() {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"qcnote_test_numbering_host";
        RegisterClassW(&wc);  // 重复注册（ERROR_CLASS_ALREADY_EXISTS）可忽略
        hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, wc.lpszClassName,
                               L"", WS_POPUP, -32000, -32000, 600, 400, nullptr,
                               nullptr, wc.hInstance, nullptr);
    }
    ~NumberingHost() {
        if (hwnd) DestroyWindow(hwnd);
    }
    NumberingHost(const NumberingHost&) = delete;
    NumberingHost& operator=(const NumberingHost&) = delete;
};

std::wstring EditText(HWND edit) {
    wchar_t buf[128] = {};
    SendMessageW(edit, WM_GETTEXT, 128, reinterpret_cast<LPARAM>(buf));
    return buf;
}

}  // namespace

// ---------------------------------------------------------------------------
// 非模态对话框驱动辅助（需求-弹窗非模态化）：open() 立即返回后泵消息至关闭，
// 再读回调结果。onOpened 内同步关闭的用例在 open() 返回时已关闭，谓词立即
// 成立——驱动保持 SendMessage 同步语义，不派发真实输入（防扰约定不变）。
// ---------------------------------------------------------------------------

namespace {

// PeekMessage 轮询泵消息直到谓词成立（上限 timeoutMs；超时返回谓词终值）
bool PumpUntil(const std::function<bool()>& done, DWORD timeoutMs = 3000) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (done()) return true;
        if (GetTickCount64() >= deadline) return false;
        Sleep(5);
    }
}

// FontDialog 回调结果聚合（sel 初值 = prefill：accepted=false 不覆盖，与原
// showModal 出参「取消保持原值」断言口径等价）
struct FontRun {
    bool accepted = false;
    FontSelection sel;
    int closedCount = 0;
};

// 打开字体对话框并泵至关闭（onOpened 由用例先行安装；回调按值记录进 run）
FontRun OpenFontAndWait(FontDialog& dlg, HWND owner, const FontSelection& prefill) {
    FontRun run;
    run.sel = prefill;
    dlg.open(owner, prefill, [&run](bool accepted, const FontSelection& sel) {
        run.accepted = accepted;
        if (accepted) run.sel = sel;
        ++run.closedCount;
    });
    PumpUntil([&run, &dlg] { return run.closedCount >= 1 && !dlg.active(); });
    return run;
}

// NumberingDialog 回调结果聚合（「确定写回」断言读回调值；取消用例按
// accepted/closedCount 判定——取消侧回调不携带写回语义）
struct NumRun {
    bool accepted = false;
    NumberingParams params{1, 1, false};
    int closedCount = 0;
};

// 打开编号对话框并泵至关闭（onOpened 由用例先行安装）
NumRun OpenNumberingAndWait(NumberingDialog& dlg, HWND owner) {
    NumRun run;
    dlg.open(owner, [&run](bool accepted, const NumberingParams& params) {
        run.accepted = accepted;
        if (accepted) run.params = params;
        ++run.closedCount;
    });
    PumpUntil([&run, &dlg] { return run.closedCount >= 1 && !dlg.active(); });
    return run;
}

}  // namespace

TEST_CASE("ParseNumberingParams 合法输入：正/负/0 与 10^15、10^6 边界含", "[ui][numbering]") {
    NumberingParams p;
    std::wstring err;
    CHECK(ParseNumberingParams(L"1", L"1", p, err));
    CHECK(p.start == 1);
    CHECK(p.step == 1);
    CHECK(err.empty());

    CHECK(ParseNumberingParams(L"-5", L"-2", p, err));  // 负起始 + 负增量（倒序）
    CHECK(p.start == -5);
    CHECK(p.step == -2);
    CHECK(ParseNumberingParams(L"0", L"1", p, err));  // 起始 0 合法
    CHECK(p.start == 0);
    CHECK(ParseNumberingParams(L"-0", L"1", p, err));  // -0 == 0（起始值合法）
    CHECK(p.start == 0);
    CHECK(ParseNumberingParams(L"3", L"-1", p, err));
    CHECK(p.start == 3);
    CHECK(p.step == -1);

    // 范围边界含端点（DEC-007）
    CHECK(ParseNumberingParams(L"1000000000000000", L"1000000", p, err));
    CHECK(p.start == kStartAbsMax);
    CHECK(p.step == kStepAbsMax);
    CHECK(ParseNumberingParams(L"-1000000000000000", L"-1000000", p, err));
    CHECK(p.start == -kStartAbsMax);
    CHECK(p.step == -kStepAbsMax);

    // padZero 不在解析范围：保持调用方原值
    NumberingParams q;
    q.padZero = true;
    CHECK(ParseNumberingParams(L"1", L"1", q, err));
    CHECK(q.padZero);
}

TEST_CASE("ParseNumberingParams 非法输入与错误消息区分", "[ui][numbering]") {
    NumberingParams p;
    std::wstring err;
    const auto fail = [&](const wchar_t* s, const wchar_t* t, const wchar_t* want) {
        CHECK_FALSE(ParseNumberingParams(s, t, p, err));
        CHECK(err == want);
    };
    // 非法十进制整数：空串 / 仅负号 / 小数 / 字母 / 尾随空格 / 前导加号
    fail(L"", L"1", L"起始值必须是整数（仅数字与可选负号）");
    fail(L"-", L"1", L"起始值必须是整数（仅数字与可选负号）");
    fail(L"1.5", L"1", L"起始值必须是整数（仅数字与可选负号）");
    fail(L"abc", L"1", L"起始值必须是整数（仅数字与可选负号）");
    fail(L"1x", L"1", L"起始值必须是整数（仅数字与可选负号）");
    fail(L"1 ", L"1", L"起始值必须是整数（仅数字与可选负号）");  // 尾随空格
    fail(L" 1", L"1", L"起始值必须是整数（仅数字与可选负号）");  // 前导空格
    fail(L"+5", L"1", L"起始值必须是整数（仅数字与可选负号）");  // 前导＋不合法
    fail(L"1", L"", L"增量必须是整数（仅数字与可选负号）");
    fail(L"1", L"-", L"增量必须是整数（仅数字与可选负号）");
    fail(L"1", L"3.0", L"增量必须是整数（仅数字与可选负号）");
    fail(L"1", L"x", L"增量必须是整数（仅数字与可选负号）");
    fail(L"1", L"2 ", L"增量必须是整数（仅数字与可选负号）");
    // 增量 0（含 -0 与 00 形态）
    fail(L"1", L"0", L"增量不能为 0");
    fail(L"1", L"-0", L"增量不能为 0");
    fail(L"1", L"00", L"增量不能为 0");
    // 超范围：10^15 / 10^6 边界不含（+1 即非法）；超长数字走溢出路径同错误
    fail(L"1000000000000001", L"1", L"起始值超出范围（绝对值不能大于 10^15）");
    fail(L"-1000000000000001", L"1", L"起始值超出范围（绝对值不能大于 10^15）");
    fail(L"99999999999999999999999999", L"1",
         L"起始值超出范围（绝对值不能大于 10^15）");
    fail(L"1", L"1000001", L"增量超出范围（绝对值不能大于 10^6）");
    fail(L"1", L"-1000001", L"增量超出范围（绝对值不能大于 10^6）");
    fail(L"1", L"999999999999999999999", L"增量超出范围（绝对值不能大于 10^6）");
    // 失败不写 out
    NumberingParams keep{7, 3, true};
    CHECK_FALSE(ParseNumberingParams(L"x", L"1", keep, err));
    CHECK(keep.start == 7);
    CHECK(keep.step == 3);
    CHECK(keep.padZero);
}

TEST_CASE("NumberingDialog 默认值 1/1/关，Enter 确定写回参数", "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    dlg.onOpened = [&]() {
        // 本用例是进程内首个编号对话框打开：记忆态为初始默认（DEC-005）
        CHECK(dlg.dialogWindowForTest() != nullptr);
        CHECK(dlg.startEditForTest() != nullptr);
        CHECK(dlg.stepEditForTest() != nullptr);
        CHECK(dlg.active());
        CHECK(EditText(dlg.startEditForTest()) == L"1");
        CHECK(EditText(dlg.stepEditForTest()) == L"1");
        CHECK(dlg.statusTextForTest().empty());
        // 输入框内 Enter（子类化拦截）= 默认按钮「确定」
        SendMessageW(dlg.startEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    NumRun run = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);  // 回调恰一次
    CHECK(run.params.start == 1);
    CHECK(run.params.step == 1);
    CHECK_FALSE(run.params.padZero);
    CHECK_FALSE(dlg.active());
    CHECK(dlg.dialogWindowForTest() == nullptr);  // 关闭后句柄清理
}

TEST_CASE("NumberingDialog 设输入、Tab 流转、Space 复选与按钮触发", "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        SetWindowTextW(dlg.startEditForTest(), L"10");
        SetWindowTextW(dlg.stepEditForTest(), L"-3");
        // Tab：起始值 → 增量（实焦点）→ 补零（虚拟焦点：对话框窗口持键）
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.stepEditForTest());
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == hwnd);
        // Space 切换聚焦的复选框
        SendMessageW(hwnd, WM_KEYDOWN, VK_SPACE, 0);
        // 鼠标路径触发「确定」（buttonRectForTest(0) 中心）
        const RECT b = dlg.buttonRectForTest(0);
        const POINT c{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        const RECT cbRect = dlg.checkBoxRectForTest();
        CHECK(!IsRectEmpty(&cbRect));
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(c.x, c.y));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(c.x, c.y));
    };
    NumRun run = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.params.start == 10);
    CHECK(run.params.step == -3);
    CHECK(run.params.padZero);
}

TEST_CASE("NumberingDialog Esc 取消不写回参数", "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    NumRun run = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);  // 回调恰一次（取消侧不写回，见 finish(false, …)）
    CHECK_FALSE(dlg.active());
}

TEST_CASE("NumberingDialog 非法输入：不关闭 + 状态行错误 + 焦点回首个非法框",
          "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        SetWindowTextW(dlg.startEditForTest(), L"12a");
        SetWindowTextW(dlg.stepEditForTest(), L"0");
        // 确定（对话框默认按钮路径）：起始值语法错 → 不关闭，焦点回起始框
        SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
        CHECK(dlg.active());
        CHECK(IsWindow(hwnd));
        CHECK(dlg.statusTextForTest() == L"起始值必须是整数（仅数字与可选负号）");
        CHECK(GetFocus() == dlg.startEditForTest());
        // 修正起始值后再确定：增量 0 → 增量错误，焦点回增量框
        SetWindowTextW(dlg.startEditForTest(), L"5");
        SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
        CHECK(dlg.active());
        CHECK(dlg.statusTextForTest() == L"增量不能为 0");
        CHECK(GetFocus() == dlg.stepEditForTest());
        // 全部合法 → 确定关闭
        SetWindowTextW(dlg.stepEditForTest(), L"2");
        SendMessageW(hwnd, WM_KEYDOWN, VK_RETURN, 0);
    };
    NumRun run = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.params.start == 5);
    CHECK(run.params.step == 2);
    // padZero 本用例不动复选框：承接进程内记忆态（由记忆用例专测），不在此断言
}

TEST_CASE("NumberingDialog 参数记忆：确定记忆、取消不记忆（DEC-005）", "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    const auto clickCheckBox = [&]() {
        const RECT cb = dlg.checkBoxRectForTest();
        const POINT c{(cb.left + cb.right) / 2, (cb.top + cb.bottom) / 2};
        SendMessageW(dlg.dialogWindowForTest(), WM_LBUTTONDOWN, MK_LBUTTON,
                     MAKELPARAM(c.x, c.y));
    };
    // 第 1 轮：设 7/2 + 翻转复选框一次（基态不论）→ 确定 → 记忆
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.startEditForTest(), L"7");
        SetWindowTextW(dlg.stepEditForTest(), L"2");
        clickCheckBox();
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    NumRun r1 = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK(r1.accepted);
    CHECK(r1.params.start == 7);
    CHECK(r1.params.step == 2);

    // 第 2 轮：改中间态后 Esc 取消 → 不记忆、不写回
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.startEditForTest(), L"999");
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    NumRun cancelled = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK_FALSE(cancelled.accepted);
    CHECK(cancelled.closedCount == 1);

    // 第 3 轮：预填上次确定值 7/2；再翻转一次复选框 → 确定值应为上次态的
    // 反相（证明复选框初值 = 上次确定值，而非每次重置）
    dlg.onOpened = [&]() {
        CHECK(EditText(dlg.startEditForTest()) == L"7");  // 记忆预填
        CHECK(EditText(dlg.stepEditForTest()) == L"2");
        clickCheckBox();
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    NumRun r2 = OpenNumberingAndWait(dlg, host.hwnd);
    CHECK(r2.accepted);
    CHECK(r2.params.start == 7);
    CHECK(r2.params.step == 2);
    CHECK(r2.params.padZero == !r1.params.padZero);  // 复选框记忆 + 翻转生效
}

TEST_CASE("NumberingDialog 双主题：EDIT 换肤色取自 CurrentPalette、双主题绘制稳健",
          "[ui][numbering]") {
    // TC-018：颜色全部经 CurrentPalette()（WM_CTLCOLOREDIT 的文字/背景画刷 +
    // WM_PAINT 完整路径），深浅两主题分别打开均正常。非模态后打开期间已可
    // 即时切主题（TC-M08 直测），本用例仍按「每轮独立打开」对齐生产语义
    //（打开时按当前主题建画刷/暗色类）。Esc 取消收场：不记忆中间态，不污染
    // 会话记忆静态（本用例为最后一个依赖编号记忆态的用例，无后续依赖）。
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    const bool darkBefore = IsDarkTheme();
    COLORREF editBk[2] = {}, editText[2] = {};
    for (int round = 0; round < 2; ++round) {
        SetTheme(round == 0);  // 深 → 浅两轮独立打开
        NumberingDialog dlg;
        COLORREF bk = 0, tx = 0;
        dlg.onOpened = [&]() {
            // 1) EDIT 换肤（WM_CTLCOLOREDIT）：文字色/背景画刷 == 当前 palette
            //    语义 token（先置哨兵色证明 proc 确实改写了 DC 色）
            HWND edit = dlg.startEditForTest();
            HDC dc = GetDC(edit);
            REQUIRE(dc != nullptr);
            SetTextColor(dc, RGB(255, 0, 255));  // 哨兵洋红
            SetBkColor(dc, RGB(255, 0, 255));
            const LRESULT brush = SendMessageW(
                dlg.dialogWindowForTest(), WM_CTLCOLOREDIT,
                reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(edit));
            tx = GetTextColor(dc);
            LOGBRUSH lb{};
            if (brush) GetObject(reinterpret_cast<HBRUSH>(brush), sizeof(lb), &lb);
            bk = lb.lbColor;
            ReleaseDC(edit, dc);
            // 2) WM_PAINT 完整绘制路径（BeginPaint；离屏可见窗口可落地）双主题不崩溃
            SendMessageW(dlg.dialogWindowForTest(), WM_PAINT, 0, 0);
            // Esc 取消（保持会话记忆不变）
            SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        };
        NumRun run = OpenNumberingAndWait(dlg, host.hwnd);
        CHECK_FALSE(run.accepted);
        CHECK(run.closedCount == 1);
        // 两轮各自与当时 CurrentPalette 一致（SetTheme 分发正确）
        CHECK(bk == ToColorRef(CurrentPalette().contentBackground));
        CHECK(tx == ToColorRef(CurrentPalette().textPrimary));
        CHECK(IsDarkTheme() == (round == 0));
        editBk[round] = bk;
        editText[round] = tx;
    }
    SetTheme(darkBefore);  // 恢复进程初始主题（用例隔离）
    // 深浅两轮取值确实不同（换肤发生，而非两轮同色假通过）
    CHECK(editBk[0] != editBk[1]);
    CHECK(editText[0] != editText[1]);
}

// ---------------------------------------------------------------------------
// 编辑区字体与字号设置（子任务 B）：FontDialog 字体对话框（TC-030~047 改写、
// TC-110~123 新增）——字体/大小两行为原生 COMBOBOX，下拉窗口/输入定位/点击/
// 滚动/鼠标捕获全部由系统接管，对话框只处理流转键与预览联动。
//
// 防扰与驱动方式对齐 NumberingDialog 用例段：复用同 TU 的离屏宿主
// NumberingHost（-32000 + WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW，不抢前台）、
// onOpened 注入驱动、SendMessageW 同步、onOpened 末尾必关闭对话框（Enter/
// Esc，open 返回时已关闭、泵谓词立即成立，不派发真实输入）。键入定位用
// WM_CHAR 逐字符
// 投递（用户键入路径，触发 CBN_EDITCHANGE → 首键入自动展开；WM_SETTEXT 为
// 程序性写入，不触发）。展开的下拉为系统顶层弹出窗口，跟随对话框位于离屏
// 坐标，不置前台、不抢焦点。枚举类用例只断言结构性质（非空/升序/无重复/
// 无 '@'/含 Consolas），不断言机器相关的其他字体。
// ---------------------------------------------------------------------------

// —— 字体枚举 / 校验纯函数（TC-030/031/032/033；与组合框改造无关，保持不变）——

TEST_CASE("EnumerateFontFamilies：非空、升序、无重复、无 '@'、含 Consolas（TC-030）",
          "[ui][fontdialog]") {
    const std::vector<std::wstring> fams = EnumerateFontFamilies();
    REQUIRE_FALSE(fams.empty());
    bool hasConsolas = false;
    for (std::size_t i = 0; i < fams.size(); ++i) {
        CHECK_FALSE(fams[i].empty());
        CHECK(fams[i][0] != L'@');  // 无 '@' 前缀竖排字体
        if (_wcsicmp(fams[i].c_str(), L"Consolas") == 0) hasConsolas = true;
        if (i > 0) {
            // 严格升序（主序不区分大小写；次序区分大小写——与实现排序谓词一致）
            const int c = _wcsicmp(fams[i - 1].c_str(), fams[i].c_str());
            CHECK((c < 0 || (c == 0 && wcscmp(fams[i - 1].c_str(), fams[i].c_str()) < 0)));
        }
    }
    CHECK(hasConsolas);  // Win10/11 自带
}

TEST_CASE("IsFontFamilyInstalled / CanonicalFontFamily：大小写归一（TC-031）",
          "[ui][fontdialog]") {
    CHECK(IsFontFamilyInstalled(L"consolas"));
    CHECK(IsFontFamilyInstalled(L"CONSOLAS"));
    CHECK_FALSE(IsFontFamilyInstalled(L"NoSuchFont-XYZ-字体测试"));
    // 枚举拼写归一：与枚举列表中 Consolas 的实际拼写一致
    const std::vector<std::wstring> fams = EnumerateFontFamilies();
    const auto it = std::find_if(fams.begin(), fams.end(), [](const std::wstring& n) {
        return _wcsicmp(n.c_str(), L"consolas") == 0;
    });
    REQUIRE(it != fams.end());
    CHECK(CanonicalFontFamily(L"conSOLas").value_or(L"?") == *it);
    CHECK_FALSE(CanonicalFontFamily(L"NoSuchFont-XYZ-字体测试").has_value());
    CHECK_FALSE(CanonicalFontFamily(L"").has_value());
}

TEST_CASE("ParseFontSize 合法输入：边界与空白容忍（TC-032）", "[ui][fontdialog]") {
    int v = 0;
    std::wstring err;
    CHECK(ParseFontSize(L"11", v, err));
    CHECK(v == 11);
    CHECK(err.empty());
    CHECK(ParseFontSize(L"6", v, err));
    CHECK(v == 6);
    CHECK(ParseFontSize(L"72", v, err));
    CHECK(v == 72);
    CHECK(ParseFontSize(L" 11 ", v, err));
    CHECK(v == 11);
    CHECK(ParseFontSize(L"\t8\t", v, err));
    CHECK(v == 8);
    // 失败不写 out
    v = 42;
    CHECK_FALSE(ParseFontSize(L"abc", v, err));
    CHECK(v == 42);
}

TEST_CASE("ParseFontSize 非法输入：错误文本统一且不写 out（TC-033）", "[ui][fontdialog]") {
    int v = 33;
    std::wstring err;
    const auto fail = [&](const wchar_t* text) {
        CHECK_FALSE(ParseFontSize(text, v, err));
        CHECK(err == L"大小须为 6 到 72 的整数");
        CHECK(v == 33);  // 失败不写 out
    };
    fail(L"");
    fail(L"   ");
    fail(L"5");
    fail(L"73");
    fail(L"abc");
    fail(L"10.5");
    fail(L"1e3");
    fail(L"11 x");
    fail(L"+11");
    fail(L"-11");
    fail(L"99999999999999999999");  // 超长溢出路径（提前截断）
}

// —— 字体对话框非模态集成（TC-034~047 原生组合框语义改写；TC-110~123 新增）——

namespace {

// 模拟用户键入：向内嵌编辑框投递 WM_CHAR（组合框经 CBN_EDITCHANGE 视为用户
// 键入路径：预览联动 + 首键入自动展开；WM_SETTEXT 为程序性写入不触发）
void TypeChar(HWND edit, wchar_t ch) {
    SendMessageW(edit, WM_CHAR, static_cast<WPARAM>(ch), 0);
}

// 组合框是否处于展开态（CB_GETDROPPEDSTATE，跨进程可用的展开判定同口径）
bool Dropped(HWND combo) {
    return combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0;
}

// 展开中的系统下拉列表窗口：线程内当前可见的唯一 ComboLBox（本机实测无
// owner、非组合框子窗口，互斥展开 → 按可见性归属，口径同生产
// FindComboListWindow 注释）
HWND DroppedListWindow() {
    HWND found = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), [](HWND hwnd, LPARAM lp) -> BOOL {
        auto* out = reinterpret_cast<HWND*>(lp);
        wchar_t cls[32] = {};
        if (GetClassNameW(hwnd, cls, 32) && lstrcmpW(cls, L"ComboLBox") == 0 &&
            IsWindowVisible(hwnd)) {
            *out = hwnd;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}

// Shift+Tab 驱动：SetKeyboardState 置 VK_SHIFT 按下态（同线程 GetKeyState
// 可见），投递后恢复；SendMessage 不改真实键盘状态，需显式注入
void SendShiftTab(HWND edit) {
    BYTE keys[256] = {};
    GetKeyboardState(keys);
    const BYTE prev = keys[VK_SHIFT];
    keys[VK_SHIFT] = 0x80;
    SetKeyboardState(keys);
    SendMessageW(edit, WM_KEYDOWN, VK_TAB, 0);
    keys[VK_SHIFT] = prev;
    SetKeyboardState(keys);
}

}  // namespace

TEST_CASE("FontDialog 原生组合框预填：结构/项数/编辑区高度/未展开（TC-034/TC-110）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    const int total = static_cast<int>(EnumerateFontFamilies().size());
    REQUIRE(total > 1);
    dlg.onOpened = [&]() {
        CHECK(dlg.active());
        const HWND hwnd = dlg.dialogWindowForTest();
        const HWND fontCombo = dlg.fontComboForTest();
        const HWND sizeCombo = dlg.sizeComboForTest();
        REQUIRE(fontCombo != nullptr);
        REQUIRE(sizeCombo != nullptr);
        // 控件契约：类 COMBOBOX（系统注册名 "ComboBox"，比较不区分大小写——
        // e2e FindWindow 定位同样不区分大小写）、ID 100/101、对话框直接子窗口
        wchar_t cls[64] = {};
        REQUIRE(GetClassNameW(fontCombo, cls, 64) > 0);
        CHECK(_wcsicmp(cls, L"COMBOBOX") == 0);
        CHECK(GetDlgCtrlID(fontCombo) == 100);
        CHECK(GetDlgCtrlID(sizeCombo) == 101);
        CHECK(GetParent(fontCombo) == hwnd);
        CHECK(GetParent(sizeCombo) == hwnd);
        // 内嵌编辑框（e2e 驱动入口）：存在、属组合框、预填文本
        REQUIRE(dlg.fontEditForTest() != nullptr);
        REQUIRE(dlg.sizeEditForTest() != nullptr);
        CHECK(GetParent(dlg.fontEditForTest()) == fontCombo);
        CHECK(EditText(dlg.fontEditForTest()) == L"Consolas");
        CHECK(EditText(dlg.sizeEditForTest()) == L"11");
        CHECK(dlg.statusTextForTest().empty());
        // 程序性预填不触发展开（enChangeGuard_ 抑制，TC-113 前置口径）
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK_FALSE(Dropped(fontCombo));
        CHECK_FALSE(Dropped(sizeCombo));
        // 项数 = 枚举族数 / 16 预设档位
        CHECK(SendMessageW(fontCombo, CB_GETCOUNT, 0, 0) == total);
        CHECK(SendMessageW(sizeCombo, CB_GETCOUNT, 0, 0) == 16);
        CHECK(dlg.listItemCountForTest() == -1);  // 未展开：无展开中列表可查
        // 内嵌编辑框高度 = 编辑区行高 Scale(28)（随 DPI；行高经 CB_SETITEMHEIGHT
        // 设置后系统按值生成编辑框——原生实测；组合框另以 CB_GETITEMHEIGHT 回读
        // 同值，列表行高同口径）
        const UINT dpi = WindowDpi(fontCombo);
        RECT er{};
        GetWindowRect(dlg.fontEditForTest(), &er);
        CHECK((er.bottom - er.top) == Scale(fontdialog_metrics::EditHeight, dpi));
        CHECK(static_cast<int>(SendMessageW(fontCombo, CB_GETITEMHEIGHT,
                                            static_cast<WPARAM>(-1), 0)) ==
              Scale(fontdialog_metrics::EditHeight, dpi));
        CHECK(static_cast<int>(SendMessageW(fontCombo, CB_GETITEMHEIGHT, 0, 0)) ==
              Scale(fontdialog_metrics::DropdownRowHeight, dpi));
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);                   // 回调恰一次
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // Esc：参数原样不写回
    CHECK_FALSE(dlg.active());
    CHECK(dlg.dialogWindowForTest() == nullptr);   // 关闭后句柄清理
    CHECK(dlg.fontComboForTest() == nullptr);
    CHECK(dlg.fontEditForTest() == nullptr);
}

TEST_CASE("FontDialog 原生组合框合法输入确定写回（族名归一枚举拼写）（TC-035）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        // 程序性 WM_SETTEXT（小写输入）：不触发键入自动展开，确定时校验归一
        SetWindowTextW(dlg.fontEditForTest(), L"consolas");
        CHECK_FALSE(dlg.listVisibleForTest());
        SetWindowTextW(dlg.sizeEditForTest(), L"14");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 确定
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel.family == CanonicalFontFamily(L"consolas").value_or(L""));  // 枚举拼写
    CHECK(run.sel.family == L"Consolas");
    CHECK(run.sel.sizePt == 14);
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog 原生组合框 Esc 取消不写回（TC-036）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"微软雅黑");
        SetWindowTextW(dlg.sizeEditForTest(), L"20");
        CHECK_FALSE(dlg.listVisibleForTest());  // 程序性写入不展开
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);  // 取消
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消：不写回、不改变设置
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog 原生组合框未安装族名：不关闭 + 状态行错误 + 焦点回字体框（TC-037）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"NoSuchFont-XYZ");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        CHECK(dlg.active());
        CHECK(IsWindow(dlg.dialogWindowForTest()));  // 不关闭
        CHECK(dlg.statusTextForTest() == L"字体「NoSuchFont-XYZ」未安装，请从列表中选择");
        CHECK(GetFocus() == dlg.fontEditForTest());  // 焦点回首个非法框（内嵌编辑框）
        // 随后 Esc 关闭：返回 false 且参数不变
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 原生组合框大小越界：不关闭 + 状态行错误 + 焦点回大小框（TC-038）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"Consolas");
        SetWindowTextW(dlg.sizeEditForTest(), L"80");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        CHECK(dlg.active());  // 不关闭（字体先校验通过，大小失败）
        CHECK(dlg.statusTextForTest() == L"大小须为 6 到 72 的整数");
        CHECK(GetFocus() == dlg.sizeEditForTest());
        // 修正大小后确定（程序性写入不展开；收起态 Enter 直达确定）
        SetWindowTextW(dlg.sizeEditForTest(), L"16");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel.sizePt == 16);
    CHECK(run.sel.family == L"Consolas");
}

TEST_CASE("FontDialog 原生组合框收起态 ↓ 展开与展开态 ↓ 原生移动（TC-039/TC-114）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND fontEdit = dlg.fontEditForTest();
        const HWND fontCombo = dlg.fontComboForTest();
        // 收起态 ↓：展开并吞掉
        SendMessageW(fontEdit, WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        CHECK(Dropped(fontCombo));
        const int sel0 = dlg.listSelectedForTest();
        REQUIRE(sel0 >= 0);  // 展开即高亮当前输入对应项
        CHECK(dlg.listItemForTest(sel0) == L"Consolas");
        // 展开态 ↓：放行原生，系统移动高亮（递增）
        SendMessageW(fontEdit, WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());  // 仍展开
        CHECK(dlg.listSelectedForTest() == sel0 + 1);
        // Esc 两连发（焦点在字体框）：先收起展开下拉、再取消关闭
        SendMessageW(fontEdit, WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        // 收起态 ↑ 与 ↓ 同代码路径展开（F-5 补钉）
        SendMessageW(fontEdit, WM_KEYDOWN, VK_UP, 0);
        CHECK(Dropped(fontCombo));
        CHECK(dlg.listVisibleForTest());
        SendMessageW(fontEdit, WM_KEYDOWN, VK_ESCAPE, 0);  // 收起
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(fontEdit, WM_KEYDOWN, VK_ESCAPE, 0);  // 取消关闭
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
}

TEST_CASE("FontDialog 原生组合框展开态 Enter 收起不关、再 Enter 确定（TC-040/TC-115）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND fontEdit = dlg.fontEditForTest();
        SendMessageW(fontEdit, WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        const int selIdx = dlg.listSelectedForTest();
        REQUIRE(selIdx >= 0);
        const std::wstring highlighted = dlg.listItemForTest(selIdx);
        SendMessageW(fontEdit, WM_KEYDOWN, VK_RETURN, 0);
        CHECK_FALSE(dlg.listVisibleForTest());  // 下拉收起
        CHECK(dlg.active());                    // 对话框不关
        CHECK(EditText(fontEdit) == highlighted);  // 编辑区 = 高亮项
        SendMessageW(fontEdit, WM_KEYDOWN, VK_RETURN, 0);  // 再 Enter：确定
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel.family == L"Consolas");
}

TEST_CASE("FontDialog 原生组合框展开态 Esc 仅收起、再 Esc 取消（TC-041/TC-116）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());  // 仅收起
        CHECK(dlg.active());                    // 对话框不关
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 原生组合框 Tab/Shift+Tab 流转与展开态收起（TC-043/TC-117）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    // 第 1 轮：循环流转 + 展开态 Tab 收起下拉并流转
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        CHECK(GetFocus() == dlg.fontEditForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.sizeEditForTest());
        // Shift+Tab 反向：大小框 → 字体框
        SendShiftTab(dlg.sizeEditForTest());
        CHECK(GetFocus() == dlg.fontEditForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.sizeEditForTest());  // 再次正向到大小框
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == hwnd);  // 确定按钮（虚拟焦点：对话框窗口持键）
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == hwnd);  // 取消按钮
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.fontEditForTest());  // 循环回字体框
        // 展开态 Tab：收起下拉并流转
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(GetFocus() == dlg.sizeEditForTest());
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);

    // 第 2 轮：Tab×2 → 确定（虚拟焦点）→ Enter 触发确定
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    FontRun run2 = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK(run2.accepted);
    CHECK(run2.closedCount == 1);
    CHECK(run2.sel == FontSelection{L"Consolas", 11});

    // 第 3 轮：Tab×3 → 取消 → Space 触发取消
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_SPACE, 0);
    };
    FontRun run3 = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run3.accepted);
    CHECK(run3.closedCount == 1);
    CHECK(run3.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

TEST_CASE("FontDialog 原生组合框大小框 ↓：展开高亮当前值、原生移动、提交档位（TC-044）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND sizeEdit = dlg.sizeEditForTest();
        const HWND sizeCombo = dlg.sizeComboForTest();
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        CHECK(SendMessageW(sizeCombo, CB_GETCOUNT, 0, 0) == 16);  // 预设档位数
        CHECK(dlg.listSelectedForTest() == 3);    // 展开即高亮当前值 "11"（第 4 档）
        CHECK(dlg.listItemForTest(3) == L"11");
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listSelectedForTest() == 4);    // 原生移动
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_RETURN, 0);  // 收起；文本 = 高亮档位
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(EditText(sizeEdit) == L"12");
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_RETURN, 0);  // 确定
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel.sizePt == 12);
}

TEST_CASE("FontDialog 原生组合框展开态列表外点击收起且不触发确定（TC-045/TC-119）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        REQUIRE(dlg.listVisibleForTest());
        // 展开期的鼠标捕获归系统下拉列表窗口（ComboLBox，线程级顶层弹出窗口；
        // 本机实测无 owner，互斥展开 → 按「线程内可见的 ComboLBox」归属）——
        // 列表外点击由系统捕获路径收口。离屏驱动：向捕获方（列表窗口）投递
        // 客户区外坐标的 WM_LBUTTONDOWN/UP（捕获期鼠标消息带窗口坐标换算的
        // 客户坐标，越界值合法）
        const HWND listBox = DroppedListWindow();
        REQUIRE(listBox != nullptr);  // 系统下拉列表窗口：线程内可见的唯一 ComboLBox
        SendMessageW(listBox, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(-100, -100));
        SendMessageW(listBox, WM_LBUTTONUP, 0, MAKELPARAM(-100, -100));
        CHECK_FALSE(dlg.listVisibleForTest());   // 列表收起（系统捕获路径）
        CHECK(dlg.active());                     // 对话框未关闭
        CHECK(dlg.statusTextForTest().empty());  // 未触发确定（无校验错误）
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 原生组合框打开期间宿主保持可用、关闭后仍启用（TC-046 反转）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    REQUIRE(IsWindowEnabled(host.hwnd));
    FontDialog dlg;
    dlg.onOpened = [&]() {
        CHECK(IsWindowEnabled(host.hwnd));  // 非模态：打开期间宿主保持可用
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(IsWindowEnabled(host.hwnd));  // 关闭后仍启用（原模态禁用语义反转）
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog 原生组合框 WM_DPICHANGED 重建：Scale 几何/收起/零 GDI 泄漏（TC-047/TC-122）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        // 采样点放重建轮前后：open 整轮的 GetGuiResources 差值含系统侧
        // 对象（EDIT caret / DWM / 主题句柄），不宜做硬断言；字体重建轮只有
        // DeleteObject/CreateFontW，泄漏立即暴露
        const auto gdi = [&] {
            return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        };
        // 组合框几何：宽 = 标签列右缘 → 右内边距；收起态窗口高 = 编辑区行高 +
        // 系统边框（本机实测 6px 设备像素，100%/200% 同值，不随 DPI 缩放——
        // 下拉列表高由 CB_SETMINVISIBLE × 列表行高驱动，展开时由系统定）
        const auto checkComboGeometry = [&](UINT dpi) {
            const int expectW = Scale(fontdialog_metrics::Width, dpi) -
                                2 * Scale(fontdialog_metrics::PaddingH, dpi) -
                                Scale(fontdialog_metrics::LabelWidth, dpi);
            const int expectH = Scale(fontdialog_metrics::EditHeight, dpi) + 6;
            RECT cr{};
            GetWindowRect(dlg.fontComboForTest(), &cr);
            CHECK((cr.right - cr.left) == expectW);
            CHECK((cr.bottom - cr.top) == expectH);
            RECT sr{};
            GetWindowRect(dlg.sizeComboForTest(), &sr);
            CHECK((sr.right - sr.left) == expectW);
            CHECK((sr.bottom - sr.top) == expectH);
            // 内嵌编辑框高度 = Scale(28)（重建后仍随 DPI）
            RECT er{};
            GetWindowRect(dlg.fontEditForTest(), &er);
            CHECK((er.bottom - er.top) == Scale(fontdialog_metrics::EditHeight, dpi));
        };
        // 展开一次再收起过站：原生组合框首次展开会惰性分配系统侧对象（下拉
        // 列表窗口/caret 等，实测净增 2 且收起后保留）——先过站再取基线，
        // 后续 DPI 重建轮的差值才只反映本对话框的字体/画刷重建
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        const DWORD gdiBefore = gdi();
        // 模拟 DPI 100% → 200%（wParam HIWORD = y dpi = 192）
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(192, 192), 0);
        RECT after{};
        GetWindowRect(hwnd, &after);
        CHECK((after.right - after.left) == Scale(fontdialog_metrics::Width, 192));
        CHECK_FALSE(dlg.listVisibleForTest());  // 展开中的下拉在 DPI 变化时收起
        checkComboGeometry(192);
        CHECK(gdi() == gdiBefore);  // 重建轮零净增（旧字体删除无泄漏）
        // 再回 100% 一轮：二次重建同样零净增（防每轮字体累积泄漏）
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(96, 96), 0);
        GetWindowRect(hwnd, &after);
        CHECK((after.right - after.left) == Scale(fontdialog_metrics::Width, 96));
        checkComboGeometry(96);
        CHECK(gdi() == gdiBefore);
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
}

TEST_CASE("FontDialog 原生组合框应用失活时收起展开下拉（F2/TC-123）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        // 展开字体下拉 → 应用失活（WM_ACTIVATEAPP wParam=FALSE）→ 系统下拉收起；
        // 捕获被夺收口不再适用（捕获归系统下拉列表，不经对话框——原 F2 的
        // 「测试侧抢捕获」子场景随自绘列表移除）
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(hwnd, WM_ACTIVATEAPP, FALSE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(dlg.active());  // 对话框不关
        // Esc 关闭（此时下拉已收，Esc 直达取消）
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

// —— 键入定位与箭头点击（TC-111/112/113/118/121 新增；原生组合框语义）——

TEST_CASE("FontDialog 原生组合框键入定位：C → Con（TC-111/TC-112）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    const std::vector<std::wstring> fams = EnumerateFontFamilies();
    dlg.onOpened = [&]() {
        const HWND fontEdit = dlg.fontEditForTest();
        // TC-111：全选后投递 WM_CHAR 'C'（用户键入路径）
        SendMessageW(fontEdit, EM_SETSEL, 0, -1);
        TypeChar(fontEdit, L'C');
        CHECK(dlg.listVisibleForTest());  // 首键入自动展开（DEC-020）
        std::wstring expectFirstC;
        for (const std::wstring& f : fams) {
            if (!f.empty() && _wcsnicmp(f.c_str(), L"C", 1) == 0) {
                expectFirstC = f;  // 枚举序首个 C 前缀族
                break;
            }
        }
        CHECK_FALSE(expectFirstC.empty());
        const int selC = dlg.listSelectedForTest();
        REQUIRE(selC >= 0);
        CHECK(dlg.listItemForTest(selC) == expectFirstC);
        // TC-112：继续键入 'o'、'n'
        TypeChar(fontEdit, L'o');
        TypeChar(fontEdit, L'n');
        CHECK(dlg.listVisibleForTest());  // 仍展开
        std::wstring expectCon;
        for (const std::wstring& f : fams) {
            if (f.size() >= 3 && _wcsnicmp(f.c_str(), L"Con", 3) == 0) {
                expectCon = f;  // 枚举序首个 Con 前缀族
                break;
            }
        }
        const int selCon = dlg.listSelectedForTest();
        REQUIRE(selCon >= 0);
        CHECK(dlg.listItemForTest(selCon) == expectCon);
        CHECK(expectCon == L"Consolas");  // Win10/11 自带（冗余校验）
        // 编辑区文本 = 键入前缀（WM_CHAR 拦截路径自管理文本：定位高亮移动、
        // 键入串保留——与测试用例 TC-112 口径一致）
        CHECK(EditText(fontEdit) == L"Con");
        // Esc 两连发（焦点在字体框）：先收起下拉、再取消关闭
        SendMessageW(fontEdit, WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(fontEdit, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

TEST_CASE("FontDialog 原生组合框 WM_SETTEXT 预填不触发展开（TC-113）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        // open 预填路径（enChangeGuard_ 抑制）：打开即未展开
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK_FALSE(Dropped(dlg.fontComboForTest()));
        CHECK_FALSE(Dropped(dlg.sizeComboForTest()));
        // 测试侧程序性 WM_SETTEXT 同属程序写入：不触发键入自动展开
        SetWindowTextW(dlg.fontEditForTest(), L"Consolas");
        CHECK_FALSE(dlg.listVisibleForTest());
        SetWindowTextW(dlg.sizeEditForTest(), L"11");
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 原生组合框非 WM_CHAR 编辑路径不自动展开（TC-124）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND fontEdit = dlg.fontEditForTest();
        const HWND fontCombo = dlg.fontComboForTest();
        // 粘贴/剪切/Del/撤销等非 WM_CHAR 编辑路径的离屏复刻：EM_REPLACESEL
        // 替换全选写入。实测（本机 Win11）：EM_REPLACESEL 经内嵌 EDIT 产生
        // EN_CHANGE 并被组合框转发为 CBN_EDITCHANGE（展开态复测时组合框会
        // 清除列表选中 CB_GETCURSEL，证明该链路存在）；调整后的对话框在此
        // 路径仅按编辑区文本刷新预览、不自动展开（DEC-020 仅键入字符路径），
        // 写入文本不会被展开重同步覆盖
        SendMessageW(fontEdit, EM_SETSEL, 0, -1);
        SendMessageW(fontEdit, EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(L"Segoe UI"));
        CHECK_FALSE(Dropped(fontCombo));        // 不自动展开（CBN_EDITCHANGE 收口）
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(EditText(fontEdit) == L"Segoe UI");  // 文本保留（无重同步覆盖）
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

TEST_CASE("FontDialog 原生组合框箭头区点击展开/收起（TC-118）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        const HWND fontCombo = dlg.fontComboForTest();
        // 箭头区：组合框右端、宽 SM_CXVSCROLL；y 取编辑区行高中点（客户区坐标）
        RECT cr{};
        GetClientRect(fontCombo, &cr);
        const int editH = static_cast<int>(
            SendMessageW(fontCombo, CB_GETITEMHEIGHT, static_cast<WPARAM>(-1), 0));
        const int cxV = GetSystemMetrics(SM_CXVSCROLL);
        const LPARAM arrow = MAKELPARAM(cr.right - cxV / 2, editH / 2);
        // 第 1 次按下/抬起 → 展开
        SendMessageW(fontCombo, WM_LBUTTONDOWN, MK_LBUTTON, arrow);
        SendMessageW(fontCombo, WM_LBUTTONUP, 0, arrow);
        CHECK(dlg.listVisibleForTest());
        // 下拉列表高由 CB_SETMINVISIBLE(可见行数常量 12) × 列表行高驱动：
        // 列表窗口至少完整容纳 12 行（滚动条可浏览全部字体）
        {
            const HWND listBox = DroppedListWindow();
            REQUIRE(listBox != nullptr);
            RECT lr{};
            GetWindowRect(listBox, &lr);
            CHECK((lr.bottom - lr.top) >= fontdialog_metrics::DropdownRows *
                        Scale(fontdialog_metrics::DropdownRowHeight,
                              WindowDpi(fontCombo)));
        }
        // 第 2 次按下/抬起 → 收起
        SendMessageW(fontCombo, WM_LBUTTONDOWN, MK_LBUTTON, arrow);
        SendMessageW(fontCombo, WM_LBUTTONUP, 0, arrow);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(dlg.active());                     // 未触发确定/取消
        CHECK(dlg.statusTextForTest().empty());
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 原生组合框大小框键入 '2' 定位首个 2 前缀档位（TC-121）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND sizeEdit = dlg.sizeEditForTest();
        // 全选后键入 '2'：自动展开且定位首个 '2' 前缀档位（"20"，第 9 档）
        SendMessageW(sizeEdit, EM_SETSEL, 0, -1);
        TypeChar(sizeEdit, L'2');
        CHECK(dlg.listVisibleForTest());
        const int sel = dlg.listSelectedForTest();
        REQUIRE(sel >= 0);
        CHECK(dlg.listItemForTest(sel) == L"20");
        // Esc 两连发（焦点在大小框）：先收起下拉、再取消关闭
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(sizeEdit, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

// —— 补测（独立测试 T 轮追加）：DEC-023 成立前提「展开后焦点仍在内嵌编辑框」
// 的进程内钉住，与非 WM_CHAR 编辑路径（EM_REPLACESEL，粘贴/剪切/Del/撤销的
// 离屏复刻）在收起/展开双态下的行为（DEC-024 / I1 实测结论复核；TC-124 的
// 扩展口径：未安装族名 + 展开态）——

TEST_CASE("FontDialog 原生组合框展开后焦点仍在内嵌编辑框 + 非 WM_CHAR 写入双态不收起不展开（DEC-023/DEC-024 补充）",
          "[ui][fontdialog]") {
    // 第 1 轮：展开后焦点钉在内嵌编辑框（真实键盘路由可抵达 WM_CHAR 键入的
    // 前提）；展开态 EM_REPLACESEL → 不收起、文本不被展开重同步覆盖
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        CHECK(GetFocus() == dlg.fontEditForTest());  // DEC-023 前提：焦点未迁移
        // 展开态写入未安装族名：不收起、文本保持
        SendMessageW(dlg.fontEditForTest(), EM_SETSEL, 0, -1);
        SendMessageW(dlg.fontEditForTest(), EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(L"NoSuchFont-XYZ"));
        CHECK(Dropped(dlg.fontComboForTest()));
        CHECK(EditText(dlg.fontEditForTest()) == L"NoSuchFont-XYZ");
        // 展开态写入已安装族名：同样不收起、文本保持
        SendMessageW(dlg.fontEditForTest(), EM_SETSEL, 0, -1);
        SendMessageW(dlg.fontEditForTest(), EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(L"Segoe UI"));
        CHECK(Dropped(dlg.fontComboForTest()));
        CHECK(EditText(dlg.fontEditForTest()) == L"Segoe UI");
        // Esc 两连发（焦点在字体框）：先收起下拉、再取消关闭
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回

    // 第 2 轮：收起态 EM_REPLACESEL 未安装族名 → 不自动展开、文本保持；确定
    // 校验按编辑区文本报错并回焦点（校验链路按文本的间接验证；预览绘制无
    // 测试钩子，见测试报告说明）
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), EM_SETSEL, 0, -1);
        SendMessageW(dlg.fontEditForTest(), EM_REPLACESEL, TRUE,
                     reinterpret_cast<LPARAM>(L"NoSuchFont-XYZ"));
        CHECK_FALSE(Dropped(dlg.fontComboForTest()));  // 不自动展开（DEC-024）
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(EditText(dlg.fontEditForTest()) == L"NoSuchFont-XYZ");  // 文本保持
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 确定
        CHECK(dlg.active());  // 未安装族名：不关闭
        CHECK_FALSE(dlg.statusTextForTest().empty());  // 状态行错误
        CHECK(GetFocus() == dlg.fontEditForTest());  // 焦点回首个非法框
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run2 = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run2.accepted);
    CHECK(run2.closedCount == 1);
    CHECK(run2.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

// TC-125U：onEditChar 的「键入无前缀匹配 → 自动收起」分支补钉（F-3；编号用
// TC-125U 避免与用例文档的 TC-125（verify-font-selftest.ps1，e2e）冲突）。
TEST_CASE("FontDialog 原生组合框键入无前缀匹配自动收起（TC-125U）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    const std::vector<std::wstring> fams = EnumerateFontFamilies();
    dlg.onOpened = [&]() {
        const HWND fontEdit = dlg.fontEditForTest();
        const HWND fontCombo = dlg.fontComboForTest();
        // 动态构造确定不存在的前缀：'C' + 首个使 "C"+ch 不前缀匹配任何族
        // 的字符（拉丁稀疏位 + 非拉丁区候选；动态校验保证不依赖具体机器
        // 字体清单，换机仍稳健）
        const auto hasPrefix = [&](const std::wstring& p) {
            for (const std::wstring& f : fams) {
                if (f.size() >= p.size() &&
                    _wcsnicmp(f.c_str(), p.c_str(), p.size()) == 0) {
                    return true;
                }
            }
            return false;
        };
        wchar_t bogus = 0;
        for (const wchar_t* p = L"zq€αΩ한"; *p; ++p) {
            if (!hasPrefix(std::wstring(L"C") + *p)) {
                bogus = *p;
                break;
            }
        }
        REQUIRE(bogus != 0);  // 候选字符不可能全部撞上既有族名
        // 逐字键入 'C'：展开且高亮首个 C 前缀族
        SendMessageW(fontEdit, EM_SETSEL, 0, -1);
        TypeChar(fontEdit, L'C');
        CHECK(Dropped(fontCombo));
        CHECK(dlg.listVisibleForTest());
        CHECK(dlg.listSelectedForTest() >= 0);
        // 继续键入使前缀无匹配：下拉自动收起（onEditChar 无匹配收口分支）
        TypeChar(fontEdit, bogus);
        CHECK_FALSE(Dropped(fontCombo));
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(EditText(fontEdit) == (std::wstring(L"C") + bogus));  // 键入前缀保留
        CHECK(dlg.active());  // 对话框未关闭
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontRun run = OpenFontAndWait(dlg, host.hwnd, FontSelection{L"Consolas", 11});
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(run.sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

// ---------------------------------------------------------------------------
// 弹窗非模态化新增用例（需求-弹窗非模态化，测试用例 TC-M01~M09）：非模态
// open 立即返回、宿主保持可用、owner 归属、重复 open 幂等、提示队列依次
// 显示、模态确认框原语义回归（TC-M06）、GDI 稳定（TC-M07）、打开期间切主题
//（TC-M08）、宿主销毁静默路径与 close 幂等（TC-M09）。
// 防扰沿用本 TU 既有约定：离屏宿主（-32000）+ WS_EX_NOACTIVATE，驱动全部
// SendMessage 同步完成（close 同步销毁 + 回调，泵谓词立即成立）。
// ---------------------------------------------------------------------------

namespace {

// 线程内指定窗口类的窗口计数（TC-M04「同窗口类计数 == 1」观测入口；
// 口径同 FontDialog 段 DroppedListWindow 的线程枚举）
struct ClassCountCtx {
    const wchar_t* cls;
    int count;
};
BOOL CALLBACK CountClassProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<ClassCountCtx*>(lp);
    wchar_t buf[64] = {};
    if (GetClassNameW(hwnd, buf, 64) && lstrcmpW(buf, ctx->cls) == 0) ++ctx->count;
    return TRUE;
}
int CountThreadWindowsOfClass(const wchar_t* cls) {
    ClassCountCtx ctx{cls, 0};
    EnumThreadWindows(GetCurrentThreadId(), CountClassProc,
                      reinterpret_cast<LPARAM>(&ctx));
    return ctx.count;
}

// TC-M04/M08/M09 最小桩客户端：SearchDialogClient 各虚函数空实现 + 调用计数
//（OnClosed 观测「用户关闭恰一次 / 宿主销毁不触发」）
class StubSearchClient : public SearchDialogClient {
public:
    std::wstring pattern;
    int closedCount = 0;
    std::wstring GetPattern() override { return pattern; }
    void SetPattern(const std::wstring& p) override { pattern = p; }
    std::wstring GetReplacement() override { return {}; }
    void SetReplacement(const std::wstring&) override {}
    bool GetOption(int) override { return false; }
    void SetOption(int, bool) override {}
    SearchDialogState GetState() override { return {}; }
    void FindNext() override {}
    void FindPrev() override {}
    void SelectCurrent() override {}
    bool SelectionIsCurrentMatch() override { return false; }
    bool ReplaceCurrent() override { return false; }
    int ReplaceAll() override { return 0; }
    void OnClosed() override { ++closedCount; }
};

// 双按钮提示/确认框规格（1=确定默认按钮，2=取消/Esc id）
DialogSpec MakeTwoButtonSpec(const wchar_t* message) {
    DialogSpec spec;
    spec.title = L"测试弹窗";
    spec.message = message;
    spec.buttons = {{L"确定", 1, true}, {L"取消", 2, false}};
    spec.escId = 2;
    return spec;
}

}  // namespace

// TC-M01/TC-M02（FontDialog 侧）：open 立即返回——打开态下宿主保持可用、
// owned 弹层归属宿主；Esc 后 active() 假、回调 (false) 恰一次、各 ForTest
// 句柄清空；Enter 后回调 (true, sel) 写回族名/字号（原 TC-035 等价语义）。
TEST_CASE("FontDialog 非模态：open 立即返回、宿主可用、Esc/Enter 回调恰一次（TC-M01/TC-M02）",
          "[ui][dialog][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    FontRun run;
    run.sel = FontSelection{L"Consolas", 11};  // 初值 = prefill（取消不写回断言口径）

    // —— TC-M01：Esc 取消 ——
    dlg.open(host.hwnd, FontSelection{L"Consolas", 11},
             [&run](bool accepted, const FontSelection& sel) {
                 run.accepted = accepted;
                 if (accepted) run.sel = sel;
                 ++run.closedCount;
             });
    // open 立即返回：对话框已打开且宿主保持可用（模态 EnableWindow(FALSE) 反转）
    CHECK(dlg.active());
    CHECK(IsWindowEnabled(host.hwnd) != FALSE);
    CHECK(GetWindow(dlg.hwnd(), GW_OWNER) == host.hwnd);  // owned 弹层归属宿主
    CHECK(dlg.dialogWindowForTest() == dlg.hwnd());       // 两钩子同一窗口
    SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&run] { return run.closedCount == 1; }));
    CHECK_FALSE(dlg.active());
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);                          // 回调恰一次
    CHECK(run.sel == FontSelection{L"Consolas", 11});     // 取消不写回
    CHECK(dlg.dialogWindowForTest() == nullptr);
    CHECK(dlg.fontComboForTest() == nullptr);
    CHECK(dlg.fontEditForTest() == nullptr);
    CHECK(dlg.sizeEditForTest() == nullptr);

    // —— TC-M02：Enter 确定 ——
    run = FontRun{};
    run.sel = FontSelection{L"Consolas", 11};
    dlg.open(host.hwnd, FontSelection{L"Consolas", 11},
             [&run](bool accepted, const FontSelection& sel) {
                 run.accepted = accepted;
                 if (accepted) run.sel = sel;
                 ++run.closedCount;
             });
    REQUIRE(dlg.active());
    SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
    CHECK(PumpUntil([&run] { return run.closedCount == 1; }));
    CHECK(run.accepted);
    CHECK(run.sel == FontSelection{L"Consolas", 11});     // 确定写回（枚举拼写/字号）
    CHECK(run.closedCount == 1);
    CHECK(dlg.dialogWindowForTest() == nullptr);
}

// TC-M02/TC-M03（NumberingDialog 侧，与测试用例 TC-M03 等价）：open 立即返回
// 同款不变式；Esc 回调 (false) 恰一次；Enter 回调 (true, params) 写回（显式
// 设值，不依赖 DEC-005 记忆态；参数记忆语义由既有用例专测）。
TEST_CASE("NumberingDialog 非模态：open 立即返回、宿主可用、Esc/Enter 回调恰一次（TC-M02/TC-M03）",
          "[ui][dialog][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    NumRun run;
    const auto reopen = [&]() {
        run = NumRun{};
        dlg.open(host.hwnd, [&run](bool accepted, const NumberingParams& params) {
            run.accepted = accepted;
            if (accepted) run.params = params;
            ++run.closedCount;
        });
    };

    reopen();
    CHECK(dlg.active());
    CHECK(IsWindowEnabled(host.hwnd) != FALSE);
    CHECK(GetWindow(dlg.hwnd(), GW_OWNER) == host.hwnd);

    // Esc 取消
    SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&run] { return run.closedCount == 1; }));
    CHECK_FALSE(dlg.active());
    CHECK_FALSE(run.accepted);
    CHECK(run.closedCount == 1);
    CHECK(dlg.dialogWindowForTest() == nullptr);
    CHECK(dlg.startEditForTest() == nullptr);

    // Enter 确定：显式设置 5/2，回调写回
    reopen();
    REQUIRE(dlg.active());
    SetWindowTextW(dlg.startEditForTest(), L"5");
    SetWindowTextW(dlg.stepEditForTest(), L"2");
    SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
    CHECK(PumpUntil([&run] { return run.closedCount == 1; }));
    CHECK(run.accepted);
    CHECK(run.params.start == 5);
    CHECK(run.params.step == 2);
    CHECK(run.closedCount == 1);
}

// TC-M04（需求-弹窗非模态化）：已打开时重复 open——同窗口类计数为 1、不重建、
// 不覆盖用户输入、不替换回调，置前并聚焦首个输入框（Search/Font/Numbering 各一）。
TEST_CASE("重复 open：同窗口类计数 1、输入不覆盖、回调不替换、焦点回首框（TC-M04）",
          "[ui][dialog][search][fontdialog][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);

    // —— SearchDialog（桩客户端）——
    {
        StubSearchClient client;
        SearchDialog dlg;
        dlg.setClient(&client);
        dlg.open(host.hwnd, false);
        REQUIRE(dlg.active());
        SetWindowTextW(dlg.findEditForTest(), L"xyz");  // EN_CHANGE → SetPattern
        dlg.open(host.hwnd, false);  // 重复 open：不重建、不覆盖输入
        CHECK(CountThreadWindowsOfClass(L"QcnoteSearchDialogWindow") == 1);
        CHECK(dlg.active());
        CHECK(EditText(dlg.findEditForTest()) == L"xyz");  // 输入未被覆盖
        CHECK(client.pattern == L"xyz");
        CHECK(GetFocus() == dlg.findEditForTest());        // 聚焦查找框
        SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK(PumpUntil([&dlg] { return !dlg.active(); }));
        CHECK(client.closedCount == 1);                    // OnClosed 恰一次
    }

    // —— FontDialog ——
    {
        FontDialog dlg;
        FontRun run;
        int secondCbCount = 0;
        dlg.open(host.hwnd, FontSelection{L"Consolas", 11},
                 [&run](bool accepted, const FontSelection& sel) {
                     run.accepted = accepted;
                     if (accepted) run.sel = sel;
                     ++run.closedCount;
                 });
        REQUIRE(dlg.active());
        SetWindowTextW(dlg.fontEditForTest(), L"Segoe UI");  // 程序性写入（不展开）
        dlg.open(host.hwnd, FontSelection{L"Arial", 20},     // 不同 prefill 不覆盖输入
                 [&secondCbCount](bool, const FontSelection&) { ++secondCbCount; });
        CHECK(CountThreadWindowsOfClass(L"QcnoteFontDialog") == 1);
        CHECK(EditText(dlg.fontEditForTest()) == L"Segoe UI");
        CHECK(GetFocus() == dlg.fontEditForTest());          // 聚焦字体框
        SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK_FALSE(run.accepted);
        CHECK(secondCbCount == 0);                           // 回调未被替换（原回调恰一次）
    }

    // —— NumberingDialog ——
    {
        NumberingDialog dlg;
        NumRun run;
        int secondCbCount = 0;
        dlg.open(host.hwnd, [&run](bool accepted, const NumberingParams& params) {
            run.accepted = accepted;
            if (accepted) run.params = params;
            ++run.closedCount;
        });
        REQUIRE(dlg.active());
        SetWindowTextW(dlg.startEditForTest(), L"9");
        dlg.open(host.hwnd,
                 [&secondCbCount](bool, const NumberingParams&) { ++secondCbCount; });
        CHECK(CountThreadWindowsOfClass(L"QcnoteNumberingDialogWindow") == 1);
        CHECK(EditText(dlg.startEditForTest()) == L"9");     // 输入未被覆盖
        CHECK(GetFocus() == dlg.startEditForTest());         // 聚焦起始值框
        SendMessageW(dlg.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK(run.accepted);
        CHECK(run.params.start == 9);                        // 原回调收到写回值
        CHECK(secondCbCount == 0);
    }
}

// TC-M05（需求-弹窗非模态化）：DialogHost::show 非模态提示——不禁用宿主；
// 同一实例已有提示在显示时第二条入队（queuedCountForTest()==1），第一条关闭
// 后自动接续显示；Enter 得 onClosed(默认按钮 id)，Esc 得 onClosed(escId)；
// 窗口类名为 QcnoteNoticeWindow（A5：与模态框类名独立可区分）。
TEST_CASE("DialogHost 非模态提示：不禁用宿主、两条依次显示、Enter/Esc 回调 id（TC-M05）",
          "[ui][dialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    DialogHost notices;
    int closedCount = 0;
    int lastId = 0;
    const auto onClose = [&](int id) {
        ++closedCount;
        lastId = id;
    };

    notices.show(host.hwnd, MakeTwoButtonSpec(L"第一条提示"), onClose);
    CHECK(notices.active());
    CHECK(IsWindowEnabled(host.hwnd) != FALSE);          // 不禁用宿主
    CHECK(notices.queuedCountForTest() == 0);
    {
        wchar_t cls[64] = {};
        GetClassNameW(notices.hwnd(), cls, 64);
        CHECK(std::wstring(cls) == L"QcnoteNoticeWindow");
    }

    notices.show(host.hwnd, MakeTwoButtonSpec(L"第二条提示"), onClose);  // 入队
    CHECK(notices.queuedCountForTest() == 1);
    CHECK(IsWindowEnabled(host.hwnd) != FALSE);

    // Enter 关闭第一条：onClosed(默认按钮 id=1)，第二条自动接续显示
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
    CHECK(PumpUntil([&] { return closedCount == 1 && notices.active(); }));
    CHECK(lastId == 1);
    CHECK(notices.queuedCountForTest() == 0);

    // Esc 关闭第二条：onClosed(escId=2)
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&] { return closedCount == 2 && !notices.active(); }));
    CHECK(lastId == 2);
    CHECK(notices.queuedCountForTest() == 0);
    CHECK(notices.lastResultForTest() == 2);
}

// TC-M06（需求-弹窗非模态化）：DialogHost::showModal 原语义回归——决策类
// 确认框模态期间宿主禁用（EnableWindow(FALSE)），Esc 关闭后恢复启用。
TEST_CASE("DialogHost showModal：模态期间宿主禁用、关闭后恢复（TC-M06）",
          "[ui][dialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    REQUIRE(IsWindowEnabled(host.hwnd));
    DialogHost modal;
    const DialogSpec spec = MakeTwoButtonSpec(L"确认框");
    modal.onOpened = [&]() {
        CHECK_FALSE(IsWindowEnabled(host.hwnd));  // 模态期间宿主被禁用（原语义）
        SendMessageW(modal.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    const int result = modal.showModal(host.hwnd, spec);
    CHECK(result == spec.escId);              // Esc → escId
    CHECK(IsWindowEnabled(host.hwnd));        // 关闭后恢复启用
    CHECK_FALSE(modal.active());
    CHECK(modal.dialogWindowForTest() == nullptr);
}

// TC-M07（需求-弹窗非模态化）：三个工具对话框 open/close 循环 3 次，GDI 对象
// 数（GetGuiResources GR_GDIOBJECTS）不增。Font 用例不展开下拉（首次展开会
// 惰性分配系统侧对象、实测净增 +2 且收起后保留——TC-047 同款口径）。每类先
// 热身一轮，一次性系统侧分配计入基线，再取基线循环断言。
TEST_CASE("GDI 对象数：open/close 循环不增（TC-M07）",
          "[ui][dialog][fontdialog][numbering][search]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    const auto gdi = [] { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
    const auto pumpAll = [] {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    // —— 热身一轮（一次性系统侧分配不计入循环断言）——
    {
        FontDialog fd;
        FontRun warm = OpenFontAndWait(fd, host.hwnd, FontSelection{L"Consolas", 11});
        CHECK_FALSE(warm.accepted);
        NumberingDialog nd;
        NumRun warmN = OpenNumberingAndWait(nd, host.hwnd);
        CHECK_FALSE(warmN.accepted);
        StubSearchClient warmClient;
        SearchDialog sd;
        sd.setClient(&warmClient);
        sd.open(host.hwnd, false);
        REQUIRE(sd.active());
        sd.close();
        REQUIRE_FALSE(sd.active());
        pumpAll();
    }
    const DWORD baseline = gdi();

    for (int i = 0; i < 3; ++i) {
        FontDialog fd;
        FontRun r = OpenFontAndWait(fd, host.hwnd, FontSelection{L"Consolas", 11});
        CHECK_FALSE(r.accepted);
        NumberingDialog nd;
        NumRun rn = OpenNumberingAndWait(nd, host.hwnd);
        CHECK_FALSE(rn.accepted);
        StubSearchClient client;
        SearchDialog sd;
        sd.setClient(&client);
        sd.open(host.hwnd, false);
        REQUIRE(sd.active());
        sd.close();
        REQUIRE_FALSE(sd.active());
    }
    pumpAll();
    CHECK(gdi() == baseline);
}

// TC-M08（需求-弹窗非模态化）：四类对话框打开期间切主题——SetTheme +
// onThemeChanged 后 QueryImmersiveDark 与主题一致；Search/Numbering 经
// WM_CTLCOLOREDIT 取画刷色 == 对应主题 contentBackground（文字 == textPrimary）；
// ApplyDarkExplorerThemeClass 返回 true（uxtheme 路径可用，EDIT 视觉类切换）；
// 双主题 WM_PAINT 完整绘制路径不崩溃（离屏可见窗口可落地，同 Numbering 双主题
// 用例手法）。
TEST_CASE("对话框打开期间切主题：DWM/EDIT 换肤/视觉类返回值/双主题绘制（TC-M08）",
          "[ui][dialog][fontdialog][numbering][search][theme]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    const bool darkBefore = IsDarkTheme();

    // 四类同时打开（非模态语义：同宿主多弹层并存）
    FontDialog fd;
    int fdClosed = 0;
    fd.open(host.hwnd, FontSelection{L"Consolas", 11},
            [&](bool, const FontSelection&) { ++fdClosed; });
    REQUIRE(fd.active());
    NumberingDialog nd;
    int ndClosed = 0;
    nd.open(host.hwnd, [&](bool, const NumberingParams&) { ++ndClosed; });
    REQUIRE(nd.active());
    StubSearchClient client;
    SearchDialog sd;
    sd.setClient(&client);
    sd.open(host.hwnd, false);
    REQUIRE(sd.active());
    DialogHost notices;
    int noticeClosed = 0;
    notices.show(host.hwnd, MakeTwoButtonSpec(L"主题切换中的提示"),
                 [&](int) { ++noticeClosed; });
    REQUIRE(notices.active());

    // WM_CTLCOLOREDIT 采样（哨兵色喂入 → 读回文字/背景画刷色，同既有手法）
    const auto sampleEdit = [&](HWND parent, HWND edit, COLORREF& tx, COLORREF& bk) {
        HDC dc = GetDC(edit);
        REQUIRE(dc != nullptr);
        SetTextColor(dc, RGB(255, 0, 255));
        SetBkColor(dc, RGB(255, 0, 255));
        const LRESULT brush = SendMessageW(parent, WM_CTLCOLOREDIT,
                                           reinterpret_cast<WPARAM>(dc),
                                           reinterpret_cast<LPARAM>(edit));
        tx = GetTextColor(dc);
        LOGBRUSH lb{};
        if (brush) GetObject(reinterpret_cast<HBRUSH>(brush), sizeof(lb), &lb);
        bk = lb.lbColor;
        ReleaseDC(edit, dc);
    };

    for (int round = 0; round < 2; ++round) {
        const bool dark = (round == 0);
        SetTheme(dark);
        fd.onThemeChanged();
        nd.onThemeChanged();
        sd.onThemeChanged();
        notices.onThemeChanged();
        // DWM 沉浸式暗色属性与主题一致
        CHECK(QueryImmersiveDark(fd.hwnd()) == dark);
        CHECK(QueryImmersiveDark(nd.hwnd()) == dark);
        CHECK(QueryImmersiveDark(sd.hwnd()) == dark);
        CHECK(QueryImmersiveDark(notices.hwnd()) == dark);
        // EDIT 视觉样式类切换（uxtheme 动态路径可用：返回 true）
        CHECK(ApplyDarkExplorerThemeClass(sd.findEditForTest(), dark));
        CHECK(ApplyDarkExplorerThemeClass(nd.startEditForTest(), dark));
        // EDIT 换肤：背景画刷/文字色 == 当时主题 contentBackground/textPrimary
        COLORREF sTx = 0, sBk = 0, nTx = 0, nBk = 0;
        sampleEdit(sd.hwnd(), sd.findEditForTest(), sTx, sBk);
        sampleEdit(nd.hwnd(), nd.startEditForTest(), nTx, nBk);
        CHECK(sBk == ToColorRef(CurrentPalette().contentBackground));
        CHECK(sTx == ToColorRef(CurrentPalette().textPrimary));
        CHECK(nBk == ToColorRef(CurrentPalette().contentBackground));
        CHECK(nTx == ToColorRef(CurrentPalette().textPrimary));
        // 双主题 WM_PAINT 完整绘制路径不崩溃
        SendMessageW(fd.hwnd(), WM_PAINT, 0, 0);
        SendMessageW(nd.hwnd(), WM_PAINT, 0, 0);
        SendMessageW(sd.hwnd(), WM_PAINT, 0, 0);
        SendMessageW(notices.hwnd(), WM_PAINT, 0, 0);
        CHECK(IsDarkTheme() == dark);
    }

    SetTheme(darkBefore);  // 恢复进程初始主题（用例隔离）
    // 逐一 Esc 关闭（同步），回调各恰一次
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(sd.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(nd.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(fd.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&] {
        return !fd.active() && !nd.active() && !sd.active() && !notices.active();
    }));
    CHECK(fdClosed == 1);
    CHECK(ndClosed == 1);
    CHECK(noticeClosed == 1);
}

// TC-M09（需求-弹窗非模态化）：宿主销毁路径——对话框打开后 DestroyWindow(host)
//（系统先销毁 owned 窗口）：active() 复位为假、回调不触发、GDI 回基线；对象
// 可再次 open；close() 幂等（连调两次不崩溃、回调恰一次）。SearchDialog 经
// 最小桩客户端验证 Esc 触发 OnClosed 恰一次、宿主销毁时不触发。
TEST_CASE("宿主销毁路径：active 复位、回调不触发、GDI 回基线、close 幂等（TC-M09）",
          "[ui][dialog][fontdialog][numbering][search]") {
    const auto gdi = [] { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
    const auto pumpAll = [] {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    };

    // —— 热身：一次性系统侧分配计入基线（TC-M07 同款口径）——
    {
        NumberingHost warmHost;
        REQUIRE(warmHost.hwnd != nullptr);
        FontDialog fd;
        OpenFontAndWait(fd, warmHost.hwnd, FontSelection{L"Consolas", 11});
        NumberingDialog nd;
        OpenNumberingAndWait(nd, warmHost.hwnd);
        StubSearchClient c;
        SearchDialog sd;
        sd.setClient(&c);
        sd.open(warmHost.hwnd, false);
        sd.close();
        DialogHost n;
        n.show(warmHost.hwnd, MakeTwoButtonSpec(L"热身"), {});
        REQUIRE(n.active());
        n.close();
        REQUIRE_FALSE(n.active());
        pumpAll();
    }

    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    const DWORD baseline = gdi();

    // 四类同时打开
    FontDialog fd;
    int fdClosed = 0;
    fd.open(host.hwnd, FontSelection{L"Consolas", 11},
            [&](bool, const FontSelection&) { ++fdClosed; });
    REQUIRE(fd.active());
    NumberingDialog nd;
    int ndClosed = 0;
    nd.open(host.hwnd, [&](bool, const NumberingParams&) { ++ndClosed; });
    REQUIRE(nd.active());
    StubSearchClient client;
    SearchDialog sd;
    sd.setClient(&client);
    sd.open(host.hwnd, false);
    REQUIRE(sd.active());
    const int closedBefore = client.closedCount;
    DialogHost notices;
    int noticeClosed = 0;
    notices.show(host.hwnd, MakeTwoButtonSpec(L"宿主退出提示"),
                 [&](int) { ++noticeClosed; });
    REQUIRE(notices.active());

    // 宿主销毁：系统先销毁 owned 窗口 → WM_DESTROY 静默路径（不回调）
    DestroyWindow(host.hwnd);
    CHECK(PumpUntil([&] {
        return !fd.active() && !nd.active() && !sd.active() && !notices.active();
    }));
    CHECK(fdClosed == 0);                       // 回调未触发
    CHECK(ndClosed == 0);
    CHECK(client.closedCount == closedBefore);  // OnClosed 未触发
    CHECK(noticeClosed == 0);
    CHECK(fd.dialogWindowForTest() == nullptr);
    CHECK(nd.dialogWindowForTest() == nullptr);
    CHECK(sd.hwnd() == nullptr);
    CHECK(notices.hwnd() == nullptr);
    // 系统销毁后 close()：幂等 no-op、不触发回调
    fd.close();
    nd.close();
    sd.close();
    notices.close();
    CHECK(fdClosed == 0);
    CHECK(ndClosed == 0);
    CHECK(noticeClosed == 0);
    pumpAll();
    CHECK(gdi() == baseline);                   // GDI 回基线

    // 对象可再次 open（新宿主）；正常 close ×2：第一次触发回调、第二次 no-op
    NumberingHost host2;
    REQUIRE(host2.hwnd != nullptr);
    fd.open(host2.hwnd, FontSelection{L"Consolas", 11},
            [&](bool, const FontSelection&) { ++fdClosed; });
    REQUIRE(fd.active());
    nd.open(host2.hwnd, [&](bool, const NumberingParams&) { ++ndClosed; });
    REQUIRE(nd.active());
    sd.open(host2.hwnd, false);
    REQUIRE(sd.active());
    notices.show(host2.hwnd, MakeTwoButtonSpec(L"复用提示"),
                 [&](int) { ++noticeClosed; });
    REQUIRE(notices.active());
    fd.close();
    fd.close();
    nd.close();
    nd.close();
    sd.close();
    sd.close();
    notices.close();
    notices.close();
    CHECK(fdClosed == 1);
    CHECK(ndClosed == 1);
    CHECK(client.closedCount == closedBefore + 1);  // OnClosed 恰一次
    CHECK(noticeClosed == 1);
    CHECK_FALSE(fd.active());
    CHECK_FALSE(nd.active());
    CHECK_FALSE(sd.active());
    CHECK_FALSE(notices.active());
}

// ---------------------------------------------------------------------------
// 累计总审返修补充（决策 A4b/A10/A12；测试用例 TC-M25 / TC-M29 / TC-M30 框架层）：
// 提示入队与模态结束后 drain、Alt+F4 关闭四类非模态弹窗、DisableOwnedPopups /
// RestoreOwnedPopups 共用助手（系统文件对话框 A4b 的直测部分；exe 内
// SystemFileDialogScope 等价路径由 --selftest-search TC-M30 覆盖）。
// ---------------------------------------------------------------------------

namespace {

// 线程 Alt 键状态守卫（仅本线程键状态表，不注入系统输入流）：Alt+F4 以
// WM_SYSKEYDOWN 形态到达时真实 Alt 处于按下态，此处对齐该上下文
struct ScopedAltState {
    BYTE saved[256]{};
    ScopedAltState() {
        GetKeyboardState(saved);
        BYTE ks[256];
        for (int i = 0; i < 256; ++i) ks[i] = saved[i];
        ks[VK_MENU] |= 0x80;
        SetKeyboardState(ks);
    }
    ~ScopedAltState() { SetKeyboardState(saved); }
    ScopedAltState(const ScopedAltState&) = delete;
    ScopedAltState& operator=(const ScopedAltState&) = delete;
};

// 向窗口投递 Alt+F4（WM_SYSKEYDOWN VK_F4，lParam 位 29 = Alt 上下文）
void SendAltF4(HWND target) {
    SendMessageW(target, WM_SYSKEYDOWN, VK_F4, static_cast<LPARAM>(1) << 29);
}

}  // namespace

// TC-M25（决策 A1/A4）：模态期间到达的提示入队、模态结束后显示。
// (a) 宿主被禁用 → show 入队（queuedCountForTest()==1）；禁用期间 drain 不显示；
//     启用后 drain 显示并回调；(b) 真实 showModal + onModalEnded → drain 的组装
//     层接线等价复现；(c) A4：已在显示的提示在模态期间被禁用、模态结束恢复。
TEST_CASE("DialogHost 提示入队：模态期间不显示、结束后 drain 显示并回调（TC-M25）",
          "[ui][dialog][m25]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    DialogHost notices;
    int closedCount = 0;
    int lastId = 0;
    const auto onClose = [&](int id) {
        ++closedCount;
        lastId = id;
    };
    const DialogSpec spec = MakeTwoButtonSpec(L"模态期间到达的提示");

    // —— (a) 手动：宿主禁用 → 入队 → drain 等待 → 启用 → drain 显示 ——
    EnableWindow(host.hwnd, FALSE);
    notices.show(host.hwnd, spec, onClose);
    CHECK(notices.queuedCountForTest() == 1);   // 入队（不丢消息）
    CHECK_FALSE(notices.active());              // 未显示
    notices.drain();
    CHECK_FALSE(notices.active());              // 宿主仍被禁用：drain 不显示
    CHECK(notices.queuedCountForTest() == 1);
    EnableWindow(host.hwnd, TRUE);
    notices.drain();
    CHECK(notices.active());                    // 启用后 drain 显示
    CHECK(notices.queuedCountForTest() == 0);
    CHECK(IsWindowEnabled(host.hwnd));          // 提示不禁用宿主
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_RETURN, 0);
    CHECK(PumpUntil([&] { return closedCount == 1 && !notices.active(); }));
    CHECK(lastId == 1);                         // 默认按钮 id 回调

    // —— (b) showModal + onModalEnded → drain（组装层接线等价）——
    closedCount = 0;
    bool queuedDuringModal = false;
    DialogHost modal;
    modal.onOpened = [&]() {
        // 模态期间（宿主被 showModal 禁用）到达的提示：入队不显示
        notices.show(host.hwnd, spec, onClose);
        queuedDuringModal = notices.queuedCountForTest() == 1 && !notices.active();
        SendMessageW(modal.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);  // 选「取消」
    };
    modal.onModalEnded = [&]() { notices.drain(); };  // 组装层：模态结束 → drain
    const int result = modal.showModal(host.hwnd, spec);
    CHECK(result == spec.escId);
    CHECK(queuedDuringModal);
    CHECK(IsWindowEnabled(host.hwnd));          // 模态结束宿主恢复
    CHECK(notices.active());                    // onModalEnded → drain 已显示入队提示
    CHECK(notices.queuedCountForTest() == 0);
    CHECK(CountThreadWindowsOfClass(L"QcnoteNoticeWindow") == 1);
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&] { return closedCount == 1 && !notices.active(); }));
    CHECK(lastId == spec.escId);
    modal.onOpened = nullptr;
    modal.onModalEnded = nullptr;

    // —— (c) A4：已在显示的提示在模态期间被禁用，模态结束恢复 ——
    notices.show(host.hwnd, spec, onClose);
    REQUIRE(notices.active());
    const HWND noticeHwnd = notices.hwnd();
    REQUIRE(IsWindowEnabled(noticeHwnd));
    bool disabledDuringModal = false;
    modal.onOpened = [&]() {
        disabledDuringModal = !IsWindowEnabled(noticeHwnd);
        SendMessageW(modal.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    modal.showModal(host.hwnd, spec);
    modal.onOpened = nullptr;
    CHECK(disabledDuringModal);                 // A4：兄弟弹层禁用
    CHECK(IsWindowEnabled(noticeHwnd));         // 模态结束恢复（窗口仍有效）
    CHECK(notices.active());                    // 仍在显示（未被销毁）
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&] { return !notices.active(); }));
}

// TC-M29（决策 A10）：向非模态弹窗发 Alt+F4（WM_SYSKEYDOWN VK_F4）→ 以 Esc 语义
// 关闭（active() 假、回调收到取消语义）。四类窗口过程同构：DialogHost 提示框、
// 查找、字体、编号对话框；对话框窗口自身持有焦点（复选/按钮虚拟焦点）与焦点在
// 内嵌 EDIT 两种形态——后者由 EDIT 子类化过程显式 close()（EDIT/组合框控件
// 默认过程不透传 WM_SYSKEYDOWN，不会产生 WM_CLOSE）；前者经窗口过程交
// DefWindowProc，其 SC_CLOSE 为异步投递 WM_CLOSE 且要求窗口持有焦点。
TEST_CASE("Alt+F4 关闭非模态弹窗：Esc 语义、回调恰一次（TC-M29）",
          "[ui][dialog][search][fontdialog][numbering][m29]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    ScopedAltState alt;  // Alt 上下文（线程键状态）
    const DialogSpec spec = MakeTwoButtonSpec(L"Alt+F4 测试");

    // —— DialogHost 非模态提示框：焦点在提示框自身 ——
    {
        DialogHost notices;
        int closedCount = 0;
        int lastId = 0;
        notices.show(host.hwnd, spec, [&](int id) { ++closedCount; lastId = id; });
        REQUIRE(notices.active());
        REQUIRE(GetFocus() == notices.hwnd());
        SendAltF4(notices.hwnd());
        CHECK(PumpUntil([&] { return closedCount == 1 && !notices.active(); }));
        CHECK(lastId == spec.escId);
        CHECK(IsWindowEnabled(host.hwnd));
    }

    // —— SearchDialog：(i) 焦点在查找框 EDIT；(ii) 焦点在对话框窗口（复选虚拟焦点）——
    {
        StubSearchClient client;
        SearchDialog dlg;
        dlg.setClient(&client);
        dlg.open(host.hwnd, false);
        REQUIRE(dlg.active());
        REQUIRE(GetFocus() == dlg.findEditForTest());
        SendAltF4(dlg.findEditForTest());
        CHECK(PumpUntil([&client, &dlg] { return client.closedCount == 1 && !dlg.active(); }));
        CHECK(client.closedCount == 1);

        const int closedBefore = client.closedCount;
        dlg.open(host.hwnd, false);
        REQUIRE(dlg.active());
        SetFocus(dlg.hwnd());  // 复选/按钮虚拟焦点：对话框窗口持有键盘焦点
        REQUIRE(GetFocus() == dlg.hwnd());
        SendAltF4(dlg.hwnd());
        CHECK(PumpUntil([&client, &dlg, closedBefore] {
            return client.closedCount == closedBefore + 1 && !dlg.active();
        }));
        CHECK(client.closedCount == closedBefore + 1);  // OnClosed 恰一次（本轮）
    }

    // —— FontDialog：焦点在对话框窗口 + 焦点在内嵌编辑框 ——
    {
        FontDialog dlg;
        FontRun run;
        const auto open = [&]() {
            run = FontRun{};
            run.sel = FontSelection{L"Consolas", 11};
            dlg.open(host.hwnd, FontSelection{L"Consolas", 11},
                     [&run](bool accepted, const FontSelection& sel) {
                         run.accepted = accepted;
                         if (accepted) run.sel = sel;
                         ++run.closedCount;
                     });
            REQUIRE(dlg.active());
        };
        open();
        SetFocus(dlg.hwnd());
        SendAltF4(dlg.hwnd());
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK_FALSE(run.accepted);  // 取消不写回
        CHECK(run.sel == FontSelection{L"Consolas", 11});
        open();  // run 复位：本轮 closedCount 从 0 计
        REQUIRE(GetFocus() == dlg.fontEditForTest());
        SendAltF4(dlg.fontEditForTest());
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK_FALSE(run.accepted);  // 取消语义（不写回）
        CHECK(run.sel == FontSelection{L"Consolas", 11});
    }

    // —— NumberingDialog：焦点在对话框窗口 + 焦点在内嵌编辑框 ——
    {
        NumberingDialog dlg;
        NumRun run;
        const auto open = [&]() {
            run = NumRun{};
            dlg.open(host.hwnd, [&run](bool accepted, const NumberingParams& params) {
                run.accepted = accepted;
                if (accepted) run.params = params;
                ++run.closedCount;
            });
            REQUIRE(dlg.active());
        };
        open();
        SetFocus(dlg.hwnd());
        SendAltF4(dlg.hwnd());
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK_FALSE(run.accepted);
        open();  // run 复位：本轮 closedCount 从 0 计
        REQUIRE(GetFocus() == dlg.startEditForTest());
        SendAltF4(dlg.startEditForTest());
        CHECK(PumpUntil([&run, &dlg] { return run.closedCount == 1 && !dlg.active(); }));
        CHECK_FALSE(run.accepted);  // 取消语义（不写回）
    }
}

// TC-M30 框架层（决策 A4b）：模态共用助手 DisableOwnedPopups / RestoreOwnedPopups
// 直测——宿主拥有的可见已启用弹层被禁用并返回（except 排除自身、不可见与
// WS_EX_NOACTIVATE 弹层排除、非本宿主的弹层不受影响）；Restore 恢复且对已
// 销毁窗口安全。exe 内 SystemFileDialogScope（三处系统文件对话框 + 文档列表
// 对话框的等价路径）由 --selftest-search TC-M30 覆盖。
TEST_CASE("DisableOwnedPopups/RestoreOwnedPopups：仅禁用宿主拥有的可交互弹层（TC-M30）",
          "[ui][dialog][search][m30]") {
    NumberingHost host;
    NumberingHost otherHost;  // 非本宿主：不受影响
    REQUIRE(host.hwnd != nullptr);
    REQUIRE(otherHost.hwnd != nullptr);
    StubSearchClient client;
    SearchDialog sd;          // 宿主兄弟弹层 1（工具对话框）
    sd.setClient(&client);
    sd.open(host.hwnd, false);
    REQUIRE(sd.active());
    DialogHost notices;       // 宿主兄弟弹层 2（提示框）
    notices.show(host.hwnd, MakeTwoButtonSpec(L"兄弟提示"));
    REQUIRE(notices.active());
    SearchDialog foreign;     // 另一宿主的弹层：不属本宿主
    foreign.setClient(&client);
    foreign.open(otherHost.hwnd, false);
    REQUIRE(foreign.active());
    const HWND hidden = CreateWindowExW(0, L"Static", L"", WS_POPUP, 0, 0, 10, 10,
                                        host.hwnd, nullptr, GetModuleHandleW(nullptr),
                                        nullptr);  // 宿主拥有但不可见：排除
    REQUIRE(hidden != nullptr);
    const HWND noActivate = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                            L"Static", L"", WS_POPUP, -32000, -32000, 10, 10,
                                            host.hwnd, nullptr, GetModuleHandleW(nullptr),
                                            nullptr);  // 可见但 WS_EX_NOACTIVATE：排除（离屏，防扰）
    REQUIRE(noActivate != nullptr);
    ShowWindow(noActivate, SW_SHOWNOACTIVATE);
    const HWND probe = CreateWindowExW(0, L"Static", L"", WS_POPUP, -32000, -32000, 10, 10,
                                       host.hwnd, nullptr, GetModuleHandleW(nullptr),
                                       nullptr);  // 宿主拥有、可见、已启用、无 NOACTIVATE：禁用（离屏，防扰）
    REQUIRE(probe != nullptr);
    ShowWindow(probe, SW_SHOWNOACTIVATE);
    REQUIRE(IsWindowVisible(probe));

    // except = 提示框自身（模态框枚举时排除本窗口的口径）
    std::vector<HWND> disabled = DisableOwnedPopups(host.hwnd, notices.hwnd());
    CHECK(disabled.size() == 2);                       // 查找对话框 + probe
    CHECK(std::find(disabled.begin(), disabled.end(), sd.hwnd()) != disabled.end());
    CHECK(std::find(disabled.begin(), disabled.end(), probe) != disabled.end());
    CHECK_FALSE(IsWindowEnabled(sd.hwnd()));           // 被禁用
    CHECK_FALSE(IsWindowEnabled(probe));
    CHECK(IsWindowEnabled(notices.hwnd()));            // except 排除
    CHECK(IsWindowEnabled(hidden));                    // 不可见：排除
    CHECK(IsWindowEnabled(noActivate));                // WS_EX_NOACTIVATE 排除
    CHECK(IsWindowEnabled(foreign.hwnd()));            // 非本宿主
    CHECK(IsWindowEnabled(host.hwnd));               // 助手不禁用宿主本身
    CHECK(IsWindowEnabled(otherHost.hwnd));

    // 恢复：被禁用弹层重新启用；已销毁条目安全跳过
    RestoreOwnedPopups(disabled);
    CHECK(IsWindowEnabled(sd.hwnd()));
    CHECK(IsWindowEnabled(probe));
    disabled.push_back(hidden);  // 即将销毁的窗口句柄
    DestroyWindow(hidden);
    RestoreOwnedPopups(disabled);  // 已销毁条目：IsWindow 为假跳过，不崩溃
    CHECK(IsWindowEnabled(sd.hwnd()));
    RestoreOwnedPopups({});  // 空列表：空操作
    DestroyWindow(probe);

    // except = 查找对话框（showModal 口径：枚举于本窗口创建之后，自身排除）
    disabled = DisableOwnedPopups(host.hwnd, sd.hwnd());
    CHECK(disabled.size() == 1);
    CHECK(disabled[0] == notices.hwnd());
    CHECK_FALSE(IsWindowEnabled(notices.hwnd()));
    CHECK(IsWindowEnabled(sd.hwnd()));
    RestoreOwnedPopups(disabled);
    CHECK(IsWindowEnabled(notices.hwnd()));
    CHECK(IsWindowEnabled(sd.hwnd()));
    // 无效 owner：空结果、不崩溃
    CHECK(DisableOwnedPopups(nullptr, nullptr).empty());
    CHECK(IsWindowEnabled(sd.hwnd()));
    // 全部恢复后弹层仍可正常关闭（EnableWindow 往返无副作用）
    SendMessageW(notices.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(sd.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(foreign.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    CHECK(PumpUntil([&] {
        return !notices.active() && !sd.active() && !foreign.active();
    }));
    DestroyWindow(noActivate);
}

