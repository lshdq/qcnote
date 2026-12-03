// M1-2 菜单系统单测：MenuModel 数据模型（结构构建/级联/勾选/enabled 查询/
// 动态条目）、ComputeMenuLayout 布局数学（列预留/DPI 换算/极值夹取/分隔行）、
// 主菜单内容构建（E1 结构与状态接线；代码着色 T3 语言子菜单结构/勾选态
// 四象限/置灰/命令与注册表对应）。全部纯逻辑，不依赖窗口存在。
#include <catch2/catch_test_macros.hpp>

#include <string>  // std::wstring（CommandName 返回值比较）

#include "core/syntax.h"  // 代码着色 T3：语言注册表（子菜单结构/命令对应断言）
#include "ui/commands.h"
#include "ui/mainmenu.h"
#include "ui/menu.h"

using namespace ui;

TEST_CASE("文档列表忙态仅禁用清单入口，动态提供取消；普通打开不变", "[menu]") {
    MainMenuState state{};
    const auto idle = BuildMainMenu(state);
    const int idleFile = idle.item(0, 0).submenu;
    REQUIRE(idle.itemCount(idleFile) == 11);
    CHECK(idle.item(idleFile, 9).enabled);
    CHECK(idle.item(idleFile, 10).enabled);
    state.documentListOperation = true;
    const auto busy = BuildMainMenu(state);
    const int file = busy.item(0, 0).submenu;
    REQUIRE(busy.itemCount(file) == 12);
    CHECK(busy.item(file, 9).command == Command::OpenDocumentList);
    CHECK_FALSE(busy.item(file, 9).enabled);
    CHECK(busy.item(file, 10).command == Command::SaveDocumentList);
    CHECK_FALSE(busy.item(file, 10).enabled);
    CHECK(busy.item(file, 11).command == Command::CancelDocumentList);
    CHECK(busy.item(file, 11).enabled);
    CHECK(busy.item(file, 1).enabled);
    CHECK(busy.item(file, 1).command == idle.item(idleFile, 1).command);
    CHECK(busy.item(file, 1).shortcut == L"Ctrl+O");
    state.documentListOperation = false;
    const auto finished = BuildMainMenu(state);
    const int finishedFile = finished.item(0, 0).submenu;
    CHECK(finished.itemCount(finishedFile) == 11);
    CHECK(finished.item(finishedFile, 9).enabled);
    CHECK(finished.item(finishedFile, 10).enabled);
}

// ---------------------------------------------------------------------------
// MenuModel：结构构建与 N 级级联
// ---------------------------------------------------------------------------

TEST_CASE("MenuModel 结构构建与三级级联", "[menu]") {
    MenuModel m;
    CHECK(m.menuCount() == 0);

    const int root = m.addMenu();            // id=0 主菜单
    const int file = m.addMenu(L"文件");     // 一级
    const int enc = m.addMenu(L"编码");      // 二级
    const int encReload = m.addMenu(L"通过编码重新加载");  // 三级
    CHECK(m.menuCount() == 4);
    CHECK(m.title(file) == L"文件");
    CHECK(m.title(root).empty());  // 主菜单无标题

    m.addItem(file, L"新建", L"Ctrl+N", Command::NewDocument);
    m.addSubmenuEntry(file, L"编码", enc);
    m.addSubmenuEntry(enc, L"通过编码重新加载", encReload);
    m.addItem(encReload, L"UTF-8", {}, Command::ReloadWithEncodingUtf8);
    m.addItem(encReload, L"GBK", {}, Command::ReloadWithEncodingGbk);

    // 文件菜单：条目 → 编码条目（指向子菜单 id）
    REQUIRE(m.itemCount(file) == 2);
    const MenuItem& newCmd = m.item(file, 0);
    CHECK(newCmd.kind == MenuItem::Kind::Action);
    CHECK(newCmd.text == L"新建");
    CHECK(newCmd.shortcut == L"Ctrl+N");
    CHECK(newCmd.command == Command::NewDocument);
    CHECK(newCmd.enabled);
    CHECK_FALSE(newCmd.checked);

    const MenuItem& encEntry = m.item(file, 1);
    CHECK(encEntry.kind == MenuItem::Kind::Submenu);
    CHECK(encEntry.submenu == enc);

    // 级联链可达：文件▸编码▸通过编码重新加载▸GBK
    const MenuItem& reloadEntry = m.item(enc, 0);
    CHECK(reloadEntry.submenu == encReload);
    CHECK(m.item(encReload, 1).command == Command::ReloadWithEncodingGbk);

    // 按命令查找（深度优先跨全部菜单）：三级条目也能定位
    const auto ref = m.findCommand(Command::ReloadWithEncodingGbk);
    REQUIRE(ref.has_value());
    CHECK(ref->menuId == encReload);
    CHECK(ref->index == 1);
    CHECK(m.item(ref->menuId, ref->index).text == L"GBK");
    CHECK_FALSE(m.findCommand(Command::Quit).has_value());  // 未定义命令
}

TEST_CASE("MenuModel 勾选与 enabled 状态更新", "[menu]") {
    MenuModel m;
    const int menu = m.addMenu();
    m.addItem(menu, L"深色主题", {}, Command::ToggleDarkTheme).checked = true;
    m.addItem(menu, L"自动换行", {}, Command::ToggleWordWrap);

    CHECK(m.isChecked(Command::ToggleDarkTheme));
    CHECK_FALSE(m.isChecked(Command::ToggleWordWrap));
    CHECK(m.isEnabled(Command::ToggleDarkTheme));

    // setChecked/setEnabled 经命令定位更新
    CHECK(m.setChecked(Command::ToggleDarkTheme, false));
    CHECK_FALSE(m.isChecked(Command::ToggleDarkTheme));
    CHECK(m.setEnabled(Command::ToggleWordWrap, false));
    CHECK_FALSE(m.isEnabled(Command::ToggleWordWrap));

    // 未定义命令：返回 false 不崩溃（未知命令按不可用处理，fail-safe）
    CHECK_FALSE(m.setChecked(Command::Quit, true));
    CHECK_FALSE(m.setEnabled(Command::Quit, true));
    CHECK_FALSE(m.isChecked(Command::Quit));
    CHECK_FALSE(m.isEnabled(Command::Quit));
}

TEST_CASE("MenuModel 动态构建条目（Tab 右键菜单预留，M1-3）", "[menu]") {
    // 右键菜单特征：运行时按目标 Tab 现场构建、条目文本可动态拼接（含数量）、
    // 无子菜单、程序化指定位置弹出（MenuHost::track 的 anchor 参数，布局外单测）
    MenuModel m;
    const int ctx = m.addMenu();
    m.addItem(ctx, L"关闭当前文件", {}, Command::CloseCurrentTab);
    m.addItem(ctx, L"关闭右边所有 (3)", {}, Command::CloseTabsToRight);
    m.addItem(ctx, L"关闭左边所有 (0)", {}, Command::CloseTabsToLeft);
    m.addItem(ctx, L"关闭其他文件", {}, Command::CloseOtherTabs);

    REQUIRE(m.itemCount(ctx) == 4);
    for (int i = 0; i < 4; ++i) {
        const MenuItem& it = m.item(ctx, i);
        CHECK(it.kind == MenuItem::Kind::Action);
        CHECK(it.enabled);
        CHECK(it.submenu == -1);
    }
    // 四个命令均可定位且互不相同（命令 id 是路由唯一键）
    Command cmds[4] = {Command::CloseCurrentTab, Command::CloseTabsToRight,
                       Command::CloseTabsToLeft, Command::CloseOtherTabs};
    for (const Command c : cmds) {
        CHECK(m.findCommand(c).has_value());
    }
    // 动态菜单同样支持勾选/置灰更新（API 一致性）
    CHECK(m.setEnabled(Command::CloseTabsToLeft, false));  // 无左边标签时置灰
    CHECK_FALSE(m.isEnabled(Command::CloseTabsToLeft));
    CHECK(m.setChecked(Command::CloseCurrentTab, true));
    CHECK(m.item(ctx, 0).checked);
}

// ---------------------------------------------------------------------------
// 主菜单内容（E1）
// ---------------------------------------------------------------------------

TEST_CASE("主菜单结构（E1）默认无文档状态", "[menu][mainmenu]") {
    const MenuModel m = BuildMainMenu(MainMenuState{});
    // 菜单森林：主菜单 + 文件/编辑/搜索/视图 + 编码/重载/转存/语言 = 9
    REQUIRE(m.menuCount() == 9);
    REQUIRE(m.itemCount(0) == 7);  // 文件▸/编辑▸/搜索▸/──/视图▸/──/退出

    CHECK(m.item(0, 0).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(0, 0).text == L"文件");
    CHECK(m.item(0, 1).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(0, 1).text == L"编辑");
    CHECK(m.item(0, 2).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(0, 2).text == L"搜索");
    CHECK(m.item(0, 3).kind == MenuItem::Kind::Separator);
    CHECK(m.item(0, 4).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(0, 4).text == L"视图");
    CHECK(m.item(0, 5).kind == MenuItem::Kind::Separator);
    CHECK(m.item(0, 6).kind == MenuItem::Kind::Action);
    CHECK(m.item(0, 6).text == L"退出");
    CHECK(m.item(0, 6).command == Command::Quit);
    CHECK(m.item(0, 6).enabled);

    // 文件菜单：五项 + 编码/语言组 + 独立的清单命令。
    const int file = m.item(0, 0).submenu;
    REQUIRE(m.itemCount(file) == 11);
    CHECK(m.item(file, 0).text == L"新建");
    CHECK(m.item(file, 0).shortcut == L"Ctrl+N");
    CHECK(m.item(file, 0).command == Command::NewDocument);
    CHECK(m.item(file, 1).text == L"打开…");
    CHECK(m.item(file, 1).shortcut == L"Ctrl+O");
    CHECK(m.item(file, 2).text == L"保存");
    CHECK(m.item(file, 3).text == L"另存为…");
    CHECK(m.item(file, 3).shortcut == L"Ctrl+Shift+S");
    CHECK(m.item(file, 4).text == L"关闭标签页");
    CHECK(m.item(file, 4).shortcut == L"Ctrl+W");
    CHECK(m.item(file, 5).kind == MenuItem::Kind::Separator);
    CHECK(m.item(file, 6).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(file, 6).text == L"编码");
    CHECK(m.item(file, 7).kind == MenuItem::Kind::Submenu);
    CHECK(m.item(file, 7).text == L"语言");
    CHECK(m.item(file, 8).kind == MenuItem::Kind::Separator);
    CHECK(m.item(file, 9).text == L"打开文档列表…");
    CHECK(m.item(file, 9).command == Command::OpenDocumentList);
    CHECK(m.item(file, 9).enabled);
    CHECK(m.item(file, 10).text == L"保存文档列表…");
    CHECK(m.item(file, 10).command == Command::SaveDocumentList);
    CHECK(m.item(file, 10).enabled);

    // 无文档：文档相关项置灰（M2 接状态源后翻转）；语言组同样级联置灰
    CHECK(m.item(file, 0).enabled);  // 新建
    CHECK(m.item(file, 1).enabled);  // 打开…
    CHECK_FALSE(m.item(file, 2).enabled);  // 保存
    CHECK_FALSE(m.item(file, 3).enabled);  // 另存为…
    CHECK_FALSE(m.item(file, 4).enabled);  // 关闭标签页
    CHECK(m.item(file, 6).enabled);        // 编码组父级（本身可达，子组内置灰）
    CHECK_FALSE(m.item(file, 7).enabled);  // 语言组：无活动文档整组禁用

    // 编码三级级联
    const int enc = m.item(file, 6).submenu;
    REQUIRE(m.itemCount(enc) == 2);
    CHECK(m.item(enc, 0).text == L"通过编码重新加载");
    CHECK(m.item(enc, 1).text == L"通过编码保存");
    CHECK_FALSE(m.item(enc, 0).enabled);  // 无 URL（未命名/无文档）整组禁用
    CHECK_FALSE(m.item(enc, 1).enabled);  // 无文档
    const int encReload = m.item(enc, 0).submenu;
    const int encSave = m.item(enc, 1).submenu;
    CHECK(m.item(encReload, 0).command == Command::ReloadWithEncodingUtf8);
    CHECK(m.item(encReload, 1).command == Command::ReloadWithEncodingGbk);
    CHECK(m.item(encSave, 0).command == Command::SaveWithEncodingUtf8);
    CHECK(m.item(encSave, 1).command == Command::SaveWithEncodingGbk);
    // 默认编码 UTF-8：「通过编码保存」UTF-8 打勾、GBK 不勾
    CHECK(m.item(encSave, 0).checked);
    CHECK_FALSE(m.item(encSave, 1).checked);

    // 编辑组（列模式填充编号）：默认（无文档）置灰；位于文件与搜索之间
    const int edit = m.item(0, 1).submenu;
    REQUIRE(m.itemCount(edit) == 1);
    CHECK(m.item(edit, 0).text == L"插入编号…");
    CHECK(m.item(edit, 0).command == Command::InsertNumbering);
    CHECK(m.item(edit, 0).shortcut.empty());  // DEC-006：无快捷键列
    CHECK_FALSE(m.item(edit, 0).enabled);     // 无文档 + 非多光标

    // 搜索：四项全置灰（无活动文档，B5 欢迎页语义）
    const int search = m.item(0, 2).submenu;
    REQUIRE(m.itemCount(search) == 5);  // 查找/替换/──/下一个/上一个
    CHECK(m.item(search, 0).text == L"查找…");
    CHECK(m.item(search, 0).shortcut == L"Ctrl+F");
    CHECK(m.item(search, 1).text == L"替换…");
    CHECK(m.item(search, 1).shortcut == L"Ctrl+H");
    CHECK(m.item(search, 2).kind == MenuItem::Kind::Separator);
    CHECK(m.item(search, 3).text == L"下一个");
    CHECK(m.item(search, 3).shortcut == L"F3");
    CHECK(m.item(search, 4).text == L"上一个");
    CHECK(m.item(search, 4).shortcut == L"Shift+F3");
    for (int i = 0; i < 5; ++i) {
        if (m.item(search, i).kind == MenuItem::Kind::Action) {
            CHECK_FALSE(m.item(search, i).enabled);
        }
    }

    // 视图：勾选态（dark/wordWrap/docList 默认不勾；lineNumbers/autoIndent
    // 默认开启即勾选）
    const int view = m.item(0, 4).submenu;
    REQUIRE(m.itemCount(view) == 7);  // 5 项 + 末尾分隔线 + 字体…
    CHECK(m.item(view, 0).text == L"深色主题");
    CHECK(m.item(view, 0).command == Command::ToggleDarkTheme);
    CHECK_FALSE(m.item(view, 0).checked);
    CHECK(m.item(view, 1).text == L"自动换行");
    CHECK(m.item(view, 1).command == Command::ToggleWordWrap);
    CHECK_FALSE(m.item(view, 1).checked);
    CHECK(m.item(view, 2).text == L"显示行号");
    CHECK(m.item(view, 2).command == Command::ToggleLineNumbers);
    CHECK(m.item(view, 2).checked);  // MainMenuState.lineNumbers 默认 true
    CHECK(m.item(view, 3).text == L"自动缩进");
    CHECK(m.item(view, 3).command == Command::ToggleAutoIndent);
    CHECK(m.item(view, 3).checked);  // MainMenuState.autoIndent 默认 true
    // 文档列表（文档列表面板）：默认隐藏即不勾选
    CHECK(m.item(view, 4).text == L"文档列表");
    CHECK(m.item(view, 4).command == Command::ToggleDocList);
    CHECK_FALSE(m.item(view, 4).checked);  // MainMenuState.docListVisible 默认 false
    CHECK(m.item(view, 4).shortcut.empty());  // 菜单唯一入口，无快捷键
    // 视图末尾：分隔线 + 字体…（全局编辑区字体/字号设置入口）
    CHECK(m.item(view, 5).kind == MenuItem::Kind::Separator);
}

// 视图▸字体…（编辑区字体设置需求 TC-010~013）：入口位置/文本/命令映射、
// 无文档与有文档两态可用性、无快捷键无勾选态、命令名，以及枚举插入后语言
// 命令组辅助函数的相对偏移不受影响
TEST_CASE("视图▸字体…菜单项（TC-010~013）", "[menu]") {
    // —— TC-010：默认态（无文档）项属性 ——
    {
        const MenuModel m = BuildMainMenu(MainMenuState{});
        const int view = m.item(0, 4).submenu;
        REQUIRE(m.itemCount(view) == 7);
        const MenuItem& it = m.item(view, 6);
        CHECK(it.text == L"字体…");                       // 全角省略号
        CHECK(it.command == Command::SetFont);
        CHECK(it.shortcut.empty());                        // 无快捷键
        CHECK_FALSE(it.checked);                           // 无勾选态
        CHECK(it.enabled);                                 // 全局设置：无文档亦可用
        CHECK(m.item(view, 5).kind == MenuItem::Kind::Separator);  // 前置分隔线
    }
    // —— TC-011/012：hasActiveDocument 两态均 enabled（全局设置语义）——
    {
        MainMenuState s;
        s.hasActiveDocument = false;
        const MenuModel m = BuildMainMenu(s);
        const int view = m.item(0, 4).submenu;
        CHECK(m.item(view, 6).enabled);
    }
    {
        MainMenuState s;
        s.hasActiveDocument = true;
        const MenuModel m = BuildMainMenu(s);
        const int view = m.item(0, 4).submenu;
        CHECK(m.item(view, 6).enabled);
    }
    // —— TC-013：命令名与语言组偏移不受视图分组插入影响 ——
    CHECK(std::wstring(CommandName(Command::SetFont)) == L"SetFont");
    // 语言组：SelectLanguageAuto..PlainText 返回 true / 下标 -1；21 语言项
    // 返回 true / 对应下标 0..20
    CHECK(isSelectLanguageCommand(Command::SelectLanguageAuto));
    CHECK(selectLanguageIndex(Command::SelectLanguageAuto) == -1);
    CHECK(isSelectLanguageCommand(Command::SelectLanguagePlainText));
    CHECK(selectLanguageIndex(Command::SelectLanguagePlainText) == -1);
    for (int i = 0; i < 21; ++i) {
        const Command lang = static_cast<Command>(
            static_cast<int>(Command::SelectLanguageC) + i);
        CHECK(isSelectLanguageCommand(lang));
        CHECK(selectLanguageIndex(lang) == i);
    }
    // SetFont 非语言命令
    CHECK_FALSE(isSelectLanguageCommand(Command::SetFont));
    CHECK(selectLanguageIndex(Command::SetFont) == -1);
}

TEST_CASE("主菜单状态接线（有文档/GBK/主题开关）", "[menu][mainmenu]") {
    MainMenuState s;
    s.hasActiveDocument = true;
    s.activeDocumentHasUrl = true;
    s.currentEncoding = MainMenuState::Encoding::Gbk;
    s.darkTheme = true;
    s.wordWrap = true;
    s.lineNumbers = false;  // 显示行号关闭态（勾选态随状态源）
    s.autoIndent = false;   // 自动缩进关闭态（勾选态随状态源）
    s.docListVisible = true;  // 文档列表面板开启态（勾选态随状态源；默认态
                              // 不勾选由默认态用例覆盖）
    const MenuModel m = BuildMainMenu(s);

    CHECK(m.isEnabled(Command::Save));
    CHECK(m.isEnabled(Command::SaveAs));
    CHECK(m.isEnabled(Command::CloseTab));
    CHECK(m.isEnabled(Command::FindDialog));
    CHECK(m.isEnabled(Command::FindNext));
    CHECK(m.isEnabled(Command::FindPrevious));
    // 有文档但非多光标（multiCursorActive 默认 false）：插入编号仍置灰
    CHECK_FALSE(m.isEnabled(Command::InsertNumbering));

    // 编码组解禁 + 当前编码 GBK 打勾（互斥）
    const int enc = m.item(m.item(0, 0).submenu, 6).submenu;
    CHECK(m.item(enc, 0).enabled);
    CHECK(m.item(enc, 1).enabled);
    const int encSave = m.item(enc, 1).submenu;
    CHECK_FALSE(m.item(encSave, 0).checked);
    CHECK(m.item(encSave, 1).checked);

    // 视图勾选（lineNumbers/autoIndent 关闭 → 不勾；开态勾选由默认态用例覆盖）
    CHECK(m.isChecked(Command::ToggleDarkTheme));
    CHECK(m.isChecked(Command::ToggleWordWrap));
    CHECK_FALSE(m.isChecked(Command::ToggleLineNumbers));
    CHECK_FALSE(m.isChecked(Command::ToggleAutoIndent));
    CHECK(m.isChecked(Command::ToggleDocList));  // 文档列表开启态勾选
}

TEST_CASE("主菜单按命令更新的集成路径（弹出前重建 + 命令定位）", "[menu][mainmenu]") {
    // M2 状态源接入后的使用方式演练：构建 → 按命令翻转勾选 → 校验
    MenuModel m = BuildMainMenu(MainMenuState{});
    CHECK_FALSE(m.isChecked(Command::ToggleWordWrap));
    CHECK(m.setChecked(Command::ToggleWordWrap, true));  // 模拟切换后重建/更新
    CHECK(m.isChecked(Command::ToggleWordWrap));
    const auto ref = m.findCommand(Command::SaveWithEncodingGbk);
    REQUIRE(ref.has_value());
    CHECK(ref->menuId != 0);  // 深层菜单条目
}

// ---------------------------------------------------------------------------
// 编辑组（列模式填充编号）：InsertNumbering 使能条件全交叉 + 顶层顺序 +
// CommandName（DEC-006 无快捷键）
// ---------------------------------------------------------------------------

TEST_CASE("编辑组插入编号使能四组合交叉与命令名", "[menu][mainmenu]") {
    // hasActiveDocument × multiCursorActive 全交叉：仅两者同时为真才可用
    for (int hasDoc = 0; hasDoc <= 1; ++hasDoc) {
        for (int multi = 0; multi <= 1; ++multi) {
            MainMenuState s;
            s.hasActiveDocument = (hasDoc == 1);
            s.multiCursorActive = (multi == 1);
            const MenuModel m = BuildMainMenu(s);
            const auto ref = m.findCommand(Command::InsertNumbering);
            REQUIRE(ref.has_value());
            const MenuItem& it = m.item(ref->menuId, ref->index);
            CHECK(it.text == L"插入编号…");
            CHECK(it.kind == MenuItem::Kind::Action);
            CHECK(it.shortcut.empty());  // DEC-006：不绑定快捷键
            CHECK(m.isEnabled(Command::InsertNumbering) ==
                  (hasDoc == 1 && multi == 1));
        }
    }

    // 顶层顺序：文件 / 编辑 / 搜索 / ── / 视图 / ── / 退出（编辑位于文件与
    // 搜索之间；任何状态下结构不变，此处取全真状态再验一次）
    MainMenuState s;
    s.hasActiveDocument = true;
    s.multiCursorActive = true;
    const MenuModel m = BuildMainMenu(s);
    REQUIRE(m.itemCount(0) == 7);
    const wchar_t* texts[7] = {L"文件", L"编辑", L"搜索", nullptr, L"视图", nullptr, L"退出"};
    for (int i = 0; i < 7; ++i) {
        if (i == 3 || i == 5) {
            CHECK(m.item(0, i).kind == MenuItem::Kind::Separator);
        } else if (i == 6) {
            CHECK(m.item(0, i).kind == MenuItem::Kind::Action);  // 退出
            CHECK(m.item(0, i).text == L"退出");
        } else {
            CHECK(m.item(0, i).kind == MenuItem::Kind::Submenu);
            CHECK(m.item(0, i).text == texts[i]);
        }
    }
    CHECK(m.isEnabled(Command::InsertNumbering));  // 文档 + 多光标 → 可用

    // 命令名（调试日志/自动化输出）
    CHECK(CommandName(Command::InsertNumbering) == L"InsertNumbering");
    CHECK(CommandName(Command::ToggleAutoIndent) == L"ToggleAutoIndent");
}

// ---------------------------------------------------------------------------
// 语言子菜单（代码着色 T3，TC-006）：结构（21 语言 + 自动/纯文本）、勾选态
// 四象限、无活动文档置灰、命令枚举与注册表对应关系
// ---------------------------------------------------------------------------

namespace {
// 语言子菜单 id（从主菜单模型取：文件▸语言▸）
int LanguageMenuOf(const MenuModel& m) {
    const int file = m.item(0, 0).submenu;
    REQUIRE(m.item(file, 7).kind == MenuItem::Kind::Submenu);
    REQUIRE(m.item(file, 7).text == L"语言");
    return m.item(file, 7).submenu;
}
}  // namespace

TEST_CASE("语言子菜单结构：21 语言项 + 分隔线 + 自动/纯文本（TC-006）", "[menu][mainmenu]") {
    MainMenuState s;
    s.hasActiveDocument = true;
    const MenuModel m = BuildMainMenu(s);
    const int lang = LanguageMenuOf(m);

    // 21 语言（core 注册表顺序）+ 分隔线 + 「自动」「纯文本」= 24 行
    REQUIRE(m.itemCount(lang) == 24);
    for (std::size_t i = 0; i < core::languageCount(); ++i) {
        const core::LanguageEntry* entry = core::languageAt(i);
        INFO("language index " << i);
        REQUIRE(entry != nullptr);
        const MenuItem& it = m.item(lang, static_cast<int>(i));
        // 语言项与注册表逐项对应：显示名 + 命令（commands.h 语言命令组按
        // 下标与注册表一一对应，mainmenu 构建依赖该约定）
        CHECK(it.kind == MenuItem::Kind::Action);
        CHECK(it.text == entry->displayName);
        CHECK(it.command == static_cast<Command>(static_cast<int>(Command::SelectLanguageC) +
                                                static_cast<int>(i)));
        CHECK(it.shortcut.empty());  // 菜单唯一入口，无快捷键
        CHECK(it.enabled);           // 叶子不承载 enabled（父级级联置灰语义）
        CHECK_FALSE(it.checked);     // 默认状态（无生效语言）无勾选
    }
    CHECK(m.item(lang, 21).kind == MenuItem::Kind::Separator);
    CHECK(m.item(lang, 22).text == L"自动");
    CHECK(m.item(lang, 22).command == Command::SelectLanguageAuto);
    CHECK(m.item(lang, 23).text == L"纯文本");
    CHECK(m.item(lang, 23).command == Command::SelectLanguagePlainText);
    // 21 个语言命令互不相同且均可定位（路由唯一键）
    for (std::size_t i = 0; i < core::languageCount(); ++i) {
        CHECK(m.findCommand(static_cast<Command>(
                  static_cast<int>(Command::SelectLanguageC) + static_cast<int>(i)))
                  .has_value());
    }
}

TEST_CASE("语言子菜单勾选态四象限（TC-006）", "[menu][mainmenu]") {
    // 象限 1：自动模式 + 生效语言为空（未命名/未知扩展名/纯文本渲染）——
    // 勾「自动」，无语言项勾选，「纯文本」不勾
    {
        MainMenuState s;
        s.hasActiveDocument = true;
        const MenuModel m = BuildMainMenu(s);
        const int lang = LanguageMenuOf(m);
        CHECK(m.item(lang, 22).checked);          // 自动
        CHECK_FALSE(m.item(lang, 23).checked);    // 纯文本
        for (int i = 0; i < 21; ++i) {
            INFO("language index " << i);
            CHECK_FALSE(m.item(lang, i).checked);
        }
    }
    // 象限 2：自动模式 + 自动识别出语言（打开 .cpp）——「自动」与「C++」
    // 同时勾选（语言项勾选 = 当前生效语言，自动识别结果同样显示勾选）
    {
        const core::LanguageEntry* cpp = core::languageById("cpp");
        REQUIRE(cpp != nullptr);
        MainMenuState s;
        s.hasActiveDocument = true;
        s.effectiveLanguageId = cpp->id;
        const MenuModel m = BuildMainMenu(s);
        const int lang = LanguageMenuOf(m);
        CHECK(m.item(lang, 22).checked);  // 仍为自动模式 → 勾「自动」
        const int cppIndex = static_cast<int>(cpp - core::languageAt(0));
        for (int i = 0; i < 21; ++i) {
            INFO("language index " << i);
            CHECK(m.item(lang, i).checked == (i == cppIndex));
        }
    }
    // 象限 3：手动指定语言（.py 手动切 JSON）——勾该语言项，「自动」不勾
    {
        const core::LanguageEntry* json = core::languageById("json");
        REQUIRE(json != nullptr);
        MainMenuState s;
        s.hasActiveDocument = true;
        s.effectiveLanguageId = json->id;
        s.manualLanguage = true;
        const MenuModel m = BuildMainMenu(s);
        const int lang = LanguageMenuOf(m);
        CHECK_FALSE(m.item(lang, 22).checked);  // 手动模式 → 不勾「自动」
        CHECK_FALSE(m.item(lang, 23).checked);
        const int jsonIndex = static_cast<int>(json - core::languageAt(0));
        for (int i = 0; i < 21; ++i) {
            INFO("language index " << i);
            CHECK(m.item(lang, i).checked == (i == jsonIndex));
        }
    }
    // 象限 4：手动指定「纯文本」——勾「纯文本」，无语言项、不勾「自动」
    {
        MainMenuState s;
        s.hasActiveDocument = true;
        s.effectiveLanguageId = {};
        s.manualLanguage = true;
        const MenuModel m = BuildMainMenu(s);
        const int lang = LanguageMenuOf(m);
        CHECK_FALSE(m.item(lang, 22).checked);
        CHECK(m.item(lang, 23).checked);
        for (int i = 0; i < 21; ++i) {
            INFO("language index " << i);
            CHECK_FALSE(m.item(lang, i).checked);
        }
    }
}

TEST_CASE("语言组无活动文档置灰、有文档可用（级联整组不可达）", "[menu][mainmenu]") {
    // 无文档：语言子菜单父级条目置灰（与编码组同款语义：叶子不单独置灰，
    // 父级置灰即整组不可达）
    {
        const MenuModel m = BuildMainMenu(MainMenuState{});
        const int file = m.item(0, 0).submenu;
        CHECK(m.item(file, 7).kind == MenuItem::Kind::Submenu);
        CHECK_FALSE(m.item(file, 7).enabled);
    }
    // 有活动文档（含未命名）：语言组可用
    {
        MainMenuState s;
        s.hasActiveDocument = true;
        const MenuModel m = BuildMainMenu(s);
        const int file = m.item(0, 0).submenu;
        CHECK(m.item(file, 7).enabled);
    }
}

TEST_CASE("语言命令枚举与 CommandName/辅助函数一致性（轻量）", "[menu][mainmenu]") {
    // 命令名（调试日志/自动化输出）
    CHECK(CommandName(Command::SelectLanguageAuto) == L"SelectLanguageAuto");
    CHECK(CommandName(Command::SelectLanguagePlainText) == L"SelectLanguagePlainText");
    CHECK(CommandName(Command::SelectLanguageC) == L"SelectLanguageC");
    CHECK(CommandName(Command::SelectLanguageYaml) == L"SelectLanguageYaml");
    // 辅助函数：语言命令区间判定 + 注册表下标映射（main.cpp 路由依赖）
    CHECK(isSelectLanguageCommand(Command::SelectLanguageAuto));
    CHECK(isSelectLanguageCommand(Command::SelectLanguageYaml));
    CHECK_FALSE(isSelectLanguageCommand(Command::Quit));
    CHECK_FALSE(isSelectLanguageCommand(Command::NewDocument));
    CHECK_FALSE(isSelectLanguageCommand(static_cast<Command>(
        static_cast<int>(Command::SelectLanguageYaml) + 1)));  // 组末之后
    CHECK(selectLanguageIndex(Command::SelectLanguageAuto) == -1);
    CHECK(selectLanguageIndex(Command::SelectLanguagePlainText) == -1);
    CHECK(selectLanguageIndex(Command::NewDocument) == -1);
    CHECK(selectLanguageIndex(Command::SelectLanguageC) == 0);
    CHECK(selectLanguageIndex(Command::SelectLanguageYaml) == 20);
    // 与注册表条目数一致（枚举组连续排布约定的钉子：commands.h 21 项语言
    // 命令 ↔ core::languageCount()）
    CHECK(selectLanguageIndex(static_cast<Command>(
              static_cast<int>(Command::SelectLanguageC) +
              static_cast<int>(core::languageCount()) - 1)) ==
          static_cast<int>(core::languageCount()) - 1);
}

// ---------------------------------------------------------------------------
// ComputeMenuLayout：布局数学
// ---------------------------------------------------------------------------

namespace {
std::vector<MenuItem> MakeLayoutItems() {
    // A（有快捷键）/ B（长标签）/ C（子菜单）
    std::vector<MenuItem> items(3);
    items[0].text = L"标签A";
    items[0].shortcut = L"Ctrl+S";
    items[1].text = L"超长标签条目文本";
    items[2].kind = MenuItem::Kind::Submenu;
    items[2].text = L"子菜单";
    return items;
}
}  // namespace

TEST_CASE("ComputeMenuLayout 列预留与夹取 100%", "[menu]") {
    const auto items = MakeLayoutItems();
    const MenuLayout L = ComputeMenuLayout(items, {100, 200, 60}, {50, 0, 0}, 96);
    // 宽 = 左段(10+20+6) + 标签列 200 + 右段(28+50 + 18 + 10) = 342 → 夹到 MaxWidth 320
    CHECK(L.width == 320);
    // 高 = 1(边框) + 3×32 + 1 = 98
    CHECK(L.height == 98);
    REQUIRE(L.rows.size() == 3);
    CHECK(L.rows[0].bounds.top == 1);
    CHECK(L.rows[0].bounds.bottom == 33);
    CHECK(L.rows[1].bounds.top == 33);
    // 标签区右界 = 快捷键列起点（320 - 106）
    CHECK(L.rows[0].text.right == 214);
    CHECK(L.rows[0].text.left == 36);
    // 快捷键区右对齐列
    CHECK(L.rows[0].shortcut.left == 242);
    CHECK(L.rows[0].shortcut.right == 292);
    // 箭头列仅在子菜单条目行（本菜单存在子菜单 → 整体预留箭头列）
    CHECK(L.rows[2].hasArrow);
    CHECK_FALSE(L.rows[0].hasArrow);
    CHECK_FALSE(L.rows[0].hasCheck);
}

TEST_CASE("ComputeMenuLayout DPI 200% 换算", "[menu]") {
    const auto items = MakeLayoutItems();
    // 200%：文本宽度按同 DPI 字体测量（近似翻倍），布局常量同倍缩放
    const MenuLayout L = ComputeMenuLayout(items, {200, 400, 120}, {100, 0, 0}, 192);
    CHECK(L.width == 640);  // 684 → 夹到 Scale(320,192)=640
    CHECK(L.height == 194);  // 1 + 3×64 + 1
    CHECK(L.rows[0].bounds.bottom == 65);  // 1+64
    CHECK(L.rows[0].text.left == 72);      // (20+40+12)
    CHECK(L.rows[0].text.right == 428);    // 640 - (56+100+36+20)
}

TEST_CASE("ComputeMenuLayout 最小宽/无快捷键列/分隔行", "[menu]") {
    // 单条目无快捷键无箭头：自然宽 66 → 夹到 MinWidth 132
    std::vector<MenuItem> items;
    items.push_back({.kind = MenuItem::Kind::Action, .text = L"确定"});
    MenuLayout L = ComputeMenuLayout(items, {20}, {0}, 96);
    CHECK(L.width == 132);
    CHECK(L.height == 34);  // 1 + 32 + 1
    CHECK(L.rows[0].shortcut.right == 0);  // 无快捷键列
    CHECK_FALSE(L.rows[0].hasArrow);

    // 分隔行高 9 逻辑、位于两行之间；勾选行 hasCheck
    std::vector<MenuItem> items3(3);
    items3[0].text = L"上";
    items3[1].kind = MenuItem::Kind::Separator;
    items3[2].text = L"下";
    items3[2].checked = true;
    L = ComputeMenuLayout(items3, {20, 0, 20}, {0, 0, 0}, 96);
    CHECK(L.rows[1].bounds.bottom - L.rows[1].bounds.top == 9);
    CHECK(L.rows[1].bounds.top == 33);   // 紧随第一行
    CHECK(L.rows[2].bounds.top == 42);
    CHECK(L.rows[2].hasCheck);
    CHECK_FALSE(L.rows[0].hasCheck);
    CHECK(L.height == 75);  // 1 + 32 + 9 + 32 + 1
}

TEST_CASE("MenuLayoutHitTest 行命中", "[menu]") {
    std::vector<MenuItem> items3(3);
    items3[0].text = L"甲";
    items3[1].kind = MenuItem::Kind::Separator;
    items3[2].text = L"乙";
    const MenuLayout L = ComputeMenuLayout(items3, {20, 0, 20}, {0, 0, 0}, 96);
    CHECK(MenuLayoutHitTest(L, {5, 5}) == 0);    // 第一行
    CHECK(MenuLayoutHitTest(L, {130, 40}) == 1); // 分隔行（几何语义：返回下标）
    CHECK(MenuLayoutHitTest(L, {5, 60}) == 2);   // 第三行
    CHECK(MenuLayoutHitTest(L, {5, 200}) == -1); // 菜单下方
    CHECK(MenuLayoutHitTest(L, {200, 5}) == -1); // 菜单右侧
    CHECK(MenuLayoutHitTest(L, {-1, 5}) == -1);  // 菜单左侧
}

// ---------------------------------------------------------------------------
// 菜单字体回退公式（Win32界面体验修复 F1 / TC-001）。lfMenuFont 主路径的
// HFONT 为 MenuHost 私有、无 ForTest 访问器，离线可钉死的是回退换算契约：
// pt→px 必须经 MulDiv(pt, dpi, 72)（96 DPI 下 9pt=12px 字符高）；此前 bug
// 根因正是误用 Scale() 把 pt 当像素（96 DPI 渲染成 9px≈6.75pt）。
// ---------------------------------------------------------------------------

TEST_CASE("菜单字体回退公式：pt→px 正确换算契约（F1 根因回归钉）", "[menu]") {
    CHECK(menu_metrics::FontPt == 9);
    // 正确换算：96 DPI 字符高 12px（=系统菜单 9pt 标准），200% 下 24px
    CHECK(-MulDiv(menu_metrics::FontPt, 96, 72) == -12);
    CHECK(-MulDiv(menu_metrics::FontPt, 192, 72) == -24);
    // 旧 bug 形态对照：Scale(9,96)=9px——断言其确为 9，锁定「回退不再走该路径」
    // 的语义对照（ensureSessionFont 回退分支使用 MulDiv 形态，见 menu.cpp）
    CHECK(Scale(menu_metrics::FontPt, 96) == 9);
}
