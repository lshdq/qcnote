// M1 UI 基建单测：主题 token 数学（Scale/BlendOver）、标题栏三段式布局、
// WM_NCHITTEST 核心（按钮/8 向缩放边缘命中，含 DPI 200% 换算正确性——
// 把「静态审查级自查」升级为可回归的代码级验证）。
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cwchar>

#include "ui/dialog.h"
#include "ui/dropdownlist.h"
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
                   true, false};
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
    oHidden[2] = {L"old", {}, false, false};
    nHidden[2] = {L"new", {}, false, false};
    CHECK(StatusDiffInvalidRects(oHidden, nHidden).empty());
}

TEST_CASE("StatusDiffInvalidRects：旧不可见→新可见（选区从无到有）→ 新 bounds 在集合",
          "[ui][statusbar]") {
    std::vector<StatusSegment> oldSegs = MakeSegments();
    std::vector<StatusSegment> newSegs = oldSegs;
    oldSegs[1] = {};  // Selection 段旧不可见（默认构造）
    newSegs[1] = {L"已选 3 字符", {106, 500, 190, 528}, true, false};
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
// 断言体系（标记色存活法，比朴素双快照更强）：
//   1) update(B)（列号 1→12：LineCol 段变宽、Total 段右移）后：
//      - 左组区标记色被新内容覆写（直绘落地的证明）且与 A 态快照存在
//        像素差异（新内容确实不同）；
//      - 右组区（编码/换行/路径）标记色逐像素存活 → 直绘写且只写差分
//        矩形（整条重绘回归即红：右组标记色会被同内容重写抹掉）；
//      - 状态栏最底行（窗口底缘 1px 边界线位置）标记色全宽存活 →
//        R3-A 底缘钳制（bar.bottom-1）的直证（去钳制回归即红）；
//      - GetUpdateRect==0：无失效排队（直绘特征）。
//   2) 等值二次 update(B) 后整条快照逐字节一致（标记色与左组内容均原样
//      → 等值跳过零绘制）。
//
// 可失败性论证（回退为失效路径即红）：失效路径下无直绘，本宿主为纯
// DefWindowProc 窗口、测试无消息循环，WM_PAINT 永不派发 → 左组区标记色
// 存活不被覆写 → 断言「左组标记色被覆写」红；同时失效区非空 →
// GetUpdateRect 断言红。整条失效（invalidateBar）与整条直绘重刷同理
// 分别经 ③ / 右组存活断言变红。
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

    // —— 1) update(B)：列号 1→12 → LineCol 变宽、Total 右移 ——
    StatusData b = a;
    b.cursorColumn = 12;
    sb.update(b);
    GdiFlush();
    // 直绘特征：无失效排队（回退失效路径时此处非 0 → 红）
    CHECK(GetUpdateRect(host.hwnd, nullptr, FALSE) == 0);
    const Snap s2 = snap();

    // 右组左界 = 路径段左缘（右组自右向左布置：编码→换行→路径，路径是
    // 组内最左段；经组件公开测试钩子取得，不依赖布局常量推算）
    const int rightGroupLeft = static_cast<int>(sb.pathRect(client).left) -
                               static_cast<int>(bar.left);
    // ① 直绘落地：左组区（LineCol/Total 差分矩形所在，最底行除外）标记色
    //    被新内容覆写（回退失效路径 → 无人覆写 → 红）
    CHECK(diffCount(sMark, s2, 0, 0, rightGroupLeft, barH - 1) > 0);
    // ② 新内容确实不同：左组区与 A 态快照存在像素差异（新列号多一位数字
    //    且 Total 段整体右移，旧文字像素 ↔ 底色必然互变）
    CHECK(diffCount(s1, s2, 0, 0, rightGroupLeft, barH - 1) > 0);
    // ③ 写且只写差分矩形：右组区（编码/换行/路径 + 组间空档 + 右边距）
    //    标记色逐像素存活（整条直绘重刷回归 → 同内容重写抹掉标记 → 红）
    CHECK(diffCount(sMark, s2, rightGroupLeft, 0, barW, barH) == 0);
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
    CHECK_FALSE(IsWindowVisible(tb.tooltipHwndForTest()));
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
    CHECK_FALSE(tb.tooltipVisibleForTest());  // 点击即收起
    CHECK_FALSE(IsWindowVisible(tb.tooltipHwndForTest()));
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
    CHECK_FALSE(tb.tooltipVisibleForTest());  // tooltip 隐藏
    CHECK_FALSE(IsWindowVisible(tb.tooltipHwndForTest()));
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
// 真实窗口模态集成（onOpened 注入驱动，对齐 searchdialog 测试先例）。
//
// 防扰：宿主离屏停泊（-32000，对齐 main.cpp --headless 的对话框锚定策略）
// + WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW（不抢前台、无任务栏项）；对话框以
// 宿主几何居中 → 一并离屏，对 Windows 可见（焦点语义成立）、对用户不可见；
// 全部驱动经 SendMessage 同步完成，onOpened 末尾必关闭对话框（模态循环
// 直接过站返回，不派发真实输入）。
//
// 注意：进程内参数记忆（DEC-005）为文件级静态，以下模态用例依赖 Catch2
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
        // 本用例是进程内首个编号对话框模态：记忆态为初始默认（DEC-005）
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
    NumberingParams params;
    CHECK(dlg.showModal(host.hwnd, params));
    CHECK(params.start == 1);
    CHECK(params.step == 1);
    CHECK_FALSE(params.padZero);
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
    NumberingParams params;
    CHECK(dlg.showModal(host.hwnd, params));
    CHECK(params.start == 10);
    CHECK(params.step == -3);
    CHECK(params.padZero);
}

TEST_CASE("NumberingDialog Esc 取消不写回参数", "[ui][numbering]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    NumberingDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    NumberingParams params{42, -7, true};
    CHECK_FALSE(dlg.showModal(host.hwnd, params));
    CHECK(params.start == 42);   // 取消：调用方 params 原样
    CHECK(params.step == -7);
    CHECK(params.padZero);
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
    NumberingParams params;
    CHECK(dlg.showModal(host.hwnd, params));
    CHECK(params.start == 5);
    CHECK(params.step == 2);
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
    NumberingParams p1;
    CHECK(dlg.showModal(host.hwnd, p1));
    CHECK(p1.start == 7);
    CHECK(p1.step == 2);

    // 第 2 轮：改中间态后 Esc 取消 → 不记忆、不写回
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.startEditForTest(), L"999");
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    NumberingParams cancelled{1, 1, false};
    CHECK_FALSE(dlg.showModal(host.hwnd, cancelled));
    CHECK(cancelled.start == 1);
    CHECK(cancelled.step == 1);

    // 第 3 轮：预填上次确定值 7/2；再翻转一次复选框 → 确定值应为上次态的
    // 反相（证明复选框初值 = 上次确定值，而非每次重置）
    dlg.onOpened = [&]() {
        CHECK(EditText(dlg.startEditForTest()) == L"7");  // 记忆预填
        CHECK(EditText(dlg.stepEditForTest()) == L"2");
        clickCheckBox();
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    NumberingParams p2;
    CHECK(dlg.showModal(host.hwnd, p2));
    CHECK(p2.start == 7);
    CHECK(p2.step == 2);
    CHECK(p2.padZero == !p1.padZero);  // 复选框记忆 + 翻转生效
}

TEST_CASE("NumberingDialog 双主题：EDIT 换肤色取自 CurrentPalette、双主题绘制稳健",
          "[ui][numbering]") {
    // TC-018：颜色全部经 CurrentPalette()（WM_CTLCOLOREDIT 的文字/背景画刷 +
    // WM_PAINT 完整路径），深浅两主题分别打开均正常。真实路径中模态期间宿主
    // 被禁用、无法切主题，故按「每轮独立打开」对齐生产语义（打开时按当前
    // 主题建画刷/暗色类）。Esc 取消收场：不记忆中间态，不污染会话记忆静态
    // （本用例为文件内最后一个编号对话框用例，声明顺序上无后续依赖）。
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
        NumberingParams params;
        CHECK_FALSE(dlg.showModal(host.hwnd, params));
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
// 编辑区字体与字号设置（子任务 B）：DropdownList 下拉列表组件（TC-020~026）
// 与 FontDialog 字体对话框（TC-030~047）。
//
// 防扰与驱动方式对齐 NumberingDialog 用例段：复用同 TU 的离屏宿主
// NumberingHost（-32000 + WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW，不抢前台）、
// onOpened 注入驱动、SendMessageW 同步、onOpened 末尾必关闭对话框（Enter/
// Esc，模态循环直接过站返回，不派发真实输入）。枚举类用例只断言结构性质
//（非空/升序/无重复/无 '@'/含 Consolas），不断言机器相关的其他字体。
// ---------------------------------------------------------------------------

// —— DropdownList 滚动数学纯函数（TC-020/021/022/023）——

TEST_CASE("DropdownList 纯函数：偏移钳制与可见行数（TC-020/022）", "[ui][dropdownlist]") {
    // ClampScrollOffset：负值/超界钳到 [0, n-visible]
    CHECK(ClampScrollOffset(0, 5, 20) == 0);
    CHECK(ClampScrollOffset(-5, 5, 20) == 0);
    CHECK(ClampScrollOffset(100, 5, 20) == 15);
    CHECK(ClampScrollOffset(3, 5, 3) == 0);  // 项数 ≤ 可见行：偏移恒 0
    // 空列表 / 可见行 0：安全返回 0，不越界、不除零
    CHECK(ClampScrollOffset(4, 0, 0) == 0);
    CHECK(ClampScrollOffset(4, 0, 10) == 0);
    CHECK(ClampScrollOffset(-1, 3, 0) == 0);
    CHECK(ClampScrollOffset(-1, -1, 5) == 0);
    // ComputeVisibleRows：正常 = min(maxRows, avail/itemHeight)
    CHECK(ComputeVisibleRows(26, 260, 10) == 10);
    CHECK(ComputeVisibleRows(26, 130, 10) == 5);
    CHECK(ComputeVisibleRows(26, 129, 10) == 4);  // 整除向下取整
    // 任一非正 → 0（含不足一行）
    CHECK(ComputeVisibleRows(0, 260, 10) == 0);
    CHECK(ComputeVisibleRows(26, 0, 10) == 0);
    CHECK(ComputeVisibleRows(26, 260, 0) == 0);
    CHECK(ComputeVisibleRows(-26, 260, 10) == 0);
    CHECK(ComputeVisibleRows(26, 25, 10) == 0);
}

TEST_CASE("DropdownList 纯函数：EnsureRowVisible 滚入可视区（TC-021）", "[ui][dropdownlist]") {
    // 已在可视区内：offset 原样
    CHECK(EnsureRowVisible(2, 5, 20, 4) == 2);
    CHECK(EnsureRowVisible(2, 5, 20, 2 + 5 - 1) == 2);  // 可视区末行
    // 向下越界：index - visibleRows + 1（使该项落在可视区末行）
    CHECK(EnsureRowVisible(0, 5, 20, 6) == 2);
    CHECK(EnsureRowVisible(1, 5, 20, 8) == 4);
    // 向下越界且受最大偏移钳制（n-visible）
    CHECK(EnsureRowVisible(2, 5, 20, 19) == 15);
    // 向上越界：index
    CHECK(EnsureRowVisible(6, 5, 20, 1) == 1);
    CHECK(EnsureRowVisible(0, 5, 20, 0) == 0);
    // 空列表 / 可见行 0：返回 0
    CHECK(EnsureRowVisible(0, 5, 0, 3) == 0);
    CHECK(EnsureRowVisible(0, 0, 10, 3) == 0);
    CHECK(EnsureRowVisible(3, -2, 10, 3) == 0);
}

TEST_CASE("DropdownList 纯函数：DPI 换算线性（TC-023）", "[ui][dropdownlist]") {
    // 行高按 Scale 换算（96 → 26，192 → 52，MulDiv 就近舍入）
    CHECK(Scale(dropdownlist_metrics::RowHeight, 96) == 26);
    CHECK(Scale(dropdownlist_metrics::RowHeight, 192) == 52);
    CHECK(Scale(dropdownlist_metrics::RowHeight, 144) == 39);
    // 可见行数随可用高度/行高等比缩放（200% 下高度翻倍 → 行数不变）
    CHECK(ComputeVisibleRows(Scale(dropdownlist_metrics::RowHeight, 96), 400, 10) == 10);
    CHECK(ComputeVisibleRows(Scale(dropdownlist_metrics::RowHeight, 192), 800, 10) == 10);
    CHECK(ComputeVisibleRows(Scale(dropdownlist_metrics::RowHeight, 192), 400, 10) == 7);
    CHECK(ComputeVisibleRows(Scale(dropdownlist_metrics::RowHeight, 144), 400, 10) == 10);
}

// —— DropdownList 状态机（真实宿主窗口；TC-024/025/026）——

namespace {

// 按当前窗口 DPI 推导列表可见行数（与 DropdownList::layout 同一纯函数链，
// 断言不依赖测试进程 DPI）
int VisibleRowsFor(const DropdownList& list, int clientHeightPx) {
    const UINT dpi = WindowDpi(list.hwndForTest());
    return ComputeVisibleRows(Scale(dropdownlist_metrics::RowHeight, dpi), clientHeightPx,
                              dropdownlist_metrics::MaxVisibleRows);
}

}  // namespace

TEST_CASE("DropdownList 状态机：setItems/setSelected 钳制与滚入（TC-024）",
          "[ui][dropdownlist]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    DropdownList list;
    REQUIRE(list.create(host.hwnd));
    std::vector<std::wstring> items;
    for (int i = 0; i < 8; ++i) items.push_back(L"item " + std::to_wstring(i));
    list.setItems(std::move(items));
    CHECK(list.itemCount() == 8);
    CHECK(list.selected() == 0);  // setItems 重置：选中首项、偏移 0
    CHECK(list.scrollOffset() == 0);
    list.show(RECT{0, 0, 200, 260});
    CHECK(list.visible());
    const int rows = VisibleRowsFor(list, 260);
    REQUIRE(rows >= 8);  // 前置：8 项全可见（滚动偏移恒 0）
    list.setSelected(6);
    CHECK(list.selected() == 6);
    CHECK(list.scrollOffset() == EnsureRowVisible(0, rows, 8, 6));
    CHECK(list.scrollOffset() == 0);
    // 越界钳制
    list.setSelected(100);
    CHECK(list.selected() == 7);
    list.setSelected(-3);
    CHECK(list.selected() == 0);
    // itemAt：越界空串
    CHECK(list.itemAt(0) == L"item 0");
    CHECK(list.itemAt(8).empty());
    CHECK(list.itemAt(-1).empty());
    list.hide();
}

TEST_CASE("DropdownList 状态机：moveSelection/pageMove/Home/End 钳制滚入（TC-025）",
          "[ui][dropdownlist]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    DropdownList list;
    REQUIRE(list.create(host.hwnd));
    std::vector<std::wstring> items;
    for (int i = 0; i < 25; ++i) items.push_back(L"i" + std::to_wstring(i));
    list.setItems(std::move(items));
    list.show(RECT{0, 0, 200, 260});
    const int rows = VisibleRowsFor(list, 260);
    REQUIRE(rows >= 1);
    // Home → 首项，偏移 0
    list.moveToEnd(true);
    CHECK(list.selected() == 0);
    CHECK(list.scrollOffset() == 0);
    // moveSelection 上越界钳到首项
    list.moveSelection(-5);
    CHECK(list.selected() == 0);
    // End → 末项并滚入（偏移 = 最大值 n - rows）
    list.moveToEnd(false);
    CHECK(list.selected() == 24);
    CHECK(list.scrollOffset() == EnsureRowVisible(0, rows, 25, 24));
    CHECK(list.scrollOffset() == 25 - rows);
    // moveSelection 下越界钳到末项
    list.moveSelection(5);
    CHECK(list.selected() == 24);
    // pageMove 翻页与钳制
    list.moveToEnd(true);
    list.pageMove(1);
    CHECK(list.selected() == std::min(24, rows));
    CHECK(list.scrollOffset() == EnsureRowVisible(0, rows, 25, std::min(24, rows)));
    list.moveToEnd(false);
    list.pageMove(1);
    CHECK(list.selected() == 24);  // 末项再下翻仍末项
    list.pageMove(-1);
    CHECK(list.selected() == 24 - rows);
    list.hide();
}

TEST_CASE("DropdownList 状态机：show/hide 与鼠标捕获收口（TC-026）",
          "[ui][dropdownlist]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    DropdownList list;
    REQUIRE(list.create(host.hwnd));
    list.setItems({L"a", L"b", L"c"});
    CHECK_FALSE(list.visible());
    list.show(RECT{10, 10, 210, 200});
    CHECK(list.visible());
    // 按下行进入捕获态（系统直接投递路径），抬起回调单击项并释放捕获
    const UINT dpi = WindowDpi(list.hwndForTest());
    const int rowH = Scale(dropdownlist_metrics::RowHeight, dpi);
    const LPARAM click = MAKELPARAM(60, rowH / 2 + 2);  // 第 1 行
    int clicked = -1;
    list.onItemClicked = [&](int idx) { clicked = idx; };
    SendMessageW(list.hwndForTest(), WM_LBUTTONDOWN, MK_LBUTTON, click);
    CHECK(GetCapture() == list.hwndForTest());
    SendMessageW(list.hwndForTest(), WM_LBUTTONUP, 0, click);
    CHECK(clicked == 0);
    CHECK(GetCapture() == nullptr);
    // 再次按下保持捕获，hide() 收口不残留捕获
    SendMessageW(list.hwndForTest(), WM_LBUTTONDOWN, MK_LBUTTON, click);
    CHECK(GetCapture() == list.hwndForTest());
    list.hide();
    CHECK_FALSE(list.visible());
    CHECK(GetCapture() == nullptr);
}

// —— 字体枚举 / 校验纯函数（TC-030/031/032/033）——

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

// —— 字体对话框模态集成（TC-034~047）——

TEST_CASE("FontDialog showModal 预填当前字体/大小（TC-034）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        CHECK(dlg.active());
        CHECK(dlg.dialogWindowForTest() != nullptr);
        CHECK(dlg.fontEditForTest() != nullptr);
        CHECK(dlg.sizeEditForTest() != nullptr);
        CHECK(EditText(dlg.fontEditForTest()) == L"Consolas");
        CHECK(EditText(dlg.sizeEditForTest()) == L"11");
        CHECK(dlg.statusTextForTest().empty());
        CHECK_FALSE(dlg.listVisibleForTest());  // 程序性预填不展开列表
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});  // Esc：参数原样不写回
    CHECK_FALSE(dlg.active());
    CHECK(dlg.dialogWindowForTest() == nullptr);  // 关闭后句柄清理
}

TEST_CASE("FontDialog 合法输入确定写回（族名归一枚举拼写）（TC-035）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"consolas");  // 小写输入
        // EN_CHANGE 触发过滤展开；Esc 仅收起列表（输入保留）
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        SetWindowTextW(dlg.sizeEditForTest(), L"14");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 确定
    };
    FontSelection sel{L"Consolas", 11};
    CHECK(dlg.showModal(host.hwnd, sel));
    CHECK(sel.family == CanonicalFontFamily(L"consolas").value_or(L""));  // 枚举拼写
    CHECK(sel.family == L"Consolas");
    CHECK(sel.sizePt == 14);
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog Esc 取消不写回（TC-036）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"微软雅黑");
        SetWindowTextW(dlg.sizeEditForTest(), L"20");
        // Esc 两连发（焦点在字体框）：先收起可能展开的过滤列表、再取消
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});  // 取消：不写回、不改变设置
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog 未安装族名：不关闭 + 状态行错误 + 焦点回字体框（TC-037）",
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
        CHECK(GetFocus() == dlg.fontEditForTest());
        // 随后 Esc 关闭：返回 false 且参数不变
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 大小越界：不关闭 + 状态行错误 + 焦点回大小框（TC-038）",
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
        // 修正大小后确定（EN_CHANGE 展开大小列表时第一次 Enter 为提交）
        SetWindowTextW(dlg.sizeEditForTest(), L"16");
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        if (dlg.active()) SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK(dlg.showModal(host.hwnd, sel));
    CHECK(sel.sizePt == 16);
    CHECK(sel.family == L"Consolas");
}

TEST_CASE("FontDialog 字体框 VK_DOWN 展开全列表与移动钳制（TC-039）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    const int total = static_cast<int>(EnumerateFontFamilies().size());
    REQUIRE(total > 1);
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        CHECK(dlg.listItemCountForTest() == total);  // ↓ 展开 = 全列表
        const int sel0 = dlg.listSelectedForTest();
        CHECK(sel0 >= 0);  // 高亮当前输入对应项（Consolas 必在列表内）
        CHECK(dlg.listItemForTest(sel0) == L"Consolas");
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listSelectedForTest() == std::min(total - 1, sel0 + 1));
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listSelectedForTest() == std::min(total - 1, sel0 + 2));
        for (int i = 0; i < total + 5; ++i) {  // 大量 ↓ → 末项钳制
            SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        }
        CHECK(dlg.listSelectedForTest() == total - 1);
        // Esc 两连发（焦点在字体框）：先收起展开列表、再取消关闭
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
}

TEST_CASE("FontDialog 列表展开时 Enter 提交高亮项并收起、再 Enter 才确定（TC-040）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        const int selIdx = dlg.listSelectedForTest();
        REQUIRE(selIdx >= 0);
        const std::wstring highlighted = dlg.listItemForTest(selIdx);
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        CHECK_FALSE(dlg.listVisibleForTest());  // 列表收起
        CHECK(dlg.active());                    // 对话框仍打开
        CHECK(EditText(dlg.fontEditForTest()) == highlighted);  // 提交高亮项
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 确定
    };
    FontSelection sel{L"Consolas", 11};
    CHECK(dlg.showModal(host.hwnd, sel));
    CHECK(sel.family == L"Consolas");
}

TEST_CASE("FontDialog 列表展开时 Esc 仅收起列表、再 Esc 才取消（TC-041）",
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
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});
}

namespace {
// 不区分大小写子串包含（ASCII 归一小写；过滤目标族名过滤词均为 ASCII）
bool ContainsMonoNoCase(const std::wstring& s) {
    std::wstring low = s;
    for (wchar_t& c : low) {
        if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return low.find(L"mono") != std::wstring::npos;
}
}  // namespace

TEST_CASE("FontDialog 输入过滤：子串不区分大小写展开（TC-042）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SetWindowTextW(dlg.fontEditForTest(), L"mono");  // WM_SETTEXT 触发 EN_CHANGE
        CHECK(dlg.listVisibleForTest());  // 有匹配 → 展开
        const int n = dlg.listItemCountForTest();
        REQUIRE(n > 0);
        for (int i = 0; i < n; ++i) {
            CHECK(ContainsMonoNoCase(dlg.listItemForTest(i)));  // 每项含 mono（不分大小写）
        }
        // Esc 两连发（焦点在字体框）：先收起过滤列表、再取消关闭
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
}

TEST_CASE("FontDialog Tab 流转：字体框→大小框→确定→取消循环、列表收起（TC-043）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;

    // 第 1 轮：循环流转 + 展开态 Tab 收起列表
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        CHECK(GetFocus() == dlg.fontEditForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.sizeEditForTest());
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == hwnd);  // 确定按钮（虚拟焦点：对话框窗口持键）
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == hwnd);  // 取消按钮
        SendMessageW(hwnd, WM_KEYDOWN, VK_TAB, 0);
        CHECK(GetFocus() == dlg.fontEditForTest());  // 循环回字体框
        // 展开态 Tab：收起列表并流转
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(GetFocus() == dlg.sizeEditForTest());
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));

    // 第 2 轮：Tab×2 → 确定（虚拟焦点）→ Enter 触发确定
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_RETURN, 0);
    };
    CHECK(dlg.showModal(host.hwnd, sel));  // 合法值 Consolas/11 → 确定
    CHECK(sel == FontSelection{L"Consolas", 11});

    // 第 3 轮：Tab×3 → 取消 → Space 触发取消
    dlg.onOpened = [&]() {
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_TAB, 0);
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_SPACE, 0);
    };
    sel = FontSelection{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});  // 取消不写回
}

TEST_CASE("FontDialog 大小框 VK_DOWN：展开预设列表、高亮当前值、提交档位（TC-044）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        CHECK(dlg.listItemCountForTest() == 16);  // 预设档位数
        CHECK(dlg.listSelectedForTest() == 3);    // "11" 为第 4 档
        CHECK(dlg.listItemForTest(3) == L"11");
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listSelectedForTest() == 4);
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 提交 "12"
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(EditText(dlg.sizeEditForTest()) == L"12");
        SendMessageW(dlg.sizeEditForTest(), WM_KEYDOWN, VK_RETURN, 0);  // 确定
    };
    FontSelection sel{L"Consolas", 11};
    CHECK(dlg.showModal(host.hwnd, sel));
    CHECK(sel.sizePt == 12);
}

TEST_CASE("FontDialog 列表展开时列表外按下：收起并吞掉点击（TC-045）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        // 列表外按下：标题区（不在任何按钮/▼/EDIT/列表矩形内）
        RECT rc{};
        GetClientRect(hwnd, &rc);
        const POINT outside{(rc.right) / 2, 10};
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(outside.x, outside.y));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(outside.x, outside.y));
        CHECK_FALSE(dlg.listVisibleForTest());   // 列表收起
        CHECK(dlg.active());                     // 对话框未关闭
        CHECK(dlg.statusTextForTest().empty());  // 未触发确定（无校验错误）
        CHECK(GetFocus() == dlg.fontEditForTest());  // 焦点项不变
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});
}

TEST_CASE("FontDialog 模态期间禁用宿主、关闭后恢复（TC-046）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    REQUIRE(IsWindowEnabled(host.hwnd));
    FontDialog dlg;
    dlg.onOpened = [&]() {
        CHECK_FALSE(IsWindowEnabled(host.hwnd));  // 期间 owner 被禁用
        SendMessageW(dlg.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(IsWindowEnabled(host.hwnd));  // 关闭后恢复启用
    CHECK_FALSE(dlg.active());
}

TEST_CASE("FontDialog WM_DPICHANGED 重建布局收起列表且重建无 GDI 泄漏（TC-047）",
          "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        // 采样点放重建轮前后：showModal 整轮的 GetGuiResources 差值含系统侧
        // 对象（EDIT caret / DWM / 主题句柄，基线 NumberingDialog 同款行为），
        // 不宜做硬断言；字体重建轮只有 DeleteObject/CreateFontW，泄漏立即暴露
        const auto gdi = [&] {
            return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        };
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        const DWORD gdiBefore = gdi();
        // 模拟 DPI 100% → 200%（wParam HIWORD = y dpi = 192）
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(192, 192), 0);
        RECT after{};
        GetWindowRect(hwnd, &after);
        CHECK((after.right - after.left) == Scale(fontdialog_metrics::Width, 192));
        CHECK_FALSE(dlg.listVisibleForTest());  // 展开中的列表在 DPI 变化时收起
        CHECK(gdi() == gdiBefore);  // 重建轮零净增（旧字体/画刷删除无泄漏）
        // 再回 100% 一轮：二次重建同样零净增（防每轮字体累积泄漏）
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(96, 96), 0);
        GetWindowRect(hwnd, &after);
        CHECK((after.right - after.left) == Scale(fontdialog_metrics::Width, 96));
        CHECK(gdi() == gdiBefore);
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
}

TEST_CASE("FontDialog 捕获被夺/应用失活时收起展开列表（F2）", "[ui][fontdialog]") {
    NumberingHost host;
    REQUIRE(host.hwnd != nullptr);
    FontDialog dlg;
    dlg.onOpened = [&]() {
        const HWND hwnd = dlg.dialogWindowForTest();
        // 1) 展开字体列表
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        // 2) 模拟捕获被系统剥夺：测试侧抢占捕获 → 对话框同步收到
        //    WM_CAPTURECHANGED → 列表收起（含预览回退输入框）
        SetCapture(host.hwnd);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(dlg.active());  // 对话框不关
        ReleaseCapture();
        // 3) 再次展开后模拟应用失活（WM_ACTIVATEAPP wParam=FALSE）
        SendMessageW(dlg.fontEditForTest(), WM_KEYDOWN, VK_DOWN, 0);
        CHECK(dlg.listVisibleForTest());
        SendMessageW(hwnd, WM_ACTIVATEAPP, FALSE, 0);
        CHECK_FALSE(dlg.listVisibleForTest());
        CHECK(dlg.active());
        // 4) Esc 关闭（此时列表已收，Esc 直达取消）
        SendMessageW(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
    };
    FontSelection sel{L"Consolas", 11};
    CHECK_FALSE(dlg.showModal(host.hwnd, sel));
    CHECK(sel == FontSelection{L"Consolas", 11});  // 取消不写回
}
