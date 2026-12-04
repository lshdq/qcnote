// qcnote M1：无边框窗口基建 + 自绘标题栏（窗口控制、菜单按钮、Tab 区）。
// M1 第二阶段：菜单系统（ui/menu + ui/mainmenu）；M1 第三阶段：Tab 条 + 欢迎页。
// M2-B：Scintilla 编辑区（editor/scintillaedit，每文档一实例）+ DocumentManager
//       接线（事件驱动 Tab/标题/状态栏/编辑器实例增删）+ 命令路由实装（A1 全
//       链路：新建/打开/保存/另存为/关闭/编码重载与转存/换行）+ 工具栏/状态栏
//       （E3）+ 基础自绘对话框（ui/dialog，E4 基座）+ 命令行位置参数打开（D2）。
// M3-B：查找替换对话框（ui/searchdialog + editor/searchcontroller，B5/DEC-009）
//       + 多光标交互映射（editor/multicursorcontroller，B4/DEC-008）+ 匹配高亮
//       indicator + 状态栏多光标字段。
// M4-B：会话/草稿接线（core/sessionmanager + core/draftcachemanager）——启动
//       恢复时序（会话文档/几何→显示→草稿→冲突决策）、运行中防抖（200ms
//       WM_TIMER 驱动会话 500ms / 草稿 1000ms）、失焦即写、热退出免提示
//       （C4：flushNow+persistNow 后直接退出）、关闭三选确认（A4，含 Tab 右键
//       批量关闭锚点 A3）、编码重载确认（B1）、草稿冲突汇总对话框（DEC-006）；
//       测试钩子：--userdir=<path>（用户目录重定向）与 --selftest-dump=<path>
//       （WM_APP+6 状态采样 JSON）。
// M5：单实例/Shell（platform/singleinstance + platform/shellintegration）——
//       启动早期命名互斥量判主（二次实例 WM_COPYDATA 转发命令行后退出码 0，
//       失败降级独立运行，D1）、主实例打开队列消化（WM_APP+8，去重激活+前置
//       窗口）、命令行位置参数绝对化（D2）、首启「添加右键菜单」提示（D3，
//       旧版询问语义非自动注册）；测试钩子：--no-shell-prompt 与
//       --selftest-shell-register/unregister/query=<suffix>（临时键名注入）。
// 外部文件改动检测（core/externalchangemonitor + main.cpp 接线，2026-11）：
//       仅活动文档受检——timer 7 轮询（默认 1000ms）+ 切换标签/窗口激活立即
//       触发；stat 初筛 + 内容哈希两级校验。干净文档静默自动重载（编码自动
//       识别），脏文档三选决策框（重新加载/保留修改/另存为…），删除一次性
//       提示；基线快照刷新 = 写路径事件订阅 + 显式刷新双保险（DEC-005）。
//       测试钩子：--watch-interval-ms=<n>（轮询间隔注入）与
//       --selftest-filewatch[=<结果文件>]（WM_APP+12 阶段推进，生产 poll tick
//       驱动等待）。
// 文档列表面板（ui/doclist + main.cpp 组装接线，任务 C）：左侧常驻列表显示
//       全部打开文档（数据与 Tab 条同源同批），点击切换、右键复用 Tab 命令集、
//       分隔条拖拽调宽（Esc/捕获丢失/失焦收口）、溢出自绘滚动条、tooltip
//       （宿主 timer 8）。布局统一走 UpdateContentLayout（完整内容区 → 面板左
//       切片 → 编辑区收缩 → 欢迎页左内缩）；显隐/宽度随会话持久化（[editor]
//       docListVisible/docListWidth，逻辑像素跨 DPI 稳定）。测试钩子：
//       --selftest-doclist[=<结果文件>]（WM_APP+13 阶段推进）与 kMsgSelftestCommand
//       7=ToggleDocList + --selftest-dump docList 采样段（持久化 e2e 用）。
// 编辑区字体设置（ui/fontdialog + main.cpp 组装接线）：视图▸末尾分隔线 +
//       「字体…」（无快捷键、无文档亦可用）打开自绘主题化对话框——字体族
//       （枚举已安装族）+ 字号（6–72 整数）两维；确定后 g_editors.setFont
//       全部编辑区实例即时应用（含行号数字；新实例经 configure 继承），随
//       会话持久化（[editor] fontName/fontSize，启动恢复钳字号 + 未安装族名
//       回退 Consolas）。测试钩子：--selftest-dump 的 font 段与
//       kMsgSelftestCommand 8=SetFont（headless e2e 跨进程驱动对话框）。
//
// 模块职责划分：
//   ui/theme    —— 语义主题 token + DPI 换算
//   ui/titlebar —— 标题栏布局/自绘/按钮交互
//   ui/tabs     —— Tab 条（数据来自 DocumentManager 快照）
//   ui/welcome  —— 欢迎页（无文档时显示；内容区随工具栏/状态栏 chrome 内缩）
//   ui/menu     —— 自绘弹出菜单框架；ui/mainmenu 主菜单内容
//   ui/toolbar  —— 工具栏（新建/打开/保存/自动换行，E3 + F2）
//   ui/statusbar—— 状态栏（行列/字符数/编码/换行/路径，E3）
//   ui/dialog   —— 基础对话框基座（E4：居中/拖动把手/边界约束；模态确认框
//                  showModal + 非模态提示 show）
//   editor/…    —— Scintilla 编辑器组件（每文档一实例；内容增量同步）
//   core/…      —— 纯逻辑文档系统（M2-A，只读使用）
//   main.cpp    —— 窗口过程与组装层：事件接线、命令路由、快捷键（消息循环拦截）、
//                  文件对话框、布局（标题栏→工具栏→编辑区/欢迎页→状态栏）
//
// 无边框方案要点（需求 E1/E2）：保留 WS_CAPTION|WS_THICKFRAME|WS_SYSMENU…，
// WM_NCCALCSIZE 客户区全窗化，WM_NCHITTEST 自定义命中（详见 M1 注释）。
//
// 快捷键：窗口级，消息循环内拦截（对齐旧 QML 窗口级 Shortcut）——编辑器持有
// 焦点时 Ctrl+N/O/S/W、Ctrl+Shift+S、Ctrl+Tab/Shift+Tab 仍生效；Ctrl+F/H 打开
// 查找替换对话框、F3/Shift+F3 关闭态跳转（B5）。多光标触发键（Ctrl+D、
// Ctrl+Alt+方向等）在 Scintilla 子类化层拦截（editor/multicursorcontroller）。
// 菜单 tracking/模态确认框/系统文件对话框打开期间各自运行模态消息循环，主循环
// 不泵消息——快捷键天然屏蔽；非模态工具对话框（查找/字体/编号）与提示框打开
// 期间主循环照常泵消息，键盘按焦点归属（A6）：焦点在对话框内时全局快捷键
// 不处理、交由对话框自身，焦点在主窗口时一切照常。
//
// M3 接入：查找替换对话框（Ctrl+F/H 实装）；M4 接入：关闭三选确认/草稿/会话；
// M5：单实例/shell；M6：深色主题；外部文件改动检测（timer 7 轮询 + 决策编排）。

#include <windows.h>
#include <windowsx.h>  // GET_X_LPARAM / GET_Y_LPARAM
#include <dwmapi.h>    // DwmSetWindowAttribute（Win11 隐藏系统边框线）
#include <commdlg.h>   // GetOpenFileNameW / GetSaveFileNameW
#include <shellapi.h>  // CommandLineToArgvW
#include <imm.h>       // IMN_* 常量（IME 消息注入自查；不调用 IMM 函数）

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "Scintilla.h"  // Scintilla_RegisterClasses：静态链接时替代 DLL 自注册

#include "core/document.h"
#include "core/documentlist.h"
#include "core/documentmanager.h"
#include "core/externalchangemonitor.h"
#include "core/format.h"
#include "core/draftcachemanager.h"
#include "core/encoding.h"
#include "core/localstorage.h"
#include "core/sessionmanager.h"
#include "core/syntax.h"
#include "core/textutil.h"
#include "editor/multicursorcontroller.h"
#include "editor/scintillaedit.h"
#include "editor/searchcontroller.h"
#include "editor/selectionhighlighter.h"
#include "platform/explorer.h"
#include "platform/shellintegration.h"
#include "platform/singleinstance.h"
#include "ui/commands.h"
#include "ui/dialog.h"
#include "ui/doclist.h"
#include "ui/mainmenu.h"
#include "ui/menu.h"
#include "ui/numberingdialog.h"
#include "ui/fontdialog.h"  // 字体对话框（编辑区字体设置；需在 numberingdialog 之后包含）
#include "ui/searchdialog.h"
#include "ui/statusbar.h"
#include "ui/tabs.h"
#include "ui/theme.h"
#include "ui/titlebar.h"
#include "ui/toolbar.h"
#include "ui/welcome.h"

namespace {

constexpr wchar_t kMainWindowClass[] = L"QcnoteMainWindow";

// 与 qcnote.rc 中 IDI_ICON1 的数值保持一致（exe 首个图标资源即任务栏/资源管理器默认图标）
constexpr int kIconResourceId = 101;

// 初始窗口尺寸（逻辑单位，需求 C1 默认几何 1000×640；PMv2 下按主屏 DPI 换算成像素）
constexpr int kInitialWidthLogical = 1000;
constexpr int kInitialHeightLogical = 640;

// 自动化验证阶段消息（WM_APP..WM_APP+9 中 MenuHost 仅透传 +0..+9；主窗口侧
// 用 +2/+3/+4 触发各模式自测推进，与弹出层透传通道无冲突、模式互斥）
constexpr UINT kMsgSelftestStage = WM_APP + 2;       // M1-2 菜单
constexpr UINT kMsgTabsSelftestStage = WM_APP + 3;   // M1-3 Tab 条
constexpr UINT kMsgDocSelftestStage = WM_APP + 4;    // M2-B 文档全链路
constexpr UINT kMsgSearchSelftestStage = WM_APP + 5; // M3-B 查找替换 + 多光标
constexpr UINT kMsgSelftestDump = WM_APP + 6;        // M4-B 状态采样（--selftest-dump）
// e2e 命令触发钩子（--headless 组合）：wParam 1=NewDocument（=Ctrl+N）
// 2=CycleTab(+1)（=Ctrl+Tab）3=CloseTab（=Ctrl+W）4=ToggleDarkTheme（=菜单
// 「深色主题」，E5 持久化 e2e 用）。真实键盘路径的 GetKeyState 判定不认
// post/sent 消息（M4-B 实测），不可见窗口也不能走
// SetForegroundWindow+keybd_event 真实输入流（会抢用户前台焦点）——测试等价
// 路径：直接触发与快捷键处理完全相同的命令函数；真实键盘路径属人工验收
constexpr UINT kMsgSelftestCommand = WM_APP + 7;
// M5 单实例打开队列消化（WM_COPYDATA 处理内只入队+投递，实际打开在此异步
// 执行——解除转发方 SendMessage 阻塞后由消息循环消化）
constexpr UINT kMsgDrainForwardedPaths = WM_APP + 8;
// M6 主题自测推进（--selftest-theme；与既有 +2..+8 模式互斥不并发）
constexpr UINT kMsgThemeSelftestStage = WM_APP + 9;
// 列模式填充编号自测推进（--selftest-numbering；+10 在 MenuHost/对话框
// WM_APP..+9 测试透传段之外，与既有自测模式互斥不并发）
constexpr UINT kMsgNumberingSelftestStage = WM_APP + 10;
// DPI 变化后行号边宽度重算（主窗口 WM_DPICHANGED 处理内 PostMessage
// 「延迟一拍」触发：入队晚于 WM_DPICHANGED 的 sent-message 链，执行时
// Scintilla 子窗口已按新 DPI 重测字体（WM_DPICHANGED_AFTERPARENT））
constexpr UINT kMsgRefreshLineNumbers = WM_APP + 11;
// 外部文件改动检测自测阶段推进（--selftest-filewatch；+12 在 MenuHost/对话框
// WM_APP..+9 测试透传段与 +10/+11 已占编号之外顺延，与既有自测模式互斥不并发）
constexpr UINT kMsgFileWatchSelftestStage = WM_APP + 12;
// 文档列表面板自测阶段推进（--selftest-doclist；+13 在 +10/+11/+12 已占编号
// 之外顺延，与既有自测模式互斥不并发；MenuHost 只透传 +0..+9，不受影响）
constexpr UINT kMsgDocListSelftestStage = WM_APP + 13;
constexpr UINT kMsgListIoSelftest = WM_APP + 15;  // 仅 --headless --selftest-list-io

// 主窗口宿主 timer id 分配（tabs.cpp / tabs.h / toolbar.h / statusbar.h /
// doclist.h 同源约定，单窗口内必须互斥，否则 WM_TIMER 互相误路由）：
//   1 = 会话防抖轮询 / 2 = Tab tooltip / 3 = 工具栏 tooltip / 4 = 状态栏
//   tooltip / 5 = 转发队列消化重试 / 6 = Tab 拖拽让位动画（kDragAnimTimerId）
//   7 = 外部文件改动检测轮询（kTimerFileWatch）
//   8 = 文档列表面板 tooltip（kDocListTooltipTimerId）
//   9 = Tab 滚动按钮连发（kScrollRepeatTimerId，tabs.h 公开）
constexpr UINT_PTR kTimerSessionFlush = 1;
// M5 转发队列消化重试定时器（模态对话框打开期间推迟消化，防重入叠加）
constexpr UINT_PTR kTimerForwardDrainRetry = 5;
static_assert(kTimerForwardDrainRetry >= 5,
              "宿主 timer id 须避开 1-4（会话轮询/Tab/工具栏/状态栏已占用）");
// 外部文件改动检测轮询定时器（间隔 g_watchIntervalMs，默认 1000ms；DEC-001）：
// 每 tick 对活动文档跑一轮检测（PollActiveDocumentNow）；切换标签/窗口激活的
// 立即检测不经此定时器。恢复期/模态期间 tick 内跳过检测（防重入）
constexpr UINT_PTR kTimerFileWatch = 7;
constexpr UINT_PTR kTimerDocumentListIo = 11;  // UI 收口轮询（worker 不持有任何 HWND）
constexpr UINT_PTR kTimerListSessionRestore = 12;

ui::TitleBar g_titleBar;
// 标题栏窗口控制按钮「按下会话」（防点击穿透，方案 A）：按下只记录 + SetCapture，
// 捕获期间移动/松开以客户区消息形态回到本窗口；松开时仍在原按钮上才执行动作。
// SetCapture 保证物理松开事件必被本窗口消化——修复旧「down 即执行」在窗口销毁
// 后 mouse-up 穿透到身后应用的缺陷（状态机见 ui::CaptionPressSession）
ui::CaptionPressSession g_captionPress;
ui::MenuHost g_menuHost;            // 菜单弹出层（模态 track；Tab 右键菜单复用）
ui::MainMenuState g_menuState;      // 弹出前按文档状态刷新
ui::TabStrip g_tabs;                // Tab 条（数据 = DocumentManager 快照）
ui::DocListPanel g_docList;         // 文档列表面板（左侧常驻列表；数据与 Tab 条
                                    // 同源同批刷新，鼠标消息由本层按区域转发）
ui::WelcomePage g_welcome;          // 欢迎页（无文档时显示，A5）
ui::Toolbar g_toolbar;              // 工具栏（E3）
ui::StatusBar g_statusBar;          // 状态栏（E3）
ui::DialogHost g_dialogHost;        // 模态确认框宿主（决策类确认框；E4 基座）
ui::DialogHost g_noticeHost;        // 非模态提示框宿主（错误/结果提示；A1：独立实例，
                                    // 与 g_dialogHost 不混用；不计入 UiLocked，入队依次显示）
ui::SearchDialog g_searchDialog;    // 查找替换对话框（B5，M3-B；非模态）
ui::NumberingDialog g_numberingDialog;  // 插入编号对话框（DEC-009：全局实例，非模态；
                                        // 确定时按当时活动编辑器重新校验多光标，A2）
ui::FontDialog g_fontDialog;  // 字体对话框（编辑区字体设置；非模态，结果经回调交付）
editor::EditorHost g_editors;       // Scintilla 编辑器（每文档一实例）
editor::MultiCursorHost g_multiCursor;      // 多光标交互映射（B4，M3-B）
editor::SearchController g_searchCtl;       // 查找控制器（B5，M3-B）
editor::SelectionHighlighter g_selectionHighlighter;  // 选区同文高亮（需求-选区相同文本高亮）
core::DocumentManager g_docManager; // 全局唯一文档管理器（M2-A）
HWND g_mainWindow = nullptr;
// 窗口标题同值短路缓存（F1）：RefreshWindowTitle 位于选区拖拽的逐帧采样路径
// （SCN_UPDATEUI → metadata 链），标题未变化时跳过 SetWindowTextW。初始为空，
// 首次调用（无文档标题 L"qcnote"）会多设置一次，无害
std::wstring g_lastWindowTitle;
int g_stTitleSets = 0;  // 自测采样：SetWindowTextW 实际执行次数（F1 短路验证）
bool g_windowActive = true;    // E2 边界线活动/非活动换色（标题栏配色不随焦点变化，E1）
bool g_trackingClientMouse = false;  // 客户区 TrackMouseEvent（TME_LEAVE）挂载标志
bool g_fileDialogOpen = false;       // 文件对话框打开中（uiLocked 语义 + WM_CLOSE 拒绝）
bool g_wordWrap = false;             // 自动换行全局开关（旧版全局语义，B2）
bool g_lineNumbers = true;           // 显示行号全局开关（默认显示，会话持久化）
bool g_autoIndent = true;            // 回车自动缩进全局开关（默认开启，会话持久化）
// 编辑区字体全局设置（默认 Consolas 11pt；所有实例共享，会话持久化
// [editor] fontName/fontSize）
editor::FontSpec g_font{editor::kDefaultFontFamily, editor::editor_metrics::FontPt};

// 启动位置参数（D2：待打开文件路径，可多个）
std::vector<std::filesystem::path> g_initialPaths;

// ---------------------------------------------------------------------------
// M4-B 会话/草稿状态
// ---------------------------------------------------------------------------

core::SessionPaths g_paths;                        // resolvePaths 结果（ini + drafts 落点）
std::unique_ptr<core::DraftCacheManager> g_drafts; // 草稿防抖管线（wWinMain 构造）
core::Debouncer g_sessionDebounce{500};            // 会话 500ms 防抖（时钟注入）
bool g_restoring = false;            // 启动恢复期屏蔽标志：事件触发的防抖不落盘
core::WindowGeometry g_lastNormal{}; // 最近 Windowed 态 normal 几何（最大化期间不更新）
bool g_lastMaximized = false;        // 最近非最小化态是否最大化（最小化不更新）
std::filesystem::path g_userDirOverride; // --userdir=<path> 测试钩子（用户根目录重定向）
std::wstring g_selftestDumpPath;         // --selftest-dump=<path> 测试钩子（状态采样输出）
bool g_headless = false;    // --headless 测试钩子：窗口不显示（消息循环照常；不扰前台）
bool g_noActivate = false;  // --noactivate 测试钩子：SW_SHOWNOACTIVATE（可见不抢焦点；metrics 用）

// —— M5 单实例/Shell（D1/D3）状态 ——
HANDLE g_singleInstanceMutex = nullptr;  // 主实例持有的命名互斥量（进程退出自动释放）
ULONG_PTR g_instanceDomainTag = 0;       // 本进程单实例域（互斥量名/窗口属性同源派生）
std::vector<std::filesystem::path> g_forwardedOpenQueue;  // WM_COPYDATA 到达的待打开队列
bool g_noShellPrompt = false;            // --no-shell-prompt 测试钩子（跳过首启右键菜单提示）
enum class ShellHookOp { None, Register, Unregister, Query };
ShellHookOp g_shellHookOp = ShellHookOp::None;  // --selftest-shell-* 测试钩子
std::wstring g_shellHookSuffix;                 // 注入的临时键名后缀（TC-I11）

// —— 外部文件改动检测（需求-外部文件改动检测）生产状态 ——
// 检测器生产注入（stat 三分采样 + LocalStorage 归一化内容哈希比对，实现见
// 「外部文件改动检测编排」段）：poll 由 timer 7 / 切换标签 / 窗口激活的
// PollActiveDocumentNow 驱动（DEC-001 单线程事件驱动，无竞态）
std::optional<core::FileStatSample> StatFileForWatch(const std::filesystem::path& path);
bool DiskContentMatchesBaseline(const std::filesystem::path& path, const core::Document& doc);
core::ExternalChangeMonitor g_fileWatch(&StatFileForWatch, &DiskContentMatchesBaseline);
int g_watchIntervalMs = 1000;  // 轮询间隔（--watch-interval-ms=<n> 测试钩子注入短值）
// 基线刷新 url 比对表（uid → 上次刷新时 url）：OnDocumentMetadataChanged 高频
// 触发（光标每次移动都发 metadata 事件），无条件刷新会在打字期间逐键重置快照
// 吸收外部改动——按 url 变化才刷新（DEC-010）
std::unordered_map<std::string, std::filesystem::path> g_fileWatchLastUrl;
struct ImportedWatchState {
    std::uint64_t revision = 0;
    std::optional<core::FileStatSample> warnedUnreadable;
};
std::unordered_map<std::string, ImportedWatchState> g_importedWatches;
std::uint64_t g_importedWatchRevision = 0;
void RefreshFileWatchBaseline(core::Document& doc);
void InvalidateImportedWatch(core::Document* doc) {
    if (!doc) return;
    const auto found = g_importedWatches.find(doc->uid());
    if (found != g_importedWatches.end()) {
        g_fileWatch.forget(doc->uid());
        found->second.revision = ++g_importedWatchRevision;
        found->second.warnedUnreadable.reset();
    }
}
void RegisterImportedWatch(core::Document& doc, const std::optional<core::FileStatSample>& stat) {
    try {
        g_fileWatchLastUrl.emplace(doc.uid(), doc.url());
        g_importedWatches.emplace(doc.uid(), ImportedWatchState{++g_importedWatchRevision});
        if (stat)
            (void)g_fileWatch.observeSample(doc, *stat, true);
    } catch (...) {
        g_fileWatch.forget(doc.uid());
        g_fileWatchLastUrl.erase(doc.uid());
        g_importedWatches.erase(doc.uid());
        throw;
    }
}
std::filesystem::path g_listIoSelftestDir;  // 非空且 headless 才启用
bool ListIoSelftestActive() { return g_headless && !g_listIoSelftestDir.empty(); }
bool g_listIoTestPersist = false;
bool g_listIoTestHoldRestore = false;
std::shared_ptr<void> g_restoreTestGate;
std::optional<std::filesystem::path> g_listIoTestOpenPath;
int g_listIoTestDraftChoice = 0; // Esc/稍后
std::size_t g_listIoDraftConflicts = 0;

struct DeferredListRestore {
    core::SessionDocumentEntry entry;
    std::deque<std::filesystem::path> draftFiles;
};
std::deque<DeferredListRestore> g_deferredListRestores;
// 已选择稍后处理的项只参与持久化，不进本次待处理队列。
std::vector<core::SessionDocumentEntry> g_postponedListRestores;
struct DeferredDraftHandoff {
    core::SessionDocumentEntry entry;
    std::shared_ptr<const bool> retired;
};
std::vector<DeferredDraftHandoff> g_deferredDraftHandoffs;
std::unordered_map<std::string, int> g_startupTabPositions;
std::optional<std::filesystem::path> g_deferredSessionActive;
bool g_deferredActiveSatisfied = false;
int g_deferredActivePosition = -1;
std::uint64_t g_activeChangeRevision = 0;
std::uint64_t g_deferredActiveRevision = 0;

// —— M1-2 菜单自动化验证（--selftest-menu=<结果文件>）状态 ——
bool g_selftestMenu = false;
std::wstring g_selftestOut;
int g_selftestStage = 0;
bool g_stCascade = false, g_stEscapeLevels = false, g_stNoCommand = false;
bool g_stFocusOpen = false, g_stFocusRestore = false;
bool g_stMouseExpand = false, g_stMouseQuit = false;
bool g_stF4BareIgnored = false, g_stF4SysQuit = false;  // P3 回归：F4 形态区分
bool g_stMenuCloseRejected = false;  // P10 回归：菜单 tracking 中 WM_CLOSE 被拒
int g_stProbe[2] = {-1, -1};
ui::Command g_lastRouted = ui::Command::None;

// —— M1-3 Tab 条自动化验证（--selftest-tabs=<结果文件>）状态 ——
bool g_selftestTabs = false;
std::wstring g_selftestTabsOut;
int g_tabsStage = 0;
int g_stActivatedCb = -1;      // 最近一次 onTabActivated 回调参数（自测采样）
int g_stCtxIndex = -1;         // 最近一次 onTabContextCommand 的 index
ui::Command g_stCtxCmd = ui::Command::None;
bool g_stTabsInit = false, g_stTabsClick = false, g_stTabsKeyboard = false;
bool g_stTabsContext = false, g_stTabsOverflow = false, g_stTabsWelcome = false;
// Tab 拖拽重排场景（TC-005..009；mock 直驱，DEC-003）
bool g_stTabsDragCommit = false, g_stTabsDragClick = false, g_stTabsDragEsc = false;
bool g_stTabsDragCapture = false, g_stTabsDragEdge = false;
int g_stReorderedFrom = -1;   // 最近一次 onTabReordered 的 from（自测采样）
int g_stReorderedTo = -1;     // 最近一次 onTabReordered 的 to
int g_stReorderedCount = 0;   // onTabReordered 触发计数

// —— M2-B 文档全链路自动化验证（--selftest-doc=<结果文件>）状态 ——
bool g_selftestDoc = false;
std::wstring g_selftestDocOut;
int g_docStage = 0;
std::filesystem::path g_selftestBaseDir;  // 结果文件所在目录（临时文件落点）

// —— M3-B 查找替换 + 多光标自动化验证（--selftest-search=<结果文件>）状态 ——
bool g_selftestSearch = false;
std::wstring g_selftestSearchOut;
int g_searchStage = 0;
std::wstring g_searchDetail;  // 各阶段采样明细（失败定位；写 <结果文件>.detail.txt）

// —— M6 主题自动化验证（--selftest-theme=<结果文件>）状态 ——
bool g_selftestTheme = false;
std::wstring g_selftestThemeOut;
int g_themeStage = 0;
std::wstring g_themeDetail;  // 采样明细（像素/DWM/Scintilla 色；失败定位）

// —— 列模式填充编号自动化验证（--selftest-numbering=<结果文件>）状态 ——
bool g_selftestNumbering = false;
std::wstring g_selftestNumberingOut;
int g_numberingStage = 0;

// —— 外部文件改动检测自动化验证（--selftest-filewatch=<结果文件>）状态 ——
// 断言采样集合/阶段推进机制见「外部文件改动检测自动化验证」段（DEC-011）
bool g_selftestFileWatch = false;
std::wstring g_selftestFileWatchOut;
int g_fileWatchStage = 0;

// —— 文档列表面板自动化验证（--selftest-doclist=<结果文件>）状态 ——
// 断言采样集合/阶段推进机制见「文档列表面板自动化验证」段
bool g_selftestDocList = false;
std::wstring g_selftestDocListOut;
int g_docListStage = 0;

// ---------------------------------------------------------------------------
// 状态查询/刷新（事件驱动）
// ---------------------------------------------------------------------------

// 持久化总开关：自测模式（menu/tabs/doc/search/theme/numbering/filewatch/doclist）
// 完全跳过会话/草稿读写——保持既有自测语义不被真实用户目录数据破坏，也不向
// 真实用户目录写入
bool SelftestModeActive() {
    return g_selftestMenu || g_selftestTabs || g_selftestDoc || g_selftestSearch ||
           g_selftestTheme || g_selftestNumbering || g_selftestFileWatch ||
           g_selftestDocList || ListIoSelftestActive();
}
bool PersistenceActive() {
    if (ListIoSelftestActive() && g_listIoTestPersist && !g_userDirOverride.empty())
        return true;
    return !SelftestModeActive();
}

/// 注入时钟（epoch ms；savedAt 与防抖共用，旧版 QDateTime 语义）
long long NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

/// 当前 exe 完整路径（运行时解析；shell 注册/D5 便携判定共用。缓冲给足
/// 长路径余量，截断时回退空路径——调用方写注册表失败会弹错误框）
std::filesystem::path ExePathOf() {
    std::wstring buffer(0x8000, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(),
                                       static_cast<DWORD>(buffer.size()));
    if (n == 0 || n >= buffer.size()) return {};
    buffer.resize(n);
    return std::filesystem::path(buffer);
}

// ---------------------------------------------------------------------------
// 会话持久化（构建 = 文档快照 + 本层维护的窗口几何/全局设置）
// ---------------------------------------------------------------------------

/// 立即落盘当前会话（文档 + normal 几何 + 最大化标志 + wordWrap/lineNumbers/
/// autoIndent/darkTheme/docListVisible/docListWidth + fontName/fontSize）
std::size_t DeferredListPosition(int position) {
    std::size_t afterLastAnchor = 0;
    for (std::size_t i = 0; i < g_docManager.documentCount(); ++i) {
        const auto found = g_startupTabPositions.find(g_docManager.documentAt(i)->uid());
        if (found == g_startupTabPositions.end()) continue;
        if (found->second > position) return i;
        afterLastAnchor = i + 1;
    }
    return afterLastAnchor;
}

bool SameSessionPath(const std::filesystem::path& a, const std::filesystem::path& b) {
    return a.lexically_normal().make_preferred() == b.lexically_normal().make_preferred();
}

void PersistSessionNow() {
    if (!PersistenceActive()) return;
    core::SessionData data = core::SessionManager::buildSessionData(g_docManager);
    // 未读、取消或明确稍后处理的条目仍属于会话，按原位置锚点补回。
    std::size_t inserted = 0;
    const auto retain = [&](const core::SessionDocumentEntry& pending) {
        const auto present = std::find_if(data.documents.begin(), data.documents.end(),
            [&](const auto& entry) {
                return !entry.url.empty() && SameSessionPath(entry.url, pending.url);
            });
        if (present != data.documents.end()) {
            present->fromDocumentList = true; // 用户在后台恢复前已自行打开
            return;
        }
        const auto index = DeferredListPosition(pending.position) + inserted++;
        data.documents.insert(data.documents.begin() + static_cast<std::ptrdiff_t>(index), pending);
        if (g_deferredSessionActive && g_activeChangeRevision == g_deferredActiveRevision
            && SameSessionPath(pending.url, *g_deferredSessionActive)) {
            data.activeUrl = pending.url;
            data.activeUid.reset();
        }
    };
    std::erase_if(g_deferredDraftHandoffs, [](const auto& handoff) { return *handoff.retired; });
    std::vector<const core::SessionDocumentEntry*> references;
    for (const auto& handoff : g_deferredDraftHandoffs) references.push_back(&handoff.entry);
    for (const auto& postponed : g_postponedListRestores) references.push_back(&postponed);
    for (const auto& pending : g_deferredListRestores) references.push_back(&pending.entry);
    std::stable_sort(references.begin(), references.end(),
                     [](auto a, auto b) { return a->position < b->position; });
    for (const auto* entry : references) retain(*entry);
    if (references.empty()) g_startupTabPositions.clear();
    data.window = g_lastNormal;
    data.window->maximized = g_lastMaximized;
    data.wordWrap = g_wordWrap;
    data.lineNumbers = g_lineNumbers;
    data.autoIndent = g_autoIndent;
    data.darkTheme = ui::IsDarkTheme();
    // 文档列表面板：显隐 + 宽度（逻辑像素，96 DPI 基准——跨 DPI 稳定）
    data.docListVisible = g_docList.visible();
    data.docListWidth = g_docList.widthLogical();
    // 编辑区字体：全局族名 + 字号（[editor] fontName/fontSize）
    data.fontName = g_font.family;
    data.fontSize = g_font.sizePt;
    core::SessionManager::persistNow(g_paths.iniPath, data);
}

/// 会话防抖触发（documentsChanged/activeDocumentChanged/documentMetadataChanged/
/// 关闭/几何变化；恢复期 g_restoring 屏蔽）
void TriggerSessionSave() {
    if (!PersistenceActive() || g_restoring) return;
    g_sessionDebounce.trigger(NowMs());
}

int IndexOfDocument(core::Document* doc) {
    if (!doc) return -1;
    const auto docs = g_docManager.documents();
    for (size_t i = 0; i < docs.size(); ++i) {
        if (docs[i] == doc) return static_cast<int>(i);
    }
    return -1;
}

bool UiLocked() {
    // 仅模态确认框（g_dialogHost）、系统文件对话框与菜单 tracking 锁窗（C4：
    // 模态期间拒绝 WM_CLOSE）；菜单 tracking（模态弹出中）同锁：WM_CLOSE 拒绝 +
    // 转发消化走 200ms 重试路径推迟（kMsgDrainForwardedPaths 的 UiLocked 分支为
    // 重试非丢弃）。非模态工具对话框（查找/字体/编号）与提示框（g_noticeHost）
    // 不计入：打开期间主窗口保持可用，WM_CLOSE 可直接退出（草稿/会话照常落盘），
    // 文件监测/转发不再暂停（需求-弹窗非模态化 U1）
    return g_dialogHost.active() || g_fileDialogOpen || g_menuHost.tracking();
}

// A6/A6b 键盘归属：焦点位于非模态**工具**对话框（查找/字体/编号，或其子窗口）
// 时，主循环的全局快捷键不处理，交由对话框自身（F3 由查找对话框转发跳转，
// 避免与 EDIT 子类双触发）；焦点在主窗口时一切照常。提示框（g_noticeHost）
// 不计入（A6b：通知不应吞快捷键——提示显示时 Ctrl+S/N/O/Tab、F3 照常）；
// Ctrl+F / Ctrl+H 也不受本判定约束（HandleGlobalShortcut 先行处理，A6b）。
// 以 GetAncestor(GA_ROOT) 判定焦点窗口所属顶层窗口（EDIT/组合框内嵌编辑框
// 均为对话框子窗口）
bool FocusInNonModalDialog() {
    HWND focus = GetFocus();
    if (!focus) return false;
    HWND root = GetAncestor(focus, GA_ROOT);
    if (!root || root == g_mainWindow) return false;
    return root == g_searchDialog.hwnd() || root == g_fontDialog.hwnd() ||
           root == g_numberingDialog.hwnd();
}

// 窗口标题：「文档名 *" - qcnote」（旧 QML title 绑定同构；无文档 "qcnote"）
void RefreshWindowTitle() {
    if (!g_mainWindow) return;
    std::wstring title = L"qcnote";
    if (core::Document* doc = g_docManager.activeDocument()) {
        title = doc->displayName();
        if (doc->modified()) title += L" *";
        title += L" - qcnote";
    }
    // 同值短路（F1）：拖拽选区等高频路径逐帧经过此函数，标题未变化时不再
    // 打扰系统（SetWindowTextW 触发系统侧文本重设）；只有标题真变才设置
    if (title == g_lastWindowTitle) return;
    g_lastWindowTitle = title;
    ++g_stTitleSets;  // 自测采样：实际调用次数（单测断言「未变 0 次 / 变化 1 次」）
    SetWindowTextW(g_mainWindow, title.c_str());
}

// 主菜单状态源刷新（弹出前取值；BuildMainMenu 为纯函数）
void RefreshMenuState() {
    core::Document* doc = g_docManager.activeDocument();
    g_menuState.hasActiveDocument = doc != nullptr;
    g_menuState.activeDocumentHasUrl = doc && !doc->url().empty();
    g_menuState.currentEncoding =
        doc && doc->encoding() == core::TextEncoding::Gbk
            ? ui::MainMenuState::Encoding::Gbk
            : ui::MainMenuState::Encoding::Utf8;
    g_menuState.darkTheme = ui::IsDarkTheme();
    g_menuState.wordWrap = g_wordWrap;
    g_menuState.lineNumbers = g_lineNumbers;
    g_menuState.autoIndent = g_autoIndent;
    g_menuState.docListVisible = g_docList.visible();  // 视图▸文档列表 勾选态
    // 语言（代码着色 T3）：生效语言 id（语言项勾选 = 当前生效语言，自动识别
    // 结果同样显示勾选——TC-006）+ 是否手动指定（「自动」/「纯文本」勾选判定）；
    // 勾选态用身份判定 effectiveLanguage（不受 16MB 阈值影响，与着色装配分离）
    if (doc) {
        if (const core::LanguageEntry* lang = core::effectiveLanguage(*doc)) {
            g_menuState.effectiveLanguageId = lang->id;
        } else {
            g_menuState.effectiveLanguageId = {};
        }
        g_menuState.manualLanguage = doc->manualLanguage().has_value();
    } else {
        g_menuState.effectiveLanguageId = {};
        g_menuState.manualLanguage = false;
    }
    // 编辑▸插入编号使能条件之一：活动编辑器选区数 ≥ 2（多光标态）；无文档
    //（欢迎页）为 false。弹出前 RefreshMenuState 全量刷新（OpenMainMenu 唯一
    // 生产调用点，勾选/置灰实时），多光标增删后无需额外事件驱动
    g_menuState.multiCursorActive =
        editor::MultiCursorHost::active(g_editors.activeWindow());
}

// ---------------------------------------------------------------------------
// 主题切换编排（E5）：token → 全部控件重绘 → DWM 属性 → Scintilla 重配置，
// 一次完成无中间态。UI 绘制层全部经 CurrentPalette() 动态取色，故除 tooltip
// 换肤与编辑器/系统表面重配置外无须逐控件通知——统一 InvalidateRect 全客户区
// + RedrawWindow 非客户区即可。
// ---------------------------------------------------------------------------

void ApplyThemeToWindowTree() {
    if (!g_mainWindow) return;
    // 1) DWM 沉浸式暗色（标题栏阴影/边框等系统表面）+ DarkMode_Explorer
    //    视觉样式类（Win11 深色滚动条路径的主窗口侧）
    ui::SetImmersiveDark(g_mainWindow, ui::IsDarkTheme());
    ui::ApplyDarkExplorerThemeClass(g_mainWindow, ui::IsDarkTheme());
    // 2) Scintilla 全部实例重配色 + 滚动条视觉样式类（retheme 内含重绘）
    g_editors.retheme();
    // 3) 系统 tooltip 控件换肤（Tab 条/工具栏/状态栏/文档列表面板各自持有实例）
    g_tabs.onThemeChanged();
    g_toolbar.onThemeChanged();
    g_statusBar.onThemeChanged();
    g_docList.onThemeChanged();
    // 3b) 已打开的应用内弹窗同步换肤（DWM 沉浸式暗色 + EDIT/组合框视觉类 +
    //     画刷重建 + 整窗重绘；非模态对话框打开期间切主题即时生效）
    if (g_dialogHost.active()) g_dialogHost.onThemeChanged();
    if (g_noticeHost.active()) g_noticeHost.onThemeChanged();
    if (g_searchDialog.active()) g_searchDialog.onThemeChanged();
    if (g_numberingDialog.active()) g_numberingDialog.onThemeChanged();
    if (g_fontDialog.active()) g_fontDialog.onThemeChanged();
    // 4) 整窗重绘：客户区全量（自绘控件全部经 CurrentPalette 取新值）+ 非客户
    //    区（FRAMECHANGED 触发 NC 重算）+ 同步更新（缩小中间态窗口）
    SetWindowPos(g_mainWindow, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
    RedrawWindow(g_mainWindow, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN |
                     RDW_UPDATENOW);
}

// 主题切换入口（菜单命令/启动恢复共用）：翻转 + 全树应用 + 菜单勾选态 + 会话
// 记忆（500ms 防抖；持久化路径 e2e 由退出前 flush 兜底）
void SetDarkTheme(bool dark) {
    if (ui::IsDarkTheme() == dark) return;
    ui::SetTheme(dark);
    ApplyThemeToWindowTree();
    RefreshMenuState();
    TriggerSessionSave();
}

void RefreshStatusBar() {
    ui::StatusData d;
    if (core::Document* doc = g_docManager.activeDocument()) {
        const editor::EditorStatus st = g_editors.statusOf(doc);
        d.hasDoc = true;
        d.cursorLine = st.line;
        d.cursorColumn = st.column;
        d.selectedChars = st.selectedChars;
        d.totalChars = st.totalChars;
        d.cursorCount = st.cursorCount;
        d.encoding = core::encodingDisplayName(doc->encoding());
        if (doc->encoding() == core::TextEncoding::Utf8 && doc->hasBom()) {
            d.encoding += L" BOM";
        }
        d.lineEnding = core::lineEndingDisplayName(doc->lineEnding());
        // 语言名（代码着色 T3）：有语言显示 displayName，纯文本显示「纯文本」
        if (const core::LanguageEntry* lang = core::effectiveLanguage(*doc)) {
            d.language = lang->displayName;
        } else {
            d.language = L"纯文本";
        }
        if (!doc->url().empty()) d.path = doc->url().wstring();
    }
    g_statusBar.update(d);
}

// Tab 数据 = 管理器文档列表快照。图标从 displayName 分类；
// hasPath 驱动右键菜单「文件重命名…/打开所在文件夹」可用性；
// path 供 tooltip 显示（完整路径，与文档列表同源语义，需求-路径显示与提示
// 定位优化；另存为/重命名后经 OnDocumentMetadataChanged 同步）。
void RefreshTabsFromManager() {
    std::vector<ui::TabItem> items;
    for (core::Document* doc : g_docManager.documents()) {
        items.push_back({doc->displayName(), doc->modified(), !doc->url().empty(),
                         doc->url().wstring()});
    }
    g_tabs.setItems(std::move(items));
}

// 文档列表面板数据 = 与 Tab 条同源同批的管理器快照（displayName + modified +
// hasPath + 完整路径——path 供 tooltip 显示）
void RefreshDocListFromManager() {
    std::vector<ui::DocListItem> items;
    items.reserve(g_docManager.documents().size());
    for (core::Document* doc : g_docManager.documents()) {
        items.push_back({doc->displayName(), doc->modified(), !doc->url().empty(),
                         doc->url().wstring()});
    }
    g_docList.setItems(std::move(items));
}

// 编辑器实例集合与管理器对齐（新增建实例、消失销毁；幂等）
void SyncEditorSet() {
    g_editors.syncToDocuments(g_docManager.documents());
}

void RefreshAllAfterDocumentsChanged() {
    SyncEditorSet();
    RefreshTabsFromManager();
    RefreshDocListFromManager();  // 与 Tab 条同源同批整表刷新
    // 拖拽重排（moveDocument）只发 documentsChanged 不发 activeDocumentChanged
    //（活动文档指针不动）：setItems 保留旧数值 activeIndex_ 会高亮到别的标签，
    // 此处从活动文档指针精确映射（与 RefreshAllAfterActiveChanged 同手法，
    // 对打开/关闭/新建等其余路径幂等）
    const int idx = IndexOfDocument(g_docManager.activeDocument());
    if (idx >= 0) g_tabs.setActiveIndex(idx);
    if (idx >= 0) g_docList.setActiveIndex(idx);
    g_toolbar.setSaveEnabled(g_docManager.activeDocument() != nullptr);
    RefreshWindowTitle();
    RefreshStatusBar();
    if (g_mainWindow) InvalidateRect(g_mainWindow, nullptr, FALSE);
}

void RefreshAllAfterActiveChanged() {
    g_editors.setActiveDocument(g_docManager.activeDocument());
    // B5：活动文档切换 → 查找状态重算（索引归 0；对话框关闭态 F3 沿新文档）
    g_searchCtl.bind(g_docManager.activeDocument(), g_editors.activeWindow());
    // 选区同文高亮：随活动文档重绑并重绘（bind 内 refresh：标签切换时新实例
    // 选区不变、无 selChanged 事件，高亮须由重绑恢复，TC-S08；无文档重绑
    // nullptr 清空状态与高亮）
    g_selectionHighlighter.bind(g_docManager.activeDocument(), g_editors.activeWindow());
    const int idx = IndexOfDocument(g_docManager.activeDocument());
    if (idx >= 0) g_tabs.setActiveIndex(idx);  // 程序化激活（不触发回调）
    if (idx >= 0) g_docList.setActiveIndex(idx);  // 同款程序化激活（滚入可视区）
    g_toolbar.setSaveEnabled(g_docManager.activeDocument() != nullptr);
    RefreshWindowTitle();
    RefreshStatusBar();
    RefreshMenuState();
    if (g_mainWindow) InvalidateRect(g_mainWindow, nullptr, FALSE);
}

void OnDocumentsChanged() {
    RefreshAllAfterDocumentsChanged();
    // M4 会话：文档集合（数量/顺序）变化 → 防抖记忆
    TriggerSessionSave();
}
// 外部文件改动检测一轮编排（定义见「外部文件改动检测编排」段）：切换标签后
// 立即检测活动文档一次（需求 3：非活动文档不做后台监测，切回时立即检测）
void PollActiveDocumentNow();

// 统一内容区布局（定义见「布局」段，RouteCommand/宽度回调在其后使用）：
// 完整内容区 → 文档列表面板左切片 → 编辑区收缩 → 欢迎页左内缩
void UpdateContentLayout(HWND hwnd);

void OnActiveDocumentChanged() {
    ++g_activeChangeRevision;
    RefreshAllAfterActiveChanged();
    // M4 会话：活动标签变化 → 防抖记忆
    TriggerSessionSave();
    // 外部文件改动检测：切换标签立即检测一次（不等下一轮 tick；恢复期跳过
    // ——启动恢复的文档逐个打开不触发检测，恢复完成后由首个 poll 兜底建快照；
    // 模态确认框期间活动切换不可达，UiLocked 为防御性判定——非模态工具对话框
    // 打开期间切标签照常立即检测）
    if (!g_restoring && !UiLocked()) {
        PollActiveDocumentNow();
    }
}
void OnDocumentModifiedChanged(core::Document* doc) {
    const int idx = IndexOfDocument(doc);
    if (idx >= 0) g_tabs.setModified(idx, doc->modified());
    if (idx >= 0) g_docList.setModified(idx, doc->modified());  // ● 标记同源
    if (doc == g_docManager.activeDocument()) RefreshWindowTitle();
    // M4 草稿：脏→干净翻转（保存/另存为/编码重载路径）→ 删条目（DEC-003）
    if (PersistenceActive() && !g_restoring && !doc->modified()) {
        g_drafts->onModifiedCleared(doc);
    }
    // 外部文件改动检测：脏→干净翻转（保存/另存为/编码重载/外部重载路径）→
    // 刷新基线快照（防自触发，DEC-005 事件订阅分支）。filewatch 不属于持久化，
    // 不加 PersistenceActive 条件；恢复期跳过（首个 poll 兜底建快照）
    if (!g_restoring && !doc->modified() && !doc->url().empty()) {
        RefreshFileWatchBaseline(*doc);
    }
}
void OnDocumentContentChanged(core::Document* doc) {
    // 编辑器自身回写不回灌（isApplying 判定）；外部重置（saveAs 遮蔽/编码重载）
    // 重装编辑器文本
    if (!g_editors.isApplying(doc)) {
        g_editors.reloadFromDocument(doc);
    }
    // B5：内容变化 → 查找匹配重算（打开态重画高亮 + 计数；关闭态缓存重算
    // 供 F3 继续——照旧版 contentsChange 恒重算语义）
    if (doc == g_docManager.activeDocument()) {
        g_searchCtl.onContentChanged();
    }
    // 选区同文高亮：外部内容变化（saveAs 遮蔽重载/编码重载/外部重载路径）
    // 后重算；键入/撤销/重做路径经 SCN_UPDATEUI 的 selChanged 已覆盖，此处
    // 双触发安全（refresh 幂等）。A3 防护阈值在 refresh 内统一判定
    if (doc == g_docManager.activeDocument()) {
        g_selectionHighlighter.refresh();
    }
    // M4 草稿：内容变化且脏 → 1000ms 防抖排队写；内容回到基线 → 立即删条目
    //（恢复期 g_restoring 屏蔽；恢复完成后由种子写入补挂，见 RestoreAtStartup）
    if (PersistenceActive() && !g_restoring) {
        g_drafts->onContentChanged(doc, NowMs());
    }
    if (doc == g_docManager.activeDocument()) RefreshStatusBar();
}
void OnDocumentMetadataChanged(core::Document* doc) {
    const int idx = IndexOfDocument(doc);
    // 另存为/改名更新 basename；Tab 与列表重新绘制时按新显示名取图标。
    if (idx >= 0) g_tabs.setDisplayName(idx, doc->displayName());
    // 文档列表面板：显示名 + 路径翻转（未命名→另存为/重命名）同步——tooltip
    // 文本与右键菜单「文件重命名…/打开所在文件夹」可用性随 hasPath 联动
    if (idx >= 0) {
        g_docList.setDisplayName(idx, doc->displayName());
        g_docList.setHasPath(idx, !doc->url().empty(), doc->url().wstring());
    }
    // url/displayName/手动语言变化 → 重算生效语言并重装配编辑器词法器（代码
    // 着色 T3：另存为换扩展名自动重识别、菜单手动切换统一走本接线；光标移动
    // 等高频 metadata 事件经 EditorHost 侧 lastLanguage 短路，零冗余装配）
    g_editors.setLanguage(doc);
    // url 空↔非空翻转或路径变化（未命名→另存为/重命名）：右键菜单新项可用性
    // 同步 + 标签 tooltip 路径更新（另存为/重命名后标签路径随 metadata 事件
    // 同步，需求-路径显示与提示定位优化 TC-09）
    if (idx >= 0) g_tabs.setHasPath(idx, !doc->url().empty(), doc->url().wstring());
    if (doc == g_docManager.activeDocument()) {
        RefreshWindowTitle();
        RefreshStatusBar();
    }
    RefreshMenuState();
    // 光标/显示名等元数据变化 → 会话记忆更新（500ms 防抖）
    TriggerSessionSave();
    // 外部文件改动检测：url 变化（另存为/重命名）→ 刷新基线快照（DEC-005 事件
    // 订阅分支 + poll 自动重建兜底）。metadata 事件不含 url 旧值，按 uid 记录
    // 上次刷新 url 比对——光标位置等高频 metadata 事件不触发（无条件刷新会在
    // 打字期间逐键重置快照吸收外部改动，DEC-010）。filewatch 独立于持久化，
    // 不加 PersistenceActive 条件；恢复期跳过
    if (!g_restoring && !doc->url().empty()) {
        std::filesystem::path& last = g_fileWatchLastUrl[doc->uid()];
        if (last != doc->url()) {
            last = doc->url();
            RefreshFileWatchBaseline(*doc);
        }
    }
}

void FocusActiveEditor() {
    if (HWND sci = g_editors.activeWindow()) {
        SetFocus(sci);
    } else if (g_mainWindow) {
        SetFocus(g_mainWindow);
    }
}

// ---------------------------------------------------------------------------
// 查找替换（B5）：SearchDialog 客户端适配（controller + 编辑器 → 对话框）
// ---------------------------------------------------------------------------

class SearchClientAdapter final : public ui::SearchDialogClient {
public:
    std::wstring GetPattern() override {
        return core::utf8ToWide(g_searchCtl.params().pattern);
    }
    void SetPattern(const std::wstring& text) override {
        g_searchCtl.setPattern(core::wideToUtf8(text));
    }
    std::wstring GetReplacement() override {
        return core::utf8ToWide(g_searchCtl.params().replacement);
    }
    void SetReplacement(const std::wstring& text) override {
        g_searchCtl.setReplacement(core::wideToUtf8(text));
    }
    bool GetOption(int idx) override {
        const auto& o = g_searchCtl.params().options;
        return idx == 0 ? o.matchCase : idx == 1 ? o.wholeWord : o.regex;
    }
    void SetOption(int idx, bool on) override {
        auto o = g_searchCtl.params().options;
        if (idx == 0) o.matchCase = on;
        else if (idx == 1) o.wholeWord = on;
        else o.regex = on;
        g_searchCtl.setOptions(o);
    }
    ui::SearchDialogState GetState() override {
        ui::SearchDialogState st;
        st.errorMessage = g_searchCtl.errorMessage();
        st.matchCount = g_searchCtl.matchCount();
        st.currentIndex = g_searchCtl.currentIndex();
        st.overflowed = g_searchCtl.overflowed();
        st.generation = g_searchCtl.generation();
        return st;
    }
    void FindNext() override { g_searchCtl.findNext(); }
    void FindPrev() override { g_searchCtl.findPrev(); }
    void SelectCurrent() override { g_searchCtl.selectCurrent(); }
    bool SelectionIsCurrentMatch() override {
        HWND sci = g_searchCtl.window();
        int start = 0, len = 0;
        if (!sci || !g_searchCtl.currentMatchRange(&start, &len)) return false;
        return static_cast<int>(SendMessageW(sci, SCI_GETSELECTIONSTART, 0, 0)) == start &&
               static_cast<int>(SendMessageW(sci, SCI_GETSELECTIONEND, 0, 0)) ==
                   start + len;
    }
    bool ReplaceCurrent() override { return g_searchCtl.replaceCurrent(); }
    int ReplaceAll() override { return g_searchCtl.replaceAll(); }
    void OnClosed() override {
        g_searchCtl.setHighlightsEnabled(false);  // DEC-009：清高亮（状态保留）
        // 决策 A3：对话框关闭 → 解除挂起，按当前选区重绘同文高亮（内部 refresh）
        g_selectionHighlighter.setSuspended(false);
        FocusActiveEditor();
    }
};

SearchClientAdapter g_searchClient;

// Ctrl+F / Ctrl+H / 菜单「查找…/替换…」。非模态：open() 立即返回，焦点归还
// 由 SearchDialog::close → OnClosed 完成（本函数不再 FocusActiveEditor）
void DoSearchDialog(bool replaceFocus) {
    // A3：已打开 → 不重建；编辑器有单行选区且不是当前匹配（A3b：对话框打开
    // 期间用户正在输入新查找串，编辑器选区仍是上次跳转留下的匹配——此时不覆盖
    // 输入）→ 更新查找串并同步输入框；再聚焦查找/替换框。分支置于无文档守卫
    // 之前：全部文档关闭后对话框仍打开时照样聚焦。
    // A3c：查找串更新仅在焦点不在查找对话框内时执行。A6b 后 Ctrl+F/H 统一走
    // 本函数，焦点在查找/替换框（正在输入）时不得用编辑器残留选区覆盖输入；
    // A3b 以「选区 == 当前匹配」为判据，但 pattern 一变索引即复位，残留选区
    // 不再是「当前匹配」，判据失效——故以焦点根窗口区分：焦点根为查找对话框
    // → 只 refocus；焦点在主窗口/编辑器/其它窗口 → 维持 A3 更新
    if (g_searchDialog.active()) {
        if (GetAncestor(GetFocus(), GA_ROOT) != g_searchDialog.hwnd()) {
            if (HWND sci = g_editors.activeWindow()) {
                const std::string sel = editor::SelectionTextForSearch(sci);
                if (!sel.empty() && !g_searchClient.SelectionIsCurrentMatch()) {
                    g_searchCtl.setPattern(sel);  // 触发重算 + 高亮（onChanged → refreshState）
                    g_searchDialog.syncPatternInput(core::utf8ToWide(sel));
                }
            }
        }
        if (replaceFocus) g_searchDialog.refocusReplace();
        else g_searchDialog.refocusFind();
        return;
    }
    core::Document* doc = g_docManager.activeDocument();
    if (!doc) return;
    if (HWND sci = g_editors.activeWindow()) {
        g_multiCursor.collapseIfActive(sci);  // DEC-008：与多光标互斥
        const std::string sel = editor::SelectionTextForSearch(sci);
        if (!sel.empty()) {
            // 预填：编辑器有不含换行的选区 → 填查找框；否则沿用上次查找串
            g_searchCtl.setPattern(sel);
        }
    }
    g_searchCtl.setHighlightsEnabled(true);  // 打开期绘制全部匹配高亮
    g_searchDialog.open(g_mainWindow, replaceFocus);
    // 决策 A3/A11：查找对话框确实打开后才挂起同文高亮（立即清，避免与
    // indicator 8/9 叠加）——窗口创建失败或 onOpened 内同步关闭时 active 为假，
    // 不留下「一直挂起」的状态；关闭经 SearchClientAdapter::OnClosed 恢复
    if (g_searchDialog.active()) g_selectionHighlighter.setSuspended(true);
}

// F3 / Shift+F3（关闭态；DEC-009：沿用缓存状态跳转，不恢复全部高亮）
void SearchJumpGlobal(bool forward) {
    if (!g_docManager.activeDocument()) return;
    if (!g_searchCtl.hasPattern() || g_searchCtl.matchCount() == 0) return;
    if (forward) g_searchDialog.doFindNext();
    else g_searchDialog.doFindPrev();
}

// ---------------------------------------------------------------------------
// 编辑▸插入编号（列模式填充编号，任务C：editor 接线）
// ---------------------------------------------------------------------------

// 编辑▸插入编号…：非模态对话框三参数 → 多光标批量填充。
// DEC-004：打开前**不**收缩多光标（与查找对话框 DEC-008 互斥语义相反——
// 编号必须保住选区集合）。非模态期间用户可回到编辑器改变选区集合/切换
// 文档，故不在打开时捕获 sci：A2 确定时按当时的活动编辑器重新校验多光标
//（≥2 选区），不满足则不填充仅关闭（与既有路由守卫一致、无新状态）。
// 对话框参数的进程内记忆/预填在 ui 层完成（DEC-005），此处只消费确定结果。
void DoInsertNumbering() {
    HWND sci = g_editors.activeWindow();
    if (!sci) return;  // 无活动文档（欢迎页；菜单已置灰，防御）
    if (!editor::MultiCursorHost::active(sci)) return;  // 非多光标（理论不可达，防御）
    g_numberingDialog.open(g_mainWindow, [](bool accepted, const ui::NumberingParams& p) {
        HWND now = g_editors.activeWindow();  // A2：按当时编辑器重新校验
        if (accepted && now && editor::MultiCursorHost::active(now)) {
            g_multiCursor.insertNumbering(now, p.start, p.step, p.padZero);
        }
        FocusActiveEditor();  // 焦点回编辑器（确定/取消同语义）
    });
}

// ---------------------------------------------------------------------------
// 视图▸字体…（编辑区字体与字号全局设置）
// ---------------------------------------------------------------------------

// 视图▸字体…：非模态对话框预填当前字体 → 确定 = 全部实例即时应用 + 会话记忆。
// 取消/Esc 不改设置（accepted=false）。字号在 UI 层已钳 [6,72]，此处按防御再
// 钳一次；族名为对话框枚举拼写（已安装校验在对话框确定路径完成）。
void DoFontDialog() {
    ui::FontSelection prefill;
    prefill.family = core::utf8ToWide(g_font.family);
    prefill.sizePt = g_font.sizePt;
    g_fontDialog.open(g_mainWindow, prefill, [](bool accepted, const ui::FontSelection& sel) {
        if (accepted) {
            g_font.family = core::wideToUtf8(sel.family);
            g_font.sizePt = std::clamp(sel.sizePt, ui::fontdialog_metrics::FontSizeMin,
                                       ui::fontdialog_metrics::FontSizeMax);
            g_editors.setFont(g_font);  // 全部实例即时应用；新实例经 configure 继承
            TriggerSessionSave();       // 500ms 防抖；退出前 flush 兜底
        }
        FocusActiveEditor();  // 焦点归还活动编辑器（无文档则主窗口）
    });
}

// ---------------------------------------------------------------------------
// 对话框与文件对话框
// ---------------------------------------------------------------------------

// 错误提示：非模态提示框（g_noticeHost；立即返回、不锁窗），焦点在提示关闭
// 时自动归还。宿主正被模态确认框禁用时入队，模态结束后显示
void ShowErrorDialog(const std::wstring& title, const std::wstring& message) {
    ui::DialogSpec spec;
    spec.title = title;
    spec.message = message;
    spec.buttons.push_back({L"确定", 1, true});
    spec.escId = 1;
    g_noticeHost.show(g_mainWindow, spec);
}

// 过滤器：DocumentManager::nameFilters 5 项分组过滤器（所有文件 / 文本 /
// 结构化文档 / 配置 / 脚本）→ Win32 双 \0 分隔形态；通配 "*" 映射 "*.*"
std::wstring BuildFileDialogFilter() {
    std::wstring filter;
    for (const std::wstring& f : g_docManager.nameFilters()) {
        filter += f;
        filter.push_back(L'\0');
        std::wstring patterns;
        const size_t open = f.find_last_of(L'(');
        const size_t close = f.find_last_of(L')');
        std::wstring inner = (open != std::wstring::npos && close != std::wstring::npos &&
                              close > open)
                                 ? f.substr(open + 1, close - open - 1)
                                 : L"*";
        std::wstring pat;
        const auto flush = [&]() {
            if (pat.empty()) return;
            if (pat == L"*") pat = L"*.*";
            if (!patterns.empty()) patterns += L";";
            patterns += pat;
            pat.clear();
        };
        for (const wchar_t ch : inner) {
            if (ch == L' ') flush();
            else pat.push_back(ch);
        }
        flush();
        if (patterns.empty()) patterns = L"*.*";
        filter += patterns;
        filter.push_back(L'\0');
    }
    return filter;  // c_str() 终止符补最后一层 \0（双 null 结尾）
}

// 默认过滤器索引：另存为/重命名默认选中"文本文件 (*.txt)"（与 lpstrDefExt 配套，
// 保持 txt 默认类型）；找不到时回退首项（Win32 nFilterIndex 为 1 基）
DWORD DefaultTextFilterIndex() {
    const auto& filters = g_docManager.nameFilters();
    for (std::size_t i = 0; i < filters.size(); ++i) {
        if (filters[i] == core::kTextFileFilter)
            return static_cast<DWORD>(i + 1);
    }
    return 1;
}

// 系统文件对话框（打开/另存为/重命名/文档列表）期间的模态门禁（决策 A4b）：
//  - g_fileDialogOpen = true：uiLocked 语义（WM_CLOSE 拒绝、单实例转发排队、
//    文件监测/轮询不重入），退出时恢复原值；
//  - 禁用主窗口拥有的非模态弹层（查找/字体/编号对话框与提示框；与
//    DialogHost::showModal 的 A4 共用 ui::DisableOwnedPopups 助手），结束后恢复
//    ——与模态确认框同一契约「模态期间宿主及其弹层不可交互」：系统对话框本身
//    已由 owner 关系屏蔽主窗口输入，须补齐的是这些兄弟弹层（此前文件对话框
//    打开期间仍可在查找框点「全部替换」）。RAII：对话框任何退出路径均恢复
struct SystemFileDialogScope {
    SystemFileDialogScope() : previous(std::exchange(g_fileDialogOpen, true)) {
        // 文件对话框窗口尚未创建（在 Get*FileName 内），不会被枚举到
        disabled_ = ui::DisableOwnedPopups(g_mainWindow, nullptr);
    }
    ~SystemFileDialogScope() {
        ui::RestoreOwnedPopups(disabled_);
        g_fileDialogOpen = previous;
    }
    SystemFileDialogScope(const SystemFileDialogScope&) = delete;
    SystemFileDialogScope& operator=(const SystemFileDialogScope&) = delete;

    const bool previous;
    std::vector<HWND> disabled_;
};

std::vector<std::filesystem::path> ShowOpenFileDialog() {
    if (ListIoSelftestActive() && g_listIoTestOpenPath) {
        auto path = std::exchange(g_listIoTestOpenPath, std::nullopt);
        return {std::move(*path)}; // 仅替代文件选择，后续走实际 Ctrl+O 命令
    }
    std::vector<std::filesystem::path> paths;
    std::wstring filter = BuildFileDialogFilter();
    auto buffer = std::make_unique_for_overwrite<wchar_t[]>(32768);  // 多选缓冲
    buffer[0] = L'\0';
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_mainWindow;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = buffer.get();
    ofn.nMaxFile = 32768;
    ofn.lpstrTitle = L"打开文件";
    ofn.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST |
                OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    BOOL ok = FALSE;
    {
        const SystemFileDialogScope modal;  // A4b：模态门禁 + 禁用兄弟弹层
        ok = GetOpenFileNameW(&ofn);
    }
    FocusActiveEditor();
    if (!ok) return paths;
    // 多选解析：dir\0file1\0file2\0\0；单选：完整路径\0
    const wchar_t* p = buffer.get();
    const std::wstring first(p);
    p += first.size() + 1;
    if (*p == L'\0') {
        paths.push_back(first);  // 单选即完整路径
    } else {
        const std::filesystem::path dir(first);
        while (*p) {
            const std::wstring name(p);
            p += name.size() + 1;
            paths.push_back(dir / name);
        }
    }
    return paths;
}

std::optional<std::filesystem::path> ShowSaveFileDialog(const core::Document* doc) {
    std::wstring filter = BuildFileDialogFilter();
    wchar_t buffer[4096] = {};
    if (doc && !doc->url().empty()) {
        wcsncpy_s(buffer, doc->url().wstring().c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_mainWindow;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = L"另存为";
    ofn.nFilterIndex = DefaultTextFilterIndex();  // 默认选中"文本文件 (*.txt)"，与 lpstrDefExt 配套
    ofn.lpstrDefExt = L"txt";  // 无扩展名时补默认扩展（旧系统对话框行为）
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                OFN_NOCHANGEDIR | OFN_NOREADONLYRETURN;
    BOOL ok = FALSE;
    {
        const SystemFileDialogScope modal;  // A4b：模态门禁 + 禁用兄弟弹层
        ok = GetSaveFileNameW(&ofn);
    }
    FocusActiveEditor();
    if (!ok || !buffer[0]) return std::nullopt;
    return std::filesystem::path(buffer);
}

// Tab 右键「文件重命名…」对话框：复用另存为形态（同过滤器/预填当前完整路径/
// g_fileDialogOpen 与 FocusActiveEditor 包夹），差别——
//   标题「重命名」；
//   不带 OFN_OVERWRITEPROMPT：目标已存在由核心层 rename 拒绝并给出明确错误，
//     避免「确认替换文件」的覆盖歧义（需求：不覆盖任何已存在文件）；
//   不带 OFN_NOREADONLYRETURN：重命名不写内容，只读文件也允许改名；
//   不设 lpstrDefExt：重命名语义下静默补 ".txt" 会意外改变文件类型，去掉更
//     符合「用户输入什么就是什么」的预期。
std::optional<std::filesystem::path> ShowRenameFileDialog(const core::Document* doc) {
    std::wstring filter = BuildFileDialogFilter();
    wchar_t buffer[4096] = {};
    const std::wstring initialPath =
        doc && !doc->url().empty() ? doc->url().wstring() : std::wstring();
    if (!initialPath.empty()) {
        wcsncpy_s(buffer, initialPath.c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_mainWindow;
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile = buffer;
    ofn.nMaxFile = 4096;
    ofn.lpstrTitle = L"重命名";
    ofn.nFilterIndex = DefaultTextFilterIndex();  // 默认选中"文本文件 (*.txt)"，与另存为保持一致
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    BOOL ok = FALSE;
    {
        const SystemFileDialogScope modal;  // A4b：模态门禁 + 禁用兄弟弹层
        ok = GetSaveFileNameW(&ofn);
    }
    FocusActiveEditor();
    if (!ok) {
        // 用户取消（CommDlgExtendedError()==0）维持静默；真失败不再吞掉（DEC-006）——
        // 预填路径含正斜杠等场景对话框直接失败，此前表现为「点击无反应」
        const DWORD err = CommDlgExtendedError();
        if (err != 0) {
            ShowErrorDialog(
                L"重命名",
                L"无法打开重命名对话框（错误码 " + std::to_wstring(err) + L"）\n" + initialPath);
        }
        return std::nullopt;
    }
    if (!buffer[0]) return std::nullopt;
    return std::filesystem::path(buffer);
}

// ---------------------------------------------------------------------------
// 命令实现（A1 全链路）
// ---------------------------------------------------------------------------

// 文档列表文件对话框：复用 SystemFileDialogScope（A4b 之前仅置 g_fileDialogOpen
// ——原 DocumentListModalScope；现与其他三处系统文件对话框同一门禁 + 兄弟弹层禁用）
std::optional<std::filesystem::path> ShowDocumentListFileDialog(bool save) {
    if (ListIoSelftestActive()) {
        if (save) return g_listIoSelftestDir / L"saved.qcnote-list";
        return g_listIoSelftestDir / L"input.qcnote-list";
    }
    constexpr wchar_t filter[] = L"qcnote 文档列表 (*.qcnote-list)\0*.qcnote-list\0";
    auto buffer = std::make_unique_for_overwrite<wchar_t[]>(32768);
    buffer[0] = L'\0';
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_mainWindow;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = buffer.get();
    ofn.nMaxFile = 32768;
    ofn.lpstrTitle = save ? L"保存文档列表" : L"打开文档列表";
    // 不依赖 OPENFILENAME 对长默认扩展名的旧兼容行为；保存选择返回后自行补全。
    // 刻意不请求覆盖确认：核心层只允许创建新文件。
    ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (save)
        ofn.Flags |= OFN_NOTESTFILECREATE;
    else
        ofn.Flags |= OFN_FILEMUSTEXIST;

    DWORD dialogError = 0;
    {
        const SystemFileDialogScope modal;  // A4b：模态门禁 + 禁用兄弟弹层
        if (save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn)) {
            std::filesystem::path picked(buffer.get());
            if (save && !picked.has_extension())
                picked += core::kDocumentListExtension;
            return picked;
        }
        dialogError = CommDlgExtendedError();
    }
    if (dialogError) {
        ShowErrorDialog(ofn.lpstrTitle,
                        L"无法打开文件对话框（错误码 " + std::to_wstring(dialogError) + L"）。");
    } else {
        FocusActiveEditor();
    }
    return std::nullopt;
}

// worker 持有输入和唯一写入权；ready (release/acquire) 发布完成结果。UI 取消只
// request_stop 并丢掉共享引用。线程池回调无管理器、窗口或 UI 全局变量。
template <typename Result>
struct DetachedUiWork {
    std::stop_source stop;
    std::atomic_bool ready{false};
    std::optional<Result> value;
};

template <typename Work, typename Result = std::invoke_result_t<Work&, std::stop_token>>
struct DetachedUiContext {
    std::shared_ptr<DetachedUiWork<Result>> result;
    Work work;
    static VOID CALLBACK run(PTP_CALLBACK_INSTANCE instance, PVOID raw) noexcept {
        std::unique_ptr<DetachedUiContext> job(static_cast<DetachedUiContext*>(raw));
        CallbackMayRunLong(instance);
        try {
            if (!job->result->stop.stop_requested())
                job->result->value.emplace(job->work(job->result->stop.get_token()));
        } catch (...) {
            // 空 value = 意外错误；回调边界不向 Win32 泄漏异常。
        }
        job->result->ready.store(true, std::memory_order_release);
    }
};

template <typename Work>
auto StartDetachedUiWork(Work work) {
    using Result = std::invoke_result_t<Work&, std::stop_token>;
    using Context = DetachedUiContext<Work, Result>;
    auto shared = std::make_shared<DetachedUiWork<Result>>();
    // 投递成功后回调随时可释放 context（包括 TrySubmit 返回前）。
    auto* context = new Context{shared, std::move(work)};
    if (!TrySubmitThreadpoolCallback(&Context::run, context, nullptr)) {
        delete context;
        throw std::runtime_error("background worker unavailable");
    }
    return shared;
}

struct ListWriteResult {
    std::expected<void, core::StorageError> written;
    std::size_t skipped;
};
using ListReadResult = std::expected<core::DocumentList, core::StorageError>;
using ListIoResult = std::variant<ListReadResult, core::DocumentListMerge, ListWriteResult>;
std::shared_ptr<DetachedUiWork<ListIoResult>> g_listWorker;
// 单槽背压：若取消时仍有阻塞中的系统 I/O，不在其后无限启动更多后台工作。
std::weak_ptr<DetachedUiWork<ListIoResult>> g_listWorkerInFlight;
std::optional<core::DocumentListMerge> g_listPendingCommit;
std::vector<core::OpenError> g_listFailures;
bool g_listWriting = false;

bool g_listIoTestAllow = false;
unsigned g_listIoTestConfirmationCount = 0;
std::wstring g_listIoTestNotice;

void ListIoNotice(std::wstring_view title, std::wstring_view message) noexcept {
    try {
        if (ListIoSelftestActive()) {
            g_listIoTestNotice.assign(title);
            g_listIoTestNotice.append(L"：").append(message);
        } else {
            ShowErrorDialog(std::wstring(title), std::wstring(message));
        }
    } catch (...) {
        OutputDebugStringW(L"[qcnote] document list notice unavailable.\n");
    }
}

bool ConfirmDocumentList() {
    if (ListIoSelftestActive()) {
        ++g_listIoTestConfirmationCount;
        return g_listIoTestAllow;
    }
    ui::DialogSpec confirm;
    confirm.title = L"打开此文档列表？";
    confirm.message = L"列表引用的文件可能经过网络。请仅打开受信任的列表。"
                      L"取消不会打开其中任何文件。";
    confirm.buttons = {{L"继续打开", 1, false}, {L"取消", 0, true}};
    const bool accepted = g_dialogHost.showModal(g_mainWindow, confirm) == 1;
    FocusActiveEditor();
    return accepted;
}

template <typename Work>
void StartDocumentListWork(Work work) {
    if (!SetTimer(g_mainWindow, kTimerDocumentListIo, 30, nullptr))
        throw std::runtime_error("document list timer unavailable");
    g_listWorker = StartDetachedUiWork(std::move(work));
    g_listWorkerInFlight = g_listWorker;
    g_menuState.documentListOperation = true;
}

void EndDocumentListWork(bool userCancelled = false) {
    const bool writing = g_listWriting;
    if (g_listWorker) g_listWorker->stop.request_stop();
    g_listWorker.reset();
    g_listPendingCommit.reset();
    g_listFailures.clear();
    g_listWriting = false;
    g_menuState.documentListOperation = false;
    if (g_mainWindow) KillTimer(g_mainWindow, kTimerDocumentListIo);
    if (userCancelled) {
        if (writing) {
            ListIoNotice(L"已请求取消保存",
                         L"若已开始原子提交，新列表仍可能创建；已有文件不会被覆盖。");
        } else {
            ListIoNotice(L"已取消打开文档列表", L"已追加的标签保留，其余条目不再打开。");
        }
    }
}

bool CanStartDocumentListWork() {
    if (g_menuState.documentListOperation || g_menuState.documentListRestore) return false;
    if (!g_listWorkerInFlight.expired()) {
        ListIoNotice(L"文档列表", L"上一项操作仍在退出，请稍后重试。");
        return false;
    }
    if (ListIoSelftestActive()) g_listIoTestNotice.clear();
    return true;
}
void StopDeferredListRestore(bool userCancelled = false);

bool CopyDocumentListDetails(const std::wstring& text) {
    if (!OpenClipboard(g_mainWindow)) return false;
    struct ClipboardScope { ~ClipboardScope() { CloseClipboard(); } } clipboard;
    const auto size = (text.size() + 1) * sizeof(wchar_t);
    const auto freeMemory = [](void* value) { GlobalFree(static_cast<HGLOBAL>(value)); };
    std::unique_ptr<void, decltype(freeMemory)> memory(GlobalAlloc(GMEM_MOVEABLE, size), freeMemory);
    if (!memory) return false;
    void* const address = GlobalLock(static_cast<HGLOBAL>(memory.get()));
    if (!address) return false;
    std::memcpy(address, text.c_str(), size);
    GlobalUnlock(static_cast<HGLOBAL>(memory.get()));
    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory.get())) return false;
    memory.release(); // 剪贴板接管 HGLOBAL
    return true;
}

void ShowDocumentListFailures(const std::vector<core::OpenError>& failures) {
    ui::DialogSpec spec;
    spec.title = L"打开文档列表结果";
    spec.message = std::to_wstring(failures.size()) + L" 个文件未能打开。";
    constexpr std::size_t displayed = 2;
    for (std::size_t i = 0; i < (std::min)(displayed, failures.size()); ++i) {
        const auto label = failures[i].path.filename().native();
        spec.message += L"\n" + (label.size() > 27 ? label.substr(0, 26) + L"…" : label);
    }
    if (failures.size() > displayed)
        spec.message += L"\n另有 " + std::to_wstring(failures.size() - displayed) + L" 项失败。";
    spec.buttons = {{L"复制全部详情", 1, false}, {L"确定", 0, true}};
    if (ListIoSelftestActive()) {
        ListIoNotice(spec.title, spec.message);
        return;
    }
    // 非模态提示：「复制全部详情」在关闭回调内执行（按值捕获失败列表——回调
    // 晚于本函数返回执行，禁止引用捕获局部）
    g_noticeHost.show(g_mainWindow, spec, [failures](int id) {
        if (id != 1) return;
        std::wstring details;
        for (const auto& failure : failures)
            details += failure.path.native() + L"\r\n" + failure.message + L"\r\n\r\n";
        if (!CopyDocumentListDetails(details))
            ListIoNotice(L"文档列表", L"无法访问剪贴板。");
    });
}

void DoSaveDocumentList() {
    try {
        if (!CanStartDocumentListWork()) return;
        auto snapshot = g_docManager.snapshotDocumentList();
        if (snapshot.paths.empty()) {
            ListIoNotice(L"保存文档列表", L"当前没有带文件路径的文档，未生成列表。");
            return;
        }
        auto picked = ShowDocumentListFileDialog(true);
        FocusActiveEditor();
        if (!picked) return;
        g_listWriting = true;
        StartDocumentListWork([target = std::move(*picked), snapshot = std::move(snapshot)](
                                  std::stop_token stop) -> ListIoResult {
            return ListWriteResult{
                core::writeDocumentList(target, snapshot.paths, stop), snapshot.skippedNoPath};
        });
    } catch (const std::exception&) {
        EndDocumentListWork();
        ListIoNotice(L"保存文档列表失败", L"无法启动后台保存。");
    }
}

void DoOpenDocumentList() {
    try {
        if (!CanStartDocumentListWork()) return;
        auto picked = ShowDocumentListFileDialog(false);
        FocusActiveEditor();
        if (!picked) return;
        StartDocumentListWork([source = std::move(*picked)](std::stop_token) -> ListIoResult {
            return core::DocumentList::read(source);
        });
    } catch (const std::exception&) {
        EndDocumentListWork();
        ListIoNotice(L"打开文档列表失败", L"无法启动后台读取。");
    }
}

void TickDocumentListIo() {
    if (UiLocked() || !g_menuState.documentListOperation) return;
    try {
        if (g_listWorker) {
            if (!g_listWorker->ready.load(std::memory_order_acquire)) return;
            auto completed = std::exchange(g_listWorker, {});
            if (!completed->value) throw std::runtime_error("document list job failed");
            auto result = std::move(*completed->value);
            if (const auto* written = std::get_if<ListWriteResult>(&result)) {
                EndDocumentListWork();
                if (!written->written) {
                    ListIoNotice(L"保存文档列表失败", written->written.error().message);
                } else if (written->skipped != 0) {
                    ListIoNotice(L"已保存文档列表", L"已跳过 " + std::to_wstring(written->skipped) +
                                 L" 个没有文件路径的文档。");
                }
                return;
            }
            if (auto* list = std::get_if<ListReadResult>(&result)) {
                if (!*list) {
                    EndDocumentListWork();
                    ListIoNotice(L"打开文档列表失败", list->error().message);
                    return;
                }
                const bool confirmed = !(*list)->paths().empty() && ConfirmDocumentList();
                auto batch = g_docManager.prepareDocumentListMerge(**list, confirmed, true);
                if (!batch || batch->empty()) {
                    EndDocumentListWork();
                    return;
                }
                StartDocumentListWork([batch = std::move(*batch),
                                       known = g_docManager.documentListKnownPaths()](
                                           std::stop_token stop) mutable -> ListIoResult {
                    batch.readNext(std::move(known), stop);
                    return std::move(batch);
                });
                return;
            }
            g_listPendingCommit.emplace(std::move(std::get<core::DocumentListMerge>(result)));
        }
        if (!g_listPendingCommit) return;
        auto known = g_docManager.documentListKnownPaths();
        if (g_listPendingCommit->needsIdentityRecheck(known)) {
            StartDocumentListWork([batch = std::move(*g_listPendingCommit), known = std::move(known)](
                                      std::stop_token stop) mutable -> ListIoResult {
                batch.recheckIdentities(std::move(known), stop);
                return std::move(batch);
            });
            g_listPendingCommit.reset();
            return;
        }
        auto failures = g_docManager.appendDocumentListStep(
            *g_listPendingCommit, known, &RegisterImportedWatch);
        for (auto& failure : failures) g_listFailures.push_back(std::move(failure));
        if (g_listPendingCommit->empty()) {
            auto allFailures = std::move(g_listFailures);
            EndDocumentListWork();
            if (!allFailures.empty()) ShowDocumentListFailures(allFailures);
        } else {
            StartDocumentListWork([batch = std::move(*g_listPendingCommit),
                                   known = g_docManager.documentListKnownPaths()](
                                       std::stop_token stop) mutable -> ListIoResult {
                batch.readNext(std::move(known), stop);
                return std::move(batch);
            });
            g_listPendingCommit.reset();
        }
    } catch (const std::exception&) {
        const bool writing = g_listWriting;
        EndDocumentListWork();
        if (writing) ListIoNotice(L"保存文档列表失败", L"后台操作失败。");
        else ListIoNotice(L"打开文档列表失败", L"操作中断；已追加的标签保留。");
    }
}

std::wstring SaveTargetLabel(const core::Document* doc) {
    if (!doc) return L"";
    return doc->url().empty() ? doc->displayName() : doc->url().wstring();
}

void DoSaveAsDocument(core::Document* doc) {
    if (!doc) return;
    const auto picked = ShowSaveFileDialog(doc);
    if (!picked) return;  // 取消另存为（M4：关闭流程接续点）
    core::Document* const shadowed = g_docManager.documentForPath(picked->lexically_normal());
    const core::SaveAsResult r = g_docManager.saveAs(doc, *picked);
    if (!r.written) {
        ShowErrorDialog(L"另存为失败", picked->wstring() + L"\n" + r.error->message);
        return;
    }
    InvalidateImportedWatch(doc);
    if (!r.error && shadowed != doc) InvalidateImportedWatch(shadowed);
    g_editors.markSaved(doc);
    if (r.error) {
        // 写盘成功但被遮蔽文档从磁盘重载失败（极少见；文档本身已保存成功）
        ShowErrorDialog(L"另存为",
                        L"文件已保存，但同路径的另一个已打开文档重新加载失败：\n" +
                            r.error->message);
    }
}

// Tab 右键「文件重命名…」（改名/移动，A3 扩展）：核心层 rename 完成磁盘移动
// 与 url 更新（保留脏状态）；成功后经 documentMetadataChanged 既有管线自动
// 刷新 Tab 显示名/标题栏/状态栏/会话记忆，组装层无需手动刷新
void DoRenameDocument(core::Document* doc) {
    if (!doc || doc->url().empty()) return;  // 未命名不可达（菜单已置灰，防御）
    const auto picked = ShowRenameFileDialog(doc);
    if (!picked) return;  // 取消重命名：无任何变化
    const auto r = g_docManager.rename(doc, *picked);
    if (!r) {
        ShowErrorDialog(L"重命名失败", picked->wstring() + L"\n" + r.error().message);
    }
}

// Tab 右键「打开所在文件夹」：资源管理器打开并选中该文件（A3 扩展）；
// 文件不在磁盘上（被外部删除）弹错误框，不启动 explorer
void DoOpenContainingFolder(core::Document* doc) {
    if (!doc || doc->url().empty()) return;  // 未命名不可达（菜单已置灰，防御）
    std::error_code ec;
    if (!std::filesystem::exists(doc->url(), ec)) {
        ShowErrorDialog(L"打开所在文件夹", L"文件不在磁盘上：\n" + doc->url().wstring());
        return;
    }
    if (!platform::OpenSelectInExplorer(doc->url())) {
        ShowErrorDialog(L"打开所在文件夹", L"文件不在磁盘上：\n" + doc->url().wstring());
    }
}

void DoSave() {
    core::Document* doc = g_docManager.activeDocument();
    if (!doc) return;
    const auto r = g_docManager.save(doc);
    if (r) {
        InvalidateImportedWatch(doc);
        g_editors.markSaved(doc);
        return;
    }
    if (r.error().kind == core::StorageErrorKind::InvalidUrl) {
        DoSaveAsDocument(doc);  // 无路径：转另存为（旧 QML doSave 语义）
        return;
    }
    ShowErrorDialog(L"保存失败", SaveTargetLabel(doc) + L"\n" + r.error().message);
}

void DoOpenPaths(const std::vector<std::filesystem::path>& paths) {
    if (paths.empty()) return;
    const auto errors = g_docManager.openPaths(paths);
    for (const core::OpenError& e : errors) {
        // 打开失败逐个弹错（不中断已成功打开的文档；内容不丢失）
        ShowErrorDialog(L"打开失败", e.path.wstring() + L"\n" + e.message);
    }
}

void DoReloadWithEncoding(core::TextEncoding encoding) {
    core::Document* doc = g_docManager.activeDocument();
    if (!doc || doc->url().empty()) return;  // 未命名禁用（菜单已置灰，防御）
    // B1：有未保存修改先确认（重新加载将丢弃；取消则不动）——干净文档直接重载
    if (doc->modified()) {
        ui::DialogSpec spec;
        spec.title = L"通过编码重新加载";
        spec.message = L"通过 ";
        spec.message += encoding == core::TextEncoding::Gbk ? L"GBK" : L"UTF-8";
        spec.message += L" 重新加载将丢弃未保存的修改";
        spec.buttons.push_back({L"重新加载", 1, true});
        spec.buttons.push_back({L"取消", 2, false});
        spec.escId = 2;
        if (g_dialogHost.showModal(g_mainWindow, spec) != 1) return;
    }
    // 重载后 modified 翻转 false → 草稿条目经 onModifiedCleared 清理（DEC-003）
    const auto r = g_docManager.reloadWithEncoding(doc, encoding);
    if (!r) {
        ShowErrorDialog(L"通过编码重新加载",
                        doc->url().wstring() + L"\n" + r.error().message);
    } else {
        InvalidateImportedWatch(doc);
    }
}

void DoSaveWithEncoding(core::TextEncoding encoding) {
    core::Document* doc = g_docManager.activeDocument();
    if (!doc) return;
    const auto r = g_docManager.saveWithEncoding(doc, encoding);
    if (r) {
        InvalidateImportedWatch(doc);
        g_editors.markSaved(doc);
        return;
    }
    if (r.error().kind == core::StorageErrorKind::InvalidUrl) {
        // 未命名：编码已保留在文档上，转另存为按该编码写出（旧语义）
        DoSaveAsDocument(doc);
        return;
    }
    ShowErrorDialog(L"保存失败", SaveTargetLabel(doc) + L"\n" + r.error().message);
}

// ---------------------------------------------------------------------------
// 外部文件改动检测编排（需求-外部文件改动检测）：core::ExternalChangeMonitor
// 纯逻辑检测器 + 本层生产注入（stat/内容查询）、轮询定时器、立即触发点与
// 判定结果决策管线（干净自动重载 / 脏三选框 / 删除一次性提示）
// ---------------------------------------------------------------------------

/// stat 查询生产注入：std::filesystem 三分——not_found → 确认不存在（MSVC
/// 实测：不存在时 status 返回 file_type::not_found **且** ec 同步置
/// ERROR_FILE_NOT_FOUND/ERROR_PATH_NOT_FOUND——not_found 是「文件确认不在」
/// 的明确信号而非查询失败，三分判定必须先看 type 再看 ec，DEC-009）；其余
/// ec 错误（权限/网络抖动，type 多为 none）→ nullopt 本轮跳过不误报删除；
/// 存在但非常规文件（目录等）→ 按不存在处理（检测只关心常规文件）；常规
/// 文件 → mtime+size 采样。mtime 经 clock_cast 换算 epoch 毫秒（file_clock 的
/// Windows 纪元 1601 与 Unix 纪元由标准库换算，毫秒精度——stat 版本只做
/// 相对比较，绝对值精度无判定影响）
std::optional<core::FileStatSample> StatFileForWatch(const std::filesystem::path& path) {
    std::error_code ec;
    const std::filesystem::file_status st = std::filesystem::status(path, ec);
    if (st.type() == std::filesystem::file_type::not_found) {
        return core::FileStatSample{false, 0, 0};  // 确认不存在（真实删除/移动）
    }
    if (ec) {
        return std::nullopt;  // 查询失败：本轮跳过，快照/判定状态不变
    }
    if (st.type() != std::filesystem::file_type::regular) {
        return core::FileStatSample{false, 0, 0};  // 目录等非常规文件：按不存在
    }
    std::error_code timeEc, sizeEc;
    const std::filesystem::file_time_type mtime = std::filesystem::last_write_time(path, timeEc);
    if (timeEc) return std::nullopt;
    const auto size = std::filesystem::file_size(path, sizeEc);
    if (sizeEc) return std::nullopt;
    const auto sysTime = std::chrono::clock_cast<std::chrono::system_clock>(mtime);
    const long long mtimeMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                  sysTime.time_since_epoch())
                                  .count();
    return core::FileStatSample{true, mtimeMs, static_cast<long long>(size)};
}

/// 内容判定生产注入：storageForUrl 分发（file:// → LocalStorage）→ read 自动
/// 识别（BOM → 严格 UTF-8 校验 → GBK）得归一化内容（UTF-8/LF/无 BOM，与内存
/// 形态直接可比）→ SHA-256 与 baselineHash 比较。读失败按「内容不符」方向返回
/// false（误报走用户决策，比静默吸收外部修改安全——需求防覆盖目标）
bool DiskContentMatchesBaseline(const std::filesystem::path& path, const core::Document& doc) {
    if (core::DocumentStorage* storage = g_docManager.storageForUrl(path)) {
        if (auto loaded = storage->read(path, std::nullopt)) {
            return core::sha256Hex(loaded->content) == doc.baselineHash();
        }
    }
    return false;
}

struct ImportWatchResult {
    std::string uid;
    std::uint64_t revision;
    std::filesystem::path path;
    std::optional<core::FileStatSample> sample;
    std::optional<core::LoadedData> loaded;
    bool bodyUnreadable = false;
    std::string alternateHash;
};
std::shared_ptr<DetachedUiWork<ImportWatchResult>> g_importWatchWorker;
std::string g_importWatchUid;
std::uint64_t g_importWatchJobRevision = 0;
constexpr std::size_t kMaxInFlightImportWatches = 3;
std::vector<std::weak_ptr<DetachedUiWork<ImportWatchResult>>> g_importWatchInFlight;
std::shared_ptr<void> g_watchTestGate;
bool g_watchTestArm = false;
bool g_watchTestFailBody = false;

void DetachImportedWatch() {
    if (g_importWatchWorker) g_importWatchWorker->stop.request_stop();
    g_importWatchWorker.reset();
    g_importWatchUid.clear();
}

std::filesystem::path ObservedIoPath(const std::filesystem::path& path) {
    const auto normalized = core::normalizeDocumentListPath(path, true);
    return normalized ? core::documentListIoPath(*normalized) : path;
}

void RefreshFileWatchBaseline(core::Document& doc) {
    const auto imported = g_importedWatches.find(doc.uid());
    if (imported == g_importedWatches.end()) {
        g_fileWatch.refreshBaseline(doc);
        return;
    }
    // 已由用户执行保存/改名等操作：使旧 worker 结果失效，下一次后台采样建立快照。
    InvalidateImportedWatch(&doc);
}

void HandleImportedWatchFinding(core::Document& doc, ImportWatchResult& result) {
    if (!result.sample) return; // 网络抖动/权限等查询失败不当作删除
    const auto prior = g_fileWatch.currentSample(doc);
    auto& warned = g_importedWatches.at(doc.uid()).warnedUnreadable;
    if (result.sample->exists && result.bodyUnreadable) {
        // 属性变化已有证据，但正文不可读。不要接受该版本或重载；相同版本
        // 只提醒一次，后续继续尝试读取，以便锁释放后仍能和旧基线比较。
        if (prior && *prior != *result.sample && warned != result.sample) {
            warned = result.sample;
            ListIoNotice(L"文件的磁盘状态已变化，但无法读取",
                doc.modified() ? L"未保存的修改仍保留；没有重新加载。请检查文件或另存副本。"
                               : L"没有重新加载。请检查文件，应用会继续检测。");
        }
        return;
    }
    warned.reset();
    // 无快照时必须实际读到正文，不能用未读取版本重置基线。
    if (result.sample->exists && !prior && !result.loaded)
        return;
    const bool matches = result.loaded && (doc.baselineMatches(result.loaded->content)
        || (!result.alternateHash.empty() && result.alternateHash == doc.baselineHash()));
    const auto verdict = g_fileWatch.observeSample(doc, *result.sample, matches, true);
    if (!verdict || *verdict == core::Verdict::Restored)
        return;
    if (*verdict == core::Verdict::Deleted) {
        ListIoNotice(L"文件已被删除或移动", doc.displayName() +
                     L"\n文档将保持打开，保存时会重新创建该文件。");
        return;
    }
    if (doc.modified()) {
        // 自测不弹真实窗口；与 Esc 一致保留当前内容，同时标记观测版本。
        if (ListIoSelftestActive()) {
            g_fileWatch.acknowledge(doc);
            ListIoNotice(L"文件已被外部修改", doc.displayName());
            return;
        }
        ui::DialogSpec spec;
        spec.title = L"文件已被外部修改";
        spec.message = doc.displayName() + L" 已在磁盘上被其他程序修改。\n"
                       L"重新加载将丢弃未保存的修改。";
        spec.buttons = {{L"重新加载", 1, true}, {L"保留修改", 2, false}, {L"另存为…", 3, false}};
        spec.escId = 2;
        const int choice = g_dialogHost.showModal(g_mainWindow, spec);
        if (choice != 1) {
            g_fileWatch.acknowledge(doc);
            if (choice == 3) DoSaveAsDocument(&doc);
            return;
        }
    }
    // 重载消费与判定同一个后台样本；不因自动重载/选择重载再于 UI 打开磁盘。
    if (!result.loaded) {
        ListIoNotice(L"无法重新加载外部改动",
                     L"文件无法读取。可检查文件后手动重新加载。");
        return;
    }
    auto& loaded = *result.loaded;
    doc.applyLoadedState(doc.url(), std::move(loaded.content), loaded.lineEnding,
                         loaded.encoding, loaded.hasBom);
    const auto size = static_cast<int>(doc.content().size());
    if (doc.cursorPosition() > size) doc.setCursorPosition(size);
    RefreshFileWatchBaseline(doc);
    (void)g_fileWatch.observeSample(doc, *result.sample, true);
}

void PollImportedDocument(core::Document& doc, const ImportedWatchState& state) {
    try {
        if (g_importWatchWorker && (g_importWatchUid != doc.uid()
                                    || g_importWatchJobRevision != state.revision))
            DetachImportedWatch();
        if (g_importWatchWorker) {
            if (!g_importWatchWorker->ready.load(std::memory_order_acquire)) return;
            auto complete = std::exchange(g_importWatchWorker, {});
            if (complete->value) HandleImportedWatchFinding(doc, *complete->value);
            return;
        }
        std::erase_if(g_importWatchInFlight, [](const auto& job) { return job.expired(); });
        if (g_importWatchInFlight.size() >= kMaxInFlightImportWatches)
            return; // 老请求可脱离，只有达到全局上界才等任一系统调用返回。
        const auto prior = g_fileWatch.currentSample(doc);
        auto gate = g_watchTestArm ? g_watchTestGate : nullptr;
        g_watchTestArm = false;
        const bool failBody = g_watchTestFailBody;
        g_importWatchUid = doc.uid();
        g_importWatchJobRevision = state.revision;
        g_importWatchInFlight.reserve(kMaxInFlightImportWatches);
        g_importWatchWorker = StartDetachedUiWork(
            [uid = doc.uid(), path = doc.url(), revision = state.revision, prior, encoding = doc.encoding(),
             gate = std::move(gate), failBody](std::stop_token stop) {
                if (gate) WaitForSingleObject(gate.get(), 10000);  // 仅 headless 注入：模拟不可打断 I/O
                ImportWatchResult result{uid, revision, path};
                if (stop.stop_requested()) return result;
                auto read = core::LocalStorage::readObserved(ObservedIoPath(path), std::nullopt,
                    [&](const core::LocalFileObservation& obs) {
                        const bool needsBody = !prior || !obs.stat || *prior != *obs.stat;
                        if (needsBody && failBody && obs.stat) {
                            result.bodyUnreadable = true;  // 仅现有 headless 接缝，先真实采样
                            return false;
                        }
                        return needsBody;
                    }, stop, false, encoding);
                if (read) {
                    result.sample = read->observation.stat;
                    result.bodyUnreadable = result.bodyUnreadable || read->bodyError.has_value();
                    if (read->data) {
                        result.alternateHash = std::move(read->alternateHash);
                        result.loaded = std::move(read->data);
                    }
                } else if (read.error().kind == core::StorageErrorKind::NotFound
                           || read.error().kind == core::StorageErrorKind::IsDirectory) {
                    result.sample = core::FileStatSample{false, 0, 0};
                }
                return result;
            });
        g_importWatchInFlight.emplace_back(g_importWatchWorker);
    } catch (const std::exception&) {
        OutputDebugStringW(L"[qcnote] imported-file watch sample failed.\n");
    }
}

/// 一轮检测编排（timer 7 tick / 切换标签 / 窗口激活共用入口）：只传活动文档
///（TC-106/108：非活动文档不做后台监测），按判定走管线——
///   Restored：静默（检测器已自清删除态，无需 UI 动作）；
///   Deleted：一次性提示（检测器删除态保证同一次删除只产出一条），文档保持
///            打开，保存时重建（LocalStorage 原子写路径）；
///   Modified：干净 → 静默自动重载（reloadFromDisk 自动识别编码，DEC-003）；
///             脏 → 三选框（重新加载=1 默认 / 保留修改=2=Esc / 另存为…=3）。
/// 模态确认框 showModal 期间模态循环泵消息：timer 7 的 WM_TIMER 会重入到达，
/// 但 UiLocked 守卫跳过（天然防重入，需求「模态期间跳过本轮检测」）；非模态
/// 提示框不锁窗，检测照常进行（提示经 g_noticeHost 入队不丢）
void PollActiveDocumentNow() {
    core::Document* doc = g_docManager.activeDocument();
    if (!doc || doc->url().empty()) { DetachImportedWatch(); return; }
    if (const auto imported = g_importedWatches.find(doc->uid()); imported != g_importedWatches.end()) {
        PollImportedDocument(*doc, imported->second);
        return;
    }
    DetachImportedWatch();
    for (const core::Finding& f : g_fileWatch.poll({doc})) {
        switch (f.verdict) {
        case core::Verdict::Restored:
            break;  // 静默：内容==基线（检测器已清除删除提示态）
        case core::Verdict::Deleted: {
            ShowErrorDialog(
                L"文件已被删除或移动",
                doc->url().wstring() + L"\n\n文档将保持打开，保存时会重新创建该文件。");
            break;
        }
        case core::Verdict::Modified: {
            if (!doc->modified()) {
                // 干净 → 静默自动重载（DEC-003 自动识别编码；事件管线刷新
                // Tab/标题/状态栏/编辑器/光标钳制——applyLoadedState 传播链）
                const auto r = g_docManager.reloadFromDisk(doc);
                if (r) {
                    g_fileWatch.refreshBaseline(*doc);  // 显式刷新（双保险之一）
                } else {
                    // 重载失败（写入中间态/被锁等低频边界）：静默降级（DEC-008）
                    // ——不弹框不打断；快照已推进到新 stat，同版本不重试，下次
                    // stat 变化重新走管线；OutputDebugStringW 留诊断线索
                    std::wstring diag = L"[qcnote] filewatch auto-reload failed: ";
                    diag += doc->url().wstring();
                    diag += L" ";
                    diag += r.error().message;
                    diag += L"\n";
                    OutputDebugStringW(diag.c_str());
                }
                break;
            }
            // 脏 → 三选框（重载将丢弃未保存修改；另存为先保住自己的修改）
            ui::DialogSpec spec;
            spec.title = L"文件已被外部修改";
            spec.message = doc->url().wstring() +
                           L" 已在磁盘上被其他程序修改。\n重新加载将丢弃未保存的修改。";
            spec.buttons.push_back({L"重新加载", 1, true});
            spec.buttons.push_back({L"保留修改", 2, false});
            spec.buttons.push_back({L"另存为…", 3, false});
            spec.escId = 2;  // Esc = 保留现状（等价「保留修改」）
            switch (g_dialogHost.showModal(g_mainWindow, spec)) {
            case 1: {  // 重新加载（丢弃未保存修改，走与干净自动重载同机制）
                const auto r = g_docManager.reloadFromDisk(doc);
                if (r) {
                    g_fileWatch.refreshBaseline(*doc);
                } else {
                    ShowErrorDialog(L"重新加载失败",
                                    doc->url().wstring() + L"\n" + r.error().message);
                }
                break;
            }
            case 2:  // 保留修改：同 stat 版本不再重复弹（DEC-004 抑制）
                g_fileWatch.acknowledge(*doc);
                break;
            case 3:  // 另存为…：先记录决策（新版本再变重新决策），再走既有另存为
                g_fileWatch.acknowledge(*doc);
                DoSaveAsDocument(doc);
                break;
            default:
                break;
            }
            break;
        }
        }
    }
}

// ---------------------------------------------------------------------------
// 关闭流程（A4 三选确认 + A3 批量关闭队列；旧 Main.qml
// closeDocumentWithConfirm/processCloseQueue/finishCloseFlow/resetCloseFlow 移植）
// ---------------------------------------------------------------------------

core::Document* g_closeFlowDoc = nullptr;   // 三选框挂起的文档
std::vector<core::Document*> g_closeQueue;  // 批量关闭待处理队列（左→右序）
core::Document* g_closeAnchor = nullptr;    // 批量关闭完成后的锚点标签（A3）

/// 三选确认框（保存=1 默认/不保存=2/取消=3=Esc）。「保存」与「不保存」经
/// ProcessCloseQueue 续推；「取消」（含 Esc）经 ResetCloseFlow 中止剩余
int ShowUnsavedChoiceDialog(const std::wstring& displayName) {
    ui::DialogSpec spec;
    spec.title = L"未保存的修改";
    spec.message = L"是否要将更改保存到 " + displayName + L"？";
    spec.buttons.push_back({L"保存", 1, true});
    spec.buttons.push_back({L"不保存", 2, false});
    spec.buttons.push_back({L"取消", 3, false});
    spec.escId = 3;
    return g_dialogHost.showModal(g_mainWindow, spec);
}

/// 三选框「保存」路径：保存当前文档。无路径转另存为（取消另存为 = 中止
/// 整个关闭流程，内容保留）；保存失败弹错误并中止（文档不关闭停留）。
/// @return true = 已保存成功（可继续关闭）；false = 中止关闭流程
bool SaveForCloseFlow(core::Document* doc) {
    const auto r = g_docManager.save(doc);
    if (r) {
        g_editors.markSaved(doc);
        return true;
    }
    if (r.error().kind == core::StorageErrorKind::InvalidUrl) {
        DoSaveAsDocument(doc);  // 无路径：转另存为（取消则中止）
        return !doc->modified();  // 另存为成功即干净；取消/失败仍脏 → 中止
    }
    ShowErrorDialog(L"保存失败", SaveTargetLabel(doc) + L"\n" + r.error().message);
    return false;
}

void ProcessCloseQueue();
void FinishCloseBatch();
void ResetCloseFlow() {
    g_closeFlowDoc = nullptr;
    g_closeQueue.clear();
    g_closeAnchor = nullptr;
}

/// 批量收尾：锚点文档仍打开则激活（A3 确定性回到被右键标签；被外部移除时由
/// close 的邻居激活规则兜底）
void FinishCloseBatch() {
    if (g_closeAnchor && IndexOfDocument(g_closeAnchor) >= 0) {
        g_docManager.setActiveDocument(g_closeAnchor);
    }
    g_closeAnchor = nullptr;
}

/// 批量关闭队列状态机：逐个取队首——
/// - 文档已不在列表（处理期间被外部移除，防御）→ 跳过；
/// - 未保存 → 挂起等三选框（「保存/不保存」续推下一个；「取消」中止剩余，
///   已完成部分生效）；
/// - 无修改 → 直接关闭继续下一个；
/// 队列空 → FinishCloseBatch 收尾（锚点仍打开则激活）。
/// 单文档路径（Ctrl+W/菜单/右键「关闭当前文件」）队列为 [doc]、锚点为空，
/// 经此无副作用
void ProcessCloseQueue() {
    while (!g_closeQueue.empty()) {
        core::Document* doc = g_closeQueue.front();
        g_closeQueue.erase(g_closeQueue.begin());
        if (IndexOfDocument(doc) < 0) continue;  // 已被外部移除：跳过
        if (!doc->modified()) {
            g_docManager.closeDocument(doc);  // 干净文档直接关闭
            continue;
        }
        g_closeFlowDoc = doc;
        const int choice = ShowUnsavedChoiceDialog(doc->displayName());
        if (choice == 1) {  // 保存
            if (!SaveForCloseFlow(doc)) {
                ResetCloseFlow();  // 保存失败/取消另存为：中止剩余全部
                return;
            }
            g_closeFlowDoc = nullptr;
            g_docManager.closeDocument(doc);
            continue;
        }
        if (choice == 2) {  // 不保存：直接关闭（documentClosed 事件自动清草稿）
            g_closeFlowDoc = nullptr;
            g_docManager.closeDocument(doc);
            continue;
        }
        // 取消（含 Esc）：中止剩余批量关闭（已关闭的不恢复）
        ResetCloseFlow();
        return;
    }
    FinishCloseBatch();
}

/// 单文档关闭入口（Ctrl+W / 菜单「关闭标签页」/ 右键「关闭当前文件」）：
/// 未保存弹三选框；干净直接关闭。多光标激活先收缩（模态交互前归位单光标）
void CloseDocumentWithConfirm(core::Document* doc) {
    if (!doc) return;
    if (HWND sci = g_editors.activeWindow()) g_multiCursor.collapseIfActive(sci);
    g_closeQueue = {doc};
    g_closeAnchor = nullptr;
    ProcessCloseQueue();
}

/// 批量关闭入口（右键「关闭右边/左边/其他文件」）：docs 从左到右逐个走单
/// 文档关闭语义，全部处理完后激活锚点（被右键的标签）
void CloseRangeWithConfirm(std::vector<core::Document*> docs, core::Document* anchor) {
    if (HWND sci = g_editors.activeWindow()) g_multiCursor.collapseIfActive(sci);
    g_closeQueue = std::move(docs);
    g_closeAnchor = anchor;
    ProcessCloseQueue();
}

void CycleTab(int delta) {
    const int n = static_cast<int>(g_docManager.documentCount());
    if (n == 0) return;
    int i = IndexOfDocument(g_docManager.activeDocument());
    if (i < 0) i = 0;
    g_docManager.activate(static_cast<size_t>(((i + delta) % n + n) % n));
}

void LogStubCommand(ui::Command cmd) {
    std::wstring log = L"[qcnote] command stub: ";
    log += ui::CommandName(cmd);
    log += L"\n";
    OutputDebugStringW(log.c_str());
}

// 语言命令执行（代码着色 T3）：活动文档手动指定/清除语言。「自动」=
// clearLanguage（按扩展名重新识别）；「纯文本」与语言项 = setLanguage（对应
// id；纯文本为 kPlainTextLanguageId 保留值）。生效语言计算、编辑器重装配
//（onMetadataChanged → EditorHost::setLanguage）、状态栏/菜单勾选刷新、会话
// N\language 键记忆（500ms 防抖）全部经 setLanguage 触发的 metadata 通知链
// 完成——本函数只改文档元数据
void DoSelectLanguage(ui::Command cmd) {
    core::Document* doc = g_docManager.activeDocument();
    if (!doc) return;
    if (cmd == ui::Command::SelectLanguageAuto) {
        doc->clearLanguage();  // 回自动模式（会话不再记录手动语言）
        return;
    }
    if (cmd == ui::Command::SelectLanguagePlainText) {
        doc->setLanguage(core::kPlainTextLanguageId);  // 强制不着色（手动指定）
        return;
    }
    if (const core::LanguageEntry* entry = core::languageAt(
            static_cast<std::size_t>(ui::selectLanguageIndex(cmd)))) {
        doc->setLanguage(entry->id);
    }
}

// 命令路由（菜单/工具栏/快捷键统一入口）
void RouteCommand(ui::Command cmd) {
    g_lastRouted = cmd;  // 供自动化验证断言

    // M1 自测模式：保持 stub 语义（除退出），mock 数据不被真实文档系统破坏
    if (g_selftestMenu || g_selftestTabs) {
        if (cmd == ui::Command::Quit && g_mainWindow) {
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
        } else {
            LogStubCommand(cmd);
        }
        return;
    }

    // 模态期间防御性拒绝（正常路径：模态循环已使本函数不可达）
    if (UiLocked() && cmd != ui::Command::Quit) return;

    // 语言命令组（代码着色 T3）：统一入口先于 switch（23 项命令经
    // DoSelectLanguage 按注册表下标分发；菜单「语言」子菜单唯一入口）
    if (ui::isSelectLanguageCommand(cmd)) {
        DoSelectLanguage(cmd);
        return;
    }

    switch (cmd) {
    case ui::Command::NewDocument:
        g_docManager.newDocument();  // 新建即激活（activeDocumentChanged → 焦点编辑器）
        break;
    case ui::Command::OpenDialog:
        DoOpenPaths(ShowOpenFileDialog());
        break;
    case ui::Command::OpenDocumentList:
        DoOpenDocumentList();
        break;
    case ui::Command::SaveDocumentList:
        DoSaveDocumentList();
        break;
    case ui::Command::CancelDocumentList:
        if (g_menuState.documentListOperation) EndDocumentListWork(true);
        else if (g_menuState.documentListRestore) StopDeferredListRestore(true);
        break;
    case ui::Command::Save:
        DoSave();
        break;
    case ui::Command::SaveAs:
        DoSaveAsDocument(g_docManager.activeDocument());
        break;
    case ui::Command::CloseTab:
        CloseDocumentWithConfirm(g_docManager.activeDocument());
        break;
    case ui::Command::ReloadWithEncodingUtf8:
        DoReloadWithEncoding(core::TextEncoding::Utf8);
        break;
    case ui::Command::ReloadWithEncodingGbk:
        DoReloadWithEncoding(core::TextEncoding::Gbk);
        break;
    case ui::Command::SaveWithEncodingUtf8:
        DoSaveWithEncoding(core::TextEncoding::Utf8);
        break;
    case ui::Command::SaveWithEncodingGbk:
        DoSaveWithEncoding(core::TextEncoding::Gbk);
        break;
    case ui::Command::FindDialog:
        DoSearchDialog(false);
        break;
    case ui::Command::ReplaceDialog:
        DoSearchDialog(true);
        break;
    case ui::Command::FindNext:
        SearchJumpGlobal(true);
        break;
    case ui::Command::FindPrevious:
        SearchJumpGlobal(false);
        break;
    case ui::Command::InsertNumbering:
        DoInsertNumbering();
        break;
    case ui::Command::SetFont:
        // 字体…：全局编辑区字体/字号设置对话框（无文档亦可用；确定后
        // 全部实例即时应用 + 会话记忆）
        DoFontDialog();
        break;
    case ui::Command::ToggleDarkTheme:
        // E5 双主题：token/控件/DWM/Scintilla 一次切换（SetDarkTheme 编排）
        SetDarkTheme(!ui::IsDarkTheme());
        break;
    case ui::Command::ToggleWordWrap:
        g_wordWrap = !g_wordWrap;
        g_editors.setWordWrap(g_wordWrap);  // 全局（旧版所有文档共享）
        g_toolbar.setWrapEnabled(g_wordWrap);  // F2：工具栏 toggle 激活态同步
        RefreshMenuState();
        break;
    case ui::Command::ToggleLineNumbers:
        // 显示行号：全局语义同 wordWrap；菜单唯一入口（无工具栏/快捷键）；
        // 不即时触发会话落盘——退出时 PersistSessionNow 统一写
        g_lineNumbers = !g_lineNumbers;
        g_editors.setLineNumbers(g_lineNumbers);  // 全局（所有文档共享）
        RefreshMenuState();
        break;
    case ui::Command::ToggleAutoIndent:
        // 自动缩进（回车复制上一行前导空白）：全局语义同 lineNumbers；
        // 菜单唯一入口（无工具栏/快捷键）；不即时触发会话落盘——退出时
        // PersistSessionNow 统一写
        g_autoIndent = !g_autoIndent;
        g_editors.setAutoIndent(g_autoIndent);  // 全局（所有文档共享）
        RefreshMenuState();
        break;
    case ui::Command::ToggleDocList:
        // 文档列表面板显隐（菜单唯一入口，无快捷键）：翻转 → 统一布局（编辑区/
        // 欢迎页随面板收缩或铺满）→ 菜单勾选态 → 会话记忆（500ms 防抖；持久化
        // e2e 由退出前 flush 兜底）→ 整窗重绘（无中间态闪烁）
        g_docList.setVisible(!g_docList.visible());
        UpdateContentLayout(g_mainWindow);
        RefreshMenuState();
        TriggerSessionSave();
        if (g_mainWindow) InvalidateRect(g_mainWindow, nullptr, FALSE);
        break;
    case ui::Command::Quit:
        // C4 热退出：无模态对话框直接退出免提示（WM_CLOSE 内 flush 草稿+会话）
        if (g_mainWindow) PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
        break;
    default:
        LogStubCommand(cmd);
        break;
    }
}

// ---------------------------------------------------------------------------
// Tab 条路由（激活/右键菜单批量关闭）
// ---------------------------------------------------------------------------

void OnTabContextCommand(int index, ui::Command cmd) {
    g_stCtxIndex = index;  // 自测采样
    g_stCtxCmd = cmd;

    // M1 Tab 自测模式：mock 数据上的 M1 行为（直接移除 + 锚点激活）
    if (g_selftestTabs) {
        const int count = g_tabs.count();
        switch (cmd) {
        case ui::Command::CloseCurrentTab:
            if (index >= 0 && index < count) g_tabs.removeTab(index);
            break;
        case ui::Command::CloseTabsToRight:
            if (index >= 0 && index < count) g_tabs.removeRange(index + 1, count);
            break;
        case ui::Command::CloseTabsToLeft:
            if (index > 0 && index < count) g_tabs.removeRange(0, index);
            break;
        case ui::Command::CloseOtherTabs:
            for (int i = count - 1; i >= 0; --i) {
                if (i != index) g_tabs.removeTab(i);
            }
            break;
        default:
            // 新命令（RenameFile/OpenContainingFolder）与未知命令：mock 数据上
            // 无文档系统语义，只记录 g_stCtxCmd 采样后直接返回（不执行锚点/
            // welcome 逻辑；正式路径见下方 switch）
            return;
        }
        // 仅三个批量关闭命令激活锚点（A3）；CloseCurrentTab 无锚点（邻居规则兜底）
        const bool batchClose = cmd == ui::Command::CloseTabsToRight ||
                                cmd == ui::Command::CloseTabsToLeft ||
                                cmd == ui::Command::CloseOtherTabs;
        if (batchClose && index >= 0 && index < g_tabs.count()) {
            g_tabs.setActiveIndex(index);  // A3 锚点
        }
        if (g_tabs.count() > 0) g_welcome.reset();
        return;
    }

    const auto docs = g_docManager.documents();
    const int count = static_cast<int>(docs.size());
    if (index < 0 || index >= count) return;
    core::Document* anchor = docs[static_cast<size_t>(index)];

    // A3 批量关闭：左→右逐个三选确认（「取消」中止剩余，已完成部分生效），
    // 全部走完后激活锚点标签（FinishCloseBatch）
    std::vector<core::Document*> range;
    switch (cmd) {
    case ui::Command::CloseCurrentTab:
        CloseDocumentWithConfirm(anchor);
        return;  // 关闭当前无锚点（邻居激活规则兜底）
    case ui::Command::RenameFile:
        DoRenameDocument(anchor);
        return;
    case ui::Command::OpenContainingFolder:
        DoOpenContainingFolder(anchor);
        return;
    case ui::Command::CloseTabsToRight:
        for (int i = index + 1; i < count; ++i) range.push_back(docs[static_cast<size_t>(i)]);
        break;
    case ui::Command::CloseTabsToLeft:
        for (int i = 0; i < index; ++i) range.push_back(docs[static_cast<size_t>(i)]);
        break;
    case ui::Command::CloseOtherTabs:
        for (int i = 0; i < count; ++i) {
            if (i != index) range.push_back(docs[static_cast<size_t>(i)]);
        }
        break;
    default:
        return;
    }
    CloseRangeWithConfirm(std::move(range), anchor);
}

void OnTabActivated(int index) {
    g_stActivatedCb = index;  // 自测采样
    if (index < 0 || index >= static_cast<int>(g_docManager.documentCount())) return;
    g_docManager.activate(static_cast<size_t>(index));
}

// ---------------------------------------------------------------------------
// 主菜单弹出（标题栏菜单按钮 → 主菜单，锚点=按钮左下角）
// ---------------------------------------------------------------------------

ui::Command OpenMainMenu(const ui::MainMenuState& state = g_menuState) {
    if (!g_mainWindow) return ui::Command::None;
    RefreshMenuState();  // 每次打开前按当前文档状态刷新（勾选/置灰实时）
    const ui::TitleBarLayout layout = g_titleBar.layout();
    POINT anchor{layout.menuButton.left, layout.menuButton.bottom};
    ClientToScreen(g_mainWindow, &anchor);
    return g_menuHost.track(g_mainWindow, ui::BuildMainMenu(state), anchor);
}

// ---------------------------------------------------------------------------
// 布局（标题栏 → 工具栏 → 编辑区/欢迎页 → 状态栏）
// ---------------------------------------------------------------------------

// 编辑区矩形（客户区坐标）：工具栏底 ~ 状态栏顶
RECT EditorContentRect(HWND hwnd) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const UINT dpi = ui::WindowDpi(hwnd);
    const int top = client.top + ui::Scale(ui::metrics::CaptionHeight, dpi) +
                    ui::Scale(ui::toolbar_metrics::Height, dpi);
    const int bottom = client.bottom - ui::Scale(ui::statusbar_metrics::Height, dpi);
    return {client.left, top, client.right, bottom};
}

// 统一内容区布局（文档列表面板 + 编辑区 + 欢迎页三方几何同源）：
//   完整内容区（EditorContentRect 的未收缩形态）→ DocListPanel.layout（组件
//   内部计算面板本体 = 左切片并施加上界钳制，幂等）→ 编辑区 = 内容区右收缩
//   （面板可见时左界 = panelRect().right）→ 欢迎页左内缩（面板宽逻辑值，内容
//   在面板右侧居中且填充不覆盖面板本体）。
//   WM_SIZE / WM_DPICHANGED（随后 WM_SIZE 重入）/ 显隐翻转 / 宽度变化回调
//   （拖拽实时与提交回退）统一走本函数——几何 DPI 基准唯一权威是 layout 入参
//   （WM_DPICHANGED 后随之触发的 WM_SIZE 必经此处完成换算）。
void UpdateContentLayout(HWND hwnd) {
    if (!hwnd) return;
    const RECT content = EditorContentRect(hwnd);
    const UINT dpi = ui::WindowDpi(hwnd);
    g_docList.layout(content, dpi);
    RECT editorRect = content;
    if (g_docList.visible()) {
        const RECT panel = g_docList.panelRect();
        if (panel.right > panel.left) editorRect.left = panel.right;
        // 欢迎页内容右移居中（面板可见时；逻辑宽经 welcome 内部 Scale 同 DPI）
        g_welcome.setLeftInset(g_docList.widthLogical());
    } else {
        g_welcome.setLeftInset(0);
    }
    // 先面板后编辑器（SetWindowPos 重排）：面板几何就位后再收缩编辑区，避免
    // WS_CLIPCHILDREN 下编辑器旧区域与新面板区域互相残留（均经随后 WM_PAINT
    // 的组装顺序绘制：标题栏→Tab→工具栏→面板→欢迎页→状态栏）
    g_editors.layout(editorRect);
}

// ---------------------------------------------------------------------------
// 窗口级快捷键（消息循环拦截；详见文件头注释）
// ---------------------------------------------------------------------------

bool HandleGlobalShortcut(UINT vk) {
    if (UiLocked()) return false;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    // A6b：Ctrl+F / Ctrl+H 始终由主循环处理——即使焦点在非模态工具对话框的复选框/
    // 按钮上（此前被对话框吞掉、无法回到输入框），经 RouteCommand → DoSearchDialog
    // 回到输入框或打开。焦点在查找框内时消息在此被消费、不再到达 EDIT 子类（其
    // Ctrl+F/Ctrl+H refocus 仅在主循环未消费时兜底，两次 refocus 幂等无害）
    if (ctrl && !shift && (vk == 'F' || vk == 'H')) {
        RouteCommand(vk == 'F' ? ui::Command::FindDialog : ui::Command::ReplaceDialog);
        return true;
    }
    const bool inToolDialog = FocusInNonModalDialog();
    // A6b：焦点在工具对话框内时 Ctrl+Shift+H 与 Ctrl+H 同义（回到替换框/打开）——
    // EDIT 子类化不区分 Shift 的既有 refocus 行为在此补齐复选框/按钮焦点场景。
    // 编辑器焦点下 Ctrl+Shift+H 保持基线行为（主循环无既有全局映射，不新增快捷键）
    if (inToolDialog && ctrl && shift && vk == 'H') {
        RouteCommand(ui::Command::ReplaceDialog);
        return true;
    }
    // A6：其余快捷键（Ctrl+N/O/S/W/Tab、F3）——键盘归属焦点窗口：焦点位于非模态
    // 工具对话框内时不处理，交由对话框自身：消除 F3 双触发（主循环 SearchJumpGlobal
    // + 对话框转发），Ctrl+N 等不误触主窗口命令。提示框不计入（A6b）
    if (inToolDialog) return false;
    if (ctrl && !shift) {
        switch (vk) {
        case 'N': RouteCommand(ui::Command::NewDocument); return true;
        case 'O': RouteCommand(ui::Command::OpenDialog); return true;
        case 'S': RouteCommand(ui::Command::Save); return true;
        case 'W': RouteCommand(ui::Command::CloseTab); return true;
        case VK_TAB: CycleTab(+1); return true;
        default: return false;
        }
    }
    if (ctrl && shift) {
        switch (vk) {
        case 'S': RouteCommand(ui::Command::SaveAs); return true;
        case VK_TAB: CycleTab(-1); return true;
        default: return false;
        }
    }
    if (!ctrl && vk == VK_F3) {
        RouteCommand(shift ? ui::Command::FindPrevious : ui::Command::FindNext);  // M3 占位
        return true;
    }
    return false;
}

// 主消息循环与自测泵共用的「分发前拦截」（快捷键 + 拖拽 Esc），返回 true = 已
// 消费（不产生 WM_CHAR、不分发）。 PumpUntil 据此复现真实主循环对键盘消息的
// 处理（A6/A6b 归属判定同样生效），避免自测与生产路径分叉
bool PreDispatchMessage(const MSG& msg) {
    // 窗口级快捷键拦截（Ctrl+N/O/S/W、Ctrl+Shift+S、Ctrl+Tab/Shift+Tab、
    // Ctrl+F/H、F3/Shift+F3）：焦点在编辑器时同样生效；菜单 tracking 模态
    // 循环期间主循环不泵消息，天然屏蔽。Ctrl+F/H 不受 A6 归属限制（A6b：焦点在
    // 工具对话框内也回输入框/打开）；其余快捷键在焦点位于工具对话框时放行
    if (msg.message == WM_KEYDOWN && !g_selftestMenu && !g_selftestTabs &&
        HandleGlobalShortcut(static_cast<UINT>(msg.wParam))) {
        return true;  // 已消费：不产生 WM_CHAR、不分发
    }
    // 拖拽取消失效修复（DEC-004 方案①）：焦点在 Scintilla 编辑器子窗口时，
    // 裸 Esc 经消息循环直达子窗口，主窗口 WM_KEYDOWN 收不到，拖拽无法取消；
    // 故在消息循环层预拦截（与上方快捷键拦截同理，焦点在编辑器时同样生效）。
    // 仅拖拽态独占：非拖拽态裸 Esc 语义完全不变（编辑器内 Esc/取消等既有
    // 行为不受影响）。selftest-tabs 为同步直驱，消息循环泵消息时不可能处于
    // 拖拽态，故无需 selftest 守卫。文档列表面板分隔条拖拽同款扩展（两种
    // 拖拽互斥——单捕获唯一持有者，判定顺序仅作防御性回退）
    if (msg.message == WM_KEYDOWN &&
        static_cast<UINT>(msg.wParam) == VK_ESCAPE &&
        (g_tabs.dragging() || g_docList.draggingSplitter())) {
        if (g_tabs.dragging()) {
            g_tabs.onKeyDown(VK_ESCAPE, false);  // Tab 拖拽态下取消拖拽
        } else {
            g_docList.onKeyDown(VK_ESCAPE);  // 面板分隔条拖拽态下取消回原宽
        }
        return true;  // 已消费：不产生 WM_CHAR、不分发到任何子窗口
    }
    return false;
}

// 自测消息泵（A7）：泵消息直到 done() 为真或超时。与主循环同一套分发前拦截；
// WM_QUIT 重新入队透传并返回 false；主窗口销毁立即 false。返回 false 的阶段
// 函数须先判 IsWindow(g_mainWindow) 再继续；对话框打开期间不要调用
// SampleThemePixels（其内部逐样泵消息会重入阶段机）
bool PumpUntil(const std::function<bool()>& done, DWORD timeoutMs = 5000) {
    if (!done) return false;
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        if (done()) return true;
        if (!IsWindow(g_mainWindow)) return false;
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(msg.wParam));  // 透传主循环
                return false;
            }
            if (!PreDispatchMessage(msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (done()) return true;
            if (!IsWindow(g_mainWindow)) return false;
        }
        if (GetTickCount64() - start >= timeoutMs) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}

// —— 自测共用辅助（弹窗非模态化；doc/search/numbering 自测共用）——
constexpr wchar_t kSearchDialogWinClass[] = L"QcnoteSearchDialogWindow";  // ui/searchdialog.cpp 窗口类
constexpr wchar_t kNoticeWinClass[] = L"QcnoteNoticeWindow";               // ui/dialog.cpp 提示框窗口类

// 本线程顶层窗口中指定类名的窗口计数（「重复 open 不产生第二个窗口」断言；
// 模态确认框 QcnoteDialogWindow 与提示框 QcnoteNoticeWindow 类名独立，A5）
int CountThreadWindowsOfClass(const wchar_t* cls) {
    struct Ctx {
        const wchar_t* cls;
        int n;
    } ctx{cls, 0};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        wchar_t buf[64] = {};
        if (GetClassNameW(h, buf, 64) && wcscmp(buf, c->cls) == 0) ++c->n;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.n;
}

// 线程键状态守卫：自测期间显式设定 Ctrl 状态（Shift/Alt 一律抬起）。
// GetKeyState 读线程键状态表，SetKeyboardState 仅影响本线程、不注入系统输入流
//（防扰约定；与查找阶段 11 的 Alt 注入同手法）——HandleGlobalShortcut 的修饰键
// 判定不受用户物理按键影响
struct ScopedModifierState {
    BYTE saved[256]{};
    explicit ScopedModifierState(bool ctrlDown, bool shiftDown = false) {
        GetKeyboardState(saved);
        BYTE ks[256];
        for (int i = 0; i < 256; ++i) ks[i] = saved[i];
        ks[VK_CONTROL] = ctrlDown ? static_cast<BYTE>(ks[VK_CONTROL] | 0x80)
                                  : static_cast<BYTE>(ks[VK_CONTROL] & 0x7F);
        ks[VK_SHIFT] = shiftDown ? static_cast<BYTE>(ks[VK_SHIFT] | 0x80)
                                 : static_cast<BYTE>(ks[VK_SHIFT] & 0x7F);
        ks[VK_MENU] &= 0x7F;
        SetKeyboardState(ks);
    }
    ~ScopedModifierState() { SetKeyboardState(saved); }
    ScopedModifierState(const ScopedModifierState&) = delete;
    ScopedModifierState& operator=(const ScopedModifierState&) = delete;
};

// 模拟主循环对一条 WM_KEYDOWN 的处理（与 wWinMain 主循环同一套分发前拦截）：
// 返回 true = 被全局快捷键消费（未分发到目标窗口）；false = 已按真实路径分发
bool DispatchKeyLikeMainLoop(HWND target, UINT vk) {
    MSG m{};
    m.hwnd = target;
    m.message = WM_KEYDOWN;
    m.wParam = vk;
    m.lParam = 1;
    const bool consumed = PreDispatchMessage(m);
    if (!consumed) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return consumed;
}

// ---------------------------------------------------------------------------
// M1-2 菜单自动化验证（--selftest-menu[=<结果文件>]）
// ---------------------------------------------------------------------------

void RunMenuSelftestStage() {
    if (g_selftestStage == 0) {
        g_selftestStage = 1;
        // 场景 A：三级级联 文件▸编码▸通过编码重新加载▸GBK → 触发命令（键盘）
        ui::MainMenuState st;
        st.hasActiveDocument = true;
        st.activeDocumentHasUrl = true;
        st.currentEncoding = ui::MainMenuState::Encoding::Gbk;
        g_menuHost.onOpened = [] {
            g_stFocusOpen = (GetFocus() == g_mainWindow);
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            for (int i = 0; i < 10; ++i) PostMessageW(root, WM_KEYDOWN, VK_DOWN, 0);
            PostMessageW(root, WM_KEYDOWN, VK_RETURN, 0);
        };
        g_stCascade = (OpenMainMenu(st) == ui::Command::ReloadWithEncodingGbk);
        g_stFocusRestore = (GetFocus() == g_mainWindow);
        PostMessageW(g_mainWindow, kMsgSelftestStage, 0, 0);
    } else if (g_selftestStage == 1) {
        g_selftestStage = 2;
        // 场景 B：默认状态主菜单，Escape 逐级关闭 + 无命令触发
        g_menuHost.onAppMessage = [](int code, WPARAM, LPARAM) -> LRESULT {
            if (code >= 0 && code < 2) g_stProbe[code] = g_menuHost.openLevelCountForTest();
            return 0;
        };
        g_menuHost.onOpened = [] {
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            PostMessageW(root, WM_KEYDOWN, VK_DOWN, 0);
            PostMessageW(root, WM_APP + 0, 0, 0);
            PostMessageW(root, WM_KEYDOWN, VK_ESCAPE, 0);
            PostMessageW(root, WM_APP + 1, 0, 0);
            PostMessageW(root, WM_KEYDOWN, VK_ESCAPE, 0);
        };
        g_lastRouted = ui::Command::None;
        const ui::Command cmd = OpenMainMenu();
        g_stEscapeLevels = (g_stProbe[0] == 2 && g_stProbe[1] == 1);
        g_stNoCommand = (cmd == ui::Command::None && g_lastRouted == ui::Command::None);
        g_stFocusRestore = g_stFocusRestore && (GetFocus() == g_mainWindow);
        g_menuHost.onAppMessage = nullptr;
        PostMessageW(g_mainWindow, kMsgSelftestStage, 0, 0);
    } else if (g_selftestStage == 2) {
        g_selftestStage = 3;
        // 场景 C：鼠标点击路径（布局数学计算行 Y）
        // 根菜单行序（列模式填充编号加入「编辑」组后）：文件/编辑/搜索/──/
        // 视图/──/退出——搜索=第 3 行，其上 4 行条目 + 2 分隔线后为退出
        const UINT dpi = ui::WindowDpi(g_mainWindow);
        const int ih = ui::Scale(ui::menu_metrics::ItemHeight, dpi);
        const int sh = ui::Scale(ui::menu_metrics::SeparatorHeight, dpi);
        const int ySearch = 1 + 2 * ih + ih / 2;
        const int yQuit = 1 + 4 * ih + 2 * sh + ih / 2;
        const int xMid = ui::Scale(60, dpi);
        g_menuHost.onAppMessage = [](int code, WPARAM, LPARAM) -> LRESULT {
            if (code == 0) g_stProbe[0] = g_menuHost.openLevelCountForTest();
            return 0;
        };
        g_menuHost.onOpened = [ySearch, yQuit, xMid] {
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            PostMessageW(root, WM_MOUSEMOVE, 0, MAKELPARAM(xMid, ySearch));
            PostMessageW(root, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(xMid, ySearch));
            PostMessageW(root, WM_APP + 0, 0, 0);
            PostMessageW(root, WM_LBUTTONUP, 0, MAKELPARAM(xMid, ySearch));
            PostMessageW(root, WM_MOUSEMOVE, 0, MAKELPARAM(xMid, yQuit));
            PostMessageW(root, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(xMid, yQuit));
            PostMessageW(root, WM_LBUTTONUP, 0, MAKELPARAM(xMid, yQuit));
        };
        g_lastRouted = ui::Command::None;
        const ui::Command cmd = OpenMainMenu();
        g_stMouseExpand = (g_stProbe[0] == 2);
        g_stMouseQuit = (cmd == ui::Command::Quit && g_lastRouted == ui::Command::Quit);
        g_menuHost.onAppMessage = nullptr;

        // 场景 D（P3 回归）：单按 F4（WM_KEYDOWN 形态）不退出也不关菜单；
        // Alt+F4（WM_SYSKEYDOWN 形态）关菜单并按退出路由。
        // 同场（P10 回归）：菜单 tracking（模态）期间主窗口 WM_CLOSE 被拒
        g_menuHost.onAppMessage = [](int code, WPARAM, LPARAM) -> LRESULT {
            if (code == 0) g_stProbe[0] = g_menuHost.openLevelCountForTest();
            return 0;
        };
        g_menuHost.onOpened = [] {
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            g_stProbe[0] = -1;
            PostMessageW(root, WM_KEYDOWN, VK_F4, 0);  // 单按 F4：忽略
            // 菜单 tracking 中 WM_CLOSE：UiLocked 拒绝（posted 队列 FIFO，
            // 先于下面的采样消息处理）
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
            PostMessageW(root, WM_APP + 0, 0, 0);      // 采样：菜单应仍打开
            PostMessageW(root, WM_KEYDOWN, VK_ESCAPE, 0);  // 正常关闭（无命令）
        };
        g_lastRouted = ui::Command::None;
        g_stF4BareIgnored = (OpenMainMenu() == ui::Command::None &&
                             g_lastRouted == ui::Command::None && g_stProbe[0] == 1);
        g_stMenuCloseRejected = IsWindow(g_mainWindow) != FALSE;  // tracking 中关闭被拒
        g_menuHost.onOpened = [] {
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            PostMessageW(root, WM_SYSKEYDOWN, VK_F4, 0);  // Alt+F4 形态：退出
        };
        g_stF4SysQuit = (OpenMainMenu() == ui::Command::Quit);
        g_menuHost.onAppMessage = nullptr;
        g_menuHost.onOpened = [] {};

        const bool all = g_stCascade && g_stEscapeLevels && g_stNoCommand && g_stFocusOpen &&
                         g_stFocusRestore && g_stMouseExpand && g_stMouseQuit &&
                         g_stF4BareIgnored && g_stF4SysQuit && g_stMenuCloseRejected;
        std::error_code ec;
        std::filesystem::path out(g_selftestOut);
        if (g_selftestOut.empty()) out = std::filesystem::current_path(ec) / "qcnote-menu-selftest.txt";
        std::ofstream f(out, std::ios::trunc);
        f << "scenario=A three-level cascade select (file>encoding>reload>gbk): "
          << (g_stCascade ? "PASS" : "FAIL") << "\n";
        f << "scenario=A focus stays on owner while menu open: "
          << (g_stFocusOpen ? "PASS" : "FAIL") << "\n";
        f << "scenario=B escape collapses level-wise (2->1->0): "
          << (g_stEscapeLevels ? "PASS" : "FAIL") << "\n";
        f << "scenario=B no command on escape: " << (g_stNoCommand ? "PASS" : "FAIL") << "\n";
        f << "scenario=B focus restored to main window: "
          << (g_stFocusRestore ? "PASS" : "FAIL") << "\n";
        f << "scenario=C mouse click expands submenu: "
          << (g_stMouseExpand ? "PASS" : "FAIL") << "\n";
        f << "scenario=C mouse click triggers command (quit): "
          << (g_stMouseQuit ? "PASS" : "FAIL") << "\n";
        f << "scenario=D bare F4 (WM_KEYDOWN) ignored, menu stays open: "
          << (g_stF4BareIgnored ? "PASS" : "FAIL") << "\n";
        f << "scenario=D Alt+F4 (WM_SYSKEYDOWN) routes quit: "
          << (g_stF4SysQuit ? "PASS" : "FAIL") << "\n";
        f << "scenario=D menu tracking rejects WM_CLOSE on main window: "
          << (g_stMenuCloseRejected ? "PASS" : "FAIL") << "\n";
        f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
        f.close();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// 解析 --selftest-menu / --selftest-tabs / --selftest-doc / --selftest-filewatch /
// --selftest-doclist（[=<结果文件>]；互斥，首个命中生效）
void ParseSelftestArg(PWSTR cmdLine) {
    struct Mode {
        const wchar_t* name;
        bool* flag;
        std::wstring* out;
    };
    const Mode modes[] = {
        {L"--selftest-menu", &g_selftestMenu, &g_selftestOut},
        {L"--selftest-tabs", &g_selftestTabs, &g_selftestTabsOut},
        // 前缀冲突消解：--selftest-doclist 须先于 --selftest-doc 判定（wcsstr
        // 子串匹配，短前缀会抢先命中长参数——首个命中生效的数组顺序约定）
        {L"--selftest-doclist", &g_selftestDocList, &g_selftestDocListOut},
        {L"--selftest-doc", &g_selftestDoc, &g_selftestDocOut},
        {L"--selftest-search", &g_selftestSearch, &g_selftestSearchOut},
        {L"--selftest-theme", &g_selftestTheme, &g_selftestThemeOut},
        {L"--selftest-numbering", &g_selftestNumbering, &g_selftestNumberingOut},
        {L"--selftest-filewatch", &g_selftestFileWatch, &g_selftestFileWatchOut},
    };
    for (const Mode& m : modes) {
        const wchar_t* p = wcsstr(cmdLine, m.name);
        if (!p) continue;
        *m.flag = true;
        const wchar_t* end = wcschr(p, L' ');
        if (!end) end = p + wcslen(p);
        const wchar_t* eq = wcschr(p, L'=');
        if (eq && eq < end) {
            std::wstring path(eq + 1, end);
            if (!path.empty() && path.front() == L'"') path.erase(path.begin());
            if (!path.empty() && path.back() == L'"') path.pop_back();
            *m.out = path;
        }
        break;  // 互斥：首个命中生效
    }
    if (g_selftestDoc && !g_selftestDocOut.empty()) {
        std::error_code ec;
        g_selftestBaseDir = std::filesystem::path(g_selftestDocOut).parent_path();
        if (g_selftestBaseDir.empty()) {
            g_selftestBaseDir = std::filesystem::current_path(ec);
        }
    }
    if (g_selftestFileWatch) {
        // 临时文件落点（场景文件写在结果文件旁；未携带路径时回退当前目录）
        std::error_code ec;
        if (!g_selftestFileWatchOut.empty()) {
            g_selftestBaseDir = std::filesystem::path(g_selftestFileWatchOut).parent_path();
        }
        if (g_selftestBaseDir.empty()) {
            g_selftestBaseDir = std::filesystem::current_path(ec);
        }
    }
    if (g_selftestDocList) {
        // 临时文件落点（场景文件写在结果文件旁；未携带路径时回退当前目录）
        std::error_code ec;
        if (!g_selftestDocListOut.empty()) {
            g_selftestBaseDir = std::filesystem::path(g_selftestDocListOut).parent_path();
        }
        if (g_selftestBaseDir.empty()) {
            g_selftestBaseDir = std::filesystem::current_path(ec);
        }
    }}

// ---------------------------------------------------------------------------
// M1-3 Tab 条自动化验证（--selftest-tabs[=<结果文件>]）
// ---------------------------------------------------------------------------

void RunTabsSelftestStage() {
    if (!g_mainWindow) {
        return;
    }
    const UINT dpi = ui::WindowDpi(g_mainWindow);
    const int capH = ui::Scale(ui::metrics::CaptionHeight, dpi);

    if (g_tabsStage == 0) {
        g_tabsStage = 1;
        // —— 场景 1：初始 mock 状态与几何 ——
        ui::TabStripGeometry geo = g_tabs.geometry();
        const int w0 = geo.tabs[0].bounds.right - geo.tabs[0].bounds.left;
        const int w1 = geo.tabs[1].bounds.right - geo.tabs[1].bounds.left;
        const int w2 = geo.tabs[2].bounds.right - geo.tabs[2].bounds.left;
        const int gaps = ui::Scale(ui::tab_metrics::Spacing, dpi) * 2;
        const int minW = ui::Scale(ui::tab_metrics::MinWidth, dpi);
        g_stTabsInit =
            g_tabs.count() == 3 && g_tabs.activeIndex() == 0 && g_tabs.focusIndex() == 0 &&
            g_tabs.item(0).modified && !g_tabs.item(1).modified &&
            g_tabs.item(0).displayName == L"未命名-1" &&
            g_tabs.item(1).displayName == L"readme.md" &&
            g_tabs.item(2).displayName == L"很长的中文文件名测试用例.txt" &&
            static_cast<int>(geo.tabs.size()) == 3 && !geo.overflow && geo.maxScroll == 0 &&
            w0 >= minW && w1 >= minW && w2 >= minW && (w0 + w1 + w2 + gaps) <= geo.viewWidth &&
            w2 > w1 &&
            !geo.tabs[0].separatorLeft && !geo.tabs[1].separatorLeft &&
            geo.tabs[2].separatorLeft;
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 1) {
        g_tabsStage = 2;
        // —— 场景 2：左键点击激活 ——
        ui::TabStripGeometry geo = g_tabs.geometry();
        const RECT& b = geo.tabs[2].bounds;
        const POINT pt{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        g_stActivatedCb = -1;
        g_tabs.onLButtonDown(pt);
        geo = g_tabs.geometry();
        g_stTabsClick = g_tabs.activeIndex() == 2 && g_stActivatedCb == 2 &&
                        g_tabs.focusIndex() == 2 &&
                        geo.tabs[1].separatorLeft &&
                        !geo.tabs[2].separatorLeft;
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 2) {
        g_tabsStage = 3;
        // —— 场景 3：键盘导航循环 ——
        g_tabs.onKeyDown(VK_LEFT, false);
        bool ok = g_tabs.focusIndex() == 1 && g_tabs.activeIndex() == 2;
        g_tabs.onKeyDown(VK_LEFT, false);
        ok = ok && g_tabs.focusIndex() == 0;
        g_tabs.onKeyDown(VK_LEFT, false);
        ok = ok && g_tabs.focusIndex() == 2;
        g_stActivatedCb = -1;
        g_tabs.onKeyDown(VK_RETURN, false);
        ok = ok && g_tabs.activeIndex() == 2 && g_stActivatedCb == 2;
        g_tabs.onKeyDown(VK_RIGHT, false);
        ok = ok && g_tabs.focusIndex() == 0;
        g_stTabsKeyboard = ok;
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 3) {
        g_tabsStage = 4;
        // —— 场景 4：拖拽重排（TC-005..009；mock 直驱口径，DEC-003）——
        // 每个子场景自足重建规范 3 Tab 序（与场景 1 相同），互不残留
        const auto resetMockTabs = [] {
            g_tabs.setItems({{L"未命名-1", true},
                             {L"readme.md", false},
                             {L"很长的中文文件名测试用例.txt", false}});
            g_tabs.setActiveIndex(0);
        };
        // 拖拽阈值采样（与 TabStrip::onMouseMove 同口径：两轴取最大，0 退 4px）
        int dragThresh =
            std::max(GetSystemMetrics(SM_CXDRAG), GetSystemMetrics(SM_CYDRAG));
        if (dragThresh <= 0) dragThresh = 4;
        // onTabReordered 采样接管：mock 直驱下 moveDocument 无文档可动，本场景
        // 断言回调值即可；生产接线（WM_CREATE 挂接的 moveDocument 管线）场景
        // 结束原样恢复（DEC-003）
        const auto prodReorder = g_tabs.onTabReordered;
        g_tabs.onTabReordered = [](int from, int to) {
            g_stReorderedFrom = from;
            g_stReorderedTo = to;
            ++g_stReorderedCount;
        };
        const auto tabCenter = [](const RECT& b) {
            return POINT{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        };
        ui::TabStripGeometry geo = g_tabs.geometry();

        // —— TC-005：拖拽提交（越阈值拖起 → 压缩流中点跨线 → 松手一次上抛）。
        //    视觉偏移式（本次需求 DEC-001）：拖拽期间 items/active/focus 恒不动，
        //    mock 直驱下 up 后 items 保持原序是正确语义——真实换序由生产
        //    moveDocument 完成（见 WM_CREATE 接线）；跨线态经 DEC-004 测试缝
        //    dragInsertIndex() 断言 ——
        resetMockTabs();
        geo = g_tabs.geometry();
        const POINT p0 = tabCenter(geo.tabs[0].bounds);
        g_stReorderedFrom = g_stReorderedTo = -1;
        g_stReorderedCount = 0;
        g_tabs.onLButtonDown(p0);  // down 即激活 tab0（已是活动项：无激活回调）
        // 越阈值即拖起（数据零改动：items/active/focus 原样）
        g_tabs.onMouseMove({p0.x + dragThresh + 2, p0.y});
        bool ok = g_tabs.dragging() && g_tabs.activeIndex() == 0 &&
                  g_tabs.item(0).displayName == L"未命名-1";
        geo = g_tabs.geometry();  // 数据零改动 → bounds 未变
        const RECT& b1 = geo.tabs[1].bounds;
        const int dragW0 = geo.tabs[0].bounds.right - geo.tabs[0].bounds.left;
        const int gapPx = b1.left - geo.tabs[0].bounds.right;
        // tab1 压缩中点：抽掉 tab0 槽位后 tab1 的静息位置中点（DEC-002）
        const int compMid1 = (b1.left - (dragW0 + gapPx)) + (b1.right - b1.left) / 2;
        const POINT p1{compMid1 + 1, p0.y};  // 严格越过 tab1 压缩中点
        g_tabs.onMouseMove(p1);
        ok = ok && g_tabs.dragging() && g_tabs.dragInsertIndex() == 1 &&
             g_tabs.item(0).displayName == L"未命名-1" &&  // 数据零改动（视觉偏移式）
             g_tabs.item(1).displayName == L"readme.md" && !g_tabs.item(1).modified &&
             g_tabs.item(2).displayName == L"很长的中文文件名测试用例.txt" &&
             g_tabs.activeIndex() == 0 && g_tabs.focusIndex() == 0;  // 索引不漂移
        g_tabs.onLButtonUp(p1);
        g_stTabsDragCommit = ok && g_stReorderedCount == 1 && g_stReorderedFrom == 0 &&
                             g_stReorderedTo == 1 && !g_tabs.dragging() &&
                             g_tabs.dragInsertIndex() == -1 &&
                             g_tabs.item(0).displayName == L"未命名-1" &&
                             g_tabs.item(1).displayName == L"readme.md";

        // —— TC-006：纯点击（未超阈值）不重排，仅激活 ——
        resetMockTabs();
        geo = g_tabs.geometry();
        const POINT p2 = tabCenter(geo.tabs[2].bounds);
        g_stReorderedCount = 0;
        g_stActivatedCb = -1;
        g_tabs.onLButtonDown(p2);              // down 即激活 tab2（回调采样）
        g_tabs.onMouseMove({p2.x + 1, p2.y});  // 1px 微动：dist²=1 恒不越阈值
        g_tabs.onLButtonUp({p2.x + 1, p2.y});
        g_stTabsDragClick =
            !g_tabs.dragging() && g_stReorderedCount == 0 && g_stActivatedCb == 2 &&
            g_tabs.activeIndex() == 2 &&
            g_tabs.item(0).displayName == L"未命名-1" &&
            g_tabs.item(2).displayName == L"很长的中文文件名测试用例.txt";

        // —— TC-007：Esc 取消（视觉偏移式：数据从未变动——清状态 + 停表 + 重绘
        //    回原位即可，不回调）——
        resetMockTabs();
        geo = g_tabs.geometry();
        const POINT e0 = tabCenter(geo.tabs[0].bounds);
        g_stReorderedCount = 0;
        g_tabs.onLButtonDown(e0);
        g_tabs.onMouseMove({e0.x + dragThresh + 2, e0.y});
        geo = g_tabs.geometry();
        const RECT& eb1 = geo.tabs[1].bounds;
        const int eW = geo.tabs[0].bounds.right - geo.tabs[0].bounds.left;
        const int eGap = eb1.left - geo.tabs[0].bounds.right;
        const int eCompMid1 = (eb1.left - (eW + eGap)) + (eb1.right - eb1.left) / 2;
        g_tabs.onMouseMove({eCompMid1 + 1, e0.y});  // 跨线（insertIndex=1，items 恒原序）
        const bool escCrossed =
            g_tabs.dragging() && g_tabs.dragInsertIndex() == 1 &&
            g_tabs.item(0).displayName == L"未命名-1" && g_tabs.activeIndex() == 0;
        const bool escConsumed = g_tabs.onKeyDown(VK_ESCAPE, false);  // 拖拽中消费
        g_stTabsDragEsc = escCrossed && escConsumed && !g_tabs.dragging() &&
                          g_tabs.dragInsertIndex() == -1 && g_stReorderedCount == 0 &&
                          g_tabs.item(0).displayName == L"未命名-1" &&
                          g_tabs.item(1).displayName == L"readme.md" &&
                          g_tabs.activeIndex() == 0;

        // —— TC-008：捕获丢失取消（同 Esc 语义：数据恒不变，不回调）——
        resetMockTabs();
        geo = g_tabs.geometry();
        const POINT c0 = tabCenter(geo.tabs[0].bounds);
        g_stReorderedCount = 0;
        g_tabs.onLButtonDown(c0);
        g_tabs.onMouseMove({c0.x + dragThresh + 2, c0.y});
        geo = g_tabs.geometry();
        const RECT& cb1 = geo.tabs[1].bounds;
        const int cW = geo.tabs[0].bounds.right - geo.tabs[0].bounds.left;
        const int cGap = cb1.left - geo.tabs[0].bounds.right;
        const int cCompMid1 = (cb1.left - (cW + cGap)) + (cb1.right - cb1.left) / 2;
        g_tabs.onMouseMove({cCompMid1 + 1, c0.y});  // 跨线（insertIndex=1，items 恒原序）
        const bool capCrossed =
            g_tabs.dragging() && g_tabs.dragInsertIndex() == 1 &&
            g_tabs.item(0).displayName == L"未命名-1" && g_tabs.activeIndex() == 0;
        g_tabs.onCaptureChanged();
        g_stTabsDragCapture = capCrossed && !g_tabs.dragging() &&
                              g_tabs.dragInsertIndex() == -1 && g_stReorderedCount == 0 &&
                              g_tabs.item(0).displayName == L"未命名-1" &&
                              g_tabs.item(1).displayName == L"readme.md" &&
                              g_tabs.activeIndex() == 0;

        // —— TC-009：溢出边缘步进滚动（移动驱动；步进 + 钳制 [0, maxScroll]；
        //    拖拽/滚动全程 items 恒不变——视觉偏移式）——
        resetMockTabs();
        for (int i = 0; i < 18; ++i) {
            g_tabs.addTab({L"溢出测试文档-" + std::to_wstring(i) + L".txt", i % 3 == 0});
        }
        geo = g_tabs.geometry();
        const int step = ui::Scale(ui::tab_metrics::DragEdgeScrollStep, dpi);
        bool ok9 = g_tabs.count() == 21 && geo.overflow && geo.maxScroll > 0 &&
                   g_tabs.scrollOffset() == 0;
        const POINT r0 = tabCenter(geo.tabs[0].bounds);  // scroll=0：tab0 可见
        g_stReorderedCount = 0;
        g_tabs.onLButtonDown(r0);
        g_tabs.onMouseMove({r0.x + dragThresh + 2, r0.y});  // 拖起（不在边缘带内）
        ok9 = ok9 && g_tabs.dragging() && g_tabs.scrollOffset() == 0;
        const POINT rightEdge{geo.area.right - 1, r0.y};  // 条区右边缘带内
        g_tabs.onMouseMove(rightEdge);
        ok9 = ok9 && g_tabs.scrollOffset() ==
                         std::min(step, g_tabs.geometry().maxScroll);  // 步进一级
        for (int i = 0; i < 60; ++i) {
            g_tabs.onMouseMove(rightEdge);  // 反复步进 → 钳制在 maxScroll
        }
        ok9 = ok9 && g_tabs.scrollOffset() == g_tabs.geometry().maxScroll;
        const POINT leftEdge{geo.area.left + 1, r0.y};  // 条区左边缘带内
        for (int i = 0; i < 60; ++i) {
            g_tabs.onMouseMove(leftEdge);  // 反向步进 → 回滚到 0（钳制下界）
        }
        ok9 = ok9 && g_tabs.scrollOffset() == 0;
        g_stReorderedCount = 0;
        g_tabs.onLButtonUp(leftEdge);
        // 松手至多一次提交（up 用既成插入槽位判定；多次跨线也只上抛一次；
        // 回调语义已由 TC-005 精确断言），items 全程恒不变
        ok9 = ok9 && !g_tabs.dragging() && g_stReorderedCount <= 1 &&
              g_tabs.item(0).displayName == L"未命名-1" &&
              g_tabs.item(1).displayName == L"readme.md" &&
              g_tabs.item(20).displayName == L"溢出测试文档-17.txt" &&
              g_tabs.activeIndex() == 0 && g_tabs.focusIndex() == 0;
        g_stTabsDragEdge = ok9;

        // —— 恢复：生产接线 + 规范 3 Tab 序（active 对齐键盘导航场景后的进入态，
        // 后续右键菜单场景依赖该 mock 状态）——
        g_tabs.onTabReordered = prodReorder;
        resetMockTabs();
        g_tabs.setActiveIndex(2);
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 4) {
        g_tabsStage = 5;
        // —— 场景 5：右键菜单弹出与命令回调 ——
        // 导航不变式：mock tab0 为未命名（hasPath=false），右键菜单尾部分隔线 +
        // 「文件重命名…/打开所在文件夹」均置灰，MenuHost 键盘导航跳过分隔线与
        // 置灰项——DOWN×2 仍选中第 1 项「关闭右边所有 (2)」，无需调整
        ui::TabStripGeometry geo = g_tabs.geometry();
        const RECT& b = geo.tabs[0].bounds;
        const POINT pt{(b.left + b.right) / 2, (b.top + b.bottom) / 2};
        g_menuHost.onOpened = [] {
            HWND root = g_menuHost.rootPopupForTest();
            if (!root) return;
            PostMessageW(root, WM_KEYDOWN, VK_DOWN, 0);
            PostMessageW(root, WM_KEYDOWN, VK_DOWN, 0);
            PostMessageW(root, WM_KEYDOWN, VK_RETURN, 0);
        };
        g_stCtxIndex = -1;
        g_stCtxCmd = ui::Command::None;
        g_tabs.onRButtonDown(pt);
        g_menuHost.onOpened = [] {};
        g_stTabsContext =
            g_stCtxIndex == 0 && g_stCtxCmd == ui::Command::CloseTabsToRight &&
            g_tabs.count() == 1 && g_tabs.activeIndex() == 0 &&
            g_tabs.item(0).displayName == L"未命名-1";
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 5) {
        g_tabsStage = 6;
        // —— 场景 6：超量溢出 + 横向滚动 + 命中路由 ——
        for (int i = 0; i < 20; ++i) {
            g_tabs.addTab({L"溢出测试文档-" + std::to_wstring(i) + L".txt", i % 3 == 0});
        }
        ui::TabStripGeometry geo = g_tabs.geometry();
        bool ok = g_tabs.count() == 21 && geo.overflow && geo.maxScroll > 0 &&
                  g_tabs.scrollOffset() == 0;
        POINT blank{geo.area.left + ui::Scale(10, dpi), ui::Scale(ui::metrics::ResizeEdge, dpi)};
        POINT s = blank;
        ClientToScreen(g_mainWindow, &s);
        ok = ok && SendMessageW(g_mainWindow, WM_NCHITTEST, 0,
                                MAKELPARAM(s.x, s.y)) == HTCLIENT;
        g_tabs.onMouseWheel(true, WHEEL_DELTA);
        ok = ok && g_tabs.scrollOffset() > 0;
        for (int i = 0; i < 200; ++i) {
            g_tabs.onMouseWheel(true, WHEEL_DELTA);
        }
        ok = ok && g_tabs.scrollOffset() == geo.maxScroll;
        for (int i = 0; i < 500; ++i) {
            g_tabs.onMouseWheel(true, -WHEEL_DELTA);
        }
        ok = ok && g_tabs.scrollOffset() == 0;
        // —— 滚动按钮（溢出时右端并排：几何 / 初始可用态 / 单击步进 / 合成节拍连发 /
        //    边界钳制置灰 / ‹ 回滚到 0 / 禁用态 no-op。上面滚轮断言已把 offset 复位 0，
        //    按钮断言从 0 起，顺序上互不干扰）——
        geo = g_tabs.geometry();
        const int btnW = ui::Scale(ui::tab_metrics::ScrollButtonWidth, dpi);
        const RECT fullArea = g_tabs.areaRect();  // 完整 tabArea（按钮贴其右缘）
        ok = ok && !IsRectEmpty(&geo.scrollLeftBtn) && !IsRectEmpty(&geo.scrollRightBtn) &&
             geo.scrollLeftBtn.right - geo.scrollLeftBtn.left == btnW &&
             geo.scrollRightBtn.right - geo.scrollRightBtn.left == btnW &&
             geo.scrollLeftBtn.right == geo.scrollRightBtn.left &&
             geo.scrollRightBtn.right == fullArea.right &&
             geo.scrollLeftBtn.top == fullArea.top &&
             geo.scrollLeftBtn.bottom == fullArea.bottom &&
             geo.area.right == fullArea.right - 2 * btnW &&  // Tab 视图右缘左移两个按钮宽
             !geo.scrollLeftEnabled && geo.scrollRightEnabled;  // 初始 offset=0 三态
        const auto btnCenter = [](const RECT& r) {
            return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
        };
        const int stepPx = ui::Scale(ui::tab_metrics::WheelStep, dpi);
        // 单击 ›：立即步进一格（clamp），随后松手收口
        geo = g_tabs.geometry();
        g_tabs.onLButtonDown(btnCenter(geo.scrollRightBtn));
        ok = ok && g_tabs.scrollOffset() == std::min(stepPx, geo.maxScroll) &&
             g_tabs.scrollButtonPressed() && g_tabs.geometry().scrollLeftEnabled;
        g_tabs.onLButtonUp(btnCenter(geo.scrollRightBtn));
        ok = ok && !g_tabs.scrollButtonPressed();
        // 按住 ›：合成节拍（id 9）连发递增，到 maxScroll 钳制（› 置灰），后续 tick 不动
        g_tabs.onLButtonDown(btnCenter(g_tabs.geometry().scrollRightBtn));
        const int maxScroll = g_tabs.geometry().maxScroll;
        bool climbed = g_tabs.scrollOffset() > 0 && g_tabs.scrollOffset() <= maxScroll;
        for (int i = 0; i < 300 && g_tabs.scrollOffset() < maxScroll; ++i) {
            const int prev = g_tabs.scrollOffset();
            g_tabs.onTimer(ui::kScrollRepeatTimerId);
            climbed = climbed && g_tabs.scrollOffset() > prev &&
                      g_tabs.scrollOffset() <= maxScroll;  // 每 tick 单调递增且钳制
        }
        ok = ok && climbed && g_tabs.scrollOffset() == maxScroll &&
             !g_tabs.geometry().scrollRightEnabled && g_tabs.scrollButtonPressed();
        for (int i = 0; i < 5; ++i) {
            g_tabs.onTimer(ui::kScrollRepeatTimerId);  // 到边界停表语义：后续 tick 不动
        }
        ok = ok && g_tabs.scrollOffset() == maxScroll;
        g_tabs.onLButtonUp(btnCenter(g_tabs.geometry().scrollRightBtn));
        // 按住 ‹：回滚递减至 0 钳制（‹ 置灰）
        g_tabs.onLButtonDown(btnCenter(g_tabs.geometry().scrollLeftBtn));
        ok = ok && g_tabs.scrollOffset() == std::max(0, maxScroll - stepPx) &&
             g_tabs.scrollButtonPressed();
        bool fell = true;
        for (int i = 0; i < 300 && g_tabs.scrollOffset() > 0; ++i) {
            const int prev = g_tabs.scrollOffset();
            g_tabs.onTimer(ui::kScrollRepeatTimerId);
            fell = fell && g_tabs.scrollOffset() < prev && g_tabs.scrollOffset() >= 0;
        }
        ok = ok && fell && g_tabs.scrollOffset() == 0 &&
             !g_tabs.geometry().scrollLeftEnabled && g_tabs.scrollButtonPressed();
        g_tabs.onLButtonUp(btnCenter(g_tabs.geometry().scrollLeftBtn));
        ok = ok && !g_tabs.scrollButtonPressed();
        // 禁用态（已在边界）‹ 按下：no-op——不步进、不记录按下态、不起表
        g_tabs.onLButtonDown(btnCenter(g_tabs.geometry().scrollLeftBtn));
        ok = ok && g_tabs.scrollOffset() == 0 && !g_tabs.scrollButtonPressed();
        g_stTabsOverflow = ok;
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 6) {
        g_tabsStage = 7;
        // —— 场景 7：清空 → 欢迎页 → 重新出现 Tab ——
        g_tabs.removeRange(0, g_tabs.count());
        bool ok = g_tabs.count() == 0 && g_tabs.activeIndex() == -1 && g_tabs.focusIndex() == -1;
        // 清空后滚动按钮消失（显隐纯函数空表恒 false → 两矩形均为空矩形）
        {
            const ui::TabStripGeometry cleared = g_tabs.geometry();
            ok = ok && IsRectEmpty(&cleared.scrollLeftBtn) &&
                 IsRectEmpty(&cleared.scrollRightBtn) && !cleared.scrollLeftEnabled &&
                 !cleared.scrollRightEnabled;
        }
        RECT br = g_welcome.buttonRect();
        const POINT bc{(br.left + br.right) / 2, (br.top + br.bottom) / 2};
        ok = ok && br.right > br.left && g_welcome.hitButton(bc);
        g_lastRouted = ui::Command::None;
        g_welcome.onLButtonDown(bc);
        ok = ok && g_lastRouted == ui::Command::OpenDialog;
        ok = ok && g_welcome.onKeyDown(VK_TAB, false) && g_welcome.buttonFocusedForTest();
        g_lastRouted = ui::Command::None;
        ok = ok && g_welcome.onKeyDown(VK_RETURN, false) &&
             g_lastRouted == ui::Command::OpenDialog;
        POINT cap{ui::Scale(500, dpi), capH / 2};
        POINT cs = cap;
        ClientToScreen(g_mainWindow, &cs);
        ok = ok && SendMessageW(g_mainWindow, WM_NCHITTEST, 0,
                                MAKELPARAM(cs.x, cs.y)) == HTCAPTION;
        g_tabs.addTab({L"新文档.md", false});
        g_tabs.setActiveIndex(0);
        ok = ok && g_tabs.count() == 1 && g_tabs.activeIndex() == 0;
        ui::TabStripGeometry geo = g_tabs.geometry();
        const RECT& tb = geo.tabs[0].bounds;
        const POINT tc{(tb.left + tb.right) / 2, (tb.top + tb.bottom) / 2};
        POINT ts = tc;
        ClientToScreen(g_mainWindow, &ts);
        ok = ok && SendMessageW(g_mainWindow, WM_NCHITTEST, 0,
                                MAKELPARAM(ts.x, ts.y)) == HTCLIENT;
        g_stTabsWelcome = ok;
        PostMessageW(g_mainWindow, kMsgTabsSelftestStage, 0, 0);
    } else if (g_tabsStage == 7) {
        g_tabsStage = 8;
        const bool all = g_stTabsInit && g_stTabsClick && g_stTabsKeyboard &&
                         g_stTabsDragCommit && g_stTabsDragClick && g_stTabsDragEsc &&
                         g_stTabsDragCapture && g_stTabsDragEdge && g_stTabsContext &&
                         g_stTabsOverflow && g_stTabsWelcome;
        std::error_code ec;
        std::filesystem::path out(g_selftestTabsOut);
        if (g_selftestTabsOut.empty()) {
            out = std::filesystem::current_path(ec) / "qcnote-tabs-selftest.txt";
        }
        std::ofstream f(out, std::ios::trunc);
        f << "scenario=initial mock state and geometry (3 tabs, separators, widths): "
          << (g_stTabsInit ? "PASS" : "FAIL") << "\n";
        f << "scenario=left click activates tab (active/focus follow, separators flip): "
          << (g_stTabsClick ? "PASS" : "FAIL") << "\n";
        f << "scenario=keyboard navigation cycles without activation, enter activates: "
          << (g_stTabsKeyboard ? "PASS" : "FAIL") << "\n";
        f << "scenario=drag reorder commit (threshold, compressed-midpoint insert, "
             "zero data mutation, one-shot submit): "
          << (g_stTabsDragCommit ? "PASS" : "FAIL") << "\n";
        f << "scenario=drag below threshold is pure click without reorder: "
          << (g_stTabsDragClick ? "PASS" : "FAIL") << "\n";
        f << "scenario=drag cancel via escape clears drag state without callback (data "
             "never mutated): "
          << (g_stTabsDragEsc ? "PASS" : "FAIL") << "\n";
        f << "scenario=drag cancel via capture loss clears drag state without callback: "
          << (g_stTabsDragCapture ? "PASS" : "FAIL") << "\n";
        f << "scenario=drag edge auto scroll steps and clamps while overflow (items "
             "unchanged): "
          << (g_stTabsDragEdge ? "PASS" : "FAIL") << "\n";
        f << "scenario=tab context menu popup and close-right command callback: "
          << (g_stTabsContext ? "PASS" : "FAIL") << "\n";
        f << "scenario=overflow horizontal scroll + scroll buttons (geometry, enabled "
             "states, click step, synthetic repeat ticks, edge clamp, rollback): "
          << (g_stTabsOverflow ? "PASS" : "FAIL") << "\n";
        f << "scenario=clear all shows welcome page, open button routes OpenDialog: "
          << (g_stTabsWelcome ? "PASS" : "FAIL") << "\n";
        f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
        f.close();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// M2-B 文档全链路自动化验证（--selftest-doc[=<结果文件>]，可携带位置参数文件）
// ---------------------------------------------------------------------------

// 断言采样集合
bool g_stDocArgOpen = false, g_stDocNew = false, g_stDocType = false, g_stDocSwitch = false;
bool g_stDocSaveAs = false, g_stDocGbk = false, g_stDocReopen = false, g_stDocStatus = false;
bool g_stDocDialog = false, g_stDocIme = false, g_stDocWrap = false, g_stDocCloseAll = false;
bool g_stDocToolbar = false, g_stDocErrorDlg = false;
bool g_stDocTitleShort = false;  // F1：标题同值短路（未变 0 次 / 变化恰 1 次）
bool g_stDocDragReorder = false;  // 拖拽重排后活动标签仍指向被拖文档（生产管线）
// —— 回车自动缩进（--selftest-doc 阶段 11；TC-002..010）——
bool g_stDocAiAlign = false;    // TC-002/003/006：行尾/缩进末尾回车对齐 + 光标位置 + 混合缩进原样复制
bool g_stDocAiFirst = false;    // TC-004：首行回车不缩进
bool g_stDocAiEmpty = false;    // TC-005：空行无空白不插入 / 纯空白行照常复制
bool g_stDocAiMulti = false;    // TC-007：多光标各自对齐 + 选区数不变
bool g_stDocAiToggle = false;   // TC-008：开关关闭行为不变（RouteCommand 分发验证）
bool g_stDocAiUndo = false;     // TC-010：单光标一次 Ctrl+Z 整体回退（coalesce）
bool g_stDocAiUndoReplace = false;  // DEC-005 固化：选区替换 Enter 一次 UNDO 整体回退（实测边界）
bool g_stDocAiUndoMulti = false;    // DEC-005 固化：多光标 Enter+缩进一次 UNDO 整体回退、选区数保持
bool g_stDocAiPaste = false;    // TC-009：粘贴含换行文本不追加缩进
// —— 弹窗非模态化（阶段 9）——
bool g_stDocNotice = false;  // TC-M19：错误提示不锁窗；连续两条依次显示、窗口计数 1
bool g_stDocModal = false;   // TC-M21：三选确认框保持模态（宿主禁用、WM_CLOSE 被拒、A4 禁用兄弟弹层）
bool g_stDocNoticeQueued = false;  // TC-M26：模态期间提示入队不显示、结束后显示且不锁窗；提示关闭后焦点回提示显示前的窗口（模态尾为主窗口，O6 已知限制）；再关闭查找对话框后焦点回编辑器
std::wstring g_docDetail;  // 各阶段采样明细（失败定位；写 <结果文件>.detail.txt）

// 辅助：读编辑器全文（UTF-8）
std::string EditorTextOf(core::Document* doc) {
    HWND sci = g_editors.windowForTest(doc);
    if (!sci) return {};
    const int len = static_cast<int>(SendMessageW(sci, SCI_GETLENGTH, 0, 0));
    std::string out(static_cast<size_t>(len) + 1, '\0');
    SendMessageW(sci, SCI_GETTEXT, out.size(), reinterpret_cast<LPARAM>(out.data()));
    out.resize(static_cast<size_t>(len));
    return out;
}

// 辅助：向编辑器同步投递一串宽字符（WM_CHAR 直投；等效 IME 上屏/键盘输入路径）
void TypeIntoEditor(core::Document* doc, const std::wstring& text) {
    HWND sci = g_editors.windowForTest(doc);
    if (!sci) return;
    for (const wchar_t ch : text) {
        SendMessageW(sci, WM_CHAR, ch, 0);
    }
}

// 辅助：读文件字节
std::string ReadFileBytes(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// 测试内存剪贴板（经 MultiCursorHost 注入；系统剪贴板在本机被环境级
// ERROR_ACCESS_DENIED 拒绝——见 M3-B 报告「问题与决策」；注入只影响
// 测试进程内多光标控制器的剪贴板存取，分发/拼接判定逻辑与真实路径相同。
// doc selftest 阶段 11（回车自动缩进 TC-009 粘贴不触发）复用）
std::string g_testClipboard;

void WriteDocSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestDocOut);
    if (g_selftestDocOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-doc-selftest.txt";
    }
    const std::pair<const char*, bool*> named[] = {
        {"startup: positional arg opens document (url/content/tab/title)", &g_stDocArgOpen},
        {"new document x3: untitled naming, activation, editor focus", &g_stDocNew},
        {"typing via WM_CHAR syncs content incrementally (modified/tab dot/title)", &g_stDocType},
        {"tab switching preserves per-document content, cursor and undo", &g_stDocSwitch},
        {"saveAs writes utf-8 lf to disk, clears dirty, updates tab/title", &g_stDocSaveAs},
        {"saveWithEncoding gbk: encoding retained on untitled, gbk bytes on disk", &g_stDocGbk},
        {"close then reopen: content/encoding/newline restored from disk", &g_stDocReopen},
        {"status bar sampling: line/col, selection chars, total, encoding, ending", &g_stDocStatus},
        {"base dialog: enter triggers default button, esc returns escId", &g_stDocDialog},
        {"ime message injection on editor does not crash (code-level check)", &g_stDocIme},
        {"word wrap toggle applies sc_wrap_word to editors", &g_stDocWrap},
        {"toolbar new button routes command via geometry hit", &g_stDocToolbar},
        {"open failure shows error dialog, no document created", &g_stDocErrorDlg},
        {"drag reorder keeps active tab on dragged document (production pipeline)", &g_stDocDragReorder},
        {"close all documents shows welcome page and returns focus", &g_stDocCloseAll},
        {"title short-circuit: unchanged skips SetWindowTextW, change sets once", &g_stDocTitleShort},
        {"auto-indent: enter copies prev-line leading ws, caret at indent end (mixed tabs)", &g_stDocAiAlign},
        {"auto-indent: enter on first line inserts nothing", &g_stDocAiFirst},
        {"auto-indent: empty prev line no ws, whitespace-only prev line copies ws", &g_stDocAiEmpty},
        {"auto-indent: multi-caret each aligns own line, selection count kept", &g_stDocAiMulti},
        {"auto-indent: toggle off via command keeps plain newline behavior", &g_stDocAiToggle},
        {"auto-indent: single ctrl+z reverts newline+indent in one step", &g_stDocAiUndo},
        {"auto-indent: selection-replace enter fully reverts in one undo, selection restored (DEC-005)", &g_stDocAiUndoReplace},
        {"auto-indent: multi-caret enter+indent fully reverts in one undo, selection count kept (DEC-005)", &g_stDocAiUndoMulti},
        {"auto-indent: paste with newlines appends no indent", &g_stDocAiPaste},
        {"TC-M19 error notice is non-modal: main window stays enabled and unlocked, two notices shown in sequence",
         &g_stDocNotice},
        {"TC-M21 unsaved-choice dialog stays modal: owner disabled, WM_CLOSE rejected, escId returned, sibling popup re-enabled (A4)",
         &g_stDocModal},
        {"TC-M26 notice arriving during modal is queued, shown after modal without locking window; after notice close focus returns to the pre-notice window (main at modal tail, O6 known limit); closing the search dialog then returns focus to editor",
         &g_stDocNoticeQueued},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag] : named) {
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    // 诊断明细（自动化失败定位；验证脚本不依赖此文件）
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_docDetail);
    detail.close();
}

void RunDocSelftestStage() {
    if (!g_mainWindow) return;
    const std::string kStartupContent = "你好 qcnote\nsecond line";

    if (g_docStage == 0) {
        g_docStage = 1;
        // —— 启动参数打开（D2）——
        bool ok = !g_initialPaths.empty() && g_docManager.documentCount() == 1;
        core::Document* argDoc = g_docManager.activeDocument();
        ok = ok && argDoc != nullptr;
        if (ok) {
            std::error_code ec;
            ok = argDoc->url().lexically_normal() ==
                     g_initialPaths[0].lexically_normal() &&
                 argDoc->content() == kStartupContent &&
                 g_tabs.count() == 1 && g_tabs.item(0).displayName == argDoc->displayName() &&
                 GetFocus() == g_editors.windowForTest(argDoc);
            wchar_t title[256] = {};
            GetWindowTextW(g_mainWindow, title, 256);
            ok = ok && wcsstr(title, argDoc->displayName().c_str()) != nullptr;
            // 状态栏字段
            ok = ok && g_statusBar.data().hasDoc &&
                 g_statusBar.data().encoding == L"UTF-8" &&
                 g_statusBar.data().lineEnding == L"LF" &&
                 g_statusBar.data().cursorLine == 1;
        }
        g_stDocArgOpen = ok;
        if (argDoc) g_docManager.closeDocument(argDoc);  // 清场进入后续场景
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 1) {
        g_docStage = 2;
        // —— 新建 3 文档 ——
        RouteCommand(ui::Command::NewDocument);
        RouteCommand(ui::Command::NewDocument);
        RouteCommand(ui::Command::NewDocument);
        const auto docs = g_docManager.documents();
        g_stDocNew =
            docs.size() == 3 && g_docManager.activeDocument() == docs[2] &&
            docs[0]->displayName() == L"new-1" && docs[1]->displayName() == L"new-2" &&
            docs[2]->displayName() == L"new-3" && g_tabs.count() == 3 &&
            g_tabs.activeIndex() == 2 &&
            GetFocus() == g_editors.windowForTest(docs[2]);
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 2) {
        g_docStage = 3;
        // —— 输入同步（字符级增量回写 + 脏标记 + 状态栏字符数）——
        auto docs = g_docManager.documents();
        core::Document* d3 = docs[2];  // 活动（未命名-3）
        TypeIntoEditor(d3, L"中文a");
        wchar_t title[256] = {};
        GetWindowTextW(g_mainWindow, title, 256);
        // 诊断明细（写 <结果文件>.detail.txt，便于失败定位）
        {
            const ui::StatusData& sd = g_statusBar.data();
            g_docDetail += L"[stage2] content=" +
                           core::utf8ToWide(d3->content()) + L" editorText=" +
                           core::utf8ToWide(EditorTextOf(d3)) +
                           L" modified=" + (d3->modified() ? L"1" : L"0") +
                           L" tabMod=" + (g_tabs.item(2).modified ? L"1" : L"0") +
                           L" title=" + std::wstring(title) +
                           L" total=" + std::to_wstring(sd.totalChars) +
                           L" line=" + std::to_wstring(sd.cursorLine) +
                           L" col=" + std::to_wstring(sd.cursorColumn) + L"\n";
        }
        bool ok = d3->content() == core::wideToUtf8(L"中文a") &&
                  EditorTextOf(d3) == core::wideToUtf8(L"中文a") && d3->modified() &&
                  g_tabs.item(2).modified;
        ok = ok && wcsstr(title, L"*") != nullptr;
        // 「中文a」= 3 字符；光标在行 1 列 4（字节偏移 7，前 3 字符）
        g_stDocType = ok && g_statusBar.data().totalChars == 3 &&
                      g_statusBar.data().cursorLine == 1 && g_statusBar.data().cursorColumn == 4;
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 3) {
        g_docStage = 4;
        // —— 切换保留（内容/光标/撤销按文档独立）——
        auto docs = g_docManager.documents();
        core::Document *d1 = docs[0], *d2 = docs[1], *d3 = docs[2];
        g_docManager.setActiveDocument(d1);
        TypeIntoEditor(d1, L"AAA");
        HWND sci1 = g_editors.windowForTest(d1);
        const int caret1 = static_cast<int>(SendMessageW(sci1, SCI_GETCURRENTPOS, 0, 0));
        g_docManager.setActiveDocument(d2);
        TypeIntoEditor(d2, L"BBB");
        g_docManager.setActiveDocument(d1);
        bool ok = EditorTextOf(d1) == "AAA" && d2->content() == "BBB" &&
                  d3->content() == core::wideToUtf8(L"中文a") &&
                  static_cast<int>(SendMessageW(sci1, SCI_GETCURRENTPOS, 0, 0)) == caret1;
        // 撤销栈跨切换保留（方案 A 核心收益）
        SendMessageW(sci1, SCI_UNDO, 0, 0);
        ok = ok && EditorTextOf(d1).empty() && d1->content().empty() && !d1->modified();
        g_stDocSwitch = ok;
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 4) {
        g_docStage = 5;
        // —— 另存为（直调 manager 等价路径；系统对话框不可自动化，UI 层另测）——
        auto docs = g_docManager.documents();
        core::Document* d2 = docs[1];  // 内容 "BBB"
        g_docManager.setActiveDocument(d2);  // 上一阶段激活停在 d1，切换到被测文档
        const auto target = g_selftestBaseDir / L"qcnote-selftest-saveas.txt";
        std::error_code ec;
        std::filesystem::remove(target, ec);
        const core::SaveAsResult r = g_docManager.saveAs(d2, target);
        bool ok = r.written && !r.error.has_value() && !d2->modified() &&
                  d2->displayName() == L"qcnote-selftest-saveas.txt" &&
                  ReadFileBytes(target) == std::string("BBB");
        g_editors.markSaved(d2);
        ok = ok && !g_tabs.item(1).modified;
        wchar_t title[256] = {};
        GetWindowTextW(g_mainWindow, title, 256);
        ok = ok && g_docManager.activeDocument() == d2 && wcsstr(title, L"*") == nullptr;
        // 标签路径同步（TC-09，需求-路径显示与提示定位优化）：另存为后标签
        // hasPath 且 path == 目标路径（tooltip 完整路径的数据来源）
        ok = ok && g_tabs.item(1).hasPath && g_tabs.item(1).path == target.wstring();
        g_stDocSaveAs = ok;
        g_docDetail += L"[stage4] tabPath=" + g_tabs.item(1).path + L"\n";
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 5) {
        g_docStage = 6;
        // —— GBK 编码转存链路 ——
        auto docs = g_docManager.documents();
        core::Document* d3 = docs[2];  // 未命名-3，内容「中文a」
        const auto gbkPath = g_selftestBaseDir / L"qcnote-selftest-gbk.txt";
        std::error_code ec;
        std::filesystem::remove(gbkPath, ec);
        // saveWithEncoding：未命名 → InvalidUrl 且编码保留（旧语义）
        auto r = g_docManager.saveWithEncoding(d3, core::TextEncoding::Gbk);
        bool ok = !r.has_value() &&
                  r.error().kind == core::StorageErrorKind::InvalidUrl &&
                  d3->encoding() == core::TextEncoding::Gbk;
        const core::SaveAsResult sr = g_docManager.saveAs(d3, gbkPath);
        ok = ok && sr.written;
        // GBK 字节：「中」= D6D0 「文」= CEC4 'a' = 61（Win32 CP936）
        const std::string gbkExpected = "\xD6\xD0\xCE\xC4\x61";
        ok = ok && ReadFileBytes(gbkPath) == gbkExpected;
        ok = ok && d3->encoding() == core::TextEncoding::Gbk && !d3->modified();
        g_stDocGbk = ok;
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 6) {
        g_docStage = 7;
        // —— 关闭 + 重开（openPaths）——
        auto docs = g_docManager.documents();
        core::Document* d3 = docs[2];
        const auto gbkPath = g_selftestBaseDir / L"qcnote-selftest-gbk.txt";
        const std::string expectedContent = core::wideToUtf8(L"中文a");
        g_docManager.closeDocument(d3);
        bool ok = g_docManager.documentCount() == 2;
        const auto errors = g_docManager.openPaths({gbkPath});
        core::Document* reopened = g_docManager.activeDocument();
        ok = ok && errors.empty() && reopened != nullptr &&
             reopened->content() == expectedContent &&
             reopened->encoding() == core::TextEncoding::Gbk &&
             reopened->lineEnding() == core::LineEnding::Lf && !reopened->modified();
        ok = ok && EditorTextOf(reopened) == expectedContent;
        // 状态栏编码显示 GBK；选中 2 字节（1 字符）→「已选 1 字符」
        HWND sci = g_editors.windowForTest(reopened);
        SendMessageW(sci, SCI_SETSEL, 0, 2);
        RefreshStatusBar();
        ok = ok && g_statusBar.data().encoding == L"GBK";
        g_stDocReopen = ok;
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 7) {
        g_docStage = 8;
        // —— 状态栏采样（行/列/选区/总字符）——
        core::Document* doc = g_docManager.activeDocument();  // GBK 重开文档「中文a」（7 字节）
        HWND sci = g_editors.windowForTest(doc);
        SendMessageW(sci, SCI_SETSEL, 0, 0);          // 清选区，光标 0
        SendMessageW(sci, SCI_GOTOPOS, 6, 0);         // 'a'（字节 6）行 1 列 3（前 2 字符）
        RefreshStatusBar();
        {
            const ui::StatusData& sd = g_statusBar.data();
            g_docDetail += L"[stage7] line=" + std::to_wstring(sd.cursorLine) +
                           L" col=" + std::to_wstring(sd.cursorColumn) +
                           L" sel=" + std::to_wstring(sd.selectedChars) +
                           L" total=" + std::to_wstring(sd.totalChars) +
                           L" enc=" + sd.encoding + L" eol=" + sd.lineEnding + L"\n";
        }
        bool ok = g_statusBar.data().cursorLine == 1 && g_statusBar.data().cursorColumn == 3 &&
                  g_statusBar.data().selectedChars == 0 && g_statusBar.data().totalChars == 3;
        SendMessageW(sci, SCI_SETSEL, 0, 7);          // 全选「中文a」（7 字节 3 字符）
        RefreshStatusBar();
        g_docDetail += L"[stage7] fullsel sel=" +
                       std::to_wstring(g_statusBar.data().selectedChars) + L"\n";
        ok = ok && g_statusBar.data().selectedChars == 3;
        // 多行内容行/列：临时改内容（经编辑器输入触发增量同步）
        SendMessageW(sci, SCI_SETSEL, 0, 0);
        TypeIntoEditor(doc, L"\nx");                  // 内容 "\nx中文a"（行 2 起点 = 字节 1）
        SendMessageW(sci, SCI_GOTOPOS, 1, 0);         // 行 2 列 1（'x' 之前）
        RefreshStatusBar();
        {
            const LRESULT rawPos = SendMessageW(sci, SCI_GETCURRENTPOS, 0, 0);
            const LRESULT rawLen = SendMessageW(sci, SCI_GETLENGTH, 0, 0);
            const editor::EditorStatus st2 = g_editors.statusOf(doc);
            g_docDetail += L"[stage7] multiline pos=" + std::to_wstring(static_cast<long long>(rawPos)) +
                           L" len=" + std::to_wstring(static_cast<long long>(rawLen)) +
                           L" liveLine=" + std::to_wstring(st2.line) +
                           L" liveCol=" + std::to_wstring(st2.column) +
                           L" barLine=" + std::to_wstring(g_statusBar.data().cursorLine) +
                           L" barCol=" + std::to_wstring(g_statusBar.data().cursorColumn) +
                           L"\n";
        }
        ok = ok && g_statusBar.data().cursorLine == 2 && g_statusBar.data().cursorColumn == 1;
        g_stDocStatus = ok;
        // —— F1 标题同值短路（计数采样）——
        {
            // 先撤销本阶段键入的 "\nx"（2 个撤销单元）回到磁盘加载态「中文a」：
            // 清脏翻转本身会设置一次标题（脏→干净的 "* " 摘除），随后从干净态
            // 开始计数，键入才能稳定产生「标题变化恰一次」的断言前提
            SendMessageW(sci, SCI_UNDO, 0, 0);
            SendMessageW(sci, SCI_UNDO, 0, 0);
            const int sets0 = g_stTitleSets;
            RefreshWindowTitle();  // 标题未变 → 短路（0 次设置）
            bool okTitle = g_stTitleSets == sets0;
            TypeIntoEditor(doc, L"t");  // 键入 → 干净→脏翻转 → 标题加 " *"（恰 1 次；
                                        // CHARADDED 光标回写的 metadata 链同值短路）
            okTitle = okTitle && g_stTitleSets == sets0 + 1;
            SendMessageW(sci, SCI_UNDO, 0, 0);  // 撤销 → 清脏 → 标题恢复（第 2 次）
            okTitle = okTitle && g_stTitleSets == sets0 + 2;
            RefreshWindowTitle();  // 恢复后未变 → 短路
            okTitle = okTitle && g_stTitleSets == sets0 + 2;
            g_docDetail += L"[stage7] titleSets0=" + std::to_wstring(sets0) +
                           L" titleSets1=" + std::to_wstring(g_stTitleSets) +
                           L" content=" + core::utf8ToWide(doc->content()) + L"\n";
            g_stDocTitleShort = okTitle;
        }
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 8) {
        g_docStage = 9;
        // —— 基础对话框（Enter 默认按钮 / Esc）——
        ui::DialogSpec spec;
        spec.title = L"测试错误";
        spec.message = L"这是一条测试消息。";
        spec.buttons.push_back({L"确定", 1, true});
        spec.buttons.push_back({L"取消", 2, false});
        spec.escId = 2;
        g_dialogHost.onOpened = [] {
            if (HWND h = g_dialogHost.dialogWindowForTest()) {
                PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
            }
        };
        int id = g_dialogHost.showModal(g_mainWindow, spec);
        g_dialogHost.onOpened = nullptr;
        bool ok = id == 1;
        g_dialogHost.onOpened = [] {
            if (HWND h = g_dialogHost.dialogWindowForTest()) {
                PostMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0);
            }
        };
        id = g_dialogHost.showModal(g_mainWindow, spec);
        g_dialogHost.onOpened = nullptr;
        g_stDocDialog = ok && id == 2;
        FocusActiveEditor();
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 9) {
        g_docStage = 10;
        // —— IME 消息注入（代码级自查：不崩溃、消息循环仍响应）——
        HWND sci = g_editors.activeWindow();
        bool ok = sci != nullptr;
        if (ok) {
            SendMessageW(sci, WM_IME_SETCONTEXT, FALSE, 0);
            SendMessageW(sci, WM_IME_ENDCOMPOSITION, 0, 0);
            SendMessageW(sci, WM_IME_NOTIFY, IMN_CLOSECANDIDATE, 0);
            ok = SendMessageW(sci, WM_NULL, 0, 0) == 0;  // 窗口仍响应
        }
        g_stDocIme = ok;
        // —— 自动换行切换（全局）——
        RouteCommand(ui::Command::ToggleWordWrap);
        ok = g_editors.wordWrap();
        for (core::Document* d : g_docManager.documents()) {
            if (HWND h = g_editors.windowForTest(d)) {
                ok = ok && SendMessageW(h, SCI_GETWRAPMODE, 0, 0) == SC_WRAP_WORD;
            }
        }
        RouteCommand(ui::Command::ToggleWordWrap);
        g_stDocWrap = ok && !g_editors.wordWrap();
        // —— 工具栏按钮路由（命中几何 + onCommand → RouteCommand → 新建）——
        {
            const size_t before = g_docManager.documentCount();
            RECT client{};
            GetClientRect(g_mainWindow, &client);
            RECT btns[4];  // F2：buttonRects 输出 4 按钮（写满 out[0..3]，须同容量）
            g_toolbar.buttonRects(client, btns);
            const POINT newBtn{(btns[0].left + btns[0].right) / 2,
                               (btns[0].top + btns[0].bottom) / 2};
            g_toolbar.onLButtonDown(newBtn);
            g_stDocToolbar = g_docManager.documentCount() == before + 1;
            CloseDocumentWithConfirm(g_docManager.activeDocument());  // 还原（干净→直接关）
        }
        // —— 打开失败错误提示（非模态提示框 g_noticeHost；TC-M19）——
        {
            const size_t before = g_docManager.documentCount();
            int opened = 0;  // onOpened 计数（两条提示各一次）
            g_noticeHost.onOpened = [&opened] {
                ++opened;
                if (HWND h = g_noticeHost.hwnd()) PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
            };
            DoOpenPaths({g_selftestBaseDir / L"不存在的文件-自测.txt"});  // 立即返回（不阻塞）
            const bool firstShown = g_noticeHost.active() && opened == 1 &&
                                    IsWindowEnabled(g_mainWindow) && !UiLocked() &&
                                    CountThreadWindowsOfClass(kNoticeWinClass) == 1;
            DoOpenPaths({g_selftestBaseDir / L"不存在的文件-自测.txt"});  // 第二条：入队
            const bool queued = g_noticeHost.queuedCountForTest() == 1 &&
                                CountThreadWindowsOfClass(kNoticeWinClass) == 1 &&
                                IsWindowEnabled(g_mainWindow);
            // 泵到两条提示全部关闭（第一条 Enter 关闭 → drain 显示第二条 → 再关闭）
            const bool allClosed = PumpUntil([&opened] {
                return opened == 2 && !g_noticeHost.active() && g_noticeHost.queuedCountForTest() == 0;
            });
            g_noticeHost.onOpened = nullptr;
            g_stDocErrorDlg = IsWindow(g_mainWindow) &&
                              g_docManager.documentCount() == before;  // 失败不产生文档
            g_stDocNotice = allClosed && firstShown && queued && IsWindow(g_mainWindow) &&
                            g_docManager.documentCount() == before &&
                            CountThreadWindowsOfClass(kNoticeWinClass) == 0;
            g_docDetail += L"[stage9-notice] opened=" + std::to_wstring(opened) +
                           L" firstShown=" + std::to_wstring(firstShown ? 1 : 0) +
                           L" queued=" + std::to_wstring(queued ? 1 : 0) +
                           L" allClosed=" + std::to_wstring(allClosed ? 1 : 0) + L"\n";
        }
        // —— TC-M21：未保存三选确认框保持模态（宿主禁用、WM_CLOSE 被拒、Esc 返回
        //    escId=3、文档保留）；A4：模态期间非模态查找对话框一并禁用、结束恢复。
        //    TC-M26 扩展：模态期间到达的提示入队不显示（A1），模态结束后经
        //    onModalEnded → drain 显示且不锁窗；提示关闭后焦点回提示显示前的
        //    窗口（模态尾为主窗口，O6 已知限制），再关闭查找对话框后焦点回
        //    编辑器 ——
        {
            core::Document* dirty = g_docManager.activeDocument();
            HWND ds = g_editors.activeWindow();
            bool sampled = false;
            bool noticeQueued = false;   // 模态期间：入队且未显示
            bool noticeShown = false;    // 模态结束后：已显示、不锁窗
            bool noticeClosed = false;   // Enter 关闭提示
            HWND focusAfterNotice = nullptr;  // 提示关闭后的焦点（明细）
            bool focusEditor = false;    // 关闭查找对话框后焦点回编辑器（提示关闭后的焦点见 focusAfterNotice 采样）
            if (!dirty || !ds) {
                g_stDocModal = false;
            } else {
                TypeIntoEditor(dirty, L"z");  // 置脏
                RouteCommand(ui::Command::FindDialog);  // 非模态：打开期间主窗口可用
                const HWND searchDlg = g_searchDialog.hwnd();
                const bool searchOpen = g_searchDialog.active() && searchDlg != nullptr &&
                                        IsWindowEnabled(searchDlg);
                g_dialogHost.onOpened = [&] {
                    sampled = !IsWindowEnabled(g_mainWindow) && UiLocked() &&
                              CountThreadWindowsOfClass(L"QcnoteDialogWindow") == 1 &&
                              (!searchOpen || !IsWindowEnabled(searchDlg));  // A4
                    // TC-M26：模态期间到达的提示 → 入队（不显示、不产生提示窗口）
                    ShowErrorDialog(L"自测提示", L"模态期间入队的提示");
                    noticeQueued = !g_noticeHost.active() &&
                                   g_noticeHost.queuedCountForTest() == 1 &&
                                   CountThreadWindowsOfClass(kNoticeWinClass) == 0;
                    PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);  // 模态期间 WM_CLOSE 被拒
                    if (HWND h = g_dialogHost.hwnd()) PostMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0);  // 「取消」
                };
                const int choice = ShowUnsavedChoiceDialog(dirty->displayName());
                g_dialogHost.onOpened = nullptr;
                const bool restored = IsWindow(g_mainWindow) && IsWindowEnabled(g_mainWindow) &&
                                       !g_dialogHost.active() && !UiLocked() &&
                                       (!searchOpen || IsWindowEnabled(searchDlg));
                // 模态结束：组装层 onModalEnded → drain 已显示入队提示；主窗口可用不锁窗
                const HWND noticeHwnd = g_noticeHost.hwnd();
                noticeShown = choice == 3 && noticeQueued && g_noticeHost.active() &&
                              noticeHwnd != nullptr && IsWindowEnabled(noticeHwnd) &&
                              g_noticeHost.queuedCountForTest() == 0 &&
                              IsWindowEnabled(g_mainWindow) && !UiLocked() &&
                              CountThreadWindowsOfClass(kNoticeWinClass) == 1 &&
                              (!searchOpen || IsWindowEnabled(searchDlg));
                // 关闭提示（Enter = 默认按钮「确定」）：不锁窗 → WM_CLOSE 也可退出的
                // 前提下提示自身可正常关闭
                if (noticeHwnd) PostMessageW(noticeHwnd, WM_KEYDOWN, VK_RETURN, 0);
                noticeClosed = PumpUntil([] { return !g_noticeHost.active(); }) &&
                               CountThreadWindowsOfClass(kNoticeWinClass) == 0 &&
                               IsWindow(g_mainWindow) && !UiLocked();
                focusAfterNotice = GetFocus();
                g_searchDialog.close();  // 收场（OnClosed 归还焦点）
                focusEditor = GetFocus() == ds;
                g_stDocModal = searchOpen && sampled && choice == 3 && restored &&
                               !g_searchDialog.active() && dirty->modified() &&
                               IndexOfDocument(dirty) >= 0 &&
                               g_docManager.activeDocument() == dirty;
                g_stDocNoticeQueued = noticeQueued && noticeShown && noticeClosed &&
                                      focusEditor && dirty->modified() &&
                                      g_docManager.activeDocument() == dirty;
                SendMessageW(ds, SCI_UNDO, 0, 0);  // 撤销键入 → 回到干净态
                g_docDetail += L"[stage9-modal] searchOpen=" + std::to_wstring(searchOpen ? 1 : 0) +
                               L" sampled=" + std::to_wstring(sampled ? 1 : 0) + L" choice=" +
                               std::to_wstring(choice) + L" restored=" +
                               std::to_wstring(restored ? 1 : 0) + L"\n";
                g_docDetail += L"[stage9-m26] queued=" + std::to_wstring(noticeQueued ? 1 : 0) +
                               L" shown=" + std::to_wstring(noticeShown ? 1 : 0) +
                               L" closed=" + std::to_wstring(noticeClosed ? 1 : 0) +
                               L" focusAfterNotice=" +
                               (focusAfterNotice == g_mainWindow
                                    ? L"main"
                                    : focusAfterNotice == searchDlg
                                          ? L"searchDlg"
                                          : focusAfterNotice == ds ? L"editor"
                                                                   : L"other") +
                               L" focusEditorAfterSearchClose=" +
                               std::to_wstring(focusEditor ? 1 : 0) + L"\n";
            }
        }
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 10) {
        g_docStage = 11;
        // —— 拖拽重排：活动标签跟随被拖文档（生产管线，TC-001/TC-002）——
        // 清场：直调 manager 关闭（干净文档无对话框），与「全部关闭」阶段同法
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);
        }
        RouteCommand(ui::Command::NewDocument);
        RouteCommand(ui::Command::NewDocument);
        RouteCommand(ui::Command::NewDocument);
        const auto docs = g_docManager.documents();
        if (docs.size() != 3 || g_tabs.count() != 3) {
            // 前置失败：跳过驱动（防无条件索引访问 UB），干净落 FAIL 并推进
            g_docDetail += L"[stage10] precondition failed: docs=" +
                           std::to_wstring(docs.size()) + L" tabs=" +
                           std::to_wstring(g_tabs.count()) + L"\n";
            g_stDocDragReorder = false;
            PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
            return;
        }
        bool ok = g_docManager.activeDocument() == docs[2] && g_tabs.activeIndex() == 2;
        core::Document* A = docs[0];
        core::Document* B = docs[1];
        core::Document* C = docs[2];
        const std::wstring nameA = A->displayName();  // 未命名编号动态，只记不断言
        // 拖拽阈值采样（与 tabs selftest 同口径：两轴取最大，<=0 退 4px）
        int dragThresh =
            std::max(GetSystemMetrics(SM_CXDRAG), GetSystemMetrics(SM_CYDRAG));
        if (dragThresh <= 0) dragThresh = 4;
        // —— TC-001：右向拖 0→2 ——
        ui::TabStripGeometry geo = g_tabs.geometry();
        const POINT p0{(geo.tabs[0].bounds.left + geo.tabs[0].bounds.right) / 2,
                       (geo.tabs[0].bounds.top + geo.tabs[0].bounds.bottom) / 2};
        g_tabs.onLButtonDown(p0);  // 按下即激活 A
        ok = ok && g_docManager.activeDocument() == A && g_tabs.activeIndex() == 0;
        g_tabs.onMouseMove({p0.x + dragThresh + 2, p0.y});  // 越阈值拖起
        // 压缩流中点（与 tabs selftest TC-005 同法）：抽掉 tab0 槽位后 tab2
        // 的静息位置中点
        const RECT& b2 = geo.tabs[2].bounds;
        const int w0 = geo.tabs[0].bounds.right - geo.tabs[0].bounds.left;
        const int gap = geo.tabs[1].bounds.left - geo.tabs[0].bounds.right;
        const int shift = w0 + gap;
        const int compMid2 = (b2.left - shift) + (b2.right - b2.left) / 2;
        const int x2 = compMid2 + 1;  // 严格越过 tab2 压缩中点
        g_tabs.onMouseMove({x2, p0.y});
        ok = ok && g_tabs.dragging() && g_tabs.dragInsertIndex() == 2;
        g_tabs.onLButtonUp({x2, p0.y});
        {
            const auto after = g_docManager.documents();
            // 核心断言：顺序 {B,C,A}、活动指针不动、Tab 高亮跟随到 2
            ok = ok && !g_tabs.dragging() && after.size() == 3 &&
                 after[0] == B && after[1] == C && after[2] == A &&
                 g_docManager.activeDocument() == A && g_tabs.activeIndex() == 2 &&
                 g_tabs.item(2).displayName == nameA &&
                 g_tabs.item(0).displayName == B->displayName();
        }
        // —— TC-002：左向拖回 2→0 ——
        geo = g_tabs.geometry();
        const POINT p2t{(geo.tabs[2].bounds.left + geo.tabs[2].bounds.right) / 2,
                        (geo.tabs[2].bounds.top + geo.tabs[2].bounds.bottom) / 2};
        g_tabs.onLButtonDown(p2t);  // A 已活动
        g_tabs.onMouseMove({p2t.x - dragThresh - 2, p2t.y});
        const int compMid0 = geo.tabs[0].bounds.left +
                             (geo.tabs[0].bounds.right - geo.tabs[0].bounds.left) / 2;
        const int x0 = compMid0 - 1;  // 严格越过 tab0 压缩中点（左侧）
        g_tabs.onMouseMove({x0, p2t.y});
        ok = ok && g_tabs.dragInsertIndex() == 0;
        g_tabs.onLButtonUp({x0, p2t.y});
        {
            const auto after = g_docManager.documents();
            ok = ok && after.size() == 3 && after[0] == A && after[1] == B &&
                 after[2] == C && g_docManager.activeDocument() == A &&
                 g_tabs.activeIndex() == 0 &&
                 g_tabs.item(0).displayName == nameA;
        }
        g_stDocDragReorder = ok;
        g_docDetail += L"[stage10] drag reorder: order restored {A,B,C}, active ptr == A, activeIndex == 0, ok=" +
                       std::wstring(ok ? L"true" : L"false") + L"\n";
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 11) {
        g_docStage = 12;
        // —— 回车自动缩进（需求-回车自动缩进；经真实 WM_KEYDOWN VK_RETURN
        //    驱动——与 B4 列选 Enter 同一路径：子类化放行 → 原生 SCI_NEWLINE →
        //    SCN_CHARADDED 补缩进。活动文档 + setContent 设场景（程序化回灌
        //    编辑器，粘贴/装载路径不触发自动缩进），断言 doc->content() 与
        //    SCI_GETCURRENTPOS/选区）——
        core::Document* doc = g_docManager.activeDocument();
        HWND s = g_editors.activeWindow();
        if (!doc || !s) {
            // 前置失败：跳过驱动（防空指针），落 FAIL 并推进
            g_docDetail += L"[stage11] precondition failed: no active doc/editor\n";
            PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
            return;
        }
        const auto enter = [&] { SendMessageW(s, WM_KEYDOWN, VK_RETURN, 0); };
        const auto curPos = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETCURRENTPOS, 0, 0));
        };
        // —— TC-002：单光标行尾回车对齐（"  ab" → "  ab\n  "，光标 7）——
        doc->setContent("  ab");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 4, 4);
        enter();
        bool alignOk = doc->content() == "  ab\n  " && curPos() == 7;
        // —— TC-003：缩进末尾断行（"\t\txy" 光标 x 前 → "\t\t\n\t\txy"，光标 5）——
        doc->setContent("\t\txy");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 2, 2);
        enter();
        alignOk = alignOk && doc->content() == "\t\t\n\t\txy" && curPos() == 5;
        // —— TC-006：Tab/空格混合前导原样字节复制（不经 tabWidth 规范化）——
        doc->setContent(" \t ab");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 5, 5);
        enter();
        alignOk = alignOk && doc->content() == " \t ab\n \t " && curPos() == 9;
        g_stDocAiAlign = alignOk;
        g_docDetail += L"[stage11-ai] align content=" + core::utf8ToWide(doc->content()) +
                       L" pos=" + std::to_wstring(curPos()) + L"\n";
        // —— TC-004：首行回车无上一行，不插入缩进（"ab\nc"，光标 3 = 新行行首）——
        doc->setContent("abc");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 2, 2);
        enter();
        g_stDocAiFirst = doc->content() == "ab\nc" && curPos() == 3;
        g_docDetail += L"[stage11-first] content=" + core::utf8ToWide(doc->content()) +
                       L" pos=" + std::to_wstring(curPos()) + L"\n";
        // —— TC-005：上一行空行（无空白）不插入；纯空白行照常复制 ——
        doc->setContent("  a\n\n");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 4, 4);  // L1 空行行首
        enter();
        bool emptyOk = doc->content() == "  a\n\n\n" && curPos() == 5;
        doc->setContent("  a\n    ");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 8, 8);  // L1 纯空白行行尾
        enter();
        emptyOk = emptyOk && doc->content() == "  a\n    \n    " && curPos() == 13;
        g_stDocAiEmpty = emptyOk;
        g_docDetail += L"[stage11-empty] content=" + core::utf8ToWide(doc->content()) +
                       L" pos=" + std::to_wstring(curPos()) + L" ok=" +
                       std::wstring(emptyOk ? L"true" : L"false") + L"\n";
        // —— TC-007：多光标各自对齐 + 选区数保持（两光标 L0/L2 行尾）——
        doc->setContent("  a\nb\n  c");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 3, 3);
        SendMessageW(s, SCI_ADDSELECTION, 9, 9);
        enter();
        const int selCount = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        g_stDocAiMulti =
            selCount == 2 && doc->content() == "  a\n  \nb\n  c\n  " &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0)) == 6 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 1, 0)) == 15;
        g_docDetail += L"[stage11-multi] sels=" + std::to_wstring(selCount) +
                       L" content=" + core::utf8ToWide(doc->content()) + L"\n";
        // —— TC-010：单光标一次 Ctrl+Z 整体回退（Scintilla undo coalesce：
        //    Enter 的 "\n" 与补缩进插入为紧邻同类型顶层插入自动合并）——
        doc->setContent("  ab");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 4, 4);
        enter();
        const std::string afterEnter = doc->content();
        SendMessageW(s, SCI_UNDO, 0, 0);
        g_stDocAiUndo = afterEnter == "  ab\n  " && doc->content() == "  ab";
        g_docDetail += L"[stage11-undo] after=" + core::utf8ToWide(afterEnter) +
                       L" undid=" + core::utf8ToWide(doc->content()) + L"\n";
        // —— DEC-005 相关回归（应改-1）：选区替换 Enter 的 undo 边界固化 ——
        //    实测（Scintilla 5.6.9）：NewLine 的 NotifyChar 在 UndoGroup 析构前
        //    发出（Editor.cxx 通知段先于 ug 作用域结束）→ 补缩进插入落在 undo
        //    组内部，一次 UNDO 即整体回退（删选区+换行+补缩进），并恢复被替换
        //    文本与选区。断言按实测固化：1 步整体回退 + 1 步后 CANUNDO=0。
        doc->setContent("  ab");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 2, 4);  // 选中 "ab"
        enter();
        const std::string replaceAfterEnter = doc->content();
        SendMessageW(s, SCI_UNDO, 0, 0);
        const std::string replaceUndo1 = doc->content();
        const int replaceCanUndo1 =
            static_cast<int>(SendMessageW(s, SCI_CANUNDO, 0, 0));
        const int replaceSelStart =
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        const int replaceSelEnd =
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        SendMessageW(s, SCI_UNDO, 0, 0);  // 边界：已无可撤销步，须为无操作
        g_stDocAiUndoReplace =
            replaceAfterEnter == "  \n  " && replaceUndo1 == "  ab" &&
            replaceCanUndo1 == 0 && doc->content() == "  ab" &&
            replaceSelStart == 2 && replaceSelEnd == 4;
        g_docDetail += L"[stage11-ai-undo-replace] after=" + core::utf8ToWide(replaceAfterEnter) +
                       L" undo1=" + core::utf8ToWide(replaceUndo1) +
                       L" canUndo1=" + std::to_wstring(replaceCanUndo1) +
                       L" sel=" + std::to_wstring(replaceSelStart) + L"," +
                       std::to_wstring(replaceSelEnd) + L"\n";
        // —— DEC-005 相关回归（应改-2）：多光标 Enter+缩进的整体 UNDO 固化 ——
        //    同上：补缩进 BEGIN/ENDUNDOACTION 嵌套在 NewLine 的 UndoGroup 内，
        //    一次 UNDO 整体回退（多光标换行+全部补缩进），选区数保持 2，
        //    内容回到 Enter 前态。按实测固化：1 步整体回退 + 选区数保持。
        doc->setContent("  a\nb\n  c");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 3, 3);
        SendMessageW(s, SCI_ADDSELECTION, 9, 9);
        enter();
        const std::string multiAfterEnter = doc->content();
        const int multiSelsAfter =
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        SendMessageW(s, SCI_UNDO, 0, 0);
        const std::string multiUndo1 = doc->content();
        const int multiSelsUndo1 =
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        const int multiCanUndo1 =
            static_cast<int>(SendMessageW(s, SCI_CANUNDO, 0, 0));
        SendMessageW(s, SCI_UNDO, 0, 0);  // 边界：已无可撤销步，须为无操作
        g_stDocAiUndoMulti =
            multiAfterEnter == "  a\n  \nb\n  c\n  " && multiSelsAfter == 2 &&
            multiUndo1 == "  a\nb\n  c" && multiSelsUndo1 == 2 &&
            multiCanUndo1 == 0 && doc->content() == "  a\nb\n  c" &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0)) == 2;
        g_docDetail += L"[stage11-ai-undo-multi] after=" + core::utf8ToWide(multiAfterEnter) +
                       L" undo1=" + core::utf8ToWide(multiUndo1) +
                       L" sels=" + std::to_wstring(multiSelsAfter) + L"/" +
                       std::to_wstring(multiSelsUndo1) +
                       L" canUndo1=" + std::to_wstring(multiCanUndo1) + L"\n";
        // —— TC-009：粘贴含换行文本不追加缩进（B5 分发路径 + 内存剪贴板
        //    注入——机制前提：粘贴经 InsertString 直插，不经 SCN_CHARADDED）——
        doc->setContent("  a");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 3, 3);
        g_testClipboard = "x\ny";
        g_multiCursor.setClipboardAccessForTest(
            [](HWND) { return g_testClipboard; },
            [](HWND, const std::string& v) { g_testClipboard = v; return true; });
        g_multiCursor.testPaste(s);
        g_multiCursor.setClipboardAccessForTest(nullptr, nullptr);
        g_stDocAiPaste = doc->content() == "  ax\ny";
        g_docDetail += L"[stage11-paste] content=" + core::utf8ToWide(doc->content()) + L"\n";
        // —— TC-008：开关关闭行为与改动前完全一致（经 RouteCommand 菜单
        //    命令路径分发验证；收场恢复开启态供后续）——
        RouteCommand(ui::Command::ToggleAutoIndent);
        bool toggleOk = !g_autoIndent && !g_editors.autoIndent() &&
                        g_menuState.autoIndent == false;
        doc->setContent("  ab");
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 4, 4);
        enter();
        toggleOk = toggleOk && doc->content() == "  ab\n" && curPos() == 5;
        RouteCommand(ui::Command::ToggleAutoIndent);  // 恢复开启（会话默认）
        toggleOk = toggleOk && g_autoIndent && g_editors.autoIndent();
        g_stDocAiToggle = toggleOk;
        g_docDetail += L"[stage11-toggle] off content=" + core::utf8ToWide(doc->content()) +
                       L" pos=" + std::to_wstring(curPos()) + L" ok=" +
                       std::wstring(toggleOk ? L"true" : L"false") + L"\n";
        PostMessageW(g_mainWindow, kMsgDocSelftestStage, 0, 0);
    } else if (g_docStage == 12) {
        g_docStage = 13;
        // —— 全部关闭 → 欢迎页 + 焦点回主窗口 ——
        const auto docs = g_docManager.documents();
        for (core::Document* d : docs) {
            // M4-B：UI 关闭路径经三选确认（CloseDocumentWithConfirm），模态框
            // 不可自动化注入——自测直调 manager 关闭（干净/脏同径，草稿清理
            // 经 documentClosed 事件驱动，自测模式持久化关闭无副作用）
            g_docManager.closeDocument(d);
        }
        bool ok = g_docManager.documentCount() == 0 && g_tabs.count() == 0 &&
                  GetFocus() == g_mainWindow;
        RECT client{};
        GetClientRect(g_mainWindow, &client);
        RECT br = g_welcome.buttonRect();
        ok = ok && br.right > br.left;  // 欢迎页按钮可见区域有效
        g_stDocCloseAll = ok;
        WriteDocSelftestResult();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// 外部文件改动检测自动化验证（--selftest-filewatch[=<结果文件>]，覆盖
// TC-101..108；--watch-interval-ms=50 注入短轮询间隔）
//
// 驱动方式（DEC-011）：生产 timer 7 每 tick 先跑 PollActiveDocumentNow（完整
// 生产管线），随后推进阶段等待计数——磁盘改动与断言之间保证确定轮数的生产
// poll 发生（posted 消息优先于 WM_TIMER 生成，故阶段消息在计数到 0 的 tick 内
// 投递，而非改动后立刻投递）。决策类三选框为模态（g_dialogHost.onOpened 注入
// 键盘：Enter=默认按钮=「重新加载」，Esc=escId=「保留修改」）；删除提示为
// 非模态提示框（g_noticeHost.onOpened，Enter=「确定」）——两者同一口径计数，
// g_fwDialogCount 不变；「另存为…」（TC-104）经等价路径模拟（系统文件对话框不可自动化，
// 与 --selftest-doc 的 saveAs 阶段同约定：直调 acknowledge + g_docManager.saveAs
// + markSaved——与生产 choice-3 分支组合的同一组函数）。
// ---------------------------------------------------------------------------

// 断言采样集合（TC 编号对应测试用例文档）
bool g_stFwSetup = false;             // 前置：临时文件创建 + openPath 打开
bool g_stFwAutoReload = false;        // TC-101：干净文档外部修改静默自动重载
bool g_stFwOwnSave = false;           // TC-107：自己保存不触发提示
bool g_stFwDirtyReload = false;       // TC-102：脏文档弹三选框，选「重新加载」
bool g_stFwKeepModified = false;      // TC-103：选「保留修改」内容/脏保持
bool g_stFwKeepNoRepeat = false;      // TC-103：同 stat 版本多轮不重复弹
bool g_stFwKeepReappear = false;      // TC-103：文件再变三选框再现（DEC-004）
bool g_stFwSaveAs = false;            // TC-104：另存为等价路径（url 更新/干净/无提示残留）
bool g_stFwDeleteOnce = false;        // TC-105：删除提示恰一次 + 保存重建后不再提示
bool g_stFwInactiveDoc = false;       // TC-106：非活动文档不被检测
bool g_stFwSwitchImmediate = false;   // TC-108：切换标签立即检测（不等 tick）
bool g_stFwActivateImmediate = false; // TC-108：窗口激活立即检测（不等 tick）
int g_fwDialogCount = 0;   // 对话框出现次数（onOpened 采样；断言「无弹框」）
UINT g_fwAutoKey = VK_RETURN;  // 自动应答键（未期望对话框兜底关闭防悬挂）
int g_fileWatchWaitTicks = 0;   // 距下一阶段的生产 poll tick 数（tick 驱动推进）
std::wstring g_fwDetail;        // 各阶段采样明细（失败定位；写 <结果文件>.detail.txt）

// 自测文件写入（二进制 UTF-8 无 BOM、LF——与 LocalStorage 归一化内容直接可比）
bool FwWriteFile(const std::filesystem::path& path, const std::string& utf8) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
    f.flush();
    return f.good();
}

// 场景内容（tag + 不同长度的填充保证各版本互异且字节数不同——stat 版本变化
// 不依赖 mtime 分辨率）
std::string FwContent(const char* tag, int pad) {
    std::string s = "外部改动检测 ";
    s += tag;
    s.push_back(' ');
    s.append(static_cast<size_t>(pad), '.');
    s.push_back('\n');
    return s;
}

// 自测辅助：光标先落文末再键入（WM_CHAR 在 Scintilla 当前光标处插入——加载
// 后光标停在 0/上次位置，场景语义 = 追加；SCI_SETSEL 同步设置，随后 CHARADDED
// 经既有链回写 doc 光标）
void FwTypeAtEnd(core::Document* doc, const std::wstring& text) {
    HWND sci = g_editors.windowForTest(doc);
    if (!sci) return;
    const LRESULT len = SendMessageW(sci, SCI_GETLENGTH, 0, 0);
    SendMessageW(sci, SCI_SETSEL, len, len);
    TypeIntoEditor(doc, text);
}

/// timer 7 tick 内生产 poll 之后调用（WM_TIMER 分支）：阶段等待计数推进，到 0
/// 投递下一阶段消息。模态对话框打开期间不消耗等待轮数（UiLocked 同门，DEC-011）
void FileWatchSelftestTick() {
    if (!g_selftestFileWatch || !g_mainWindow) return;
    if (g_fileWatchWaitTicks > 0 && --g_fileWatchWaitTicks == 0) {
        PostMessageW(g_mainWindow, kMsgFileWatchSelftestStage, 0, 0);
    }
}

void WriteFileWatchSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestFileWatchOut);
    if (g_selftestFileWatchOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-filewatch-selftest.txt";
    }
    const std::pair<const char*, bool*> named[] = {
        {"setup: temp file created and opened (snapshot auto-established)",
         &g_stFwSetup},
        {"TC-101 clean doc auto-reloads silently on external modify",
         &g_stFwAutoReload},
        {"TC-107 own save does not trigger any prompt",
         &g_stFwOwnSave},
        {"TC-102 dirty doc shows 3-choice dialog, reload discards edits",
         &g_stFwDirtyReload},
        {"TC-103 keep-modified preserves in-memory content and dirty flag",
         &g_stFwKeepModified},
        {"TC-103 same stat version does not re-prompt on later polls",
         &g_stFwKeepNoRepeat},
        {"TC-103 new disk version re-prompts (decision recorded per stat)",
         &g_stFwKeepReappear},
        {"TC-104 save-as equivalent path: url updated, clean, no prompt left",
         &g_stFwSaveAs},
        {"TC-105 deletion prompts once; save recreates file, no prompt after",
         &g_stFwDeleteOnce},
        {"TC-106 inactive document is not detected (content untouched)",
         &g_stFwInactiveDoc},
        {"TC-108 tab switch polls immediately (before next tick)",
         &g_stFwSwitchImmediate},
        {"TC-108 window activation polls immediately (before next tick)",
         &g_stFwActivateImmediate},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag] : named) {
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    // 诊断明细（自动化失败定位；验证脚本不依赖此文件）
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_fwDetail);
    detail.close();
}

// 阶段机（kMsgFileWatchSelftestStage 逐段推进；每段末置 g_fileWatchWaitTicks，
// 由生产 poll tick 计数到 0 后投递下一段——磁盘改动与断言之间恒有确定轮数的
// 完整生产检测发生）
void RunFileWatchSelftestStage() {
    if (!g_mainWindow) return;
    std::error_code ec;

    if (g_fileWatchStage == 0) {
        g_fileWatchStage = 1;
        // —— 前置：创建 TC-101 临时文件并打开（openPath → 切换标签立即检测 →
        //     快照自动建立；TC-108 切换立即检测路径的顺带覆盖）——
        const auto fileA = g_selftestBaseDir / L"fw-tc101.txt";
        std::filesystem::remove(fileA, ec);
        g_stFwSetup = FwWriteFile(fileA, FwContent("A", 4));
        const auto opened = g_docManager.openPath(fileA);
        g_stFwSetup = g_stFwSetup && opened.has_value() &&
                      g_docManager.activeDocument() == *opened;
        // 对话框采样 + 自动应答挂全程（未期望对话框兜底关闭防悬挂：Enter=
        // 默认按钮，断言经 g_fwDialogCount 判定失败）。模态三选框
        //（g_dialogHost）与非模态删除提示（g_noticeHost，ShowErrorDialog 路径）
        // 同一回调计数/应答——提示框非模态，onOpened 内 PostMessage 后由主循环
        // 消化关闭，检测与阶段计数照常推进
        g_fwAutoKey = VK_RETURN;
        g_fwDialogCount = 0;
        const auto fwAnswer = [] {
            ++g_fwDialogCount;
            if (g_fwAutoKey != 0) {
                HWND h = g_dialogHost.active() ? g_dialogHost.hwnd() : g_noticeHost.hwnd();
                if (h) PostMessageW(h, WM_KEYDOWN, g_fwAutoKey, 0);
            }
        };
        g_dialogHost.onOpened = fwAnswer;
        g_noticeHost.onOpened = fwAnswer;
        g_fwDetail += L"[stage0] setup=" + std::wstring(g_stFwSetup ? L"1" : L"0") +
                      L" docs=" + std::to_wstring(g_docManager.documentCount()) + L"\n";
        g_fileWatchWaitTicks = 2;  // 稳态余量（快照已由 openPath 立即检测建立）
    } else if (g_fileWatchStage == 1) {
        g_fileWatchStage = 2;
        // —— TC-101：外部改写为 B（不同字节数保 stat 版本变化）——
        core::Document* doc = g_docManager.activeDocument();
        bool ok = doc != nullptr && doc->url() == (g_selftestBaseDir / L"fw-tc101.txt");
        if (ok) {
            ok = doc->content() == FwContent("A", 4) && !doc->modified();
            FwWriteFile(doc->url(), FwContent("B", 40));
        }
        g_fwDetail += L"[stage1] tc101 overwrite ok=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        g_fileWatchWaitTicks = 4;  // 4 轮 poll：首轮检测 + 自动重载同步完成
    } else if (g_fileWatchStage == 2) {
        g_fileWatchStage = 3;
        // —— 断言 TC-101：静默自动重载（内容/编辑器/标题/状态栏），无对话框 ——
        core::Document* doc = g_docManager.activeDocument();
        wchar_t title[256] = {};
        GetWindowTextW(g_mainWindow, title, 256);
        bool ok = doc != nullptr && doc->content() == FwContent("B", 40) &&
                  !doc->modified() && EditorTextOf(doc) == FwContent("B", 40) &&
                  g_fwDialogCount == 0 && wcsstr(title, L"*") == nullptr;
        ok = ok && g_statusBar.data().hasDoc &&
             g_statusBar.data().totalChars ==
                 static_cast<long long>(core::utf8CharCount(FwContent("B", 40)));
        g_stFwAutoReload = ok;
        g_fwDetail += L"[stage2] tc101 autoReload=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— TC-107 前置：编辑置脏 → 自己保存（真实 DoSave 路径）——
        if (doc) {
            FwTypeAtEnd(doc, L"用户编辑");
            DoSave();
        }
        g_fileWatchWaitTicks = 4;  // 保存后多轮 poll：基线已刷新（事件 + 显式双保险）
    } else if (g_fileWatchStage == 3) {
        g_fileWatchStage = 4;
        // —— 断言 TC-107：自己保存不触发提示；磁盘已写回内存内容 ——
        core::Document* doc = g_docManager.activeDocument();
        const std::string saved = FwContent("B", 40) + core::wideToUtf8(L"用户编辑");
        bool ok = doc != nullptr && !doc->modified() && g_fwDialogCount == 0 &&
                  doc->content() == saved && ReadFileBytes(doc->url()) == saved;
        g_stFwOwnSave = ok;
        g_fwDetail += L"[stage3] tc107 ownSave=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— 清场 + TC-102 前置：打开新文件 C ——
        if (doc) g_docManager.closeDocument(doc);  // 干净文档直接关（无对话框）
        const auto fileC = g_selftestBaseDir / L"fw-tc102.txt";
        std::filesystem::remove(fileC, ec);
        FwWriteFile(fileC, FwContent("C", 6));
        const auto openedC = g_docManager.openPath(fileC);  // [[nodiscard]]：捕获结果
        if (!openedC.has_value() || *openedC == nullptr) {
            g_fwDetail += L"[stage3] openPath(fileC) failed\n";
        }
        g_fileWatchWaitTicks = 2;
    } else if (g_fileWatchStage == 4) {
        g_fileWatchStage = 5;
        // —— TC-102：编辑置脏 → 外部改写 D → 等三选框出现（Enter=重新加载）——
        core::Document* doc = g_docManager.activeDocument();
        bool ok = doc != nullptr && doc->url() == (g_selftestBaseDir / L"fw-tc102.txt") &&
                  doc->content() == FwContent("C", 6) && !doc->modified();
        if (ok) {
            FwTypeAtEnd(doc, L"用户编辑");
            FwWriteFile(doc->url(), FwContent("D", 44));
        }
        g_fwAutoKey = VK_RETURN;  // 三选框默认按钮 = 重新加载
        g_fwDetail += L"[stage4] tc102 setup ok=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        g_fileWatchWaitTicks = 4;  // 首轮 poll 弹框 + 模态内自动应答 + 重载同步完成
    } else if (g_fileWatchStage == 5) {
        g_fileWatchStage = 6;
        // —— 断言 TC-102：重载丢弃编辑、干净、编辑器同步、对话框恰一次 ——
        core::Document* doc = g_docManager.activeDocument();
        bool ok = doc != nullptr && doc->content() == FwContent("D", 44) &&
                  !doc->modified() && EditorTextOf(doc) == FwContent("D", 44) &&
                  g_fwDialogCount == 1;
        g_stFwDirtyReload = ok;
        g_fwDetail += L"[stage5] tc102 dirtyReload=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— TC-103 前置：再置脏 → 外部改写 E → Esc=保留修改 ——
        if (ok) {
            FwTypeAtEnd(doc, L"再编辑");
            FwWriteFile(doc->url(), FwContent("E", 8));
        }
        g_fwAutoKey = VK_ESCAPE;  // escId=2 = 保留修改
        g_fileWatchWaitTicks = 4;
    } else if (g_fileWatchStage == 6) {
        g_fileWatchStage = 7;
        // —— 断言 TC-103（保留修改）：内存内容/脏保持；对话框第二次出现 ——
        core::Document* doc = g_docManager.activeDocument();
        const std::string kept = FwContent("D", 44) + core::wideToUtf8(L"再编辑");
        bool ok = doc != nullptr && doc->content() == kept && doc->modified() &&
                  g_fwDialogCount == 2;
        g_stFwKeepModified = ok;
        g_fwDetail += L"[stage6] tc103 keep=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— 同 stat 版本多轮 poll：不重复弹（DEC-004 抑制）——
        g_fileWatchWaitTicks = 5;
    } else if (g_fileWatchStage == 7) {
        g_fileWatchStage = 8;
        // —— 断言 TC-103（不重复弹）——
        const bool ok = (g_fwDialogCount == 2);
        g_stFwKeepNoRepeat = ok;
        g_fwDetail += L"[stage7] tc103 noRepeat=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— 文件再变 F（新 stat 版本）→ 三选框再现，Esc=再次保留 ——
        core::Document* doc = g_docManager.activeDocument();
        if (doc) {
            FwWriteFile(doc->url(), FwContent("F", 48));
        }
        g_fwAutoKey = VK_ESCAPE;
        g_fileWatchWaitTicks = 4;
    } else if (g_fileWatchStage == 8) {
        g_fileWatchStage = 9;
        // —— 断言 TC-103（再现）：文件再变重新进入决策（第三次对话框）——
        core::Document* doc = g_docManager.activeDocument();
        const std::string kept = FwContent("D", 44) + core::wideToUtf8(L"再编辑");
        const bool ok = doc != nullptr && g_fwDialogCount == 3 && doc->content() == kept &&
                        doc->modified();
        g_stFwKeepReappear = ok;
        g_fwDetail += L"[stage8] tc103 reappear=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— TC-104（等价路径）：三选框「另存为…」= acknowledge + saveAs +
        //     markSaved（系统文件对话框不可自动化；生产 choice-3 分支组合的
        //     同一组函数，直接注入目标路径，DEC-011）——
        if (doc) {
            const auto fileAs = g_selftestBaseDir / L"fw-tc104-另存为.txt";
            std::filesystem::remove(fileAs, ec);
            g_fileWatch.acknowledge(*doc);
            const core::SaveAsResult sr = g_docManager.saveAs(doc, fileAs);
            if (sr.written) g_editors.markSaved(doc);
        }
        g_fileWatchWaitTicks = 4;  // 新 url 快照（metadata url 变化 + 干净翻转双保险）
    } else if (g_fileWatchStage == 9) {
        g_fileWatchStage = 10;
        // —— 断言 TC-104：url 更新、干净、磁盘内容即内存内容、无提示残留 ——
        core::Document* doc = g_docManager.activeDocument();
        const std::string saved = FwContent("D", 44) + core::wideToUtf8(L"再编辑");
        const auto fileAs = g_selftestBaseDir / L"fw-tc104-另存为.txt";
        bool ok = doc != nullptr && doc->url() == fileAs && !doc->modified() &&
                  doc->content() == saved && ReadFileBytes(fileAs) == saved &&
                  g_fwDialogCount == 3;
        g_stFwSaveAs = ok;
        g_fwDetail += L"[stage9] tc104 saveAs=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— TC-105 前置：置脏 → 删除磁盘文件（删除提示=单按钮框，Enter=确定）——
        if (doc) {
            FwTypeAtEnd(doc, L"删除前编辑");
        }
        g_fwAutoKey = VK_RETURN;
        if (doc) {
            const bool removed = std::filesystem::remove(doc->url(), ec);
            g_fwDetail += L"[stage9] remove=" + std::wstring(removed ? L"1" : L"0") +
                          L" ec=" + std::to_wstring(ec.value()) +
                          L" url=" + doc->url().wstring() +
                          L" snapshots=" + std::to_wstring(static_cast<int>(g_fileWatch.snapshotCount())) +
                          L"\n";
        }
        g_fileWatchWaitTicks = 4;
    } else if (g_fileWatchStage == 10) {
        g_fileWatchStage = 11;
        // —— 断言 TC-105（提示恰一次）：文档仍打开、内容未变、对话框第四次 ——
        core::Document* doc = g_docManager.activeDocument();
        const std::string kept = FwContent("D", 44) + core::wideToUtf8(L"再编辑") +
                                 core::wideToUtf8(L"删除前编辑");
        bool ok = doc != nullptr && g_fwDialogCount == 4 && doc->content() == kept &&
                  doc->modified() && g_docManager.documentCount() == 1;
        g_fwDetail += L"[stage10] tc105 deleteNotice=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        g_fileWatchWaitTicks = 5;  // 多轮 poll：删除态不再重复提示
    } else if (g_fileWatchStage == 11) {
        g_fileWatchStage = 12;
        // —— 断言 TC-105（不重复提示）+ 保存重建（DoSave 真实路径）——
        core::Document* doc = g_docManager.activeDocument();
        bool ok = (g_fwDialogCount == 4);
        g_fwDetail += L"[stage11] tc105 noRepeat=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        if (doc) {
            DoSave();  // 文件重建（LocalStorage 原子写；modified 翻转刷新基线）
        }
        g_fileWatchWaitTicks = 4;  // 保存后多轮 poll：不再提示
    } else if (g_fileWatchStage == 12) {
        g_fileWatchStage = 13;
        // —— 断言 TC-105（保存重建后不再提示）——
        core::Document* doc = g_docManager.activeDocument();
        const std::string saved = FwContent("D", 44) + core::wideToUtf8(L"再编辑") +
                                  core::wideToUtf8(L"删除前编辑");
        bool ok = doc != nullptr && g_fwDialogCount == 4 && !doc->modified() &&
                  std::filesystem::exists(doc->url(), ec) &&
                  ReadFileBytes(doc->url()) == saved;
        g_stFwDeleteOnce = ok;
        g_fwDetail += L"[stage12] tc105 rebuild=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— 清场 + TC-106 前置：两个文件 A1（活动）/B1 ——
        if (doc) g_docManager.closeDocument(doc);
        const auto fileA1 = g_selftestBaseDir / L"fw-tc106-a.txt";
        const auto fileB1 = g_selftestBaseDir / L"fw-tc106-b.txt";
        std::filesystem::remove(fileA1, ec);
        std::filesystem::remove(fileB1, ec);
        FwWriteFile(fileA1, FwContent("A1", 10));
        FwWriteFile(fileB1, FwContent("B1", 12));
        const auto openedA1 = g_docManager.openPath(fileA1);  // [[nodiscard]]：捕获结果
        if (!openedA1.has_value() || *openedA1 == nullptr) {
            g_fwDetail += L"[stage12] openPath(fileA1) failed\n";
        }
        core::Document* docB = g_docManager.openPath(fileB1).value_or(nullptr);
        if (docB) g_docManager.setActiveDocument(g_docManager.documentForPath(fileA1));
        // 非活动文档 B1 外部改写：多轮 poll 只查活动文档 A1（TC-106）
        if (docB) {
            FwWriteFile(docB->url(), FwContent("B2", 52));
        }
        g_fileWatchWaitTicks = 6;
    } else if (g_fileWatchStage == 13) {
        g_fileWatchStage = 14;
        // —— 断言 TC-106：B1 内容未被重载、无任何提示 ——
        const auto fileB1 = g_selftestBaseDir / L"fw-tc106-b.txt";
        core::Document* docB = g_docManager.documentForPath(fileB1);
        core::Document* docA = g_docManager.activeDocument();
        bool ok = docB != nullptr && docA != nullptr &&
                  docB->content() == FwContent("B1", 12) &&
                  g_docManager.activeDocument() == docA && g_fwDialogCount == 4;
        g_stFwInactiveDoc = ok;
        g_fwDetail += L"[stage13] tc106 inactive=" + std::wstring(ok ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— TC-108（切换标签立即检测）：激活 B1 → 同步立即检测 → 干净 →
        //     静默自动重载（断言在切换返回后立即采样，未等 tick）——
        if (docB) {
            g_docManager.setActiveDocument(docB);
            ok = docB->content() == FwContent("B2", 52) && !docB->modified() &&
                 EditorTextOf(docB) == FwContent("B2", 52) && g_fwDialogCount == 4;
        } else {
            ok = false;
        }
        g_stFwSwitchImmediate = ok;
        g_fwDetail += L"[stage13] tc108 switchImmediate=" + std::wstring(ok ? L"1" : L"0") +
                      L" content=" + core::utf8ToWide(docB ? docB->content() : std::string()) +
                      L"\n";
        // —— TC-108（窗口激活）前置：B1 再改一次（新 stat 版本）——
        if (docB) {
            FwWriteFile(docB->url(), FwContent("B3", 56));
        }
        // 模拟窗口失活→激活（SendMessage 直驱 = 真实 WM_ACTIVATE 处理路径；
        // 先发 WA_INACTIVE 置非活动态，保证「非激活→激活」翻转成立）
        SendMessageW(g_mainWindow, WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
        SendMessageW(g_mainWindow, WM_ACTIVATE, MAKEWPARAM(WA_ACTIVE, 0), 0);
        // —— 断言 TC-108（激活立即检测）：同步重载完成（未等 tick）——
        bool okA = docB != nullptr && docB->content() == FwContent("B3", 56) &&
                   !docB->modified() && g_fwDialogCount == 4;
        g_stFwActivateImmediate = okA;
        g_fwDetail += L"[stage13] tc108 activateImmediate=" + std::wstring(okA ? L"1" : L"0") +
                      L" dialogs=" + std::to_wstring(g_fwDialogCount) + L"\n";
        // —— 收尾：清场 + 写结果 + 退出 ——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 均干净：直接关（无对话框）
        }
        g_dialogHost.onOpened = nullptr;
        g_noticeHost.onOpened = nullptr;
        WriteFileWatchSelftestResult();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// 文档列表面板自动化验证（--selftest-doclist=<结果文件>）
//
// 覆盖 TC-001（默认隐藏+菜单开关+编辑区收缩）/ TC-002（条目与文档状态同步）/
// TC-003（点击切换）/ TC-004（分隔条拖拽调宽：提交/Esc 回退/钳制）/ TC-006 部分
//（溢出滚动+滚入可视区）/ TC-008（空面板+欢迎页联动）。会话持久化往返
//（TC-005 UI 侧闭环）由 verify-doclist-selftest.ps1 的双 launch e2e 阶段覆盖
//（非 selftest 模式，走真实会话）。
// 回归覆盖：headless 下给真实主窗及 Scintilla 子窗发送鼠标消息，验证提示待发、
// 取消及旧节拍不会复活；不验证提示窗口实际显示（该分支由独立桌面测试覆盖）。
// ---------------------------------------------------------------------------

// 断言采样集合
bool g_stDlDefaultHidden = false, g_stDlToggleShow = false, g_stDlItems = false;
bool g_stDlClickActivate = false, g_stDlDragWidth = false, g_stDlDragEsc = false;
bool g_stDlDragClamp = false, g_stDlOverflowScroll = false, g_stDlEmptyPanel = false;
bool g_stDlWelcomeSync = false, g_stDlThemeFlip = false;
bool g_stDlPaintPixels = false;  // 真实 WM_PAINT 终态像素（面板绘制隔离接线守卫）
bool g_stDlTipClientCancel = false, g_stDlTipClientNoRevival = false;
bool g_stDlTipNcCancel = false, g_stDlTipNcNoRevival = false;
// 采样助手定义在 CaptureClientPixel 之后（对齐 SampleThemePixels 位置）；阶段机
// 在其之前，故前向声明
bool SampleDocListPanelPixels();
int g_stDocListWidthCb = -1;      // 最近一次 onWidthChanged 参数（生产接线采样）
int g_stDocListWidthCbCount = 0;  // onWidthChanged 触发计数（生产接线采样）
std::wstring g_docListDetail;     // 各阶段采样明细（失败定位；写 <结果文件>.detail.txt）

bool DocListSelftestTooltipCleared() {
    return g_docList.hoverIndexForTest() == -1 && !g_docList.tooltipPendingForTest() &&
           !g_docList.tooltipVisibleForTest();
}

bool ProbeDocListSelftestTooltipCancel(UINT editorMessage) {
    const HWND sci = g_editors.activeWindow();
    const auto geo = g_docList.geometryForTest();
    RECT row{}, editorRect{};
    if (!g_headless || IsWindowVisible(g_mainWindow) || !sci ||
        GetParent(sci) != g_mainWindow || !GetWindowRect(sci, &editorRect) ||
        geo.items.empty() || !IntersectRect(&row, &geo.items.front(), &geo.listArea)) {
        g_docListDetail += L"[tooltip] hidden main window, editor or visible row unavailable\n";
        return false;
    }
    const bool nc = editorMessage == WM_NCMOUSEMOVE;
    SendMessageW(g_mainWindow, WM_MOUSEMOVE, 0,
                 MAKELPARAM((row.left + row.right) / 2, (row.top + row.bottom) / 2));
    const bool pending = g_docList.hoverIndexForTest() == 0 &&
                         g_docList.tooltipPendingForTest() && !g_docList.tooltipVisibleForTest();
    // 不给主窗送 WM_MOUSELEAVE：只让真实 Scintilla 子窗收到指定的 move。
    SendMessageW(sci, editorMessage, nc ? HTVSCROLL : 0,
                 nc ? MAKELPARAM(editorRect.right - 1, (editorRect.top + editorRect.bottom) / 2)
                    : MAKELPARAM(8, 8));
    const bool cleared = DocListSelftestTooltipCleared();
    g_docListDetail += (nc ? L"[tooltip NC]" : L"[tooltip client]");
    g_docListDetail += L" pending=" + std::to_wstring(pending) +
                       L" cancelled=" + std::to_wstring(cleared) + L"\n";
    return pending && cleared;
}

bool ProbeDocListSelftestTooltipNoRevival(const wchar_t* route) {
    const bool remainedCleared = DocListSelftestTooltipCleared();
    // 即使已停表，旧 id 8 的 WM_TIMER 仍可能在队列里；经过正常主窗路由验证。
    SendMessageW(g_mainWindow, WM_TIMER, ui::kDocListTooltipTimerId, 0);
    const bool staleIgnored = DocListSelftestTooltipCleared();
    g_docListDetail += std::wstring(L"[tooltip ") + route + L"] afterDelayCleared=" +
                       std::to_wstring(remainedCleared) + L" afterStaleTimerCleared=" +
                       std::to_wstring(staleIgnored) + L"\n";
    return remainedCleared && staleIgnored;
}

void CALLBACK AdvanceDocListSelftestAfterHoverDelay(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    PostMessageW(hwnd, kMsgDocListSelftestStage, 0, 0);
}

bool ScheduleDocListSelftestAfterHoverDelay() {
    // 自测专用 callback timer，不占生产的 1–9 号，也不阻塞正在泵消息的 UI 线程。
    constexpr UINT_PTR kProbeTimerId = 0xD1157;
    if (SetTimer(g_mainWindow, kProbeTimerId, ui::doclist_metrics::TooltipDelayMs + 50,
                 AdvanceDocListSelftestAfterHoverDelay)) {
        return true;
    }
    g_docListDetail += L"[tooltip] probe timer could not be started\n";
    return false;
}

// 辅助：编辑器实例在主窗口客户区中的左界（布局收缩断言采样）
int EditorClientLeft(HWND sci, HWND main) {
    if (!sci) return -1;
    RECT r{};
    if (!GetWindowRect(sci, &r)) return -1;
    POINT pt{r.left, r.top};
    if (!ScreenToClient(main, &pt)) return -1;
    return pt.x;
}

void WriteDocListSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestDocListOut);
    if (g_selftestDocListOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-doclist-selftest.txt";
    }
    const struct {
        const char* name;
        const bool* passed;
        bool headlessOnly = false;
    } named[] = {
        {"TC-001 default hidden on fresh start (no panel, menu unchecked)",
         &g_stDlDefaultHidden},
        {"TC-001 toggle via command shows panel, editor area shrinks right of panel",
         &g_stDlToggleShow},
        {"TC-002 items sync with manager (count/active/modified mark/hasPath+path)",
         &g_stDlItems},
        {"TC-003 synthetic click on item switches active document (list+tab+title)",
         &g_stDlClickActivate},
        {"TC-004 splitter drag resizes width live, commit fires final callback",
         &g_stDlDragWidth},
        {"TC-004 escape during drag cancels back to original width (callback fired)",
         &g_stDlDragEsc},
        {"TC-004 drag clamps to [MinWidth, contentWidth/3] logical bounds",
         &g_stDlDragClamp},
        {"TC-006 overflow wheel scroll + programmatic activate scrolls into view",
         &g_stDlOverflowScroll},
        {"TC-008 close-all keeps empty panel visible (no items, no scrollbar)",
         &g_stDlEmptyPanel},
        {"TC-008 welcome content shifts right of visible panel, returns on new doc",
         &g_stDlWelcomeSync},
        {"TC-009 theme flip repaints panel without crash, visibility unchanged",
         &g_stDlThemeFlip},
        {"flicker-fix: real WM_PAINT end-state pixels (active row / panel bg / "
         "right separator) after panel paint isolation",
         &g_stDlPaintPixels},
        {"tooltip: main hover pending, Scintilla WM_MOUSEMOVE cancels",
         &g_stDlTipClientCancel, true},
        {"tooltip: client cancellation survives full delay and stale WM_TIMER",
         &g_stDlTipClientNoRevival, true},
        {"tooltip: main hover pending, Scintilla WM_NCMOUSEMOVE cancels",
         &g_stDlTipNcCancel, true},
        {"tooltip: NC cancellation survives full delay and stale WM_TIMER",
         &g_stDlTipNcNoRevival, true},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag, headlessOnly] : named) {
        if (headlessOnly && !g_headless) {
            f << "scenario=" << name << ": SKIP (requires --headless)\n";
            continue;
        }
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_docListDetail);
    detail.close();
}

// 阶段机（kMsgDocListSelftestStage 逐段推进；每段末 PostMessage 下一段）
void RunDocListSelftestStage() {
    if (!g_mainWindow || !g_selftestDocList || g_docListStage >= 9) return;
    std::error_code ec;
    const UINT dpi = ui::WindowDpi(g_mainWindow);

    if (g_docListStage == 0) {
        g_docListStage = 1;
        // —— TC-001：默认隐藏 + 命令翻转 + 编辑区收缩 ——
        RouteCommand(ui::Command::NewDocument);  // 建一个文档（编辑器实例可采样）
        const int sciLeftBefore = EditorClientLeft(g_editors.activeWindow(), g_mainWindow);
        g_stDlDefaultHidden = !g_docList.visible() && !g_menuState.docListVisible &&
                              g_docList.panelRect().right <= g_docList.panelRect().left;
        // 命令路径翻转（与菜单「视图▸文档列表」同一 RouteCommand）
        RouteCommand(ui::Command::ToggleDocList);
        const RECT panel = g_docList.panelRect();
        const RECT content = g_docList.contentRect();
        const int sciLeftAfter = EditorClientLeft(g_editors.activeWindow(), g_mainWindow);
        g_stDlToggleShow = g_docList.visible() && g_menuState.docListVisible &&
                           panel.right > panel.left && panel.left == content.left &&
                           panel.top == content.top && panel.bottom == content.bottom &&
                           sciLeftBefore >= 0 && sciLeftAfter == panel.right;
        g_docListDetail += L"[stage0] hidden=" + std::wstring(g_stDlDefaultHidden ? L"1" : L"0") +
                           L" show=" + std::wstring(g_stDlToggleShow ? L"1" : L"0") +
                           L" sciLeft " + std::to_wstring(sciLeftBefore) + L"->" +
                           std::to_wstring(sciLeftAfter) + L" panelRight=" +
                           std::to_wstring(panel.right) + L"\n";
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 1) {
        g_docListStage = 2;
        // —— TC-002：条目与文档状态同步（2 磁盘文件 + 1 未命名置脏）——
        const auto fileA = g_selftestBaseDir / L"dl-a.txt";
        const auto fileB = g_selftestBaseDir / L"dl-b.txt";
        std::filesystem::remove(fileA, ec);
        std::filesystem::remove(fileB, ec);
        const bool wrote = FwWriteFile(fileA, "doclist A\n") && FwWriteFile(fileB, "doclist B\n");
        const auto openedA = g_docManager.openPath(fileA);
        const auto openedB = g_docManager.openPath(fileB);
        bool ok = wrote && openedA.has_value() && openedB.has_value();
        const auto docs = g_docManager.documents();
        ok = ok && docs.size() == 3 && g_docList.count() == 3 &&
             g_docList.activeIndex() == 2;  // 末开激活
        if (ok) {
            // 未命名（0）：激活后键入置脏 + 无路径；磁盘条目（1/2）：hasPath + 完整路径
            g_docManager.setActiveDocument(docs[0]);
            TypeIntoEditor(docs[0], L"改");
            g_docManager.setActiveDocument(docs[1]);
            ok = g_docList.item(0).modified && !g_docList.item(0).hasPath &&
                 g_docList.item(0).displayName == docs[0]->displayName() &&
                 g_docList.item(1).hasPath && g_docList.item(1).path == fileA.wstring() &&
                 g_docList.item(1).displayName == L"dl-a.txt" &&
                 !g_docList.item(1).modified && g_docList.activeIndex() == 1;
        }
        g_stDlItems = ok;
        // 真实 WM_PAINT 终态像素采样（面板绘制隔离接线守卫：WM_PAINT 先把面板
        // 矩形排除出标题栏/Tab/工具栏剪裁、恢复后面板独占绘制——恢复遗漏即红）
        g_stDlPaintPixels = SampleDocListPanelPixels();
        g_docListDetail += L"[stage1] items=" + std::wstring(g_stDlItems ? L"1" : L"0") +
                           L" count=" + std::to_wstring(g_docList.count()) +
                           L" active=" + std::to_wstring(g_docList.activeIndex()) +
                           L" paintPixels=" + std::wstring(g_stDlPaintPixels ? L"1" : L"0") +
                           L"\n";
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 2) {
        g_docListStage = 3;
        // —— TC-003：合成点击条目 → 活动文档切换（列表/Tab/标题联动）——
        const auto docs = g_docManager.documents();
        bool ok = docs.size() == 3 && g_docManager.activeDocument() == docs[1];
        if (ok) {
            ui::DocListGeometry geo = g_docList.geometryForTest();
            const RECT& row = geo.items[2];
            const POINT pt{(row.left + row.right) / 2, (row.top + row.bottom) / 2};
            g_stActivatedCb = -1;  // 复用 Tab 激活回调采样（doclist 与 tabs 同处理器）
            g_docList.onLButtonDown(pt);  // 合成点击（对齐 tabs selftest 直驱口径）
            wchar_t title[256] = {};
            GetWindowTextW(g_mainWindow, title, 256);
            ok = g_docManager.activeDocument() == docs[2] &&
                 g_docList.activeIndex() == 2 && g_tabs.activeIndex() == 2 &&
                 g_stActivatedCb == 2 &&
                 wcsstr(title, docs[2]->displayName().c_str()) != nullptr;
        }
        g_stDlClickActivate = ok;
        g_docListDetail += L"[stage2] click=" + std::wstring(g_stDlClickActivate ? L"1" : L"0") +
                           L" active=" + std::to_wstring(g_docList.activeIndex()) + L"\n";
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 3) {
        g_docListStage = 4;
        // —— TC-004：分隔条拖拽（提交/Esc 回退/钳制边界）——
        const auto splitterPt = [&]() {
            const RECT panel = g_docList.panelRect();
            return POINT{panel.right - 2, (panel.top + panel.bottom) / 2};
        };
        // 拖拽提交：+60 逻辑（物理 dx = Scale(60)）
        const int startWidth = g_docList.widthLogical();
        g_stDocListWidthCb = -1;
        g_stDocListWidthCbCount = 0;
        const POINT sp0 = splitterPt();
        g_docList.onLButtonDown(sp0);
        bool committed = g_docList.draggingSplitter();
        g_docList.onMouseMove({sp0.x + ui::Scale(60, dpi), sp0.y});
        const int draggedWidth = g_docList.widthLogical();
        const int sciLeft = EditorClientLeft(g_editors.activeWindow(), g_mainWindow);
        g_docList.onLButtonUp(sp0);  // 松手提交（最终 onWidthChanged）
        committed = committed && g_docList.widthLogical() > startWidth &&
                    g_docList.widthLogical() <= startWidth + 61 &&  // 60 逻辑 + 取整余量
                    draggedWidth == g_docList.widthLogical() &&
                    g_stDocListWidthCbCount >= 1 &&
                    g_stDocListWidthCb == g_docList.widthLogical() &&
                    !g_docList.draggingSplitter() && sciLeft == g_docList.panelRect().right;
        g_stDlDragWidth = committed;

        // Esc 回退：拖 +30 后取消回原宽（回调上抛回退值）
        const int escStart = g_docList.widthLogical();
        g_stDocListWidthCb = -1;
        const POINT sp1 = splitterPt();
        g_docList.onLButtonDown(sp1);
        g_docList.onMouseMove({sp1.x + ui::Scale(30, dpi), sp1.y});
        const bool escMoved = g_docList.widthLogical() != escStart &&
                              g_docList.draggingSplitter();
        const bool escConsumed = g_docList.onKeyDown(VK_ESCAPE);  // 拖拽中消费
        g_stDlDragEsc = escMoved && escConsumed && !g_docList.draggingSplitter() &&
                        g_docList.widthLogical() == escStart &&
                        g_stDocListWidthCb == escStart;

        // 钳制边界：极左 → MinWidth；极右 → 内容区宽/3 上界（layout 记录）
        const int maxLogical = g_docList.maxWidthLogicalForTest();
        const POINT sp2 = splitterPt();
        g_docList.onLButtonDown(sp2);
        g_docList.onMouseMove({sp2.x - ui::Scale(2000, dpi), sp2.y});
        const int clampedMin = g_docList.widthLogical();
        g_docList.onMouseMove({sp2.x + ui::Scale(5000, dpi), sp2.y});
        const int clampedMax = g_docList.widthLogical();
        g_docList.onLButtonUp(sp2);
        g_stDlDragClamp = clampedMin == ui::doclist_metrics::MinWidth &&
                          clampedMax <= std::max(ui::doclist_metrics::MinWidth, maxLogical) &&
                          clampedMax >= clampedMin && !g_docList.draggingSplitter();
        // 收口后回标称宽（后续阶段几何稳定）；程序化设宽不经回调，主动重布局
        //（编辑区/欢迎页随面板右界同步——与 RestoreAtStartup 同款收口）
        g_docList.setWidthLogical(ui::doclist_metrics::DefaultWidth);
        UpdateContentLayout(g_mainWindow);
        g_docListDetail += L"[stage3] commit=" + std::wstring(g_stDlDragWidth ? L"1" : L"0") +
                           L" esc=" + std::wstring(g_stDlDragEsc ? L"1" : L"0") +
                           L" clamp=" + std::wstring(g_stDlDragClamp ? L"1" : L"0") +
                           L" min=" + std::to_wstring(clampedMin) +
                           L" max=" + std::to_wstring(clampedMax) +
                           L" upper=" + std::to_wstring(maxLogical) + L"\n";
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 4) {
        g_docListStage = 5;
        // —— TC-006：多文档溢出滚动（setItems 直驱造数据；恢复真实数据在后段）——
        std::vector<ui::DocListItem> many;
        many.reserve(40);
        for (int i = 0; i < 40; ++i) {
            many.push_back({L"条目-" + std::to_wstring(i), false, false, L""});
        }
        g_docList.setItems(std::move(many));
        ui::DocListGeometry geo = g_docList.geometryForTest();
        bool ok = geo.overflow && g_docList.scrollOffsetForTest() == 0;
        // 滚轮向下（负 delta = 内容向下滚出 = 偏移增大）；钳制上界
        g_docList.onMouseWheel(-WHEEL_DELTA);
        const int scrolled = g_docList.scrollOffsetForTest();
        // 程序化激活末条目 → 滚入可视区（完整可见）
        g_docList.setActiveIndex(39);
        geo = g_docList.geometryForTest();
        const RECT& last = geo.items[39];
        ok = ok && scrolled > 0 && scrolled <= geo.maxScroll &&
             g_docList.scrollOffsetForTest() >= scrolled &&
             last.top >= geo.panel.top && last.bottom <= geo.panel.bottom;
        // 滚轮向上回顶（步长 3 行的整数倍钳制回 0）
        g_docList.onMouseWheel(WHEEL_DELTA * 100);
        ok = ok && g_docList.scrollOffsetForTest() == 0;
        g_stDlOverflowScroll = ok;
        g_docListDetail += L"[stage4] overflow=" + std::wstring(g_stDlOverflowScroll ? L"1" : L"0") +
                           L" scrolled=" + std::to_wstring(scrolled) +
                           L" max=" + std::to_wstring(geo.maxScroll) + L"\n";
        // 恢复真实数据（与文档管理器重新对齐）
        RefreshDocListFromManager();
        const int idx = IndexOfDocument(g_docManager.activeDocument());
        if (idx >= 0) g_docList.setActiveIndex(idx);
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 5) {
        g_docListStage = 6;
        // —— TC-008：关闭全部 → 空面板照常显示 + 欢迎页内容右移居中 ——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 直调 manager（置脏条目也直接关）
        }
        ui::DocListGeometry geo = g_docList.geometryForTest();
        // 空面板：无条目、无滚动条、面板本体照常（Notepad++ 常驻语义）
        g_stDlEmptyPanel = g_docList.visible() && g_docList.count() == 0 && !geo.overflow &&
                           geo.items.empty() && g_docList.panelRect().right >
                                                   g_docList.panelRect().left;
        // 欢迎页联动：面板可见时欢迎内容在面板右侧（buttonRect 左界 ≥ 面板右界；
        // 绘制门在 WM_PAINT 的 g_tabs.count()==0 条件，几何本身可随时采样）
        const RECT btn = g_welcome.buttonRect();
        const RECT panel = g_docList.panelRect();
        const bool welcomeShifted = g_tabs.count() == 0 && btn.right > btn.left &&
                                    btn.left >= panel.right - 1;
        // 新建文档：面板出现条目、Tab 条非空（欢迎页绘制门关闭、编辑区接管）
        RouteCommand(ui::Command::NewDocument);
        g_stDlWelcomeSync = welcomeShifted && g_tabs.count() == 1 &&
                            g_docList.count() == 1 && g_docList.activeIndex() == 0;
        g_docListDetail += L"[stage5] empty=" + std::wstring(g_stDlEmptyPanel ? L"1" : L"0") +
                           L" welcomeSync=" + std::wstring(g_stDlWelcomeSync ? L"1" : L"0") +
                           L" btnLeft=" + std::to_wstring(btn.left) +
                           L" panelRight=" + std::to_wstring(panel.right) + L"\n";
        PostMessageW(g_mainWindow, kMsgDocListSelftestStage, 0, 0);
    } else if (g_docListStage == 6) {
        g_docListStage = 7;
        // —— TC-009：主题翻转重绘不崩溃（真实命令路径；含空面板/有条目两形态）——
        const bool visibleBefore = g_docList.visible();
        const bool countBefore = g_docList.count() == 1;
        RouteCommand(ui::Command::ToggleDarkTheme);
        UpdateWindow(g_mainWindow);  // 同步重绘（自测模式窗口离屏可见，WM_PAINT 走通）
        RouteCommand(ui::Command::ToggleDarkTheme);
        UpdateWindow(g_mainWindow);
        g_stDlThemeFlip = IsWindow(g_mainWindow) != FALSE &&
                          g_docList.visible() == visibleBefore &&
                          (g_docList.count() == 1) == countBefore;
        g_docListDetail += L"[stage6] themeFlip=" + std::wstring(g_stDlThemeFlip ? L"1" : L"0") +
                           L"\n";
        if (g_headless) {
            // 上面的像素用例需要离屏绘制；提示接线回归则连 HWND 都隐藏，
            // 防止 tooltip 控件自行调整位置后出现在输入桌面。
            SetWindowPos(g_mainWindow, nullptr, 0, 0, 0, 0,
                         SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE);
            g_stDlTipClientCancel = ProbeDocListSelftestTooltipCancel(WM_MOUSEMOVE);
            if (ScheduleDocListSelftestAfterHoverDelay()) return;
        }
    } else if (g_docListStage == 7 && g_headless) {
        g_docListStage = 8;
        g_stDlTipClientNoRevival = ProbeDocListSelftestTooltipNoRevival(L"client") &&
                                  g_stDlTipClientCancel;
        g_stDlTipNcCancel = ProbeDocListSelftestTooltipCancel(WM_NCMOUSEMOVE);
        if (ScheduleDocListSelftestAfterHoverDelay()) return;
    } else if (g_docListStage == 8 && g_headless) {
        g_stDlTipNcNoRevival = ProbeDocListSelftestTooltipNoRevival(L"NC") && g_stDlTipNcCancel;
    }
    if (g_docListStage >= 7) {
        g_docListStage = 9;
        // —— 收尾：写结果 + 退出 ——
        WriteDocListSelftestResult();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// M3-B 查找替换 + 多光标自动化验证（--selftest-search[=<结果文件>]）
//
// 驱动方式（A7：保留阶段机 + 嵌套泵）：查找对话框非模态后，阶段 0 经
// RouteCommand(FindDialog) 打开即返回，随后 PumpUntil(!active) 泵消息到对话框
// 关闭——投递给主窗口的 kMsgSearchSelftestStage 阶段消息（1..6）在泵内推进；
// 对话框内控件用同步 SendMessage 驱动（EDIT WM_CHAR/WM_KEYDOWN、按钮/复选
// WM_LBUTTONDOWN/UP 命中几何）。阶段 7+ 在对话框关闭态由主循环推进；阶段
// 12+ 为非模态新场景（TC-M10..M14、M22、M24、M15）；阶段 19..24 为选区同文
// 高亮场景（TC-S04..S10，需求-选区相同文本高亮；采样前泵一拍让 SCN_UPDATEUI
// 的 selChanged → SelectionHighlighter::refresh 走完）；阶段 25..28 为 A6b/A4b/
// A3c 场景（TC-M27/M28/M30/M31）。
// ---------------------------------------------------------------------------

bool g_stSchPrefill = false, g_stSchCount = false, g_stSchEnterWrap = false;
bool g_stSchPrevBtn = false, g_stSchToggles = false, g_stSchInvalidRe = false;
bool g_stSchReplaceCur = false, g_stSchReplaceAll = false, g_stSchUndoOnce = false;
bool g_stSchCloseKeep = false, g_stSchF3NoHi = false, g_stSchInvalidate = false;
bool g_stSchCtrlD = false, g_stSchAllOcc = false, g_stSchAddLine = false;
bool g_stSchImeDist = false, g_stSchUndoOnceMc = false, g_stSchPasteDist = false;
bool g_stSchPasteFull = false, g_stSchCopyJoin = false, g_stSchLineEnds = false;
bool g_stSchKbColumn = false;
// —— 弹窗非模态化（阶段 0 + 阶段 12+）——
bool g_stSchNonModal = false;       // 阶段 0：宿主可用/owner=主窗口/同类窗口 1/关闭不改位置与选区
bool g_stSchLiveEdit = false;      // TC-M10：打开期间编辑器键入 → 计数/状态行实时变化
bool g_stSchRefocus = false;       // TC-M11：重复 Ctrl+F/H → 1 窗口、A3 更新查找串、A3b 不覆盖、焦点归位
bool g_stSchEditorF3 = false;      // TC-M12：编辑器焦点 F3 跳转并刷新状态行
bool g_stSchTabSwitch = false;     // TC-M13：切换标签 → 计数重算 + 新编辑器高亮
bool g_stSchMultiConv = false;     // TC-M14：多选区 + 对话框 Enter → 收敛单选区、状态栏光标数
bool g_stSchNoDocs = false;        // TC-M22：关闭全部文档 → 仍打开/无匹配/操作安全/Esc 焦点回主窗
bool g_stSchKeyOwner = false;      // TC-M24：键盘归属（对话框内 F3/Ctrl+N；编辑器 F3/Ctrl+F A3b）
bool g_stSchCloseWhileOpen = false;  // TC-M15：重新打开查找后 WM_CLOSE 正常退出（退出由脚本判定）
RECT g_schDlgRectAtOpen{};         // 阶段 0 打开时对话框矩形（关闭前比对：位置不变）
RECT g_schDlgRectBeforeClose{};    // 阶段 6 关闭前对话框矩形
int g_schSelStartBeforeClose = -1; // 阶段 6 关闭前编辑器选区（关闭后比对：不变）
int g_schSelEndBeforeClose = -1;
// 列选鼠标按下/拖拽（修复 1+3：剥 MK_SHIFT 转发 + 矩形虚拟列；DEC-007 后
// Alt 一律物理键状态，注入形态与真实系统输入重合）
bool g_stSchNativeFlags = false, g_stSchMouseRect = false, g_stSchRectVirtual = false;
bool g_stSchKbColEmpty = false;
bool g_stSchMouseTap = false;   // C-3：按下即松开（无拖动）→ 非矩形、无残留
bool g_stSchX1NotAlt = false;   // A-2 锁定：X1 侧键（wParam 0x20）不误触发 Alt+click
// —— 选区同文高亮（需求-选区相同文本高亮；阶段 19..24 = TC-S04..S10）——
bool g_stSelHlWordSub = false;    // TC-S04：整词/子串匹配、取消清高亮
bool g_stSelHlMultiCur = false;   // TC-S05：多光标不高亮、Esc 收缩恢复
bool g_stSelHlSuspend = false;    // TC-S06：查找对话框打开挂起、关闭恢复
bool g_stSelHlEditUndo = false;   // TC-S07：键入/撤销/重做跟随；高亮不动 modified/canUndo
bool g_stSelHlTabSwitch = false;  // TC-S08：两文档切换各自高亮一致
bool g_stSelHlPerf1MB = false;    // TC-S09：1 MB 文档溢出提前终止路径 refresh ≤ 8ms
bool g_stSelHlPerfFull = false;   // TC-S09 扩展（A7）：非溢出全量扫描 + 绘制 ≤ 8ms
bool g_stSelHlPerfPatho = false;  // TC-S09 扩展（A7）：病态输入（单字符游程选末尾 200B）≤ 50ms
bool g_stSelHlPerfCapDraw = false;  // TC-S09 扩展（A8）：~5000 处超绘制上限 2000 → 不绘制（indicator 10 全 0）且 refresh ≤ 8ms
bool g_stSelHlOver4MB = false;    // TC-S10：> 4 MB 文档不高亮（A3 防护）
// —— 累计总审返修（A6b/A4b）——
bool g_stSchKeyOwnerA6b = false;  // TC-M27：复选框/按钮焦点下 Ctrl+F/H/Ctrl+Shift+H 回输入框；对话框内 F3 仅一次
bool g_stSchNoticeShortcuts = false;  // TC-M28：提示显示中 Ctrl+S / F3 / Ctrl+N 照常生效
bool g_stSchFileDialogScope = false;  // TC-M30：SystemFileDialogScope 等价路径（A4b）
bool g_stSchFocusGuard = false;  // TC-M31（A3c）：焦点在查找对话框内 Ctrl+F/H 不覆盖输入；对照焦点在编辑器时 A3 更新

// 测试内容（字节偏移在注释中给出）
const std::string kSearchContent = "foo abc foo\nbar foo\nabc\nfoofoo";
// foo: 0,8,16,24,27（foofoo 内两处不与全字边界重合）；abc: 4,20
const std::string kMcContent = "foo bar foo\nbaz foo\nab foo";
// L0 0-10(\n11) L1 12-18(\n19) L2 20-25(end26)；foo: 0,8,16,23；baz: 12
const std::string kColumnContent = "aaa\nbbbb\ncc\ndddd";
// L0 0-2(\n3) L1 4-7(\n8) L2 9-10(\n11) L3 12-15(end16)

void SearchSelftestClick(HWND dialog, const RECT& r) {
    const POINT c{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    SendMessageW(dialog, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(c.x, c.y));
    SendMessageW(dialog, WM_LBUTTONUP, 0, MAKELPARAM(c.x, c.y));
}

// 查找框输入模式（EM_SETSEL 全选 + 逐字符 WM_CHAR——EN_CHANGE 可靠触发）
void SearchSelftestTypePattern(HWND edit, const wchar_t* text) {
    SendMessageW(edit, EM_SETSEL, 0, -1);
    for (const wchar_t* p = text; *p; ++p) {
        SendMessageW(edit, WM_CHAR, *p, 0);
    }
}

bool SearchSelftestClipboardText(HWND, std::wstring* out) {
    *out = core::utf8ToWide(g_testClipboard);
    return true;
}

bool SearchSelftestSetClipboard(HWND, const std::string& utf8) {
    g_testClipboard = utf8;
    return true;
}

void WriteSearchSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestSearchOut);
    if (g_selftestSearchOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-search-selftest.txt";
    }
    const std::pair<const char*, bool*> named[] = {
        {"dialog open prefills selection text and selects all", &g_stSchPrefill},
        {"live recompute: count + indicator sampling (fill/clear)", &g_stSchCount},
        {"enter advances with wrap-around (5 matches cycle)", &g_stSchEnterWrap},
        {"previous button steps backward", &g_stSchPrevBtn},
        {"three toggles change counts (case/word/regex semantics)", &g_stSchToggles},
        {"invalid regex shows error, no crash", &g_stSchInvalidRe},
        {"replace current: single edit, index advances to next", &g_stSchReplaceCur},
        {"replace all: N edits in one undo group", &g_stSchReplaceAll},
        {"undo once reverts whole replace-all batch", &g_stSchUndoOnce},
        {"close keeps match state (DEC-009) and clears highlights", &g_stSchCloseKeep},
        {"closed-state F3 jumps without restoring highlights", &g_stSchF3NoHi},
        {"content change after close recomputes cached matches", &g_stSchInvalidate},
        {"ctrl+D selects word then appends next occurrence", &g_stSchCtrlD},
        {"ctrl+shift+L selects all occurrences, esc collapses to last", &g_stSchAllOcc},
        {"ctrl+alt+up adds cursor at same char column", &g_stSchAddLine},
        {"IME commit path (WM_CHAR) distributes to all carets", &g_stSchImeDist},
        {"multi-caret edit is single undo step", &g_stSchUndoOnceMc},
        {"paste distributes when lines match carets", &g_stSchPasteDist},
        {"paste inserts full text when lines mismatch", &g_stSchPasteFull},
        {"copy joins selections by line with empty for cursors", &g_stSchCopyJoin},
        {"shift+alt+I puts cursors at line ends", &g_stSchLineEnds},
        {"keyboard column select: rect extend + no-cross-line step", &g_stSchKbColumn},
        {"mouse-down forward flags strip MK_SHIFT (alt-only, pure fn)", &g_stSchNativeFlags},
        {"alt+shift mouse down starts empty rect at press point", &g_stSchMouseRect},
        {"rect drag keeps virtual col on empty line + typing pads", &g_stSchRectVirtual},
        {"keyboard column select keeps virtual col on empty line", &g_stSchKbColEmpty},
        {"mouse down+up without drag leaves single caret at press point (C-3)", &g_stSchMouseTap},
        {"X1 button (MK_XBUTTON1) click not misread as alt+click (DEC-007/A-2)", &g_stSchX1NotAlt},
        {"non-modal open: owner stays enabled, owned popup, single window class; close keeps caret and position",
         &g_stSchNonModal},
        {"TC-M10 typing in editor while dialog open recomputes count and status live",
         &g_stSchLiveEdit},
        {"TC-M11 repeat ctrl+f/ctrl+h: one window, selection becomes pattern (A3), current match kept (A3b: selection on non-first match + case-different pattern, editor focus), focus in field",
         &g_stSchRefocus},
        {"TC-M12 editor-focused F3 still jumps and refreshes status line",
         &g_stSchEditorF3},
        {"TC-M13 tab switch recomputes count and repaints highlights on new editor",
         &g_stSchTabSwitch},
        {"TC-M14 multi-cursor then dialog enter converges to one selection, statusbar cursor count updated",
         &g_stSchMultiConv},
        {"TC-M22 close all docs keeps dialog open with no-match status, edits safe, esc returns focus to main",
         &g_stSchNoDocs},
        {"TC-M24 keyboard ownership: f3/ctrl+n inside dialog not routed to main; editor f3 jumps, ctrl+f honours A3b (selection on non-first current match keeps typed pattern)",
         &g_stSchKeyOwner},
        {"TC-M15 reopened dialog then WM_CLOSE exits cleanly with results written", &g_stSchCloseWhileOpen},
        {"TC-S04 selection occurrence highlight: whole-word then substring matching, cancel clears",
         &g_stSelHlWordSub},
        {"TC-S05 multi-cursor suppresses occurrence highlight, esc collapse restores",
         &g_stSelHlMultiCur},
        {"TC-S06 search dialog open suspends occurrence highlight, close restores",
         &g_stSelHlSuspend},
        {"TC-S07 typing/undo/redo follows highlight; highlight itself does not touch modified/canUndo",
         &g_stSelHlEditUndo},
        {"TC-S08 two documents keep their own occurrence highlights across tab switches",
         &g_stSelHlTabSwitch},
        {"TC-S09 1MB document overflow early-terminate path: selection refresh within 8ms (timing in detail)",
         &g_stSelHlPerf1MB},
        {"TC-S09 full scan + draw on 1MB document (non-overflow, ~500 matches) within 8ms (A7; ~5000-match draw-cap case asserted separately, A8)",
         &g_stSelHlPerfFull},
        {"TC-S09 draw cap on 1MB document (~5000 matches exceed kMaxDrawOccurrences 2000): not drawn, refresh within 8ms (A8)",
         &g_stSelHlPerfCapDraw},
        {"TC-S09 pathological input (1MB single-char run, select last 200 bytes) within 50ms (A7, timing in detail)",
         &g_stSelHlPerfPatho},
        {"TC-S10 >4MB document selection not highlighted (A3 guard)",
         &g_stSelHlOver4MB},
        {"TC-M27 checkbox/button focus: ctrl+f/ctrl+h/ctrl+shift+h return focus to fields via main loop (A6b); f3 inside dialog jumps once",
         &g_stSchKeyOwnerA6b},
        {"TC-M28 notice showing: ctrl+s / f3 / ctrl+n main shortcuts still work (notice not counted in A6)",
         &g_stSchNoticeShortcuts},
        {"TC-M30 system file dialog scope: uiLocked, sibling popups disabled during, restored after (A4b equivalent path)",
         &g_stSchFileDialogScope},
        {"TC-M31 focus inside search dialog (field, or dialog root after tab to checkbox): repeated ctrl+f/ctrl+h keeps typed pattern (A3c); control case with editor focus updates pattern (A3)",
         &g_stSchFocusGuard},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag] : named) {
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_searchDetail);
    detail.close();
}

void RunSearchSelftestStage() {
    if (!g_mainWindow) return;

    if (g_searchStage == 0) {
        g_searchStage = 1;
        // —— 建文档 + 装内容 ——
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kSearchContent);
        HWND sci = g_editors.windowForTest(doc);
        bool ok = sci != nullptr && EditorTextOf(doc) == kSearchContent;
        if (ok) {
            SendMessageW(sci, SCI_SETSEL, 0, 3);  // 选 "foo"（预填源）
            g_searchDialog.onOpened = [] {
                HWND edit = g_searchDialog.findEditForTest();
                wchar_t buf[64] = {};
                GetWindowTextW(edit, buf, 64);
                DWORD selStart = 0, selEnd = 0;
                SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&selStart),
                             reinterpret_cast<LPARAM>(&selEnd));
                g_stSchPrefill = wcscmp(buf, L"foo") == 0 && selStart == 0 && selEnd == 3 &&
                                 GetFocus() == edit;
                // 实时计算 + indicator 采样（匹配处 1 / 非匹配处 0）
                const HWND s = g_editors.activeWindow();
                g_stSchCount =
                    g_searchCtl.matchCount() == 5 &&
                    g_searchCtl.currentIndex() == 0 &&
                    SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 0) == 1 &&
                    SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 3) == 0 &&
                    g_searchDialog.statusTextForTest() == L"第 1 个 / 共 5 个";
                // 对话框顶部对齐（y≈96 逻辑）+ 水平居中
                RECT wr{}, or_ = {};
                GetWindowRect(g_searchDialog.dialogWindowForTest(), &wr);
                GetWindowRect(g_mainWindow, &or_);
                const UINT dpi = ui::WindowDpi(g_mainWindow);
                auto diff = [](LONG a, LONG b) { return a > b ? a - b : b - a; };
                const bool posOk =
                    diff(wr.top, or_.top + ui::Scale(96, dpi)) <= ui::Scale(4, dpi) &&
                    diff((wr.left + wr.right) / 2,
                         (or_.left + or_.right) / 2) <= ui::Scale(4, dpi);
                g_searchDetail += L"[open] buf=" + std::wstring(buf) +
                                  L" sel=" + std::to_wstring(selStart) + L"," +
                                  std::to_wstring(selEnd) +
                                  L" focusIsEdit=" +
                                  (GetFocus() == edit ? L"1" : L"0") +
                                  L" top=" + std::to_wstring(wr.top) +
                                  L" expTop=" + std::to_wstring(or_.top + ui::Scale(96, dpi)) +
                                  L" cx=" + std::to_wstring((wr.left + wr.right) / 2) +
                                  L" expCx=" + std::to_wstring((or_.left + or_.right) / 2) +
                                  L" posOk=" + (posOk ? L"1" : L"0") + L"\n";
                g_stSchPrefill = g_stSchPrefill && posOk;
                PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
            };
            RouteCommand(ui::Command::FindDialog);  // 非模态：立即返回（阶段 1..6 在下方泵内推进）
            g_searchDialog.onOpened = nullptr;
            // —— 打开态采样（非模态）：宿主可用、owner 为主窗口、同类窗口恰 1 ——
            HWND dlg = g_searchDialog.dialogWindowForTest();
            RECT wr{};
            if (dlg) GetWindowRect(dlg, &wr);
            g_schDlgRectAtOpen = wr;
            g_stSchNonModal = dlg != nullptr && IsWindowEnabled(g_mainWindow) && !UiLocked() &&
                              GetWindow(dlg, GW_OWNER) == g_mainWindow &&
                              CountThreadWindowsOfClass(kSearchDialogWinClass) == 1;
            // —— 泵到对话框关闭：阶段 1..6 经投递的阶段消息在泵内推进（阶段 6 Esc）——
            const bool closed = PumpUntil([] { return !g_searchDialog.active(); });
            if (!IsWindow(g_mainWindow)) return;  // 泵返回 false 的防御
            // —— 关闭后断言（DEC-009 + 位置不变）——
            HWND s = g_editors.activeWindow();
            g_stSchCloseKeep =
                closed && g_searchCtl.matchCount() == 4 &&  // 匹配状态保留（替换后的 4 处）
                SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 8) == 0 &&
                GetFocus() == s;  // 焦点回编辑器
            const auto selOf = [s](int msg) {
                return static_cast<int>(SendMessageW(s, msg, 0, 0));
            };
            g_stSchNonModal = g_stSchNonModal && closed &&
                              EqualRect(&g_schDlgRectAtOpen, &g_schDlgRectBeforeClose) &&
                              selOf(SCI_GETSELECTIONSTART) == g_schSelStartBeforeClose &&
                              selOf(SCI_GETSELECTIONEND) == g_schSelEndBeforeClose;
            g_searchDetail +=
                L"[nonmodal] open=" + std::to_wstring(g_stSchNonModal ? 1 : 0) +
                L" closed=" + std::to_wstring(closed ? 1 : 0) +
                L" rectOpen=(" + std::to_wstring(g_schDlgRectAtOpen.left) + L"," +
                std::to_wstring(g_schDlgRectAtOpen.top) + L") rectBeforeClose=(" +
                std::to_wstring(g_schDlgRectBeforeClose.left) + L"," +
                std::to_wstring(g_schDlgRectBeforeClose.top) + L") sel=" +
                std::to_wstring(selOf(SCI_GETSELECTIONSTART)) + L"," +
                std::to_wstring(selOf(SCI_GETSELECTIONEND)) + L" expected=" +
                std::to_wstring(g_schSelStartBeforeClose) + L"," +
                std::to_wstring(g_schSelEndBeforeClose) + L"\n";
        }
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 1) {
        g_searchStage = 2;
        // （阶段 0 的泵内）Enter 环绕推进（预填选区已在首个匹配上 → 首按即推进）
        HWND edit = g_searchDialog.findEditForTest();
        HWND s = g_editors.activeWindow();
        const int expect[] = {8, 16, 24, 27, 0};  // 5 次按下（含环绕回 0）
        bool ok = true;
        for (int pos : expect) {
            SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
            const int got = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
            g_searchDetail += L"[enter] expect=" + std::to_wstring(pos) + L" got=" +
                              std::to_wstring(got) + L" idx=" +
                              std::to_wstring(g_searchCtl.currentIndex()) + L"\n";
            ok = ok && got == pos;
        }
        g_stSchEnterWrap = ok && g_searchCtl.currentIndex() == 0;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 2) {
        g_searchStage = 3;
        // 「上一个」按钮（鼠标命中几何驱动）
        HWND dlg = g_searchDialog.dialogWindowForTest();
        SearchSelftestClick(dlg, g_searchDialog.buttonRectForTest(
                                     ui::searchdialog_metrics::ButtonFindPrev));
        HWND s = g_editors.activeWindow();
        g_stSchPrevBtn = g_searchCtl.currentIndex() == 4 &&
                         static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 27;
        g_searchDetail += L"[prev] idx=" + std::to_wstring(g_searchCtl.currentIndex()) +
                          L" start=" + std::to_wstring(static_cast<int>(
                                           SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0))) +
                          L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 3) {
        g_searchStage = 4;
        // —— 三开关计数变化 ——
        HWND dlg = g_searchDialog.dialogWindowForTest();
        HWND edit = g_searchDialog.findEditForTest();
        SearchSelftestTypePattern(edit, L"Foo");  // 大小写不敏感默认：5
        bool ok = g_searchCtl.matchCount() == 5;
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckCase));
        ok = ok && g_searchCtl.matchCount() == 0 &&
             g_searchDialog.statusTextForTest() == L"无匹配";  // "Foo" 无精确匹配
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckCase));
        ok = ok && g_searchCtl.matchCount() == 5;
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckWholeWord));
        ok = ok && g_searchCtl.matchCount() == 3;  // foofoo 内两处非全字
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckRegex));
        ok = ok && g_searchCtl.matchCount() == 5;  // 正则模式忽略全字
        g_stSchToggles = ok;
        // —— 无效正则 ——
        SearchSelftestTypePattern(edit, L"[");
        g_stSchInvalidRe = g_searchCtl.matchCount() == 0 &&
                           !g_searchCtl.errorMessage().empty() &&
                           g_searchDialog.statusTextForTest() == g_searchCtl.errorMessage();
        // 恢复：模式 "foo"、全字关、正则关
        SearchSelftestTypePattern(edit, L"foo");
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckRegex));
        ok = g_searchCtl.matchCount() == 3;  // 正则关后全字仍开
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckWholeWord));
        g_stSchToggles = g_stSchToggles && ok && g_searchCtl.matchCount() == 5;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 4) {
        g_searchStage = 5;
        // —— 替换当前（替换后索引指向下一个）——
        HWND dlg = g_searchDialog.dialogWindowForTest();
        // 替换框经 EM_SETSEL + WM_CHAR 录入（EN_CHANGE 可靠触发路径）
        SearchSelftestTypePattern(g_searchDialog.replaceEditForTest(), L"XY");
        SearchSelftestClick(dlg, g_searchDialog.buttonRectForTest(
                                     ui::searchdialog_metrics::ButtonReplace));
        core::Document* doc = g_docManager.activeDocument();
        HWND s = g_editors.activeWindow();
        // [0,3)→"XY"（-1 字节）：余 foo 在 7,15,23,26；caret=2 → 下一个=7（index 0）
        g_stSchReplaceCur =
            doc->content() == "XY abc foo\nbar foo\nabc\nfoofoo" &&
            g_searchCtl.matchCount() == 4 && g_searchCtl.currentIndex() == 0 &&
            static_cast<int>(SendMessageW(s, SCI_GETCURRENTPOS, 0, 0)) == 2 &&
            g_searchDialog.statusTextForTest() == L"第 1 个 / 共 4 个";
        g_searchDetail += L"[replaceCur] content=" + core::utf8ToWide(doc->content()) +
                          L" idx=" + std::to_wstring(g_searchCtl.currentIndex()) +
                          L" status=" + g_searchDialog.statusTextForTest() + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 5) {
        g_searchStage = 6;
        // —— 全部替换单批撤销 ——
        HWND dlg = g_searchDialog.dialogWindowForTest();
        SearchSelftestClick(dlg, g_searchDialog.buttonRectForTest(
                                     ui::searchdialog_metrics::ButtonReplaceAll));
        core::Document* doc = g_docManager.activeDocument();
        HWND s = g_editors.activeWindow();
        bool ok = doc->content() == "XY abc XY\nbar XY\nabc\nXYXY" &&
                  g_searchDialog.statusTextForTest() == L"已替换 4 处";
        // SCI_UNDO 一步回滚全部替换（单批撤销）
        SendMessageW(s, SCI_UNDO, 0, 0);
        g_stSchReplaceAll = ok && g_searchDialog.statusTextForTest() == L"已替换 4 处";
        g_stSchUndoOnce =
            doc->content() == "XY abc foo\nbar foo\nabc\nfoofoo" &&
            g_searchCtl.matchCount() == 4;  // 内容变化自动重算
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 6) {
        g_searchStage = 7;
        // —— Esc 关闭（DEC-009：高亮清、状态留）——
        // 关闭前采样对话框矩形与编辑器选区（阶段 0 泵返回后断言关闭不改位置）
        if (HWND d = g_searchDialog.dialogWindowForTest()) {
            GetWindowRect(d, &g_schDlgRectBeforeClose);
        }
        HWND s6 = g_editors.activeWindow();
        g_schSelStartBeforeClose =
            static_cast<int>(SendMessageW(s6, SCI_GETSELECTIONSTART, 0, 0));
        g_schSelEndBeforeClose =
            static_cast<int>(SendMessageW(s6, SCI_GETSELECTIONEND, 0, 0));
        SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        // 非模态：close 同步销毁窗口；阶段 0 的 PumpUntil(!active) 随即返回
        //（后续断言在阶段 0 的泵返回处）
    } else if (g_searchStage == 7) {
        g_searchStage = 8;
        // —— 关闭态 F3（不恢复高亮）+ 缓存失效 ——
        HWND s = g_editors.activeWindow();
        RouteCommand(ui::Command::FindNext);
        // 撤销后重算保持 currentIndex=-1（replaceAll 后 0 匹配 → -1；undo 重算
        // 不凭空制造当前匹配）→ F3 首跳定位首个匹配（7）
        g_stSchF3NoHi =
            g_searchCtl.currentIndex() == 0 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 7 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0)) == 10 &&
            SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 7) == 0;
        g_searchDetail += L"[f3] idx=" + std::to_wstring(g_searchCtl.currentIndex()) +
                          L" start=" + std::to_wstring(static_cast<int>(
                                           SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0))) +
                          L"\n";
        // 内容破坏一处匹配 → 重算（关闭态缓存失效）
        SendMessageW(s, SCI_SETSEL, 7, 10);
        SendMessageW(s, SCI_CLEAR, 0, 0);  // 删一个 "foo"（余 13,20,23）
        bool ok = g_searchCtl.matchCount() == 3;
        RouteCommand(ui::Command::FindNext);  // F3 仍可用（index 1 → 2 → 20）
        g_stSchInvalidate = ok && g_searchCtl.matchCount() == 3 &&
                            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 20;
        g_searchDetail += L"[invalidate] count=" + std::to_wstring(g_searchCtl.matchCount()) +
                          L" start=" + std::to_wstring(static_cast<int>(
                                           SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0))) +
                          L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 8) {
        g_searchStage = 9;
        // —— 多光标（换内容）——
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kMcContent);
        HWND s = g_editors.activeWindow();
        auto selStart = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        };
        auto selEnd = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        };
        auto selCount = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        };
        // Ctrl+D：选词 → 追加下一个相同词
        SendMessageW(s, SCI_GOTOPOS, 2, 0);  // 光标置于首个 "foo" 中
        g_multiCursor.testKeyDown(s, 'D', true, false, false);
        bool ok = selCount() == 1 && selStart() == 0 && selEnd() == 3;
        g_multiCursor.testKeyDown(s, 'D', true, false, false);
        ok = ok && selCount() == 2 &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNSTART, 1, 0)) == 8;
        g_stSchCtrlD = ok;
        // Esc 收缩末光标（保留其 anchor/caret）
        g_multiCursor.testKeyDown(s, VK_ESCAPE, false, false, false);
        ok = selCount() == 1 && selStart() == 8 && selEnd() == 11;
        // Ctrl+Shift+L：全部相同 → Esc 收缩
        g_multiCursor.testKeyDown(s, 'L', true, true, false);
        ok = ok && selCount() == 4;
        g_stSchAllOcc = selCount() == 4;
        g_multiCursor.testKeyDown(s, VK_ESCAPE, false, false, false);
        ok = ok && selCount() == 1 && selStart() == 23 && selEnd() == 26;
        // Ctrl+Alt+↑：同字符列加光标（L2 col3 → L1 col3 = pos15）
        SendMessageW(s, SCI_SETSEL, 23, 23);
        g_multiCursor.testKeyDown(s, VK_UP, true, false, true);
        g_stSchAddLine = selCount() == 2 &&
                         static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0)) == 15;
        // 状态栏多光标字段（B4：光标 ×N；选区字符数 = 各选区合计）
        SendMessageW(s, SCI_SETSEL, 0, 3);  // 单选区 "foo"（3 字符）
        SendMessageW(s, SCI_ADDSELECTION, 8, 11);  // 第二选区 "foo"（+3 字符）
        RefreshStatusBar();
        g_stSchAddLine = g_stSchAddLine &&
                         g_statusBar.data().cursorCount == 2 &&
                         g_statusBar.data().selectedChars == 6;
        SendMessageW(s, SCI_SETSEL, 23, 23);  // 还原为单光标进入 IME 场景
        g_multiCursor.testKeyDown(s, VK_UP, true, false, true);
        // IME 提交分发路径（WM_CHAR → InsertCharacter 与 GCS_RESULTSTR 同路径）：
        // 两个空光标 {15} {23} 各插入「中」（字符列 3：L1 在 'z' 后、L2 在空格后）
        TypeIntoEditor(doc, L"\x4E2D");
        g_stSchImeDist = doc->content() == "foo bar foo\nbaz中 foo\nab 中foo";
        g_searchDetail += L"[ime-pre] typing=" +
                          std::to_wstring(static_cast<int>(
                              SendMessageW(s, SCI_GETADDITIONALSELECTIONTYPING, 0, 0))) +
                          L" multiSel=" +
                          std::to_wstring(static_cast<int>(
                              SendMessageW(s, SCI_GETMULTIPLESELECTION, 0, 0))) +
                          L" selCount=" + std::to_wstring(selCount()) +
                          L" content=" + core::utf8ToWide(doc->content()) + L"\n";
        // 单批撤销：一步回滚两处编辑（UndoSelectionHistory 还原多选区）
        SendMessageW(s, SCI_UNDO, 0, 0);
        g_stSchUndoOnceMc = doc->content() == kMcContent && selCount() == 2;
        g_searchDetail += L"[ime] content=" + core::utf8ToWide(doc->content()) +
                          L" undid=" + (doc->content() == kMcContent ? L"1" : L"0") +
                          L" selCount=" + std::to_wstring(selCount()) + L"\n";
        (void)ok;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 9) {
        g_searchStage = 10;
        // 注入内存剪贴板（后续 Ctrl+C/V 断言确定性；见 g_testClipboard 注释）
        g_multiCursor.setClipboardAccessForTest(
            [](HWND) { return g_testClipboard; },
            [](HWND, const std::string& s) { g_testClipboard = s; return true; });
        core::Document* doc = g_docManager.activeDocument();
        HWND s = g_editors.activeWindow();
        auto selCount = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        };
        // —— 粘贴分发（行数 == 光标数）——
        SendMessageW(s, SCI_SETSEL, 1, 1);
        const int x = static_cast<int>(
            SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 12));  // 'b' of baz
        const int y = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 12));
        g_multiCursor.testAltClick(s, {x, y});  // 加光标 → 2 个
        bool twoCarets = selCount() == 2;
        const bool setOk = SearchSelftestSetClipboard(s, "X1\nY2");
        std::wstring clipProbe;
        const bool readOk = SearchSelftestClipboardText(s, &clipProbe);
        g_searchDetail += L"[clipprobe] setOk=" + std::to_wstring(setOk ? 1 : 0) +
                          L" readOk=" + std::to_wstring(readOk ? 1 : 0) +
                          L" readback=" + clipProbe + L"\n";
        g_multiCursor.testPaste(s);
        g_stSchPasteDist = twoCarets && selCount() == 2 &&
                           doc->content() == "fX1oo bar foo\nY2baz foo\nab foo";
        g_searchDetail += L"[pasteDist] two=" + std::to_wstring(twoCarets ? 1 : 0) +
                          L" content=" + core::utf8ToWide(doc->content()) + L"\n";
        // —— 粘贴整份（行数 != 光标数）——
        SendMessageW(s, SCI_SETSEL, 0, 0);
        SearchSelftestSetClipboard(s, "A\nB");
        g_multiCursor.testPaste(s);
        g_stSchPasteFull = doc->content() == "A\nBfX1oo bar foo\nY2baz foo\nab foo";
        // —— 多选区复制（排序拼接；空光标贡献空行）——
        SendMessageW(s, SCI_SETSEL, 0, 3);  // 选中前 3 字符 "A\nB"（跨行选区）
        const int px = static_cast<int>(SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 5));
        const int py = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 5));
        g_multiCursor.testAltClick(s, {px, py});  // 加空光标（pos 5）
        std::wstring clip;
        g_multiCursor.testKeyDown(s, 'C', true, false, false);
        SearchSelftestClipboardText(s, &clip);
        g_stSchCopyJoin = clip == L"A\nB\n";  // 选区文本 + 空光标空行
        g_searchDetail += L"[copyJoin] clip=" + core::utf8ToWide(core::wideToUtf8(clip)) +
                          L" (len " + std::to_wstring(clip.size()) + L")\n";
        // —— Shift+Alt+I 行尾光标 ——
        doc->setContent(kMcContent);
        s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 0, 14);  // 跨 L0..L1
        g_multiCursor.testKeyDown(s, 'I', false, true, true);
        g_stSchLineEnds = selCount() == 2 &&
                          static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0)) == 11 &&
                          static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 1, 0)) == 19;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 10) {
        g_searchStage = 11;
        // —— 键盘列选（Ctrl+Alt+Shift+方向）——
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kColumnContent);
        HWND s = g_editors.activeWindow();
        auto selCount = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        };
        SendMessageW(s, SCI_SETSEL, 2, 2);  // L0 col2
        g_multiCursor.testKeyDown(s, VK_DOWN, true, true, true);  // 矩形扩到 L1
        bool ok = selCount() == 2 &&
                  SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) != 0;
        g_multiCursor.testKeyDown(s, VK_DOWN, true, true, true);  // 扩到 L2
        ok = ok && selCount() == 3;
        g_multiCursor.testKeyDown(s, VK_LEFT, true, true, true);  // 活动角 2→1（不跨行）
        ok = ok && selCount() == 3 &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNSTART, 0, 0)) == 1 &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNEND, 0, 0)) == 2;
        g_stSchKbColumn = ok;
        g_searchDetail += L"[kbcol] sels2=" +
                          std::to_wstring(static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0))) +
                          L" rect=" +
                          std::to_wstring(static_cast<int>(SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0))) +
                          L" n0=[" + std::to_wstring(static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNSTART, 0, 0))) +
                          L"," + std::to_wstring(static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNEND, 0, 0))) +
                          L"]\n";
        // Enter：矩形选区先转普通多选区再逐光标换行（不塌缩）。经真实
        // WM_KEYDOWN 路径（子类化 → streamify 放行 → 原生 SCI_NEWLINE）；
        // WM_CHAR '\r' 只会插入字面 CR，不是换行命令
        SendMessageW(s, WM_KEYDOWN, VK_RETURN, 0);
        g_stSchKbColumn = g_stSchKbColumn && selCount() == 3 &&
                          doc->content() == "a\na\nb\nbb\nc\n\ndddd";
        g_searchDetail += L"[kbcol-enter] sels=" + std::to_wstring(selCount()) +
                          L" content=" + core::utf8ToWide(doc->content()) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 11) {
        g_searchStage = 12;
        // —— 列选鼠标按下/拖拽集成（修复 1+3：按下转发剥 MK_SHIFT + 矩形虚拟列）——
        // 纯函数断言（转发 flags 调整；纯函数不读键状态，alt/ctrl 由调用方
        // 传入）。0x20 在真实鼠标消息 wParam 中是 MK_XBUTTON1 侧键（WinUser.h）
        // 而非 Alt——MK_ALT 属 OLE 拖放协议常量（oleidl.h），DEC-007
        constexpr UINT kMkXButton1 = 0x20;
        bool ok =
            editor::NativeMouseDownFlags(kMkXButton1 | MK_SHIFT, true, false) == kMkXButton1 &&
            editor::NativeMouseDownFlags(kMkXButton1 | MK_SHIFT | MK_CONTROL, true, true) ==
                (kMkXButton1 | MK_SHIFT | MK_CONTROL) &&
            editor::NativeMouseDownFlags(MK_SHIFT, false, false) == MK_SHIFT &&
            editor::NativeMouseDownFlags(kMkXButton1, true, false) == kMkXButton1;
        g_stSchNativeFlags = ok;

        core::Document* doc = g_docManager.activeDocument();
        doc->setContent("abcdef\n\nxy");  // L0 "abcdef" [0,6) L1 空行 [7,8) L2 "xy" [8,10)
        HWND s = g_editors.activeWindow();
        auto selCount = [&] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        };
        // 虚拟空间配置（修复 3 的基础）
        ok = ok && static_cast<int>(SendMessageW(s, SCI_GETVIRTUALSPACEOPTIONS, 0, 0)) ==
                        SCVS_RECTANGULARSELECTION;

        // 旧非空选区 [0,3)（caret=3 ≠ 按下点）；按下点取 L0 列 4（旧选区外——
        // 点在已有非空选区内会走原生选区拖放分支，DEC-001 已知权衡路径，不测）
        SendMessageW(s, SCI_SETSEL, 0, 3);
        const int px = static_cast<int>(SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 4));
        const int py = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 4));
        // 本层与 Scintilla 的 Alt 修饰键均从物理键盘状态读取（GetKeyState
        // (VK_MENU)，ScintillaWin.cxx:1142；DEC-007——合成消息 wParam 不携带
        // Alt，0x20 是 MK_XBUTTON1）——置本线程键状态表 Alt down（仅影响本
        // 线程 GetKeyState，不注入系统输入流；防扰约定），测后恢复
        BYTE keyState[256] = {}, savedState[256] = {};
        GetKeyboardState(savedState);
        for (int i = 0; i < 256; ++i) keyState[i] = savedState[i];
        keyState[VK_MENU] |= 0x80;
        SetKeyboardState(keyState);

        // C-3（DEC-007 伴随项）：按下即松开（无拖动）——真实形态 DOWN→UP
        // 立即成对：断言非矩形、无残留（单光标空选区定格于按下点 pos5，不是
        // 旧选区扩展、不是矩形）。按下点取 pos5：与拖拽按下点 pos4 相邻列但
        // 相距一个字宽（> Editor.cxx:4834 multiClick 判定的 3px 容差），合成
        // 注入的微秒级间隔不会被判成双击（真实用户两次按压亦远超该窗口）
        const int qx = static_cast<int>(SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 5));
        const int qy = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 5));
        SendMessageW(s, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(qx, qy));
        SendMessageW(s, WM_LBUTTONUP, 0, MAKELPARAM(qx, qy));
        const bool tapOk =
            SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) == 0 && selCount() == 1 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0)) == 5 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNANCHOR, 0, 0)) == 5;
        g_stSchMouseTap = tapOk;
        g_searchDetail += L"[mousetap] rect=" +
                          std::to_wstring(static_cast<int>(SendMessageW(
                              s, SCI_SELECTIONISRECTANGLE, 0, 0))) +
                          L" sels=" + std::to_wstring(selCount()) +
                          L" caret=" +
                          std::to_wstring(static_cast<int>(
                              SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0))) + L"\n";

        // Alt+Shift 按下（子类化放行路径剥 MK_SHIFT 后转发）：空矩形于按下点，
        // 不拉出旧选区（修复前普通 Shift+click 扩展语义 → 矩形锚落在旧
        // anchor=0）。真实形态 wParam=MK_LBUTTON|MK_SHIFT（无 0x20——真实
        // 消息该位是 MK_XBUTTON1，DEC-007），Alt 经上方物理键状态注入；
        // 按下点 pos4 与 C-3 的 pos5 错开（规避 multiClick 判定，见上）
        SendMessageW(s, SCI_SETSEL, 0, 3);  // C-3 定格单光标后恢复旧选区前提
        SendMessageW(s, WM_LBUTTONDOWN, MK_LBUTTON | MK_SHIFT, MAKELPARAM(px, py));
        const bool downOk =
            SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) != 0 &&
            selCount() == 1 &&
            static_cast<int>(SendMessageW(s, SCI_GETRECTANGULARSELECTIONANCHOR, 0, 0)) == 4 &&
            static_cast<int>(SendMessageW(s, SCI_GETRECTANGULARSELECTIONCARET, 0, 0)) == 4;
        g_stSchMouseRect = downOk;
        g_searchDetail += L"[mousedn] rect=" +
                          std::to_wstring(static_cast<int>(SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0))) +
                          L" sels=" + std::to_wstring(selCount()) +
                          L" anchor=" +
                          std::to_wstring(static_cast<int>(SendMessageW(s, SCI_GETRECTANGULARSELECTIONANCHOR, 0, 0))) +
                          L" caret=" +
                          std::to_wstring(static_cast<int>(SendMessageW(s, SCI_GETRECTANGULARSELECTIONCARET, 0, 0))) +
                          L"\n";

        // 拖到 L2：矩形逐行展开 L0..L2（一次 move 直达——后续 move 会被原生
        // autoScroll 节流吞掉，ButtonMoveWithModifiers 的 ticksToWait=200/tickSize=10）；
        // x 同为列 4：L1 空行 / L2 "xy"（2 字符）均超行宽 → 端点得虚拟列（修复 3）
        const int dx = px;
        const int fy = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 9));
        SendMessageW(s, WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT, MAKELPARAM(dx, fy));
        const int rectVs = static_cast<int>(
            SendMessageW(s, SCI_GETRECTANGULARSELECTIONCARETVIRTUALSPACE, 0, 0));
        const bool dragOk = selCount() == 3 && rectVs > 0;
        g_searchDetail += L"[rectdrag] sels=" + std::to_wstring(selCount()) +
                          L" rectVs=" + std::to_wstring(rectVs) + L"\n";

        // 抬起 → 先原生 ButtonUp（caret 角行虚拟列保留）→ 定格普通多选区
        SendMessageW(s, WM_LBUTTONUP, 0, MAKELPARAM(dx, fy));
        const bool upOk = selCount() == 3 &&
                          SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) == 0;
        int emptyVs = 0, cornerVs = 0;  // 空行（pos7）与 caret 角行（pos10）
        for (int i = 0; i < selCount(); ++i) {
            const int caretPos = static_cast<int>(SendMessageW(
                s, SCI_GETSELECTIONNCARET, static_cast<WPARAM>(i), 0));
            const int vs = static_cast<int>(SendMessageW(
                s, SCI_GETSELECTIONNCARETVIRTUALSPACE, static_cast<WPARAM>(i), 0));
            if (caretPos == 7) emptyVs = vs;
            if (caretPos == 10) cornerVs = vs;
        }
        // 空行与 caret 角行（主选区）虚拟列均保留（DEC-005「松手后终点不回弹」；
        // cornerVs==rectVs：定格只换 selType 不动选区集合）
        g_stSchRectVirtual = ok && dragOk && upOk &&
                             emptyVs > 0 && cornerVs == rectVs;
        g_searchDetail += L"[rectup] sels=" + std::to_wstring(selCount()) +
                          L" emptyVs=" + std::to_wstring(emptyVs) +
                          L" cornerVs=" + std::to_wstring(cornerVs) +
                          L" rectVs=" + std::to_wstring(rectVs) + L"\n";

        // P1（TC-004）：定格后键入自动补列 + 字符（InsertCharacter 的
        // RealizeVirtualSpace；ADDITIONALSELECTIONTYPING 分发所有光标）——
        // L0 光标 pos4 → "abcdZef"；L1 空行光标在缩进位（vs=4）→ Scintilla 经
        // SetLineIndentation 按 useTabs（tabWidth=4，产品默认）补 "\t" 再插 'Z'；
        // L2 光标 pos10 非缩进位（vs=2）→ 补 2 空格再插 'Z'
        SetKeyboardState(savedState);  // 恢复线程键状态（Alt up）
        TypeIntoEditor(doc, L"Z");
        const bool typeOk = doc->content() == "abcdZef\n\tZ\nxy  Z";
        g_stSchRectVirtual = g_stSchRectVirtual && typeOk;
        g_searchDetail += L"[recttype] content=" + core::utf8ToWide(doc->content()) +
                          L" typeOk=" + std::to_wstring(typeOk ? 1 : 0) + L"\n";

        // TC-005：键盘列选（Ctrl+Alt+Shift+↓）在空行/短行上列终点不钳回第 1 列。
        // SCI_LINEDOWNRECTEXTEND 原生路径按 lastXChosen 粘性列定位
        // （Editor.cxx CursorUpOrDown 矩形分支 → PositionUpOrDown），
        // UserVirtualSpace 允许矩形端点落虚拟列。SCI_SETSEL 不刷新
        // lastXChosen，先用常规右移（SCI_CHARRIGHT 每步 SetLastXChosen）把
        // 粘性列同步到 col4——与真实用户移动光标/点选路径等价
        doc->setContent("abcdef\n\nxy");  // L0 [0,6) L1 空 [7,7) L2 "xy" [8,10)
        SendMessageW(s, SCI_SETSEL, 0, 0);
        for (int i = 0; i < 4; ++i) SendMessageW(s, SCI_CHARRIGHT, 0, 0);  // col4
        g_multiCursor.testKeyDown(s, VK_DOWN, true, true, true);  // 矩形扩到空行 L1
        int kbEmptyVs = 0;
        for (int i = 0; i < selCount(); ++i) {
            if (static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET,
                                              static_cast<WPARAM>(i), 0)) == 7) {
                kbEmptyVs = static_cast<int>(SendMessageW(
                    s, SCI_GETSELECTIONNCARETVIRTUALSPACE, static_cast<WPARAM>(i), 0));
            }
        }
        const bool kbDown1 = selCount() == 2 &&
                             SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) != 0 &&
                             kbEmptyVs == 4;  // col4 粘性：空行 0 实字符 → vs=4
        auto dumpRectSels = [&]() {
            for (int i = 0; i < selCount(); ++i) {
                g_searchDetail += L"[kbsel" + std::to_wstring(i) + L"] caret=" +
                                  std::to_wstring(static_cast<int>(SendMessageW(
                                      s, SCI_GETSELECTIONNCARET, static_cast<WPARAM>(i), 0))) +
                                  L"vs" + std::to_wstring(static_cast<int>(SendMessageW(
                                      s, SCI_GETSELECTIONNCARETVIRTUALSPACE,
                                      static_cast<WPARAM>(i), 0))) +
                                  L" anchor=" +
                                  std::to_wstring(static_cast<int>(SendMessageW(
                                      s, SCI_GETSELECTIONNANCHOR, static_cast<WPARAM>(i), 0))) +
                                  L"vs" + std::to_wstring(static_cast<int>(SendMessageW(
                                      s, SCI_GETSELECTIONNANCHORVIRTUALSPACE,
                                      static_cast<WPARAM>(i), 0))) + L"\n";
            }
        };
        dumpRectSels();  // 第 1 次 DOWN 后现场（证据）
        g_multiCursor.testKeyDown(s, VK_DOWN, true, true, true);  // 扩到 L2 "xy"
        int kbShortVs = 0;
        for (int i = 0; i < selCount(); ++i) {
            if (static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET,
                                              static_cast<WPARAM>(i), 0)) == 10) {
                kbShortVs = static_cast<int>(SendMessageW(
                    s, SCI_GETSELECTIONNCARETVIRTUALSPACE, static_cast<WPARAM>(i), 0));
            }
        }
        // 短行 "xy"（2 实字符）：col4 = 2 实 + 2 虚 → vs=2；钳制（修复前
        // SCVS_NONE）时两处 vs 均为 0
        g_stSchKbColEmpty = kbDown1 && selCount() == 3 && kbShortVs == 2;
        dumpRectSels();  // 第 2 次 DOWN 后现场（证据）
        g_searchDetail += L"[kbempty] sels=" + std::to_wstring(selCount()) +
                          L" rect=" +
                          std::to_wstring(static_cast<int>(SendMessageW(
                              s, SCI_SELECTIONISRECTANGLE, 0, 0))) +
                          L" emptyVs=" + std::to_wstring(kbEmptyVs) +
                          L" shortVs=" + std::to_wstring(kbShortVs) + L"\n";

        // —— A-2 锁定（DEC-007）：X1 侧键不误触发 Alt+单击 ——真实 X1+左键
        // 单击 wParam 恒含 MK_XBUTTON1(0x20)（WinUser.h:2735），修复前被当
        // MK_ALT：纯 X1 点击误加光标、X1+Shift 误剥 MK_SHIFT。本线程物理 Alt
        // 已恢复 up（上方 savedState），不消费 → 原生普通/Shift+click 语义
        doc->setContent("abcdef\n\nxy");  // L0 [0,6) L1 空 [7,8) L2 "xy" [8,10)
        SendMessageW(s, SCI_SETSEL, 1, 1);  // 单光标 pos1（≠点击点）
        const int x1x = static_cast<int>(SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 9));
        const int x1y = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 9));
        // 纯 X1+左键点击：不加光标（选区数不变），原生单击移光标到点击点 pos9
        SendMessageW(s, WM_LBUTTONDOWN, MK_LBUTTON | kMkXButton1, MAKELPARAM(x1x, x1y));
        SendMessageW(s, WM_LBUTTONUP, 0, MAKELPARAM(x1x, x1y));
        const bool x1PlainOk = selCount() == 1 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONNCARET, 0, 0)) == 9;
        // X1+左键+Shift：Shift 不被误剥 → 原生 Shift+click 从 pos1 扩展到
        // 点击点 pos5。点击点与上次 X1 点击（pos9，L2 行）错开行（规避
        // Editor.cxx:4834 multiClick 同点判定——同点重按会触发双击词选分支）
        const int x5x = static_cast<int>(SendMessageW(s, SCI_POINTXFROMPOSITION, 0, 5));
        const int x5y = static_cast<int>(SendMessageW(s, SCI_POINTYFROMPOSITION, 0, 5));
        SendMessageW(s, SCI_SETSEL, 1, 1);
        SendMessageW(s, WM_LBUTTONDOWN, MK_LBUTTON | kMkXButton1 | MK_SHIFT,
                     MAKELPARAM(x5x, x5y));
        SendMessageW(s, WM_LBUTTONUP, 0, MAKELPARAM(x5x, x5y));
        g_stSchX1NotAlt = x1PlainOk && selCount() == 1 &&
            SendMessageW(s, SCI_SELECTIONISRECTANGLE, 0, 0) == 0 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 1 &&
            static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0)) == 5;
        g_searchDetail += L"[x1click] plain=" + std::to_wstring(x1PlainOk ? 1 : 0) +
                          L" sels=" + std::to_wstring(selCount()) +
                          L" start=" + std::to_wstring(static_cast<int>(
                              SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0))) +
                          L" end=" + std::to_wstring(static_cast<int>(
                              SendMessageW(s, SCI_GETSELECTIONEND, 0, 0))) + L"\n";
        // 非模态新场景在后续阶段推进（对话框关闭态 → 阶段 12 重新打开）
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 12) {
        g_searchStage = 13;
        // —— TC-M10：非模态打开期间向编辑器注入 WM_CHAR → 计数/状态行实时变化 ——
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent("foo abc foo\nbar\n");
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 0, 0);  // 无选区：打开路径沿用上次查找串
        g_searchCtl.setPattern("foo");      // 2 处（阶段 0 关闭态保留的 pattern 被替换）
        RouteCommand(ui::Command::FindDialog);
        bool ok = g_searchDialog.active() && IsWindowEnabled(g_mainWindow) && !UiLocked() &&
                  g_searchCtl.matchCount() == 2 && CountThreadWindowsOfClass(kSearchDialogWinClass) == 1;
        const int countBefore = g_searchCtl.matchCount();
        const std::wstring statusBefore = g_searchDialog.statusTextForTest();
        TypeIntoEditor(doc, L"foo ");  // 编辑器键入（对话框打开、焦点在对话框）
        ok = ok && doc->content() == "foo foo abc foo\nbar\n" &&
             g_searchCtl.matchCount() == 3 &&
             g_searchDialog.statusTextForTest().find(L"共 3 个") != std::wstring::npos &&
             SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 0) == 1 &&
             SendMessageW(s, SCI_INDICATORVALUEAT, editor::kIndicatorSearchMatch, 3) == 0 &&
             g_searchDialog.active();
        g_stSchLiveEdit = ok;
        g_searchDetail += L"[m10] before=" + std::to_wstring(countBefore) + L"/\"" + statusBefore +
                          L"\" after=" + std::to_wstring(g_searchCtl.matchCount()) + L"/\"" +
                          g_searchDialog.statusTextForTest() + L"\" content=" +
                          core::utf8ToWide(doc->content()) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 13) {
        g_searchStage = 14;
        // —— TC-M11：A3 重复 Ctrl+F / Ctrl+H ——
        // 覆盖点分工：A3 = 本条 (1)（焦点在编辑器、选区非当前匹配 → 更新查找串）；
        // A3b = 本条 (2) 显式非巧合结构：选区停在非首匹配、查找框为字节不同的
        // 同义串、焦点在编辑器 → Ctrl+F 不覆盖（判据是「选区 == 当前匹配」而非
        // 「与首匹配比较」或「字面比较选区文本」，退化实现在此即红）；A3c（焦点
        // 在对话框内不更新）由 TC-M31 覆盖
        HWND s = g_editors.activeWindow();
        HWND edit = g_searchDialog.findEditForTest();
        wchar_t buf[32] = {};
        // (1) A3：内容 "foo foo abc foo\nbar\n"（TC-M10 键入后）："abc" 在 [8,11)
        SendMessageW(s, SCI_SETSEL, 8, 11);  // 选 "abc"（非当前匹配 → A3 更新查找串）
        SetFocus(s);  // A3/A3b 更新判据的前提：焦点不在查找对话框内（A3c 见 TC-M31）
        RouteCommand(ui::Command::FindDialog);
        GetWindowTextW(edit, buf, 32);
        bool ok = CountThreadWindowsOfClass(kSearchDialogWinClass) == 1 &&
                  wcscmp(buf, L"abc") == 0 && GetFocus() == edit &&
                  g_searchCtl.matchCount() == 1 && IsWindowEnabled(g_mainWindow);
        // (2) A3b：输入 "FOO"（同匹配集、字节异于选区文本 "foo"）→ Enter 首跳
        //     定位 [0,3) → Enter 推进到非首匹配 idx 1 [4,7) → 焦点回编辑器 →
        //     Ctrl+H：选区 == 当前匹配 → 不覆盖查找串、焦点回替换框
        SearchSelftestTypePattern(edit, L"FOO");
        SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);  // 首跳定位（idx 0 → [0,3)）
        SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);  // 推进（idx 1 → [4,7)）
        ok = ok && g_searchCtl.currentIndex() == 1 &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 4 &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0)) == 7;
        SetFocus(s);
        RouteCommand(ui::Command::ReplaceDialog);
        GetWindowTextW(edit, buf, 32);
        ok = ok && wcscmp(buf, L"FOO") == 0 &&
             g_searchCtl.params().pattern == "FOO" &&
             GetFocus() == g_searchDialog.replaceEditForTest() &&
             CountThreadWindowsOfClass(kSearchDialogWinClass) == 1;
        g_stSchRefocus = ok;
        g_searchDetail += L"[m11] text=\"" + std::wstring(buf) + L"\" count=" +
                          std::to_wstring(g_searchCtl.matchCount()) + L" focusReplace=" +
                          std::to_wstring(GetFocus() == g_searchDialog.replaceEditForTest() ? 1 : 0) +
                          L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 14) {
        g_searchStage = 15;
        // —— TC-M12：编辑器焦点 F3 跳转并刷新状态行（主循环全局快捷键照常）——
        HWND s = g_editors.activeWindow();
        g_searchCtl.setPattern("foo");  // 3 处；索引归 0
        g_searchDialog.syncPatternInput(L"foo");
        const auto selStart = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        };
        const auto selEnd = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        };
        bool ok = g_searchCtl.matchCount() == 3 &&
                  g_searchDialog.statusTextForTest() == L"第 1 个 / 共 3 个";
        {
            ScopedModifierState noMod(false);  // Ctrl/Shift 抬起（仅本线程键状态）
            SetFocus(s);                       // 焦点回编辑器（非模态：对话框仍打开）
            // 首跳：全新会话选区不在当前匹配 → 定位当前匹配（不推进）
            ok = ok && DispatchKeyLikeMainLoop(s, VK_F3) &&  // 编辑器焦点：被主循环消费
                 g_searchCtl.currentIndex() == 0 && selStart() == 0 && selEnd() == 3 &&
                 g_searchDialog.statusTextForTest() == L"第 1 个 / 共 3 个";
            ok = ok && DispatchKeyLikeMainLoop(s, VK_F3) &&
                 g_searchCtl.currentIndex() == 1 && selStart() == 4 && selEnd() == 7 &&  // 第 2 处 "foo" @4
                 g_searchDialog.statusTextForTest() == L"第 2 个 / 共 3 个";
        }
        g_stSchEditorF3 = ok;
        g_searchDetail += L"[m12] idx=" + std::to_wstring(g_searchCtl.currentIndex()) +
                          L" sel=" + std::to_wstring(selStart()) + L"," +
                          std::to_wstring(selEnd()) + L" status=\"" +
                          g_searchDialog.statusTextForTest() + L"\"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 15) {
        g_searchStage = 16;
        // —— TC-M13：切换标签 → 计数按新文档重算、新编辑器有高亮 ——
        core::Document* doc1 = g_docManager.activeDocument();
        HWND s1 = g_editors.activeWindow();
        g_docManager.newDocument();  // 新建即激活（空文档 → 无匹配）
        core::Document* doc2 = g_docManager.activeDocument();
        HWND s2 = g_editors.activeWindow();
        const auto ind = [](HWND sci, int pos) {
            return static_cast<int>(SendMessageW(sci, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSearchMatch, pos));
        };
        bool ok = g_searchDialog.active() && doc2 != doc1 && s2 != nullptr && s2 != s1 &&
                  IsWindowEnabled(g_mainWindow) && g_searchCtl.matchCount() == 0 &&
                  g_searchDialog.statusTextForTest() == L"无匹配" && ind(s2, 0) == 0;
        doc2->setContent("foo\nfoo\n");  // 新文档内容 → 重算 2 处 + 高亮落在新编辑器
        ok = ok && g_searchCtl.matchCount() == 2 && ind(s2, 0) == 1 && ind(s2, 4) == 1;
        g_docManager.setActiveDocument(doc1);  // 切回：重算 3 处 + 高亮回原编辑器
        ok = ok && g_editors.activeWindow() == s1 && g_searchCtl.matchCount() == 3 &&
             ind(s1, 0) == 1 && g_searchDialog.active();
        g_stSchTabSwitch = ok;
        g_searchDetail += L"[m13] count=" + std::to_wstring(g_searchCtl.matchCount()) +
                          L" indS1=" + std::to_wstring(ind(s1, 0)) + L"\n";
        g_docManager.closeDocument(doc2);  // 干净文档直接关（doc1 仍活动）
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 16) {
        g_searchStage = 17;
        // —— TC-M14：编辑器 Ctrl+D 得 2 选区 → 对话框 Enter → 收敛单选区、状态栏光标数 ——
        HWND s = g_editors.activeWindow();  // doc1："foo foo abc foo\nbar\n"
        const auto selCount = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        };
        SendMessageW(s, SCI_SETSEL, 0, 0);
        g_multiCursor.testKeyDown(s, 'D', true, false, false);  // 选词 "foo"
        g_multiCursor.testKeyDown(s, 'D', true, false, false);  // 追加下一个 → 2 选区
        bool ok = selCount() == 2 && g_searchDialog.active() &&
                  g_statusBar.data().cursorCount == 2;
        // 对话框 Enter（查找框焦点路径）：查找下一个 → 原生 SCI_SETSEL 收敛为单匹配。
        // SCN_UPDATEUI 为 Scintilla 空闲排队通知，状态栏刷新经主循环消化——泵到
        // 状态栏光标数更新为止
        SendMessageW(g_searchDialog.findEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        const int cursorCountBeforePump = g_statusBar.data().cursorCount;
        const bool statusBarUpdated = PumpUntil([] { return g_statusBar.data().cursorCount == 1; }, 2000);
        ok = ok && selCount() == 1 && g_searchDialog.active() && IsWindow(g_mainWindow) &&
             SendMessageW(s, SCI_GETSELECTIONS, 0, 0) == 1 && statusBarUpdated;
        g_searchDetail += L"[m14-prepump] cursorCount=" + std::to_wstring(cursorCountBeforePump) +
                          L" updated=" + std::to_wstring(statusBarUpdated ? 1 : 0) + L"\n";
        g_stSchMultiConv = ok;
        g_searchDetail += L"[m14] sels=" + std::to_wstring(selCount()) + L" cursorCount=" +
                          std::to_wstring(g_statusBar.data().cursorCount) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 17) {
        g_searchStage = 18;
        // —— TC-M22：关闭全部文档 → 对话框仍打开、状态行「无匹配」、操作查找框
        //    不崩溃、Esc 后焦点回主窗口 ——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 直调 manager（非模态：无 UI 关闭路径）
        }
        HWND dlg = g_searchDialog.dialogWindowForTest();
        HWND edit = g_searchDialog.findEditForTest();
        bool ok = g_docManager.documentCount() == 0 && g_editors.activeWindow() == nullptr &&
                  g_searchDialog.active() && dlg != nullptr && IsWindow(dlg) &&
                  IsWindowEnabled(g_mainWindow) && g_searchCtl.matchCount() == 0 &&
                  g_searchDialog.statusTextForTest() == L"无匹配";
        // 操作查找框与控件（无文档：控制器重绑为空，不得崩溃）
        SearchSelftestTypePattern(edit, L"foo");
        SearchSelftestClick(dlg, g_searchDialog.buttonRectForTest(
                                     ui::searchdialog_metrics::ButtonFindNext));
        // 复选点击两次（开 → 关：覆盖控件操作且不改变选项状态，供后续阶段沿用）
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckCase));
        SearchSelftestClick(dlg, g_searchDialog.checkBoxRectForTest(
                                     ui::searchdialog_metrics::CheckCase));
        ok = ok && g_searchDialog.statusTextForTest() == L"无匹配" &&
             g_searchDialog.active() && IsWindow(dlg) && IsWindow(g_mainWindow);
        // Esc 发到查找框 EDIT（真实路径：EDIT 子类化内同步关闭）
        SendMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 0);
        ok = ok && !g_searchDialog.active() && IsWindow(g_mainWindow) &&
             GetFocus() == g_mainWindow &&  // 无编辑器 → 焦点回主窗口
             CountThreadWindowsOfClass(kSearchDialogWinClass) == 0;
        g_stSchNoDocs = ok;
        g_searchDetail += L"[m22] activeAfterClose=" +
                          std::to_wstring(g_searchDialog.active() ? 1 : 0) + L" focusMain=" +
                          std::to_wstring(GetFocus() == g_mainWindow ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 18) {
        g_searchStage = 19;
        // —— TC-M24：键盘归属（A6）——
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent("foo foo foo\n");
        HWND s = g_editors.activeWindow();
        g_searchCtl.setPattern("foo");  // 3 处
        SendMessageW(s, SCI_SETSEL, 0, 0);
        RouteCommand(ui::Command::FindDialog);
        HWND edit = g_searchDialog.findEditForTest();
        wchar_t buf[32] = {};
        const auto selStart = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        };
        const auto selEnd = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        };
        const auto textIs = [&](const wchar_t* expected) {
            wchar_t cur[32] = {};
            GetWindowTextW(edit, cur, 32);
            return wcscmp(cur, expected) == 0;
        };
        const bool ok0 = g_searchDialog.active() && g_searchCtl.matchCount() == 3 &&
                         g_docManager.documentCount() == 1;
        bool a1 = false, a2 = false, b = false, c = false, d = false;
        std::wstring trace;
        {
            ScopedModifierState noMod(false);
            // (a) 焦点在对话框内：F3 → 主循环不处理（A6）→ 对话框自身跳转恰一次
            SetFocus(edit);
            const bool consumed1 = DispatchKeyLikeMainLoop(edit, VK_F3);
            a1 = !consumed1 && g_searchCtl.currentIndex() == 0 && selStart() == 0;  // 首跳 → 首个匹配
            const bool consumed2 = DispatchKeyLikeMainLoop(edit, VK_F3);
            a2 = !consumed2 && g_searchCtl.currentIndex() == 1 && selStart() == 4;  // 推进一步 = 恰一次
            trace += L"(a) c1=" + std::to_wstring(consumed1 ? 1 : 0) + L" idx=" +
                     std::to_wstring(g_searchCtl.currentIndex()) + L" c2=" +
                     std::to_wstring(consumed2 ? 1 : 0) + L"\n";
        }
        {
            ScopedModifierState ctrlDown(true);
            SetFocus(edit);
            // (b) 焦点在对话框内：Ctrl+N → 主循环不处理 → 不建新文档
            const bool consumedN = DispatchKeyLikeMainLoop(edit, 'N');
            b = !consumedN && g_docManager.documentCount() == 1 && g_searchDialog.active();
            trace += L"(b) cN=" + std::to_wstring(consumedN ? 1 : 0) + L" docs=" +
                     std::to_wstring(g_docManager.documentCount()) + L"\n";
        }
        {
            ScopedModifierState noMod(false);
            // (c) 焦点在编辑器：F3 照常由主循环处理（SearchJumpGlobal 跳转）
            SetFocus(s);
            const bool consumed3 = DispatchKeyLikeMainLoop(s, VK_F3);
            c = consumed3 && g_searchCtl.currentIndex() == 2 && selStart() == 8;
            trace += L"(c) c3=" + std::to_wstring(consumed3 ? 1 : 0) + L" idx=" +
                     std::to_wstring(g_searchCtl.currentIndex()) + L" sel=" +
                     std::to_wstring(selStart()) + L"\n";
        }
        {
            // (d) A3b 显式非巧合结构（覆盖点分工：A3 = TC-M11 (1)；A3c = TC-M31）：
            // 焦点在编辑器、选区停在非首匹配、查找框为字节不同的同义串 → Ctrl+F
            // 不覆盖。输入 "FOO"（大小写不敏感 → 匹配集不变、索引复位）→ F3 首跳
            // 定位 [0,3) → 再 F3 推进到非首匹配 idx 1 [4,7) → Ctrl+F：选区 ==
            // 当前匹配 → 不覆盖（判据退化成「与首匹配比较」或字面比较时此处即红）
            SearchSelftestTypePattern(edit, L"FOO");
            const bool typed = textIs(L"FOO");
            ScopedModifierState noMod(false);
            SetFocus(s);
            const bool consumed4 = DispatchKeyLikeMainLoop(s, VK_F3);   // 首跳定位 [0,3)
            const bool consumed4b = DispatchKeyLikeMainLoop(s, VK_F3);  // 推进 idx 1 → [4,7)
            const bool onMatch = selStart() == 4 && selEnd() == 7;
            ScopedModifierState ctrlDown(true);
            const bool consumed5 = DispatchKeyLikeMainLoop(s, 'F');
            d = typed && consumed4 && consumed4b && onMatch && consumed5 &&
                textIs(L"FOO") &&  // 未被覆盖
                GetFocus() == edit && g_searchCtl.params().pattern == "FOO" &&
                CountThreadWindowsOfClass(kSearchDialogWinClass) == 1;
            trace += L"(d) typed=" + std::to_wstring(typed ? 1 : 0) + L" c4=" +
                     std::to_wstring(consumed4 ? 1 : 0) + L" c4b=" +
                     std::to_wstring(consumed4b ? 1 : 0) + L" onMatch=" +
                     std::to_wstring(onMatch ? 1 : 0) + L" c5=" +
                     std::to_wstring(consumed5 ? 1 : 0) + L" pattern=" +
                     core::utf8ToWide(g_searchCtl.params().pattern) + L"\n";
        }
        const bool ok = ok0 && a1 && a2 && b && c && d;
        g_stSchKeyOwner = ok;
        g_searchDetail += L"[m24] ok0=" + std::to_wstring(ok0 ? 1 : 0) + L" a1=" +
                          std::to_wstring(a1 ? 1 : 0) + L" a2=" + std::to_wstring(a2 ? 1 : 0) +
                          L" b=" + std::to_wstring(b ? 1 : 0) + L" c=" +
                          std::to_wstring(c ? 1 : 0) + L" d=" + std::to_wstring(d ? 1 : 0) +
                          L"\n" + trace;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 19) {
        g_searchStage = 20;
        // —— TC-S04：选区同文高亮整词/子串口径（indicator 10）——
        // SCN_UPDATEUI 为空闲/绘制通知：SCI_SETSEL 后泵一拍让 selChanged →
        // SelectionHighlighter::refresh 走完再采样（下同）
        if (g_searchDialog.active()) {
            SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        }
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 直调 manager（收场上场景）
        }
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kSearchContent);
        HWND s = g_editors.activeWindow();
        const auto ind10 = [s](int pos) {
            return static_cast<int>(SendMessageW(s, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        const auto pump = [](DWORD ms = 60) { PumpUntil([] { return false; }, ms); };
        bool ok = s != nullptr;
        // (a) 选中整词 "foo"（0..3）：整词出现 0/8/16 ==1；foofoo 内 24/27、
        //     abc@4 非出现 ==0（不区分大小写全字口径，TC-S01 同源）
        SendMessageW(s, SCI_SETSEL, 0, 3);
        pump();
        ok = ok && ind10(0) == 1 && ind10(8) == 1 && ind10(16) == 1 &&
             ind10(24) == 0 && ind10(27) == 0 && ind10(4) == 0 &&
             g_selectionHighlighter.matchCount() == 3;
        // (b) 选中 "oo"（1..3，部分单词）→ 子串口径：1/9/17/25/28 ==1
        SendMessageW(s, SCI_SETSEL, 1, 3);
        pump();
        ok = ok && ind10(1) == 1 && ind10(9) == 1 && ind10(17) == 1 &&
             ind10(25) == 1 && ind10(28) == 1 &&
             g_selectionHighlighter.matchCount() == 5;
        // (c) 取消选区 → 全 0
        SendMessageW(s, SCI_SETSEL, 0, 0);
        pump();
        ok = ok && ind10(0) == 0 && ind10(1) == 0 && ind10(8) == 0 &&
             ind10(16) == 0 && ind10(28) == 0;
        g_stSelHlWordSub = ok;
        g_searchDetail += L"[s04] word3=" +
                          std::to_wstring(g_selectionHighlighter.matchCount()) +
                          L" ok=" + std::to_wstring(ok ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 20) {
        g_searchStage = 21;
        // —— TC-S05：多光标不高亮、Esc 收缩恢复；TC-S06：查找对话框挂起/恢复 ——
        HWND s = g_editors.activeWindow();  // 上一阶段文档（kSearchContent）
        const auto ind10 = [s](int pos) {
            return static_cast<int>(SendMessageW(s, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        const auto pump = [](DWORD ms = 60) { PumpUntil([] { return false; }, ms); };
        bool ok = s != nullptr;
        // 基线：单光标（无选区）→ Ctrl+D 选词 + 追加下一个 → 2 选区
        SendMessageW(s, SCI_SETSEL, 0, 0);
        pump();
        {
            ScopedModifierState noMod(false);
            g_multiCursor.testKeyDown(s, 'D', true, false, false);  // 选词 "foo" (0,3)
            g_multiCursor.testKeyDown(s, 'D', true, false, false);  // 追加 (8,11)
        }
        pump();
        const int selsAfterD = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        const int i0a = ind10(0), i8a = ind10(8), i16a = ind10(16);
        ok = ok && selsAfterD == 2 && i0a == 0 && i8a == 0 && i16a == 0;  // 多光标不高亮
        // Esc 收缩：保留最末选区 (8,11)——主选区端点不变、集合数 2→1（scintillaedit
        // 的 selChanged 判定含集合数），恢复单选区同文高亮
        {
            ScopedModifierState noMod(false);
            g_multiCursor.testKeyDown(s, VK_ESCAPE, false, false, false);
        }
        pump();
        const int selsAfterEsc = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
        const int escSelS = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        const int escSelE = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        const int i0b = ind10(0), i8b = ind10(8), i16b = ind10(16);
        const int mc5 = g_selectionHighlighter.matchCount();
        const bool sk5 = g_selectionHighlighter.skipped();
        const bool ov5 = g_selectionHighlighter.overflowed();
        ok = ok && selsAfterEsc == 1 && i0b == 1 && i8b == 1 && i16b == 1 && mc5 == 3;
        g_stSelHlMultiCur = ok;
        g_searchDetail += L"[s05] selsD=" + std::to_wstring(selsAfterD) +
                          L" i0a=" + std::to_wstring(i0a) + L" i8a=" + std::to_wstring(i8a) +
                          L" i16a=" + std::to_wstring(i16a) +
                          L" selsEsc=" + std::to_wstring(selsAfterEsc) +
                          L" sel=" + std::to_wstring(escSelS) + L"," +
                          std::to_wstring(escSelE) +
                          L" i0b=" + std::to_wstring(i0b) + L" i8b=" + std::to_wstring(i8b) +
                          L" i16b=" + std::to_wstring(i16b) + L" mc=" + std::to_wstring(mc5) +
                          L" sk=" + std::to_wstring(sk5 ? 1 : 0) +
                          L" ov=" + std::to_wstring(ov5 ? 1 : 0) +
                          L" ok=" + std::to_wstring(g_stSelHlMultiCur ? 1 : 0) + L"\n";
        // TC-S06：查找对话框打开（A3 挂起）→ indicator 10 全 0；Esc 关闭 → 恢复
        RouteCommand(ui::Command::FindDialog);  // 非模态：立即返回
        pump();
        bool ok6 = g_searchDialog.active() && IsWindowEnabled(g_mainWindow) &&
                   ind10(0) == 0 && ind10(8) == 0 && ind10(16) == 0;
        SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        pump();
        ok6 = ok6 && !g_searchDialog.active() &&
              ind10(0) == 1 && ind10(8) == 1 && ind10(16) == 1;
        g_stSelHlSuspend = ok6;
        g_searchDetail += L"[s06] ok=" + std::to_wstring(ok6 ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 21) {
        g_searchStage = 22;
        // —— TC-S07：键入/撤销/重做高亮跟随；高亮本身不动 modified/canUndo ——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);
        }
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kSearchContent);
        HWND s = g_editors.activeWindow();
        const auto ind10 = [s](int pos) {
            return static_cast<int>(SendMessageW(s, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        const auto pump = [](DWORD ms = 60) { PumpUntil([] { return false; }, ms); };
        const auto modified = [s] {
            return SendMessageW(s, SCI_GETMODIFY, 0, 0) != 0;
        };
        const auto canUndo = [s] { return SendMessageW(s, SCI_CANUNDO, 0, 0) != 0; };
        bool ok = s != nullptr;
        SendMessageW(s, SCI_SETSEL, 0, 0);
        pump();
        const bool modBefore = modified();   // 装载态（SETSAVEPOINT → false）
        const bool undoBefore = canUndo();
        // 选整词 foo → 3 处高亮；选区移动（16..19 同词）→ 高亮跟随；
        // 高亮仅经 indicator 绘制：modified/canUndo 前后一致
        SendMessageW(s, SCI_SETSEL, 0, 3);
        pump();
        const int i0a7 = ind10(0), i8a7 = ind10(8), i16a7 = ind10(16);
        const bool ma7 = modified(), ua7 = canUndo();
        ok = ok && i0a7 == 1 && i8a7 == 1 && i16a7 == 1 &&
             ma7 == modBefore && ua7 == undoBefore;
        SendMessageW(s, SCI_SETSEL, 16, 19);
        pump();
        const int i0b7 = ind10(0), i8b7 = ind10(8), i16b7 = ind10(16);
        ok = ok && i0b7 == 1 && i8b7 == 1 && i16b7 == 1 &&
             modified() == modBefore && canUndo() == undoBefore;
        // 键入 X（真实 WM_CHAR）替换 16..19 的 "foo"：光标落在替换处（零宽选区
        // → 高亮清除，selectionOccurrences 对空白选区 skip）；modified/canUndo
        // 翻转是编辑本身的效果（非高亮所致）
        SendMessageW(s, WM_CHAR, 'X', 0);
        pump();
        const int i0c7 = ind10(0), i8c7 = ind10(8), i16c7 = ind10(16);
        const int mc7c = g_selectionHighlighter.matchCount();
        const bool mod7c = modified(), undo7c = canUndo();
        ok = ok && i16c7 == 0 && i0c7 == 0 && i8c7 == 0 &&
             mod7c && undo7c && mc7c == 0;
        // 撤销 → 内容与（非空）选区恢复 (16,19) → 高亮恢复 3 处；重做 → X 回来、
        // 选区回零宽 (19,19) → 高亮再清除（跟随语义的两向覆盖）
        SendMessageW(s, SCI_UNDO, 0, 0);
        pump();
        const int i0d7 = ind10(0), i8d7 = ind10(8), i16d7 = ind10(16);
        const int mc7d = g_selectionHighlighter.matchCount();
        ok = ok && i0d7 == 1 && i8d7 == 1 && i16d7 == 1 && mc7d == 3;
        SendMessageW(s, SCI_REDO, 0, 0);
        pump();
        const int i0e7 = ind10(0), i8e7 = ind10(8), i16e7 = ind10(16);
        const int mc7e = g_selectionHighlighter.matchCount();
        ok = ok && i16e7 == 0 && i0e7 == 0 && i8e7 == 0 && mc7e == 0;
        g_stSelHlEditUndo = ok;
        g_searchDetail += L"[s07] a=" + std::to_wstring(i0a7) + std::to_wstring(i8a7) +
                          std::to_wstring(i16a7) + L" m=" + std::to_wstring(ma7 ? 1 : 0) +
                          std::to_wstring(ua7 ? 1 : 0) +
                          L" b=" + std::to_wstring(i0b7) + std::to_wstring(i8b7) +
                          std::to_wstring(i16b7) +
                          L" c=" + std::to_wstring(i0c7) + std::to_wstring(i8c7) +
                          std::to_wstring(i16c7) + L" mc=" + std::to_wstring(mc7c) +
                          L" mu=" + std::to_wstring(mod7c ? 1 : 0) +
                          std::to_wstring(undo7c ? 1 : 0) +
                          L" d=" + std::to_wstring(i0d7) + std::to_wstring(i8d7) +
                          std::to_wstring(i16d7) + L" mc=" + std::to_wstring(mc7d) +
                          L" e=" + std::to_wstring(i0e7) + std::to_wstring(i8e7) +
                          std::to_wstring(i16e7) + L" mc=" + std::to_wstring(mc7e) +
                          L" mod0=" + std::to_wstring(modBefore ? 1 : 0) +
                          L" undo0=" + std::to_wstring(undoBefore ? 1 : 0) +
                          L" ok=" + std::to_wstring(ok ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 22) {
        g_searchStage = 23;
        // —— TC-S08：两个文档各自选区 → 切换标签后各自高亮一致 ——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);
        }
        g_docManager.newDocument();
        core::Document* doc1 = g_docManager.activeDocument();
        doc1->setContent(kSearchContent);
        HWND s1 = g_editors.windowForTest(doc1);
        SendMessageW(s1, SCI_SETSEL, 0, 3);  // doc1 选 "foo"（3 处整词）
        g_docManager.newDocument();
        core::Document* doc2 = g_docManager.activeDocument();
        doc2->setContent("foo\nfoo bar\n");
        HWND s2 = g_editors.windowForTest(doc2);
        SendMessageW(s2, SCI_SETSEL, 0, 3);  // doc2 选 "foo"（0/4 两处整词）
        const auto indOn = [](HWND w, int pos) {
            return static_cast<int>(SendMessageW(w, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        const auto pump = [](DWORD ms = 60) { PumpUntil([] { return false; }, ms); };
        pump();
        // 采样点 8 = "foo bar" 的 'b'（匹配 run [4,7) 外；INDICATORVALUEAT 对
        // run 内任意位置均返回 1，采样点须避开区间）
        bool ok = s1 && s2 && indOn(s2, 0) == 1 && indOn(s2, 4) == 1 && indOn(s2, 8) == 0;
        const int d2a = indOn(s2, 0), d2b = indOn(s2, 4), d2c = indOn(s2, 8);
        // 切回 doc1：bind 重绑内 refresh 恢复（新实例选区不变、无 selChanged 事件）
        g_docManager.setActiveDocument(doc1);
        pump();
        const bool activeIsS1 = g_editors.activeWindow() == s1;
        const int d1a = indOn(s1, 0), d1b = indOn(s1, 8), d1c = indOn(s1, 16), d1d = indOn(s1, 24);
        ok = ok && activeIsS1 && d1a == 1 && d1b == 1 && d1c == 1 && d1d == 0;
        // 再切 doc2：两处恢复一致
        g_docManager.setActiveDocument(doc2);
        pump();
        const bool activeIsS2 = g_editors.activeWindow() == s2;
        const int e2a = indOn(s2, 0), e2b = indOn(s2, 4), e2c = indOn(s2, 8);
        ok = ok && activeIsS2 && e2a == 1 && e2b == 1 && e2c == 0;
        g_stSelHlTabSwitch = ok;
        g_searchDetail += L"[s08] d2=" + std::to_wstring(d2a) + std::to_wstring(d2b) +
                          std::to_wstring(d2c) + L" actS1=" +
                          std::to_wstring(activeIsS1 ? 1 : 0) +
                          L" d1=" + std::to_wstring(d1a) + std::to_wstring(d1b) +
                          std::to_wstring(d1c) + std::to_wstring(d1d) + L" actS2=" +
                          std::to_wstring(activeIsS2 ? 1 : 0) +
                          L" e2=" + std::to_wstring(e2a) + std::to_wstring(e2b) +
                          std::to_wstring(e2c) +
                          L" ok=" + std::to_wstring(ok ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 23) {
        g_searchStage = 24;
        // —— TC-S09（含 A7/A8 扩展）：均计一次完整 refresh()（扫描 + 清 + 绘制）——
        //   (1) 溢出提前终止：1 MB "line foo bar\n" 选 "foo"（~80K 处 > 10000 → 截断不绘制）≤ 8ms
        //   (2) 非溢出全量扫描 + 绘制：1 MB、~500 处整词匹配（≤ 2000 绘制上限，全部绘制）≤ 8ms
        //   (2b) 绘制上限（A8）：~5000 处 > kMaxDrawOccurrences 2000 → 不绘制（indicator 10 全 0）≤ 8ms
        //   (3) 病态输入：1 MB 单字符游程 + '\n'，选末尾 200 字节（旧算法 O(n×m) 206~487ms）≤ 50ms
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);
        }
        g_docManager.newDocument();
        constexpr std::size_t k1MB = static_cast<std::size_t>(1024) * 1024;
        const auto ind10 = [](HWND s, int pos) {
            return static_cast<int>(SendMessageW(s, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        // QPC 计时：按当前选区做一次完整 refresh（扫描 + 清 + 重绘），返回毫秒
        const auto timeRefresh = [] {
            LARGE_INTEGER freq{}, t0{}, t1{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            g_selectionHighlighter.refresh();
            QueryPerformanceCounter(&t1);
            return static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 /
                   static_cast<double>(freq.QuadPart);
        };
        // (1) 溢出提前终止路径
        const std::string unit = "line foo bar\n";  // 13B；foo 在行内 5..8
        std::string big;
        big.reserve(k1MB + unit.size());
        while (big.size() < k1MB) {
            big += unit;
        }
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(big);
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 5, 8);  // 选 "foo"
        PumpUntil([] { return false; }, 60);  // 常规链路先收敛（高亮/清场走完）
        const double ms1 = timeRefresh();
        // 匹配数远超 10000 → 溢出防护不绘制（A3）；时限口径按需求 ≤ 8ms
        const bool overflow1 = g_selectionHighlighter.overflowed();
        const bool ok1 = ms1 <= 8.0 && overflow1 &&
                         !g_selectionHighlighter.skipped() && ind10(s, 5) == 0;
        g_stSelHlPerf1MB = ok1;
        const int matches1 = g_selectionHighlighter.matchCount();
        // (2) 非溢出全量扫描 + 绘制：单元 ~2KB 含 1 处 "foo"（整词）→ ~500 处（≤ 2000
        //     绘制上限，全部绘制）；(2b) 另测一组 ~5000 处（A8）：超 kMaxDrawOccurrences
        //     2000 → 断言不绘制（indicator 10 全 0）且 refresh ≤ 8ms。Scintilla
        //     INDICATORFILLRANGE 逐段插入为 O(k²)，数千段时绘制本身即超 8ms，
        //     与扫描算法无关——查找高亮同受此约束
        const auto measureFull = [&](const std::string& unit) {
            struct FullTiming {
                double refreshMs = 0;
                double scanMs = 0;
                int matches = 0;
                int bytes = 0;
                int fooAt = 0;
                bool indicatorsOk = false;
                HWND s = nullptr;
            } t;
            std::string content;
            content.reserve(k1MB + unit.size());
            while (content.size() < k1MB) {
                content += unit;
            }
            doc->setContent(content);
            t.s = g_editors.activeWindow();
            t.fooAt = static_cast<int>(unit.find("foo"));
            SendMessageW(t.s, SCI_SETSEL, t.fooAt, t.fooAt + 3);  // 选 "foo"
            PumpUntil([] { return false; }, 60);
            t.refreshMs = timeRefresh();
            t.matches = g_selectionHighlighter.matchCount();
            t.indicatorsOk = !g_selectionHighlighter.overflowed() &&
                             !g_selectionHighlighter.skipped() &&
                             ind10(t.s, t.fooAt) == 1 &&
                             ind10(t.s, t.fooAt + static_cast<int>(unit.size())) == 1 &&
                             ind10(t.s, 0) == 0;  // "line" 起始处非匹配
            // 纯扫描计时（同内容同选区，对照：refresh − scan ≈ 清 + 绘制）
            LARGE_INTEGER freq{}, t0{}, t1{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            const core::SelectionOccurrenceResult r =
                core::selectionOccurrences(content, t.fooAt, t.fooAt + 3);
            QueryPerformanceCounter(&t1);
            t.scanMs = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 /
                       static_cast<double>(freq.QuadPart);
            t.bytes = static_cast<int>(content.size());
            if (static_cast<int>(r.matches.size()) != t.matches) t.indicatorsOk = false;
            return t;
        };
        const auto full500 = measureFull("line " + std::string(2000, 'x') + " foo bar\n");  // ~2017B/单元
        const bool ok2 = full500.refreshMs <= 8.0 && full500.matches > 400 &&
                         full500.matches < core::kMaxMatches && full500.indicatorsOk;
        g_stSelHlPerfFull = ok2;
        const auto full5000 = measureFull("line " + std::string(190, 'x') + " foo bar\n");  // ~209B/单元（A8 绘制上限）
        s = full5000.s;
        const bool capped5000 = g_selectionHighlighter.drawCapped();
        const bool indFoo5000Zero = ind10(s, full5000.fooAt) == 0;
        const bool indMid5000Zero = ind10(s, full5000.fooAt + 3) == 0;
        const bool indZero5000 = ind10(s, 0) == 0;
        const bool ok2b = full5000.refreshMs <= 8.0 && full5000.matches > editor::kMaxDrawOccurrences &&
                          capped5000 && indFoo5000Zero && indMid5000Zero && indZero5000;
        g_stSelHlPerfCapDraw = ok2b;
        // (3) 病态输入：'a'×(1MB-1) + '\n'，选末尾 200 字节 'a'×199+'\n'
        //    （旧逐位置整窗比较每个位置都比到末字节才失败；A6 稀疏端定位键取 '\n'，仅一个候选）
        std::string patho(static_cast<std::size_t>(k1MB) - 1, 'a');
        patho.push_back('\n');
        doc->setContent(patho);
        s = g_editors.activeWindow();
        const int pStart = static_cast<int>(patho.size()) - 200;
        SendMessageW(s, SCI_SETSEL, pStart, pStart + 200);
        PumpUntil([] { return false; }, 60);
        const double ms3 = timeRefresh();
        const int matches3 = g_selectionHighlighter.matchCount();
        const bool ok3 = ms3 <= 50.0 && !g_selectionHighlighter.overflowed() &&
                         !g_selectionHighlighter.skipped() && matches3 == 1 &&
                         ind10(s, pStart) == 1 && ind10(s, 0) == 0;
        g_stSelHlPerfPatho = ok3;
        wchar_t buf[320];
        swprintf_s(buf, L"[s09] (1) overflow: refreshMs=%.3f matches=%d overflow=%d ok=%d\n",
                   ms1, matches1, overflow1 ? 1 : 0, ok1 ? 1 : 0);
        g_searchDetail += buf;
        swprintf_s(buf, L"[s09] (2) fullScan+draw ~500 matches: refreshMs=%.3f scanMs=%.3f drawMs~=%.3f matches=%d bytes=%d ok=%d\n",
                   full500.refreshMs, full500.scanMs, full500.refreshMs - full500.scanMs,
                   full500.matches, full500.bytes, ok2 ? 1 : 0);
        g_searchDetail += buf;
        swprintf_s(buf, L"[s09] (2b) draw-cap ~5000 matches (A8): refreshMs=%.3f scanMs=%.3f matches=%d bytes=%d capped=%d indFoo=%d indMid=%d ind0=%d ok=%d\n",
                   full5000.refreshMs, full5000.scanMs, full5000.matches, full5000.bytes,
                   capped5000 ? 1 : 0, indFoo5000Zero ? 0 : 1, indMid5000Zero ? 0 : 1,
                   indZero5000 ? 0 : 1, ok2b ? 1 : 0);
        g_searchDetail += buf;
        swprintf_s(buf, L"[s09] (3) pathological run+nl select-last-200: refreshMs=%.3f matches=%d bytes=%d ok=%d\n",
                   ms3, matches3, static_cast<int>(patho.size()), ok3 ? 1 : 0);
        g_searchDetail += buf;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 24) {
        g_searchStage = 25;
        // —— TC-S10：> 4 MB 文档选中不高亮（决策 A3 防护）——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);
        }
        g_docManager.newDocument();
        const std::string unit = "line foo bar\n";
        std::string huge;
        huge.reserve(static_cast<std::size_t>(4) * 1024 * 1024 + 512);
        while (huge.size() <= static_cast<std::size_t>(4) * 1024 * 1024) {
            huge += unit;
        }
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(huge);
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 5, 8);
        PumpUntil([] { return false; }, 60);
        const auto ind10 = [s](int pos) {
            return static_cast<int>(SendMessageW(s, SCI_INDICATORVALUEAT,
                                                 editor::kIndicatorSelectionOccurrence, pos));
        };
        const bool ok = s != nullptr && ind10(5) == 0 && ind10(unit.size() + 5) == 0 &&
                        g_selectionHighlighter.skipped() &&
                        g_selectionHighlighter.matchCount() == 0;
        g_stSelHlOver4MB = ok;
        g_searchDetail += L"[s10] bytes=" +
                          std::to_wstring(static_cast<long long>(
                              g_docManager.activeDocument()->content().size())) +
                          L" ok=" + std::to_wstring(ok ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 25) {
        g_searchStage = 26;
        // —— TC-M27（A6b）：焦点在查找对话框的复选框/按钮上（对话框窗口自身持有键盘
        //    焦点）→ Ctrl+F / Ctrl+H / Ctrl+Shift+H 始终由主循环处理（RouteCommand →
        //    DoSearchDialog 回到输入框）；对话框内 F3 仍由对话框自身处理、仅跳转一次；
        //    Ctrl+N 等其余快捷键在对话框内不路由（A6 保留）——
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 清场（含 > 4 MB 文档）
        }
        g_docManager.newDocument();
        core::Document* doc27 = g_docManager.activeDocument();
        doc27->setContent("foo foo foo\n");
        HWND s27 = g_editors.activeWindow();
        g_searchCtl.setPattern("foo");  // 3 处
        SendMessageW(s27, SCI_SETSEL, 0, 0);
        RouteCommand(ui::Command::FindDialog);
        HWND dlg27 = g_searchDialog.dialogWindowForTest();
        HWND edit27 = g_searchDialog.findEditForTest();
        HWND rep27 = g_searchDialog.replaceEditForTest();
        const auto selStart27 = [s27] {
            return static_cast<int>(SendMessageW(s27, SCI_GETSELECTIONSTART, 0, 0));
        };
        // 从查找框出发 Tab × item 次：焦点流转到复选（2..4）/按钮（5..），对话框窗口持有焦点
        const auto tabTo = [&](int item) {
            g_searchDialog.refocusFind();
            for (int i = 0; i < item; ++i) SendMessageW(dlg27, WM_KEYDOWN, VK_TAB, 0);
            return dlg27 != nullptr && GetFocus() == dlg27;
        };
        bool ok27 = g_searchDialog.active() && dlg27 != nullptr &&
                    g_searchCtl.matchCount() == 3 && IsWindowEnabled(g_mainWindow);
        bool a = false, b = false, c = false, d = false, e = false;
        std::wstring trace;
        {
            ScopedModifierState ctrlDown(true);
            // (a) 复选框焦点（item 2）→ Ctrl+F：主循环消费 → 焦点回查找框并全选
            const bool at2 = tabTo(2);
            const bool cF = DispatchKeyLikeMainLoop(dlg27, 'F');
            DWORD ss = 0, se = 0;
            SendMessageW(edit27, EM_GETSEL, reinterpret_cast<WPARAM>(&ss),
                         reinterpret_cast<LPARAM>(&se));
            const int len = static_cast<int>(SendMessageW(edit27, WM_GETTEXTLENGTH, 0, 0));
            const bool focusEditA = GetFocus() == edit27;  // 采样于本步（trace 稍后拼接）
            a = at2 && cF && focusEditA && ss == 0 && se == static_cast<DWORD>(len);
            // (b) 按钮焦点（item 5）→ Ctrl+H：焦点回替换框
            const bool at5 = tabTo(5);
            const bool cH = DispatchKeyLikeMainLoop(dlg27, 'H');
            const bool focusRepB = GetFocus() == rep27;
            b = at5 && cH && focusRepB;
            // (d) 复选框焦点 → Ctrl+N：A6 保留——对话框内不路由到主窗口（不建新文档）
            const int docsBefore = static_cast<int>(g_docManager.documentCount());
            const bool at2d = tabTo(2);
            const bool cN = DispatchKeyLikeMainLoop(dlg27, 'N');
            d = at2d && !cN && g_docManager.documentCount() == docsBefore &&
                g_searchDialog.active();
            trace += L"(a) at2=" + std::to_wstring(at2 ? 1 : 0) + L" cF=" +
                     std::to_wstring(cF ? 1 : 0) + L" focusEdit=" +
                     std::to_wstring(focusEditA ? 1 : 0) + L" sel=" +
                     std::to_wstring(ss) + L"," + std::to_wstring(se) + L"/" +
                     std::to_wstring(len) + L"\n";
            trace += L"(b) at5=" + std::to_wstring(at5 ? 1 : 0) + L" cH=" +
                     std::to_wstring(cH ? 1 : 0) + L" focusRep=" +
                     std::to_wstring(focusRepB ? 1 : 0) + L"\n";
            trace += L"(d) at2=" + std::to_wstring(at2d ? 1 : 0) + L" cN=" +
                     std::to_wstring(cN ? 1 : 0) + L" docs=" +
                     std::to_wstring(g_docManager.documentCount()) + L"\n";
        }
        {
            ScopedModifierState ctrlShift(true, true);
            // (c) 复选框焦点 → Ctrl+Shift+H：焦点在工具对话框内时与 Ctrl+H 同义（回替换框）
            const bool at2 = tabTo(2);
            const bool cSH = DispatchKeyLikeMainLoop(dlg27, 'H');
            const bool focusRepC = GetFocus() == rep27;
            c = at2 && cSH && focusRepC;
            trace += L"(c) at2=" + std::to_wstring(at2 ? 1 : 0) + L" cSH=" +
                     std::to_wstring(cSH ? 1 : 0) + L" focusRep=" +
                     std::to_wstring(focusRepC ? 1 : 0) + L"\n";
        }
        {
            ScopedModifierState noMod(false);
            // (e) 复选框焦点 → F3：主循环不处理（A6：避免与 EDIT 子类双触发）→ 对话框
            //    自身跳转恰一次（首跳 → 首个匹配 idx 0；再按 → idx 1，选区 4）
            const bool at2 = tabTo(2);
            const bool c1 = DispatchKeyLikeMainLoop(dlg27, VK_F3);
            const bool first = !c1 && g_searchCtl.currentIndex() == 0 && selStart27() == 0;
            const bool c2 = DispatchKeyLikeMainLoop(dlg27, VK_F3);
            e = at2 && first && !c2 && g_searchCtl.currentIndex() == 1 && selStart27() == 4 &&
                g_searchDialog.active();
            trace += L"(e) at2=" + std::to_wstring(at2 ? 1 : 0) + L" c1=" +
                     std::to_wstring(c1 ? 1 : 0) + L" c2=" + std::to_wstring(c2 ? 1 : 0) +
                     L" idx=" + std::to_wstring(g_searchCtl.currentIndex()) + L" sel=" +
                     std::to_wstring(selStart27()) + L"\n";
        }
        ok27 = ok27 && a && b && c && d && e && g_searchDialog.active() &&
               CountThreadWindowsOfClass(kSearchDialogWinClass) == 1 &&
               IsWindowEnabled(g_mainWindow);
        g_stSchKeyOwnerA6b = ok27;
        g_searchDetail += L"[m27] ok=" + std::to_wstring(ok27 ? 1 : 0) + L" a=" +
                          std::to_wstring(a ? 1 : 0) + L" b=" + std::to_wstring(b ? 1 : 0) +
                          L" c=" + std::to_wstring(c ? 1 : 0) + L" d=" +
                          std::to_wstring(d ? 1 : 0) + L" e=" + std::to_wstring(e ? 1 : 0) +
                          L"\n" + trace;
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 26) {
        g_searchStage = 27;
        // —— TC-M28（A6b）：提示框显示中（焦点在提示框）→ 主窗口快捷键照常生效 ——
        //    Ctrl+S 需要有路径的文档（未命名会弹出真实「另存为」系统对话框，headless
        //    不可驱动）：写临时文件并经打开路径载入；Ctrl+N 新建；F3 跳转
        if (g_searchDialog.active()) {
            SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        }
        std::error_code ec28;
        const std::filesystem::path m28File =
            std::filesystem::path(g_selftestSearchOut.empty()
                                      ? std::filesystem::current_path(ec28).wstring()
                                      : g_selftestSearchOut)
                .parent_path() /
            L"m28-notice-shortcuts.txt";
        {
            std::ofstream f(m28File, std::ios::binary | std::ios::trunc);
            f << "foo foo foo\n";
        }
        DoOpenPaths({m28File});
        core::Document* doc28 = g_docManager.activeDocument();
        HWND s28 = g_editors.activeWindow();
        bool ok28 = doc28 != nullptr && s28 != nullptr && !doc28->url().empty() &&
                    doc28->content() == "foo foo foo\n";
        SendMessageW(s28, SCI_SETSEL, static_cast<WPARAM>(doc28->content().size()),
                     static_cast<LPARAM>(doc28->content().size()));  // 光标移到末尾再键入
        TypeIntoEditor(doc28, L"x");  // 置脏（供 Ctrl+S 实际落盘）；匹配仍在 0/4/8
        g_searchCtl.setPattern("foo");  // 3 处；索引归 -1（全新会话）
        SendMessageW(s28, SCI_SETSEL, 0, 0);
        ShowErrorDialog(L"自测提示", L"提示显示中的主窗口快捷键");
        const HWND notice28 = g_noticeHost.hwnd();
        ok28 = ok28 && g_noticeHost.active() && notice28 != nullptr &&
               GetFocus() == notice28 && IsWindowEnabled(g_mainWindow) && !UiLocked();
        bool a = false, b = false, c = false;
        std::wstring trace;
        {
            ScopedModifierState ctrlDown(true);
            // (a) Ctrl+S：主循环消费 → RouteCommand(Save) → 落盘清脏
            const bool cS = DispatchKeyLikeMainLoop(notice28, 'S');
            a = cS && !doc28->modified() && g_noticeHost.active();
            // (c) Ctrl+N：主循环消费 → 新建文档（提示仍显示）
            const int docsBefore = static_cast<int>(g_docManager.documentCount());
            const bool cN = DispatchKeyLikeMainLoop(notice28, 'N');
            c = cN && g_docManager.documentCount() == docsBefore + 1 &&
                g_noticeHost.active();
            trace += L"(a) cS=" + std::to_wstring(cS ? 1 : 0) + L" modified=" +
                     std::to_wstring(doc28->modified() ? 1 : 0) + L"\n";
            trace += L"(c) cN=" + std::to_wstring(cN ? 1 : 0) + L" docs=" +
                     std::to_wstring(g_docManager.documentCount()) + L"/" +
                     std::to_wstring(docsBefore) + L"\n";
        }
        {
            ScopedModifierState noMod(false);
            // (b) F3：主循环消费 → SearchJumpGlobal → 定位首个匹配（idx 0、选区 0..3）
            //    注：Ctrl+N 后活动文档为新文档（空内容，无匹配）——切回 doc28 再按
            g_docManager.setActiveDocument(doc28);
            HWND s = g_editors.activeWindow();
            SendMessageW(s, SCI_SETSEL, 0, 0);
            const HWND noticeNow = g_noticeHost.hwnd();
            SetFocus(noticeNow);  // 切换文档可能把焦点移到编辑器：显式回到提示框
            const bool cF3 = DispatchKeyLikeMainLoop(noticeNow, VK_F3);
            b = cF3 && g_searchCtl.currentIndex() == 0 &&
                static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0)) == 0 &&
                static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0)) == 3 &&
                g_noticeHost.active();
            trace += L"(b) cF3=" + std::to_wstring(cF3 ? 1 : 0) + L" idx=" +
                     std::to_wstring(g_searchCtl.currentIndex()) + L"\n";
        }
        // 关闭提示：焦点归还（prevFocus_），不锁窗
        if (HWND h = g_noticeHost.hwnd()) PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
        const bool closed28 = PumpUntil([] { return !g_noticeHost.active(); }) &&
                              CountThreadWindowsOfClass(kNoticeWinClass) == 0 &&
                              IsWindow(g_mainWindow) && !UiLocked();
        ok28 = ok28 && a && b && c && closed28;
        g_stSchNoticeShortcuts = ok28;
        g_searchDetail += L"[m28] ok=" + std::to_wstring(ok28 ? 1 : 0) + L" a=" +
                          std::to_wstring(a ? 1 : 0) + L" b=" + std::to_wstring(b ? 1 : 0) +
                          L" c=" + std::to_wstring(c ? 1 : 0) + L" closed=" +
                          std::to_wstring(closed28 ? 1 : 0) + L"\n" + trace;
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 收场（doc28 已保存干净；新建文档干净）
        }
        std::error_code ec;
        std::filesystem::remove(m28File, ec);
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 27) {
        g_searchStage = 28;
        // —— TC-M30（A4b）：系统文件对话框期间的模态门禁 —— headless 无法驱动真实
        //    GetOpenFileName/GetSaveFileName（会弹出可见系统对话框，违反防扰约定），
        //    三处系统文件对话框（打开/另存为/重命名）与文档列表对话框共用的
        //    SystemFileDialogScope 在此直测（等价路径：进入作用域 == 文件对话框打开）——
        g_docManager.newDocument();
        core::Document* doc30 = g_docManager.activeDocument();
        doc30->setContent("foo\n");
        HWND s30 = g_editors.activeWindow();
        RouteCommand(ui::Command::FindDialog);  // 兄弟弹层 1：非模态工具对话框
        ShowErrorDialog(L"自测提示", L"文件对话框前的提示");  // 兄弟弹层 2：提示框
        const HWND searchDlg30 = g_searchDialog.hwnd();
        const HWND notice30 = g_noticeHost.hwnd();
        const bool before30 = g_searchDialog.active() && g_noticeHost.active() &&
                              searchDlg30 != nullptr && notice30 != nullptr &&
                              IsWindowEnabled(searchDlg30) && IsWindowEnabled(notice30) &&
                              !g_fileDialogOpen && !UiLocked();
        bool inside30 = false, rejected30 = false, queued30 = false;
        {
            const SystemFileDialogScope modal;  // = 进入系统文件对话框
            inside30 = g_fileDialogOpen && UiLocked() &&  // 模态门禁：uiLocked 语义
                       !IsWindowEnabled(searchDlg30) && !IsWindowEnabled(notice30) &&  // A4b
                       IsWindowEnabled(g_mainWindow);  // 助手不禁用宿主本身
            // 期间到达的提示：入队（提示已在显示 → 入队不丢）
            ShowErrorDialog(L"自测提示", L"文件对话框期间到达的提示");
            queued30 = g_noticeHost.queuedCountForTest() == 1 && g_noticeHost.active();
            // 模态期间 WM_CLOSE 被拒（UiLocked）：泵一拍让消息派发，主窗口仍在
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
            PumpUntil([] { return false; }, 50);
            rejected30 = IsWindow(g_mainWindow) && g_fileDialogOpen && UiLocked();
        }
        // 作用域结束：门禁标志与兄弟弹层恢复
        const bool after30 = !g_fileDialogOpen && !UiLocked() && IsWindow(g_mainWindow) &&
                             IsWindowEnabled(searchDlg30) && IsWindowEnabled(notice30) &&
                             g_searchDialog.active() && g_noticeHost.active();
        // 关闭第一条提示 → drain 显示入队的第二条 → 再关闭
        if (HWND h = g_noticeHost.hwnd()) PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
        const bool secondShown = PumpUntil([] { return g_noticeHost.active() &&
                                                       g_noticeHost.queuedCountForTest() == 0; }) &&
                                 g_noticeHost.active() &&
                                 CountThreadWindowsOfClass(kNoticeWinClass) == 1;
        if (HWND h = g_noticeHost.hwnd()) PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
        const bool allClosed30 = PumpUntil([] { return !g_noticeHost.active(); }) &&
                                 CountThreadWindowsOfClass(kNoticeWinClass) == 0;
        // 兄弟弹层恢复后仍可正常关闭
        SendMessageW(searchDlg30, WM_KEYDOWN, VK_ESCAPE, 0);
        const bool ok30 = before30 && inside30 && rejected30 && queued30 && after30 &&
                          secondShown && allClosed30 && !g_searchDialog.active() &&
                          IsWindow(g_mainWindow) && !UiLocked() &&
                          GetFocus() == s30;  // 查找对话框关闭 → 焦点回编辑器
        g_stSchFileDialogScope = ok30;
        g_searchDetail += L"[m30] ok=" + std::to_wstring(ok30 ? 1 : 0) + L" before=" +
                          std::to_wstring(before30 ? 1 : 0) + L" inside=" +
                          std::to_wstring(inside30 ? 1 : 0) + L" rejected=" +
                          std::to_wstring(rejected30 ? 1 : 0) + L" queued=" +
                          std::to_wstring(queued30 ? 1 : 0) + L" after=" +
                          std::to_wstring(after30 ? 1 : 0) + L" secondShown=" +
                          std::to_wstring(secondShown ? 1 : 0) + L" allClosed=" +
                          std::to_wstring(allClosed30 ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 28) {
        g_searchStage = 29;
        // —— TC-M31（A3c）：焦点在查找对话框内时重复 Ctrl+F/H 不用编辑器残留选区
        //    覆盖正在输入的查找串。A6b 后 Ctrl+F/H 统一走 DoSearchDialog，而 A3b
        //    以「选区 == 当前匹配」为判据：pattern 一变索引即复位，判据失效——
        //    故 A3 的查找串更新仅当焦点不在对话框内时执行（对照分支覆盖 A3）——
        if (g_searchDialog.active()) {
            SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        }
        for (core::Document* d : g_docManager.documents()) {
            g_docManager.closeDocument(d);  // 清场（TC-M30 遗留文档）
        }
        g_docManager.newDocument();
        g_docManager.activeDocument()->setContent("foo bar\nfoo bar\n");  // foo: 0,8；bar: 4,12
        HWND s = g_editors.activeWindow();
        g_searchCtl.setPattern("foo");  // 2 处；索引复位（全新会话）
        g_searchDialog.syncPatternInput(L"foo");
        RouteCommand(ui::Command::FindDialog);  // 打开（非模态）
        HWND edit = g_searchDialog.findEditForTest();
        wchar_t buf[32] = {};
        const auto selStart = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONSTART, 0, 0));
        };
        const auto selEnd = [s] {
            return static_cast<int>(SendMessageW(s, SCI_GETSELECTIONEND, 0, 0));
        };
        const auto textIs = [&](const wchar_t* expected) {
            wchar_t cur[32] = {};
            GetWindowTextW(edit, cur, 32);
            return wcscmp(cur, expected) == 0;
        };
        bool ok = g_searchDialog.active() && g_searchCtl.matchCount() == 2;
        // Enter：首跳定位首个 foo [0,3) → 再 Enter 推进到第二个 foo（选区 [8,11)）
        SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
        SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
        ok = ok && g_searchCtl.currentIndex() == 1 && selStart() == 8 && selEnd() == 11;
        // 焦点在查找框输入 "bar"（WM_CHAR 直投不动焦点；pattern 变化 → 索引复位，
        // 编辑器残留选区 [8,11) 自此不再是「当前匹配」——A3b 判据失效）
        SetFocus(edit);
        SearchSelftestTypePattern(edit, L"bar");
        const bool focusInDlg =
            GetAncestor(GetFocus(), GA_ROOT) == g_searchDialog.hwnd();
        ok = ok && focusInDlg && g_searchCtl.params().pattern == "bar";
        // Ctrl+F（A3c）：查找串仍为 "bar"、焦点回查找框
        RouteCommand(ui::Command::FindDialog);
        GetWindowTextW(edit, buf, 32);
        ok = ok && wcscmp(buf, L"bar") == 0 && GetFocus() == edit &&
             g_searchCtl.params().pattern == "bar" &&
             CountThreadWindowsOfClass(kSearchDialogWinClass) == 1;
        // Ctrl+H（A3c）：查找串仍为 "bar"、焦点回替换框
        RouteCommand(ui::Command::ReplaceDialog);
        GetWindowTextW(edit, buf, 32);
        ok = ok && wcscmp(buf, L"bar") == 0 &&
             GetFocus() == g_searchDialog.replaceEditForTest() &&
             g_searchCtl.params().pattern == "bar";
        // ② Tab 至复选框（复选为自绘控件：实际 Win32 焦点落在对话框根窗口，
        //    即「虚拟焦点在对话框根」）再 Ctrl+F——A3c 守卫以焦点根窗口判定，
        //    本分支防其退化为 GetFocus()==findEdit_ 判定（A16/最终复审可选项）
        SetFocus(edit);                              // 回查找框（Ctrl+H 遗留替换框焦点）
        SendMessageW(edit, WM_KEYDOWN, VK_TAB, 0);   // 查找框 → 替换框
        SendMessageW(edit, WM_KEYDOWN, VK_TAB, 0);   // 替换框 → 复选框（焦点根 = 对话框窗口）
        ok = ok && GetFocus() == g_searchDialog.hwnd() &&
             g_searchCtl.params().pattern == "bar";
        RouteCommand(ui::Command::FindDialog);
        GetWindowTextW(edit, buf, 32);
        ok = ok && wcscmp(buf, L"bar") == 0 && GetFocus() == edit &&
             g_searchCtl.params().pattern == "bar";
        const bool tabRootKept = g_searchCtl.params().pattern == "bar";  // 分支②时点采样（对照分支改 "foo" 前才非 0）
        // 对照（A3）：焦点移到编辑器、选区停在 [8,11)（非当前匹配）→ Ctrl+F 把
        // 选区文本填入查找串
        SetFocus(s);
        RouteCommand(ui::Command::FindDialog);
        GetWindowTextW(edit, buf, 32);
        ok = ok && wcscmp(buf, L"foo") == 0 && GetFocus() == edit &&
             g_searchCtl.params().pattern == "foo";
        g_stSchFocusGuard = ok;
        g_searchDetail += L"[m31] idx=" + std::to_wstring(g_searchCtl.currentIndex()) +
                          L" pattern=" + core::utf8ToWide(g_searchCtl.params().pattern) +
                          L" focusFind=" + std::to_wstring(GetFocus() == edit ? 1 : 0) +
                          L" focusReplace=" +
                          std::to_wstring(GetFocus() == g_searchDialog.replaceEditForTest() ? 1 : 0) +
                          L" tabRootKept=" +
                          std::to_wstring(tabRootKept ? 1 : 0) +
                          L"\n";
        if (g_searchDialog.active()) {
            SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        }
        PostMessageW(g_mainWindow, kMsgSearchSelftestStage, 0, 0);
    } else if (g_searchStage == 29) {
        g_searchStage = 30;
        // —— TC-M15：重新打开查找 → 写结果文件 → 主窗口 WM_CLOSE 正常退出 ——
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 0, 0);
        if (g_searchDialog.active()) {
            SendMessageW(g_searchDialog.dialogWindowForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        }
        RouteCommand(ui::Command::FindDialog);  // 重新打开（非模态）
        g_stSchCloseWhileOpen = g_searchDialog.active() && IsWindow(g_mainWindow) &&
                                IsWindowEnabled(g_mainWindow) && !UiLocked();
        WriteSearchSelftestResult();
        // 非模态：UiLocked 为假 → 直接退出；owned 对话框由系统先行销毁
        //（WM_DESTROY 静默清理，不回调），进程正常退出由验证脚本判定
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// 列模式填充编号自动化验证（--selftest-numbering[=<结果文件>]）
//
// 驱动方式（A7：保留阶段机 + 嵌套泵）：打开对话框前投递 kMsgNumberingSelftestStage，
// RouteCommand 后非模态 open 立即返回，PumpUntil(!active) 泵消息到对话框关闭——
// 阶段消息（1/3：Enter 确定等）在泵内由主循环同一套分发逻辑推进。对话框为
// DEC-009 全局实例 g_numberingDialog，经 dialogWindowForTest 定位。EDIT 用
// EM_SETSEL+WM_CHAR 录入、Enter/Tab/Space 用 WM_KEYDOWN
// （EDIT 子类化与对话框键盘流转的真实路径）。另直调 g_multiCursor.insertNumbering
// 覆盖非空选区替换与路由防御两层；TC-M17 覆盖非模态期间多光标被取消（A2）。
// ---------------------------------------------------------------------------

bool g_stNumMenuState = false, g_stNumFill = false, g_stNumUndoRedo = false;
bool g_stNumPadNeg = false, g_stNumReplace = false, g_stNumGuard = false;
bool g_stNumPrefill = false;  // 对话框预填（默认 1/1；DEC-005 会话内记忆一致性）
bool g_stNumNonModal = false;  // 非模态打开：宿主可用、不锁窗；泵到关闭后确定生效
bool g_stNumCollapsed = false;  // TC-M17（A2）：打开期间多光标收缩 → 确定不填充仅关闭
std::wstring g_numberingDetail;  // 采样明细（失败定位；写 <结果文件>.detail.txt）

// 测试内容：L0 alpha[0,5) \n5 L1 beta[6,10) \n10 L2 gamma[11,16)
const std::string kNumberingContent = "alpha\nbeta\ngamma";

void WriteNumberingSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestNumberingOut);
    if (g_selftestNumberingOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-numbering-selftest.txt";
    }
    const std::pair<const char*, bool*> named[] = {
        {"menu gating: welcome/single-caret greyed, multi-cursor enables item",
         &g_stNumMenuState},
        {"dialog prefills 1/1 defaults, focus on start edit", &g_stNumPrefill},
        {"dialog ok fills numbers top-down, carets at number ends (3 carets)",
         &g_stNumFill},
        {"single undo reverts whole batch, redo restores all numbers",
         &g_stNumUndoRedo},
        {"pad-zero auto width with negatives: -15/-05/05 (sign outside width)",
         &g_stNumPadNeg},
        {"non-empty selections replaced in place, outside text untouched",
         &g_stNumReplace},
        {"route guards: single-caret/no-document command is a no-op", &g_stNumGuard},
        {"non-modal open keeps main window enabled and unlocked; ok applies after pumping until closed",
         &g_stNumNonModal},
        {"TC-M17 multi-cursor collapsed while dialog open: ok closes without filling (A2)",
         &g_stNumCollapsed},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag] : named) {
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_numberingDetail);
    detail.close();
}

// 3 行行首空光标（L0 行首 + Ctrl+Alt+↓×2 —— 真实多光标手势直调入口）
void NumberingSelftestLineStartCarets(HWND s) {
    SendMessageW(s, SCI_SETSEL, 0, 0);
    g_multiCursor.testKeyDown(s, VK_DOWN, true, false, true);
    g_multiCursor.testKeyDown(s, VK_DOWN, true, false, true);
}

// 各选区光标位置（CollectSelections 同序，升序）
std::vector<int> NumberingSelftestCarets(HWND s) {
    const int n = static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0));
    std::vector<int> out;
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.push_back(static_cast<int>(
            SendMessageW(s, SCI_GETSELECTIONNCARET, static_cast<WPARAM>(i), 0)));
    }
    return out;
}

// 定位打开中的编号对话框（DEC-009 起为全局实例，直接取测试句柄；
// 保留 owner/WS_POPUP 校验以确认确为打开中的编号对话框）
HWND NumberingSelftestDialog() {
    HWND dlg = g_numberingDialog.dialogWindowForTest();
    if (!dlg || !IsWindow(dlg)) return nullptr;
    if (::GetParent(dlg) != g_mainWindow) return nullptr;
    if (!(::GetWindowLongPtrW(dlg, GWL_STYLE) & WS_POPUP)) return nullptr;
    return dlg;
}

// 对话框的两个 EDIT 子控件（上=起始值、下=增量；按几何取，不依赖控件 id/Z 序；
// 类名用不区分大小写比较——注册名 "EDIT" 的规范名是 "Edit"）
void NumberingSelftestEdits(HWND dlg, HWND& startEdit, HWND& stepEdit) {
    startEdit = stepEdit = nullptr;
    RECT rStart{}, rStep{};
    for (HWND c = ::GetWindow(dlg, GW_CHILD); c; c = ::GetWindow(c, GW_HWNDNEXT)) {
        wchar_t cls[16] = {};
        if (!GetClassNameW(c, cls, 16) || _wcsicmp(cls, L"EDIT") != 0) continue;
        RECT rc{};
        GetWindowRect(c, &rc);
        if (!startEdit || rc.top < rStart.top) {
            stepEdit = startEdit;  // 更靠上的成为起始框，原候选让位增量框
            rStep = rStart;
            startEdit = c;
            rStart = rc;
        } else if (!stepEdit || rc.top < rStep.top) {
            stepEdit = c;
            rStep = rc;
        }
    }
}

void RunNumberingSelftestStage() {
    if (!g_mainWindow) return;

    if (g_numberingStage == 0) {
        g_numberingStage = 1;
        // —— 场景1 菜单状态（TC-011）：无文档/单光标置灰、多光标可用 ——
        // 无文档（自测模式不恢复会话，初始即欢迎页）
        RefreshMenuState();
        bool ok = !g_menuState.hasActiveDocument && !g_menuState.multiCursorActive &&
                  !ui::BuildMainMenu(g_menuState)
                       .isEnabled(ui::Command::InsertNumbering);
        // 单光标文档：仍置灰
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kNumberingContent);
        HWND s = g_editors.windowForTest(doc);
        RefreshMenuState();
        ok = ok && g_menuState.hasActiveDocument && !g_menuState.multiCursorActive &&
             !ui::BuildMainMenu(g_menuState).isEnabled(ui::Command::InsertNumbering);
        // 多光标（3 空光标，Ctrl+Alt+↓ 真实手势直调）：可用
        NumberingSelftestLineStartCarets(s);
        RefreshMenuState();
        ok = ok && editor::MultiCursorHost::active(s) && g_menuState.multiCursorActive &&
             ui::BuildMainMenu(g_menuState).isEnabled(ui::Command::InsertNumbering);
        g_stNumMenuState = ok;

        // —— 场景2 对话框填充（TC-001）——
        // 先投递阶段消息再打开对话框：非模态 open 立即返回（主窗口保持可用），
        // 阶段 1 在下方泵内推进（Enter 确定 → 回调按当时编辑器填充 → 关闭）
        PostMessageW(g_mainWindow, kMsgNumberingSelftestStage, 0, 0);
        RouteCommand(ui::Command::InsertNumbering);  // 非模态：立即返回
        g_stNumNonModal = g_numberingDialog.active() && IsWindowEnabled(g_mainWindow) &&
                          !UiLocked() &&
                          CountThreadWindowsOfClass(L"QcnoteNumberingDialogWindow") == 1;
        const bool closed1 =
            PumpUntil([] { return !g_numberingDialog.active(); }) && IsWindow(g_mainWindow);
        g_stNumNonModal = g_stNumNonModal && closed1;
        const std::string kFilled = "1alpha\n2beta\n3gamma";
        g_stNumFill = closed1 && doc->content() == kFilled && EditorTextOf(doc) == kFilled &&
                      NumberingSelftestCarets(s) == std::vector<int>{1, 8, 14};
        g_numberingDetail +=
            L"[fill] content=" + core::utf8ToWide(doc->content()) + L" carets=";
        for (int c : NumberingSelftestCarets(s)) {
            g_numberingDetail += std::to_wstring(c) + L",";
        }
        g_numberingDetail += L"\n";
        // —— TC-010 单批撤销/重做：一步整体回滚、一步恢复 ——
        SendMessageW(s, SCI_UNDO, 0, 0);
        bool undoOk = doc->content() == kNumberingContent;
        SendMessageW(s, SCI_REDO, 0, 0);
        undoOk = undoOk && doc->content() == kFilled;
        SendMessageW(s, SCI_UNDO, 0, 0);  // 回滚收场，供场景 2b 复用干净文本
        undoOk = undoOk && doc->content() == kNumberingContent;
        g_stNumUndoRedo = undoOk;
        PostMessageW(g_mainWindow, kMsgNumberingSelftestStage, 0, 0);
    } else if (g_numberingStage == 1) {
        g_numberingStage = 2;
        // （模态循环内）默认预填 1/1 → Enter 确定（对话框键盘流转真实路径：
        // 焦点在输入框上，Enter = 默认按钮「确定」→ accept 校验通过关闭）
        HWND dlg = NumberingSelftestDialog();
        if (!dlg) {
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);  // 防御逃生（结果缺文件→FAIL）
            return;
        }
        HWND startEdit = nullptr, stepEdit = nullptr;
        NumberingSelftestEdits(dlg, startEdit, stepEdit);
        wchar_t sbuf[32] = {}, tbuf[32] = {};
        if (startEdit) GetWindowTextW(startEdit, sbuf, 32);
        if (stepEdit) GetWindowTextW(stepEdit, tbuf, 32);
        g_stNumPrefill = startEdit && stepEdit && wcscmp(sbuf, L"1") == 0 &&
                         wcscmp(tbuf, L"1") == 0 && GetFocus() == startEdit;
        g_numberingDetail += L"[dlg1] start=" + std::wstring(sbuf) + L" step=" +
                             std::wstring(tbuf) + L"\n";
        SendMessageW(dlg, WM_KEYDOWN, VK_RETURN, 0);  // Enter = 确定
    } else if (g_numberingStage == 2) {
        g_numberingStage = 3;
        // —— 场景2b 补零+负数（TC-005；含 TC-003 补零自动位数语义，等价小规模）——
        core::Document* doc = g_docManager.activeDocument();
        HWND s = g_editors.activeWindow();
        NumberingSelftestLineStartCarets(s);
        PostMessageW(g_mainWindow, kMsgNumberingSelftestStage, 0, 0);
        RouteCommand(ui::Command::InsertNumbering);  // 非模态：立即返回（阶段 3 泵内驱动）
        const bool closed2 =
            PumpUntil([] { return !g_numberingDialog.active(); }) && IsWindow(g_mainWindow);
        const std::string kPadded = "-15alpha\n-05beta\n05gamma";
        g_stNumPadNeg = closed2 && doc->content() == kPadded && EditorTextOf(doc) == kPadded &&
                        NumberingSelftestCarets(s) == std::vector<int>{3, 12, 19};
        g_numberingDetail +=
            L"[padneg] content=" + core::utf8ToWide(doc->content()) + L" carets=";
        for (int c : NumberingSelftestCarets(s)) {
            g_numberingDetail += std::to_wstring(c) + L",";
        }
        g_numberingDetail += L"\n";
        SendMessageW(s, SCI_UNDO, 0, 0);  // 回滚收场（单批撤销断言已在场景 2 覆盖）
        PostMessageW(g_mainWindow, kMsgNumberingSelftestStage, 0, 0);
    } else if (g_numberingStage == 3) {
        g_numberingStage = 4;
        // （模态循环内）预填=上次确定值（1/1；DEC-005 会话内记忆，与默认一致）
        // → 录入 -15/10 → Tab 流转到复选（EDIT 子类化转发）→ Space 勾补零
        // → Enter 确定
        HWND dlg = NumberingSelftestDialog();
        if (!dlg) {
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
            return;
        }
        HWND startEdit = nullptr, stepEdit = nullptr;
        NumberingSelftestEdits(dlg, startEdit, stepEdit);
        wchar_t sbuf[32] = {}, tbuf[32] = {};
        if (startEdit) GetWindowTextW(startEdit, sbuf, 32);
        if (stepEdit) GetWindowTextW(stepEdit, tbuf, 32);
        g_numberingDetail += L"[dlg2] start=" + std::wstring(sbuf) + L" step=" +
                             std::wstring(tbuf) + L"\n";
        if (!startEdit || !stepEdit) {
            PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
            return;
        }
        SearchSelftestTypePattern(startEdit, L"-15");  // EM_SETSEL 全选+逐字符 WM_CHAR
        SearchSelftestTypePattern(stepEdit, L"10");
        SendMessageW(startEdit, WM_KEYDOWN, VK_TAB, 0);  // → 增量框（子类化流转）
        SendMessageW(stepEdit, WM_KEYDOWN, VK_TAB, 0);   // → 复选（虚拟焦点）
        SendMessageW(dlg, WM_KEYDOWN, VK_SPACE, 0);      // Space 勾选补零
        SendMessageW(dlg, WM_KEYDOWN, VK_RETURN, 0);     // Enter = 确定
    } else if (g_numberingStage == 4) {
        g_numberingStage = 5;
        // —— 场景3 非空选区替换（TC-008；编辑器层直调）——
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent("xx\nyy\nzz");  // L0 [0,2) L1 [3,5) L2 [6,8)
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 0, 2);           // 选中 "xx"
        SendMessageW(s, SCI_ADDSELECTION, 3, 5);     // "yy"
        SendMessageW(s, SCI_ADDSELECTION, 6, 8);     // "zz"
        g_multiCursor.insertNumbering(s, 1, 1, false);
        g_stNumReplace = doc->content() == "1\n2\n3" && EditorTextOf(doc) == "1\n2\n3" &&
                         NumberingSelftestCarets(s) == std::vector<int>{1, 3, 5};
        g_numberingDetail +=
            L"[replace] content=" + core::utf8ToWide(doc->content()) + L"\n";
        // —— 路由防御：单光标 / 无文档 no-op（不弹对话框、同步返回）——
        g_multiCursor.testKeyDown(s, VK_ESCAPE, false, false, false);  // 收缩单光标
        RouteCommand(ui::Command::InsertNumbering);  // 非多光标：DoInsertNumbering 直接返回
        bool guard = doc->content() == "1\n2\n3";    // 文本不变（若误弹模态则超时暴露）
        g_docManager.closeDocument(doc);  // 直调 manager 关闭（doc 自测同款先例）
        RouteCommand(ui::Command::InsertNumbering);  // 无活动编辑器：直接返回
        guard = guard && g_docManager.documentCount() == 0 &&
                g_editors.activeWindow() == nullptr;
        g_stNumGuard = guard;
        PostMessageW(g_mainWindow, kMsgNumberingSelftestStage, 0, 0);  // 阶段 5：TC-M17
    } else if (g_numberingStage == 5) {
        g_numberingStage = 6;
        // —— TC-M17（A2）：多光标 → 打开编号 → 泵内回编辑器 Esc 收缩为单光标 →
        //    对话框 Enter 确定 → 按当时编辑器重新校验失败：不填充、内容不变、
        //    对话框关闭 ——
        g_docManager.newDocument();
        core::Document* doc = g_docManager.activeDocument();
        doc->setContent(kNumberingContent);
        HWND s = g_editors.windowForTest(doc);
        NumberingSelftestLineStartCarets(s);  // 3 空光标（L0/L1/L2 行首）
        const bool multiBefore = editor::MultiCursorHost::active(s);
        RouteCommand(ui::Command::InsertNumbering);  // 非模态：立即返回
        bool ok = multiBefore && g_numberingDialog.active() && IsWindowEnabled(g_mainWindow);
        // 泵内：消息照常流转一小段（对话框打开、主窗口可用），焦点回编辑器
        PumpUntil([] { return false; }, 60);
        if (!IsWindow(g_mainWindow)) return;
        HWND dlg = g_numberingDialog.dialogWindowForTest();
        ok = ok && dlg != nullptr && g_numberingDialog.active();
        {
            ScopedModifierState noMod(false);
            SetFocus(s);  // 非模态：用户回到编辑器
            DispatchKeyLikeMainLoop(s, VK_ESCAPE);  // Esc → 多光标收缩为单光标（主循环分发路径）
        }
        ok = ok && !editor::MultiCursorHost::active(s) && g_numberingDialog.active() &&
             static_cast<int>(SendMessageW(s, SCI_GETSELECTIONS, 0, 0)) == 1;
        // Enter 发到起始值 EDIT（真实路径：焦点在输入框内按 Enter → EDIT 子类化
        // → accept → 同步移除子类化并销毁对话框——调用栈内销毁的稳定性覆盖）
        SendMessageW(g_numberingDialog.startEditForTest(), WM_KEYDOWN, VK_RETURN, 0);
        ok = ok && !g_numberingDialog.active() && IsWindow(g_mainWindow) &&
             IsWindowEnabled(g_mainWindow) && doc->content() == kNumberingContent &&
             EditorTextOf(doc) == kNumberingContent &&
             CountThreadWindowsOfClass(L"QcnoteNumberingDialogWindow") == 0;
        g_stNumCollapsed = ok;
        g_numberingDetail += L"[m17] multiBefore=" + std::to_wstring(multiBefore ? 1 : 0) +
                            L" content=" + core::utf8ToWide(doc->content()) + L" active=" +
                            std::to_wstring(g_numberingDialog.active() ? 1 : 0) + L"\n";
        WriteNumberingSelftestResult();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// M6 主题自动化验证（--selftest-theme[=<结果文件>]）
//
// 断言层次（浅 → 深 → 浅一轮回合）：
//   1) 状态标志与菜单命令路径（RouteCommand(ToggleDarkTheme) = 视图菜单等价）；
//   2) DWMWA_USE_IMMERSIVE_DARK_MODE：主窗口 + 基础对话框 + 查找对话框
//     （DwmGetWindowAttribute 读回）；
//   3) 像素采样：PrintWindow(PW_RENDERFULLCONTENT) 抓离屏窗口（M5 已验证
//     「离屏可见可截图」路径），标题栏/工具栏/内容区（欢迎页）/状态栏四点
//     命中两套 token（浅 #dde2ec/#f2f4f8/#ffffff/#e8ebf1 ↔ 深 #171c24/
//     #232833/#262b34/#1d222b）；
//   4) Scintilla 配色：STYLEGETFORE/BACK、GETCARETFORE、INDICGETFORE/ALPHA
//     按主题重设（编辑区像素经 API 断言——PrintWindow 对子窗口内容的
//     稳定性不作假设）。
// 驱动方式与既有自测一致：kMsgThemeSelftestStage 逐阶段推进，防扰（离屏
// TOOLWINDOW + SW_SHOWNOACTIVATE，全程零可见元素零前台抢占）。
// ---------------------------------------------------------------------------

bool g_stThLightBaseline = false, g_stThLightEditor = false;
bool g_stThDarkApply = false, g_stThDarkPixels = false, g_stThDarkEditor = false;
bool g_stThDialogDwm = false, g_stThSearchDwm = false;
bool g_stThSearchLive = false;  // TC-M20：查找对话框打开期间切主题即时生效（DWM + EDIT 画刷）
bool g_stThBackLight = false, g_stThBackEditor = false;

// PrintWindow + PW_RENDERFULLCONTENT：经 DWM 重定向表面抓取（对「可见但
// 离屏」的自测窗口可用）；无边框自绘窗口 client == 整窗，客户区坐标即位图
// 坐标。outArgb 为 0xAARRGGBB
bool CaptureClientPixel(HWND hwnd, int x, int y, uint32_t& outArgb) {
    RECT rc{};
    if (!hwnd || !GetClientRect(hwnd, &rc)) return false;
    if (x < 0 || y < 0 || x >= rc.right || y >= rc.bottom) return false;
    HDC wndDc = GetDC(hwnd);
    if (!wndDc) return false;
    HDC mem = CreateCompatibleDC(wndDc);
    HBITMAP bmp = CreateCompatibleBitmap(wndDc, rc.right, rc.bottom);
    bool ok = false;
    if (mem && bmp) {
        const HGDIOBJ old = SelectObject(mem, bmp);
        ok = PrintWindow(hwnd, mem, PW_RENDERFULLCONTENT) != FALSE;
        const COLORREF px = ok ? GetPixel(mem, x, y) : CLR_INVALID;
        if (px == CLR_INVALID) {
            ok = false;
        } else {
            outArgb = 0xFF000000u | ((px & 0xFFu) << 16) | (px & 0xFF00u) |
                      ((px >> 16) & 0xFFu);
        }
        SelectObject(mem, old);
    }
    if (bmp) DeleteObject(bmp);
    if (mem) DeleteDC(mem);
    ReleaseDC(hwnd, wndDc);
    return ok;
}

// 四点采样（标题栏/工具栏/内容区/状态栏）与期望色比对；不匹配记明细。
// 首帧竞态防御：窗口刚显示时 DWM 重定向表面可能尚未合成（抓到纯黑），
// 逐样泵消息 + 300ms 内重试；纯黑不是任何 token 色，重试不吞真回归
bool SampleThemePixels(uint32_t titleExp, uint32_t toolbarExp, uint32_t contentExp,
                       uint32_t statusExp) {
    RECT client{};
    GetClientRect(g_mainWindow, &client);
    const UINT dpi = ui::WindowDpi(g_mainWindow);
    const int capH = ui::Scale(ui::metrics::CaptionHeight, dpi);
    const int toolH = ui::Scale(ui::toolbar_metrics::Height, dpi);
    const int statH = ui::Scale(ui::statusbar_metrics::Height, dpi);
    struct Sample {
        const char* name;
        POINT pt;
        uint32_t expected;
    };
    const Sample samples[] = {
        {"titleBar", {client.right / 2, capH / 2}, titleExp},
        {"toolbar", {client.right / 2, capH + toolH / 2}, toolbarExp},
        {"content", {client.right / 2, capH + toolH + ui::Scale(30, dpi)}, contentExp},
        {"statusBar", {client.right / 2, client.bottom - statH / 2}, statusExp},
    };
    bool ok = true;
    for (const Sample& s : samples) {
        uint32_t got = 0;
        bool captured = false;
        bool match = false;
        for (int attempt = 0; attempt < 30 && !match; ++attempt) {
            UpdateWindow(g_mainWindow);  // 同步刷新后采样
            captured = CaptureClientPixel(g_mainWindow, s.pt.x, s.pt.y, got);
            match = captured && (got & 0xFFFFFFu) == (s.expected & 0xFFFFFFu);
            if (!match) {
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                Sleep(10);
            }
        }
        ok = ok && match;
        wchar_t buf[128];
        swprintf_s(buf, L"[%hs] exp=%06X got=%06X captured=%d\n", s.name,
                   static_cast<unsigned>(s.expected & 0xFFFFFFu),
                   static_cast<unsigned>(got & 0xFFFFFFu), captured ? 1 : 0);
        g_themeDetail += buf;
    }
    return ok;
}

// 文档列表面板真实 WM_PAINT 终态像素采样（闪烁修复 R2：面板绘制隔离接线守卫）。
// WM_PAINT 在面板可见时先把面板矩形排除出标题栏/Tab/工具栏的剪裁区、恢复后由
// 面板独占绘制——若恢复遗漏，面板区域无任何组件落笔（TitleBar 清底亦被排除），
// 采样不到面板配色；排除矩形若偏大，右缘分隔线亦画不到。三点采样：活动行右缘
//（文字区外）= toolbarBackground、条目下方空白 = titleBarBackground、右缘 1px =
// border（期望色恒经 CurrentPalette 取，主题无关）。采样手法与首帧竞态防御对齐
// SampleThemePixels（UpdateWindow 同步重绘 → PrintWindow 抓取 → 逐样泵消息重试）
bool SampleDocListPanelPixels() {
    const ui::DocListGeometry geo = g_docList.geometryForTest();
    const int active = g_docList.activeIndex();
    if (active < 0 || active >= static_cast<int>(geo.items.size()) ||
        geo.panel.right <= geo.panel.left) {
        return false;
    }
    const ui::ThemePalette& pal = ui::CurrentPalette();
    const RECT& row = geo.items[static_cast<size_t>(active)];
    const int rowCy = static_cast<int>(row.top + row.bottom) / 2;
    // 右缘内缩 6 < RightPadding(10)：采样点恒落在标签矩形（右界 = row.right −
    // RightPadding）之外的右内边距区，与条目文件名长度无关（超长名 DT_END_ELLIPSIS
    // 亦止于标签右界）
    const int inset = ui::Scale(6, ui::WindowDpi(g_mainWindow));
    struct Sample {
        const char* name;
        POINT pt;
        uint32_t expected;
    };
    const Sample samples[] = {
        {"activeRow", {static_cast<LONG>(static_cast<int>(row.right) - inset), rowCy},
         pal.toolbarBackground},
        {"panelBg",
         {static_cast<LONG>((static_cast<int>(geo.panel.left) +
                             static_cast<int>(geo.panel.right)) /
                            2),
          static_cast<LONG>(static_cast<int>(geo.panel.top) + 5 * geo.itemHeight +
                            geo.itemHeight / 2)},
         pal.titleBarBackground},
        {"separator", {static_cast<LONG>(static_cast<int>(geo.panel.right) - 1), rowCy},
         pal.border},
    };
    bool ok = true;
    for (const Sample& s : samples) {
        uint32_t got = 0;
        bool captured = false;
        bool match = false;
        for (int attempt = 0; attempt < 30 && !match; ++attempt) {
            UpdateWindow(g_mainWindow);  // 同步刷新后采样
            captured = CaptureClientPixel(g_mainWindow, s.pt.x, s.pt.y, got);
            match = captured && (got & 0xFFFFFFu) == (s.expected & 0xFFFFFFu);
            if (!match) {
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
                Sleep(10);
            }
        }
        ok = ok && match;
        wchar_t buf[128];
        swprintf_s(buf, L"[%hs] exp=%06X got=%06X captured=%d\n", s.name,
                   static_cast<unsigned>(s.expected & 0xFFFFFFu),
                   static_cast<unsigned>(got & 0xFFFFFFu), captured ? 1 : 0);
        g_docListDetail += buf;
    }
    return ok;
}

// Scintilla 当前配色按期望 token 断言（编辑器 API 读回；比像素更稳定）
bool CheckEditorThemeColors(uint32_t foreExp, uint32_t backExp, uint32_t caretExp,
                            uint32_t indicMatchExp, int indicAlphaExp,
                            uint32_t indicBorderExp) {
    core::Document* doc = g_docManager.activeDocument();
    HWND sci = g_editors.windowForTest(doc);
    if (!sci) return false;
    const auto colorOf = [](LRESULT c) {
        return static_cast<uint32_t>((c & 0xFFu) << 16) | (c & 0xFF00u) |
               ((c >> 16) & 0xFFu);
    };
    const LRESULT fore = SendMessageW(sci, SCI_STYLEGETFORE, STYLE_DEFAULT, 0);
    const LRESULT back = SendMessageW(sci, SCI_STYLEGETBACK, STYLE_DEFAULT, 0);
    const LRESULT caret = SendMessageW(sci, SCI_GETCARETFORE, 0, 0);
    const LRESULT ind8 = SendMessageW(sci, SCI_INDICGETFORE,
                                      editor::kIndicatorSearchMatch, 0);
    const LRESULT ind8a = SendMessageW(sci, SCI_INDICGETALPHA,
                                       editor::kIndicatorSearchMatch, 0);
    const LRESULT ind9 = SendMessageW(sci, SCI_INDICGETFORE,
                                      editor::kIndicatorSearchCurrent, 0);
    // 选区同文高亮 indicator 10（TC-S11，需求-选区相同文本高亮）：fore =
    // 当前色板 selectionBackground、alpha 固定 0x55（约 1/3 透明）、形状
    // ROUNDBOX（形状为非颜色线索；深浅两主题各自断言，色随 token 派生）
    const uint32_t selBackExp = ui::CurrentPalette().selectionBackground & 0xFFFFFFu;
    const LRESULT ind10 = SendMessageW(sci, SCI_INDICGETFORE,
                                       editor::kIndicatorSelectionOccurrence, 0);
    const LRESULT ind10a = SendMessageW(sci, SCI_INDICGETALPHA,
                                        editor::kIndicatorSelectionOccurrence, 0);
    const LRESULT ind10s = SendMessageW(sci, SCI_INDICGETSTYLE,
                                        editor::kIndicatorSelectionOccurrence, 0);
    const auto u = [](LRESULT c) -> unsigned {
        return static_cast<unsigned>(c & 0xFFFFFFu);
    };
    const bool ok = colorOf(fore) == (foreExp & 0xFFFFFFu) &&
                    colorOf(back) == (backExp & 0xFFFFFFu) &&
                    colorOf(caret) == (caretExp & 0xFFFFFFu) &&
                    colorOf(ind8) == (indicMatchExp & 0xFFFFFFu) &&
                    ind8a == indicAlphaExp &&
                    colorOf(ind9) == (indicBorderExp & 0xFFFFFFu) &&
                    colorOf(ind10) == selBackExp &&
                    ind10a == 0x55 && ind10s == INDIC_ROUNDBOX;
    wchar_t buf[160];
    swprintf_s(buf, L"[editor] fore=%06X back=%06X caret=%06X i8=%06X a8=%d i9=%06X "
                    L"i10=%06X(exp %06X) a10=%d s10=%d\n",
               u(fore), u(back), u(caret), u(ind8), static_cast<int>(ind8a), u(ind9),
               u(ind10), selBackExp, static_cast<int>(ind10a),
               static_cast<int>(ind10s));
    g_themeDetail += buf;
    return ok;
}

void WriteThemeSelftestResult() {
    std::error_code ec;
    std::filesystem::path out(g_selftestThemeOut);
    if (g_selftestThemeOut.empty()) {
        out = std::filesystem::current_path(ec) / "qcnote-theme-selftest.txt";
    }
    const std::pair<const char*, bool*> named[] = {
        {"light baseline: flag off + main-window DWM dark attr false + pixel hits "
         "(#dde2ec/#f2f4f8/#ffffff/#e8ebf1)",
         &g_stThLightBaseline},
        {"light baseline: editor style/indicator colors from light palette",
         &g_stThLightEditor},
        {"toggle to dark via menu command: flag flips + DWM dark attr true",
         &g_stThDarkApply},
        {"dark pixels hit tokens (#171c24/#232833/#262b34/#1d222b)",
         &g_stThDarkPixels},
        {"dark editor: back/fore/caret/indicator 8+9 reconfigured", &g_stThDarkEditor},
        {"base dialog popup inherits DWM dark attribute in dark theme",
         &g_stThDialogDwm},
        {"search dialog popup + its DWM dark attribute in dark theme",
         &g_stThSearchDwm},
        {"TC-M20 open search dialog follows live theme toggles (DWM attr + edit brush color)",
         &g_stThSearchLive},
        {"toggle back to light: pixels return to light tokens", &g_stThBackLight},
        {"light editor colors restored after toggling back", &g_stThBackEditor},
    };
    bool all = true;
    std::ofstream f(out, std::ios::trunc);
    for (const auto& [name, flag] : named) {
        f << "scenario=" << name << ": " << (*flag ? "PASS" : "FAIL") << "\n";
        all = all && *flag;
    }
    f << "overall: " << (all ? "PASS" : "FAIL") << "\n";
    f.close();
    std::ofstream detail(std::filesystem::path(out).wstring() + L".detail.txt",
                         std::ios::trunc);
    detail << core::wideToUtf8(g_themeDetail);
    detail.close();
}

void RunThemeSelftestStage() {
    if (!g_mainWindow) return;
    const auto& light = ui::LightPalette();
    const auto& dark = ui::DarkPalette();

    if (g_themeStage == 0) {
        g_themeStage = 1;
        // —— 浅色基线（无文档 → 欢迎页内容区可采样）——
        g_stThLightBaseline = !ui::IsDarkTheme() &&
                              !ui::QueryImmersiveDark(g_mainWindow) &&
                              SampleThemePixels(light.titleBarBackground,
                                                light.toolbarBackground,
                                                light.contentBackground,
                                                light.statusBarBackground);
        // 建文档：编辑器实例配色断言（浅色 token）
        g_docManager.newDocument();
        g_stThLightEditor = CheckEditorThemeColors(
            light.textPrimary, light.contentBackground, light.accent,
            light.searchMatch, static_cast<int>(light.searchMatch >> 24),
            light.searchMatchBorder);
        PostMessageW(g_mainWindow, kMsgThemeSelftestStage, 0, 0);
    } else if (g_themeStage == 1) {
        g_themeStage = 2;
        // —— 切深色（真实命令路径：与视图菜单同一 RouteCommand）——
        RouteCommand(ui::Command::ToggleDarkTheme);
        g_stThDarkApply = ui::IsDarkTheme() && ui::QueryImmersiveDark(g_mainWindow);
        // 关文档回欢迎页：内容区为父窗口绘制（欢迎页 contentBackground）
        g_docManager.closeDocument(g_docManager.activeDocument());
        g_stThDarkPixels = g_stThDarkApply &&
                           SampleThemePixels(dark.titleBarBackground,
                                             dark.toolbarBackground,
                                             dark.contentBackground,
                                             dark.statusBarBackground);
        // 再建文档：编辑器配色按深色 token 重设
        g_docManager.newDocument();
        g_stThDarkEditor = CheckEditorThemeColors(
            dark.textPrimary, dark.contentBackground, dark.accent, dark.searchMatch,
            static_cast<int>(dark.searchMatch >> 24), dark.searchMatchBorder);
        // 基础对话框弹出层：深色下创建即挂 DWM 暗色（读回断言）
        {
            ui::DialogSpec spec;
            spec.title = L"主题自测";
            spec.message = L"深色主题弹出层 DWM 属性采样。";
            spec.buttons.push_back({L"确定", 1, true});
            spec.escId = 1;
            g_dialogHost.onOpened = [] {
                g_stThDialogDwm = ui::QueryImmersiveDark(
                    g_dialogHost.dialogWindowForTest());
                if (HWND h = g_dialogHost.dialogWindowForTest()) {
                    PostMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
                }
            };
            g_dialogHost.showModal(g_mainWindow, spec);
            g_dialogHost.onOpened = nullptr;
        }
        PostMessageW(g_mainWindow, kMsgThemeSelftestStage, 0, 0);
    } else if (g_themeStage == 2) {
        g_themeStage = 3;
        // —— TC-M20：深色下打开查找对话框（非模态）→ 采样 DWM → 切浅色 → 对话框
        //    DWM 属性与 EDIT 画刷色同步 → 切回深色再断言 → Esc 关闭（不再依赖
        //    onOpened 内同步 Esc；对话框打开期间不调用 SampleThemePixels）——
        HWND s = g_editors.activeWindow();
        SendMessageW(s, SCI_SETSEL, 0, 0);
        RouteCommand(ui::Command::FindDialog);  // 非模态：立即返回（深色下创建）
        HWND d = g_searchDialog.dialogWindowForTest();
        g_stThSearchDwm = g_searchDialog.active() && d != nullptr && ui::QueryImmersiveDark(d);
        // 经对话框窗口过程取 WM_CTLCOLOREDIT 返回的画刷色（EDIT 背景换肤口径）
        const auto editBrushIs = [&](HWND edit, uint32_t expectedArgb) {
            HDC dc = GetDC(d);
            if (!dc) return false;
            const LRESULT r = SendMessageW(d, WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc),
                                           reinterpret_cast<LPARAM>(edit));
            LOGBRUSH lb{};
            const bool ok = GetObjectW(reinterpret_cast<HGDIOBJ>(r), sizeof(lb), &lb) != 0 &&
                            lb.lbColor == ui::ToColorRef(expectedArgb) &&
                            GetBkColor(dc) == ui::ToColorRef(expectedArgb);
            ReleaseDC(d, dc);
            return ok;
        };
        bool ok = g_stThSearchDwm;
        // 切浅色：对话框打开期间切主题（ApplyThemeToWindowTree → onThemeChanged）
        RouteCommand(ui::Command::ToggleDarkTheme);
        ok = ok && IsWindow(d) && g_searchDialog.active() && !ui::QueryImmersiveDark(d) &&
             editBrushIs(g_searchDialog.findEditForTest(), light.contentBackground) &&
             editBrushIs(g_searchDialog.replaceEditForTest(), light.contentBackground);
        const bool lightOk = ok;
        // 切回深色再断言
        RouteCommand(ui::Command::ToggleDarkTheme);
        ok = ok && IsWindow(d) && g_searchDialog.active() && ui::QueryImmersiveDark(d) &&
             editBrushIs(g_searchDialog.findEditForTest(), dark.contentBackground) &&
             editBrushIs(g_searchDialog.replaceEditForTest(), dark.contentBackground);
        g_stThSearchLive = ok;
        // Esc 发到查找框 EDIT（真实路径：EDIT 子类化内同步关闭；焦点回编辑器）
        SendMessageW(g_searchDialog.findEditForTest(), WM_KEYDOWN, VK_ESCAPE, 0);
        g_stThSearchLive = g_stThSearchLive && !g_searchDialog.active() && IsWindow(g_mainWindow) &&
                           GetFocus() == s;
        g_themeDetail += L"[tc-m20] light=" + std::to_wstring(lightOk ? 1 : 0) +
                         L" dark=" + std::to_wstring(ok ? 1 : 0) + L"\n";
        PostMessageW(g_mainWindow, kMsgThemeSelftestStage, 0, 0);
    } else if (g_themeStage == 3) {
        g_themeStage = 4;
        // —— 切回浅色：像素/编辑器全部回到浅 token ——
        RouteCommand(ui::Command::ToggleDarkTheme);
        g_docManager.closeDocument(g_docManager.activeDocument());
        g_stThBackLight =
            !ui::IsDarkTheme() && !ui::QueryImmersiveDark(g_mainWindow) &&
            SampleThemePixels(light.titleBarBackground, light.toolbarBackground,
                              light.contentBackground, light.statusBarBackground);
        g_docManager.newDocument();
        g_stThBackEditor = CheckEditorThemeColors(
            light.textPrimary, light.contentBackground, light.accent,
            light.searchMatch, static_cast<int>(light.searchMatch >> 24),
            light.searchMatchBorder);
        WriteThemeSelftestResult();
        PostMessageW(g_mainWindow, WM_CLOSE, 0, 0);
    }
}

// ---------------------------------------------------------------------------
// M4-B 启动恢复（会话 → 几何 → 显示 → 草稿 → 冲突决策）+ 状态采样钩子
// ---------------------------------------------------------------------------

/// 文件存在性预检注入（parseSession）：缺失/目录按坏条目静默跳过（C1）
bool SessionFileProbe(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec) && std::filesystem::is_regular_file(path, ec);
}

/// 磁盘状态查询注入（恢复分类）：url → 磁盘加载归一化内容（LF、无 BOM）的
/// SHA-256；缺失/不可读 nullopt（LocalStorage 读 + sha256Hex，与写入侧同源）
std::optional<std::string> DiskHashOf(const std::filesystem::path& path) {
    const core::LocalStorage storage;
    auto loaded = storage.read(path, std::nullopt);
    if (!loaded) return std::nullopt;
    return core::sha256Hex(loaded->content);
}

/// 应用单条草稿恢复计划；返回落位文档（代开失败返回 nullptr）
core::Document* ApplyDraftRestorePlan(const core::DraftRestorePlan& plan) {
    if (plan.target == core::DraftRestorePlan::Target::ApplyToUrlDoc) {
        core::Document* doc = g_docManager.documentForPath(plan.url);
        if (!doc) {
            // 会话未打开该文件：代开（自动识别编码；打开失败按计划落空处理）
            auto opened = g_docManager.openPath(plan.url);
            if (opened) doc = *opened;
        }
        if (!doc) return nullptr;
        // 光标先设（Document 只钳负值，上界在此钳到草稿内容长度），setContent
        // 触发的 documentContentChanged → 编辑器重装时按文档光标落位（单次同步）
        doc->setCursorPosition(std::min(plan.entry.cursor,
                                        static_cast<int>(plan.entry.content.size())));
        doc->setContent(plan.entry.content);  // 应用为未保存修改（置脏 → ●）
        return doc;
    }
    // 未命名重建：沿用记录显示名（编号器跳占用），插入位置钳制后按位插入
    const int index = core::DraftCacheManager::clampInsertIndex(
        plan.insertIndex, static_cast<int>(g_docManager.documentCount()));
    core::Document* doc = g_docManager.restoreUntitledDraft(plan.entry.untitledName, index);
    // 光标先设、内容后写：setContent 触发的 documentContentChanged → 编辑器
    // 重装时按文档光标落位（与 ApplyToUrlDoc 分支同一次序，单次同步）
    doc->setCursorPosition(std::min(plan.entry.cursor,
                                    static_cast<int>(plan.entry.content.size())));
    doc->setRestoredUntitledContent(plan.entry.content); // 空恢复副本也要在启动收口续写
    return doc;
}

/// 草稿恢复后的手动语言恢复（代码着色 T3 接线，T2 接线点）：草稿条目本身
/// 不含语言，按计划条目的 uid（草稿主键，文件与未命名条目均携带）在会话
/// 文档条目中找同 uid 者取 N\language 应用（恢复重建的未命名文档 uid 为新
/// 生成值，不能按 doc->uid() 匹配——两侧旧 uid 在 plan.entry 与会话条目对齐）。
/// 文件条目会话侧 uid 为空（不落盘）→ 不命中，其语言已由 openPath 循环经
/// URL 条目应用，无重复路径；无键/未命中零动作（自动识别语义）
void ApplyDraftPlanLanguage(const core::DraftRestorePlan& plan, core::Document* doc,
                            const core::SessionData& session) {
    if (!doc || plan.entry.uid.empty()) return;
    for (const auto& entry : session.documents) {
        if (!entry.uid.empty() && entry.uid == plan.entry.uid) {
            core::SessionManager::applySessionLanguage(doc, entry);
            return;
        }
    }
}

/// 草稿冲突汇总对话框（DEC-006 单框汇总；标题/文案按 M4-B 需求）。
/// @return 1=恢复 2=丢弃 0=未决（Esc——条目保留在缓存目录，下次启动再问）
int ShowDraftConflictDialog(const std::vector<core::DraftConflict>& conflicts) {
    ui::DialogSpec spec;
    spec.title = L"检测到未恢复的草稿";
    spec.message = L"下列文件在上次退出时有未保存的修改，可以恢复为未保存的修改或丢弃：\n";
    for (const core::DraftConflict& c : conflicts) {
        spec.message += L"\n" + c.displayName;
        spec.message += c.missing ? L"（文件已不存在）" : L"（文件已被其他程序修改）";
    }
    spec.widthLogical = 440;  // 旧 QML 草稿冲突框同宽
    spec.buttons.push_back({L"恢复", 1, true});
    spec.buttons.push_back({L"丢弃", 2, false});
    spec.escId = 0;  // Esc = 稍后处理：不动作（旧版同款，下次启动再次提示）
    return g_dialogHost.showModal(g_mainWindow, spec);
}

struct DeferredListResult {
    std::expected<core::LocalObservedRead, core::StorageError> loaded;
    std::optional<core::DraftEntry> draft;
    std::string diskHash; // 只有需要草稿比较时计算
    std::string draftHash; // 交接只清理已成功再落盘的原正文
    bool draftMatchesDisk = false; // 后台对正规化正文逐字节比较，非基线哈希判断
};
std::shared_ptr<DetachedUiWork<DeferredListResult>> g_deferredListWorker;

void StopDeferredListRestore(bool userCancelled) {
    if (g_deferredListWorker) g_deferredListWorker->stop.request_stop();
    g_deferredListWorker.reset();
    if (g_restoreTestGate) SetEvent(g_restoreTestGate.get());
    g_restoreTestGate.reset();
    g_menuState.documentListRestore = false;
    if (g_mainWindow) KillTimer(g_mainWindow, kTimerListSessionRestore);
    if (userCancelled) {
        TriggerSessionSave();
        ListIoNotice(L"已暂停文档列表恢复", L"未处理的引用已保留，下次启动时可继续恢复。");
    }
}

void StartDeferredListRestore(HWND hwnd) {
    if (g_deferredListRestores.empty()) return;
    if (ListIoSelftestActive() && g_listIoTestHoldRestore) {
        if (const HANDLE handle = CreateEventW(nullptr, TRUE, FALSE, nullptr))
            g_restoreTestGate = std::shared_ptr<void>(handle, [](void* h) { CloseHandle(h); });
    }
    if (SetTimer(hwnd, kTimerListSessionRestore, 30, nullptr))
        g_menuState.documentListRestore = true;
}

int ChooseDeferredDraftConflict(const std::filesystem::path& url, const core::Document* doc) {
    ui::DialogSpec spec;
    spec.title = L"检测到未恢复的草稿";
    spec.message = url.filename().native();
    spec.message += doc && doc->modified()
        ? L" 当前已有未保存的修改。\n恢复为独立文档，不会覆盖当前标签或磁盘文件。"
        : L" 的磁盘内容或当前基线与草稿不匹配。\n恢复为独立文档，不会覆盖磁盘文件。";
    spec.buttons = {{L"恢复为副本", 1, true}, {L"丢弃草稿", 2, false}, {L"稍后", 0, false}};
    spec.escId = 0;
    if (ListIoSelftestActive()) {
        ++g_listIoDraftConflicts;
        ListIoNotice(spec.title, spec.message);
        return g_listIoTestDraftChoice;
    }
    return g_dialogHost.showModal(g_mainWindow, spec);
}

void ApplyDeferredListDraft(const core::SessionDocumentEntry& entry,
                            const std::filesystem::path& draftFile, DeferredListResult& result,
                            core::Document*& doc, bool matchesDocumentBaseline) {
    if (!result.draft || !SameSessionPath(result.draft->url, entry.url)) {
        g_postponedListRestores.push_back(entry); // 无法读取或核对，不碰原缓存
        return;
    }
    auto& draft = *result.draft;
    if (result.draftMatchesDisk) {
        // 同 URL 已有完整正文；旧草稿即使记录了不同基线，也没有未保存差异。
        // 只清理当前这份缓存，不修改已打开标签（可能另有未保存内容）。
        std::error_code ec;
        std::filesystem::remove(draftFile, ec);
        if (ec) g_postponedListRestores.push_back(entry);
        return;
    }
    core::Document* target = doc;
    const bool safeApply = doc && !doc->modified() && matchesDocumentBaseline
        && !result.diskHash.empty() && result.diskHash == draft.baselineHash;
    if (!safeApply) {
        const int choice = ChooseDeferredDraftConflict(entry.url, doc);
        if (choice == 2) {
            std::error_code ec;
            std::filesystem::remove(draftFile, ec);
            if (ec) g_postponedListRestores.push_back(entry);
            return;
        }
        if (choice != 1) {
            // 即使当前 URL 已打开，也要保留独立引用：用户仍可能关闭或另存当前标签。
            g_postponedListRestores.push_back(entry);
            return;
        }
        target = g_docManager.restoreUntitledDraft(entry.url.filename().native(), -1);
        core::SessionManager::applySessionLanguage(target, entry);
        if (!doc) doc = target;
    }
    auto retired = g_drafts->trackRestoredDraft(*target, draftFile, std::move(result.draftHash));
    g_deferredDraftHandoffs.push_back({entry, std::move(retired)});
    target->setCursorPosition((std::min)(draft.cursor, static_cast<int>(draft.content.size())));
    if (target->url().empty() && draft.content.empty()) {
        target->setRestoredUntitledContent(std::move(draft.content));
        // 新建空副本没有正文变化事件，但确有待保存的恢复内容。
        g_drafts->onContentChanged(target, NowMs());
    } else {
        target->setContent(std::move(draft.content));
    }
}

void TickDeferredListRestore() {
    if (!g_menuState.documentListRestore || UiLocked() || g_deferredListRestores.empty()) return;
    try {
        auto& pending = g_deferredListRestores.front(); // UI 独有；后台只拿拷贝
        core::Document* doc = g_docManager.documentForPath(pending.entry.url);
        // 先接管现有标签的监测，随后恢复光标等元数据不会走普通同步 stat。
        if (doc && !doc->fromDocumentList()) {
            RegisterImportedWatch(*doc, std::nullopt);
            doc->markFromDocumentList();
        }
        const auto draftFile = pending.draftFiles.empty() ? std::filesystem::path{}
                                                        : pending.draftFiles.front();
        if (!g_deferredListWorker && (!doc || !draftFile.empty())) {
            g_deferredListWorker = StartDetachedUiWork(
                [url = pending.entry.url, encoding = pending.entry.encoding,
                 draftFile, gate = g_restoreTestGate](std::stop_token stop) {
                    if (gate) WaitForSingleObject(gate.get(), 10000);
                    DeferredListResult out{
                        core::LocalStorage::readObserved(ObservedIoPath(url), encoding, {}, stop, false)};
                    if (!stop.stop_requested() && !draftFile.empty()) {
                        out.draft = core::DraftCacheManager::readEntry(draftFile);
                        if (out.draft) {
                            if (out.loaded && out.loaded->data && !out.loaded->bodyError) {
                                const auto& disk = out.loaded->data->content;
                                out.draftMatchesDisk = disk == out.draft->content;
                                if (!out.draftMatchesDisk)
                                    out.diskHash = core::sha256Hex(disk);
                            }
                            if (!out.draftMatchesDisk)
                                out.draftHash = core::sha256Hex(out.draft->content);
                        }
                    }
                    return out;
                });
            return;
        }
        if (g_deferredListWorker) {
            if (!g_deferredListWorker->ready.load(std::memory_order_acquire)) return;
            auto finished = std::exchange(g_deferredListWorker, {});
            if (!finished->value) throw std::runtime_error("session restore worker failed");
            auto& result = *finished->value;
            bool matchesDocumentBaseline = doc && result.loaded && result.loaded->data
                && doc->baselineMatches(result.loaded->data->content);
            if (!doc && result.loaded && result.loaded->data) {
                doc = g_docManager.insertListDocument(
                    pending.entry.url, std::move(*result.loaded->data),
                    DeferredListPosition(pending.entry.position), false,
                    [&](core::Document& staged) {
                        staged.setCursorPosition((std::min)(pending.entry.cursor,
                            static_cast<int>(staged.content().size())));
                        core::SessionManager::applySessionLanguage(&staged, pending.entry);
                        RegisterImportedWatch(staged, result.loaded->observation.stat);
                        g_startupTabPositions.emplace(staged.uid(), pending.entry.position);
                    });
                matchesDocumentBaseline = true; // 同一个后台读取结果已作为新标签基线
            }
            if (!draftFile.empty()) {
                ApplyDeferredListDraft(pending.entry, draftFile, result, doc, matchesDocumentBaseline);
                pending.draftFiles.pop_front();
            }
        }
        if (doc && !doc->url().empty())
            g_startupTabPositions.try_emplace(doc->uid(), pending.entry.position);
        if (doc) {
            const bool followSession = g_activeChangeRevision == g_deferredActiveRevision;
            const bool wanted = !doc->url().empty() && g_deferredSessionActive
                && SameSessionPath(doc->url(), *g_deferredSessionActive);
            const bool fallback = !g_deferredActiveSatisfied && !doc->url().empty()
                && pending.entry.position > g_deferredActivePosition;
            if (!g_docManager.activeDocument() || (followSession && (wanted || fallback))) {
                g_docManager.setActiveDocument(doc);
                if (followSession) g_deferredActiveRevision = g_activeChangeRevision;
            }
            if (wanted) g_deferredActiveSatisfied = true;
            if (fallback) g_deferredActivePosition = pending.entry.position;
        }
        if (pending.draftFiles.empty())
            g_deferredListRestores.pop_front(); // “稍后”从工作队列消费，仍持久化原引用
        if (g_deferredListRestores.empty()) {
            StopDeferredListRestore();
            if (g_postponedListRestores.empty() && g_deferredDraftHandoffs.empty())
                g_startupTabPositions.clear();
        }
        TriggerSessionSave();
    } catch (const std::exception&) {
        StopDeferredListRestore(); // 保留尚未处理的引用；不要在本轮重复提交
        ListIoNotice(L"文档列表恢复中断", L"未处理的引用已保留。");
    }
}

/// 枚举全部显示器工作区（validateGeometry 的 screens 注入）
std::vector<RECT> CollectWorkAreas() {
    std::vector<RECT> areas;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR, HDC, LPRECT rect, LPARAM lp) -> BOOL {
            reinterpret_cast<std::vector<RECT>*>(lp)->push_back(*rect);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&areas));
    return areas;
}

/// 默认几何：1000×640（主屏 DPI 换算）居中于主屏工作区（首启/几何离屏回退）
core::WindowGeometry DefaultGeometry() {
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const UINT dpi = ui::WindowDpi(nullptr);
    core::WindowGeometry geom;
    geom.width = ui::Scale(kInitialWidthLogical, dpi);
    geom.height = ui::Scale(kInitialHeightLogical, dpi);
    geom.x = work.left + ((work.right - work.left) - geom.width) / 2;
    geom.y = work.top + ((work.bottom - work.top) - geom.height) / 2;
    geom.maximized = false;
    return geom;
}

/// 启动恢复（窗口显示前执行文档/几何恢复，显示后执行草稿恢复与冲突决策）。
/// 时序（对齐旧 Main.qml Component.onCompleted + M4-A 执行计划）：
///  1) parseSession（存在性预检注入）→ 按序 openPath（forced=记录编码）→
///     逐文档光标钳制恢复 → active 命中激活 / 未命中激活最后成功文档；
///  2) validateGeometry（真实屏幕工作区）→ 应用或默认 1000×640 居中；
///     先几何后最大化标志；
///  3) wordWrap 恢复（全局开关）；
///  4) ShowWindow（此前不可见——避免几何跳变闪烁）；
///  5) restore(drafts) 执行恢复计划；conflicts 非空 → 冲突汇总对话框 →
///     resolveConflicts 执行；激活按 activatedRestoredIndex / activateFirst；
///  6) 解除恢复屏蔽 → 恢复的脏文档按新 uid 种子入草稿防抖（旧版「续写」
///     语义：崩溃安全窗回到 1s）→ 统一 persistNow 一次（首启也写 [window]）。
void RestoreAtStartup(HWND hwnd) {
    g_restoring = true;

    const core::SessionData session = core::SessionManager::parseSession(
        g_paths.iniPath, &SessionFileProbe);

    // —— [editor] darkTheme（E5）：先于文档打开与窗口显示——编辑器实例 configure
    //    与 DWM/滚动条属性都按目标主题一次就位，无浅→深跳变闪烁
    if (session.darkTheme && *session.darkTheme) {
        SetDarkTheme(true);
    }

    // —— [editor] wordWrap（先于文档打开：新编辑器实例 configure 时继承）——
    if (session.wordWrap) {
        g_wordWrap = *session.wordWrap;
        g_editors.setWordWrap(g_wordWrap);
        g_toolbar.setWrapEnabled(g_wordWrap);  // F2：会话恢复后按钮激活态一致
        RefreshMenuState();
    }

    // —— [editor] lineNumbers（同款先于文档打开；无记录保持默认显示）——
    if (session.lineNumbers) {
        g_lineNumbers = *session.lineNumbers;
    }
    g_editors.setLineNumbers(g_lineNumbers);  // 此时无实例：仅落标志，后续 configure 继承

    // —— [editor] autoIndent（回车自动缩进；无记录保持默认开启）——
    if (session.autoIndent) {
        g_autoIndent = *session.autoIndent;
    }
    g_editors.setAutoIndent(g_autoIndent);  // 仅落标志：SCN_CHARADDED 处理时读取

    // —— [editor] docListVisible/docListWidth（文档列表面板；无记录保持默认
    //    隐藏/200）。先 setVisible/setWidthLogical（未布局时仅钳下限，不会被误
    //    钳），随后 WM_CREATE 的初始 UpdateContentLayout 与此处几何应用的
    //    WM_SIZE → UpdateContentLayout 首次 layout 自然施加上界钳制（内容区宽/3
    //    ——恢复侧上限钳制闭环）；菜单勾选态随 RefreshMenuState 自然同步 ——
    g_docList.setVisible(session.docListVisible.value_or(false));
    g_docList.setWidthLogical(
        session.docListWidth.value_or(ui::doclist_metrics::DefaultWidth));

    // —— [editor] fontName/fontSize（编辑区字体；无记录保持默认 Consolas 11pt）。
    //    族名经 CanonicalFontFamily 归一：命中则取枚举拼写（后续字体对话框
    //    预填/比较口径一致），未命中（未安装，便携/跨机器 ini）保持默认
    //    Consolas（DEC-003）；字号钳 [6,72]。此时无编辑器实例：仅落值，
    //    后续 configure 继承 ——
    {
        editor::FontSpec f{editor::kDefaultFontFamily, editor::editor_metrics::FontPt};
        if (session.fontName) {
            if (const auto canon = ui::CanonicalFontFamily(core::utf8ToWide(*session.fontName))) {
                f.family = core::wideToUtf8(*canon);
            }
        }
        if (session.fontSize) {
            f.sizePt = std::clamp(*session.fontSize, ui::fontdialog_metrics::FontSizeMin,
                                  ui::fontdialog_metrics::FontSizeMax);
        }
        g_font = f;
        g_editors.setFont(g_font);  // 此时无实例：仅落值，后续 configure 继承
    }

    // —— 1) 文档按序打开 + 光标恢复 + 手动语言恢复 ——
    for (const auto& entry : session.documents) {
        if (entry.fromDocumentList && !entry.url.empty())
            g_deferredListRestores.push_back({entry, {}});
    }
    const bool hasDeferred = !g_deferredListRestores.empty();
    core::Document* lastSuccess = nullptr;
    for (const auto& entry : session.documents) {
        if (entry.url.empty() || entry.fromDocumentList) continue;
        auto opened = g_docManager.openPath(entry.url, entry.encoding);
        if (!opened) continue;  // 打开失败静默跳过（C1：零弹错）
        core::Document* doc = *opened;
        // 光标：钳上界（Document 只钳负值）；编辑器经 reloadFromDocument 同步
        doc->setCursorPosition(std::min(entry.cursor,
                                        static_cast<int>(doc->content().size())));
        // 会话手动语言恢复（代码着色 T3，T2 接线点：applySessionLanguage 内部
        // 同值短路；无键/自动模式零动作，旧会话前向兼容【DEC-004】）。置于
        // reloadFromDocument 之前：重装文本后的统一重着色直接按最终语言执行
        core::SessionManager::applySessionLanguage(doc, entry);
        g_editors.reloadFromDocument(doc);
        if (hasDeferred) g_startupTabPositions.emplace(doc->uid(), entry.position);
        lastSuccess = doc;
    }
    // active 命中激活 / 未命中（含 activeUid 场景兜底）激活最后成功文档；
    // activeUid 的精确匹配由草稿恢复的 activatedRestoredIndex 接力（C2 三级优先）
    core::Document* activeTarget = nullptr;
    if (session.activeUrl) {
        activeTarget = g_docManager.documentForPath(*session.activeUrl);
    }
    if (hasDeferred) {
        g_deferredActiveSatisfied = activeTarget != nullptr;
        if (session.activeUrl &&
            std::any_of(g_deferredListRestores.begin(), g_deferredListRestores.end(),
                [&](const auto& pending) { return SameSessionPath(pending.entry.url, *session.activeUrl); })) {
            g_deferredSessionActive = *session.activeUrl;
        }
        if (lastSuccess) g_deferredActivePosition = g_startupTabPositions.at(lastSuccess->uid());
    }
    if (!activeTarget) activeTarget = lastSuccess;
    if (activeTarget) g_docManager.setActiveDocument(activeTarget);

    // —— 2) 窗口几何：校验后应用（先几何后最大化标志）——
    core::WindowGeometry geom = DefaultGeometry();
    if (session.window) {
        if (auto valid = core::SessionManager::validateGeometry(*session.window,
                                                                 CollectWorkAreas())) {
            geom = *valid;
        }
    }
    SetWindowPos(hwnd, nullptr, geom.x, geom.y, geom.width, geom.height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    g_lastNormal = geom;  // WM_MOVE/WM_SIZE 亦会记录（此处显式兜底）
    g_lastMaximized = false;
    // --headless（最终复审应改-N1）：上一步几何恢复把 WinMain 的启动停泊覆盖
    // 为真实屏幕内几何，owner 锚定弹层（字体/查找/编号对话框、菜单弹层、提示
    // 框、草稿冲突模态框）以其为中心 SW_SHOW 即在屏幕内可见（主窗口本身不显
    // 示，但弹层自身可见）。重新停泊到主工作区下方屏幕外的等价离屏点，一处修
    // 复覆盖全部 owner 锚定弹层。不用 WinMain 启动停泊的 (-32000,-32000)：
    // 跨进程 e2e 驱动把窗口坐标按 16 位打包进消息 lParam（负坐标掩码后超出
    // Int16 上限会溢出，实测 MakeLParam 类助手 FATAL），(320,20000) 同样全程
    // 离屏且落在 Int16 正区间；停泊触发的 WM_MOVE 会把停泊坐标记入
    // g_lastNormal，随后用恢复几何覆盖回，会话保存与 dump 的几何口径仍为
    // 「恢复的几何」
    if (g_headless) {
        SetWindowPos(hwnd, nullptr, 320, 20000, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        g_lastNormal = geom;
    }
    // 会话恢复的 docList 值已就位（上方 [editor] 段），统一重布局一次兜底：
    // 恢复几何与创建时尺寸相同时 SetWindowPos 不产生 WM_SIZE（尺寸未变），
    // 面板可见/宽度的最终几何须经本调用落实（编辑区收缩/欢迎页左内缩）
    UpdateContentLayout(hwnd);

    // —— 4) 显示（几何已就位，无跳变；恢复最大化优先于 nCmdShow）——
    // --noactivate：可见但不抢前台焦点（metrics「启动到可见」计时口径保留）；
    // --headless（e2e/持久化路径）：完全不显示——e2e 驱动全为消息直投，
    // 无焦点语义依赖；headless 下几何断言按 dump 口径（dump 报 g_lastNormal
    // 逻辑几何，GetWindowRect 为停泊坐标 (320,20000)）
    if (g_noActivate) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
    } else if (!g_headless) {
        ShowWindow(hwnd, session.window && session.window->maximized
                             ? SW_SHOWMAXIMIZED
                             : SW_SHOWNORMAL);
        UpdateWindow(hwnd);
    }

    // —— 5) 草稿恢复（纯计划 → 执行）——
    const auto deferredFor = [&](const std::filesystem::path& url) {
        return std::find_if(g_deferredListRestores.begin(), g_deferredListRestores.end(),
            [&](const auto& pending) { return SameSessionPath(pending.entry.url, url); });
    };
    core::SessionData draftSession = session;
    if (hasDeferred) {
        for (auto& entry : draftSession.documents) {
            if (entry.fromDocumentList) continue;
            entry.position -= static_cast<int>(std::count_if(
                g_deferredListRestores.begin(), g_deferredListRestores.end(),
                [&](const auto& pending) { return pending.entry.position < entry.position; }));
        }
    }
    std::function<bool(const std::filesystem::path&)> deferDraft;
    if (hasDeferred)
        deferDraft = [&](const auto& url) { return deferredFor(url) != g_deferredListRestores.end(); };
    core::RestoreOutcome outcome = core::DraftCacheManager::restore(
        g_paths.draftsDir, draftSession, &DiskHashOf, deferDraft);
    for (auto& [url, draftFile] : outcome.deferredFiles) {
        const auto found = deferredFor(url);
        if (found != g_deferredListRestores.end()) found->draftFiles.push_back(std::move(draftFile));
    }
    std::vector<core::Document*> applied;  // 与 restored 计划一一对应（失败为空）
    for (const auto& plan : outcome.restored) {
        core::Document* doc = ApplyDraftRestorePlan(plan);
        applied.push_back(doc);
        // 未命名条目的手动语言随草稿计划按旧 uid 匹配会话条目恢复（T3 接线）
        ApplyDraftPlanLanguage(plan, doc, session);
        if (hasDeferred && doc && !plan.entry.uid.empty()) {
            const auto it = std::find_if(session.documents.begin(), session.documents.end(),
                [&](const auto& entry) { return entry.uid == plan.entry.uid; });
            if (it != session.documents.end())
                g_startupTabPositions.emplace(doc->uid(), it->position);
        }
    }
    if (!outcome.conflicts.empty()) {
        const int choice = ShowDraftConflictDialog(outcome.conflicts);
        if (choice != 0) {  // 0 = Esc 未决：条目保留，下次启动再问
            core::ConflictResolution resolution =
                core::DraftCacheManager::resolveConflicts(
                    outcome.conflicts, choice == 1,
                    g_docManager.activeDocument() != nullptr, &DiskHashOf);
            core::Document* firstConflictApplied = nullptr;
            for (const auto& plan : resolution.plans) {
                core::Document* doc = ApplyDraftRestorePlan(plan);
                ApplyDraftPlanLanguage(plan, doc, session);
                if (doc && !firstConflictApplied) firstConflictApplied = doc;
            }
            // 冲突恢复是用户显式交互决策：空场景激活首个恢复文档（DEC-006）
            if (resolution.activateFirst && firstConflictApplied) {
                g_docManager.setActiveDocument(firstConflictApplied);
            }
        }
    }
    // 激活三级优先的本轮落地：activatedRestoredIndex ≥ 0 → 激活对应恢复文档
    //（activeUid 匹配 / 空场景首个恢复；-1 = 维持会话恢复设定的活动标签）
    if (outcome.activatedRestoredIndex >= 0) {
        const auto idx = static_cast<size_t>(outcome.activatedRestoredIndex);
        if (idx < applied.size() && applied[idx]) {
            g_docManager.setActiveDocument(applied[idx]);
            if (hasDeferred && session.activeUid
                && outcome.restored[idx].entry.uid == *session.activeUid) {
                g_deferredActiveSatisfied = true;
            }
        }
    }

    // —— 6) 收尾：解除屏蔽 → 种子续写 → 统一 persistNow ——
    g_restoring = false;
    g_deferredActiveRevision = g_activeChangeRevision;
    for (core::Document* doc : applied) {
        if (doc && doc->modified()) {
            g_drafts->onContentChanged(doc, NowMs());  // 按新 uid 续写（预期行为）
        }
    }
    PersistSessionNow();
    FocusActiveEditor();
}

// ---------------------------------------------------------------------------
// --selftest-dump 状态采样（e2e 断言辅助，仅测试钩子用途）
// ---------------------------------------------------------------------------

/// JSON 字符串转义（UTF-8 内容原样，控制字符/引号/反斜杠转义）
std::string JsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (const char raw : s) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    return out;
}

/// kMsgSelftestDump 处理：当前文档列表（名/路径/uid/光标/脏/内容）、激活
/// 下标、窗口矩形（headless 下为停泊坐标 (320,20000)）与 normal 几何
/// （dump 口径 = g_lastNormal 逻辑几何）→ JSON 写 g_selftestDumpPath（临时文件 +
/// 原子替换，避免采样方读到半截）。e2e 经 SendMessageTimeout 同步调用后读文件
void WriteSelftestDump() {
    if (g_selftestDumpPath.empty() || !g_mainWindow) return;
    std::string json = "{\n  \"documents\": [\n";
    const auto docs = g_docManager.documents();
    core::Document* active = g_docManager.activeDocument();
    int activeIndex = -1;
    for (size_t i = 0; i < docs.size(); ++i) {
        core::Document* doc = docs[i];
        if (doc == active) activeIndex = static_cast<int>(i);
        char editorHwnd[32] = "null";
        std::string language = "plaintext";  // 无语言（纯文本/未命名）
        std::string lexer;                    // Scintilla 词法器名（空 = 未装配）
        if (HWND sci = g_editors.windowForTest(doc)) {
            snprintf(editorHwnd, sizeof(editorHwnd), "\"0x%llX\"",
                     static_cast<unsigned long long>(
                         reinterpret_cast<ULONG_PTR>(sci)));
            // 代码着色 T3 测试钩子：dump 暴露每文档语言 id 与实际装配的词法
            // 器名（SCI_GETLEXERLANGUAGE 无词法器返回空串），供 headless
            // selftest/e2e 直接断言装配结果（TC-007/012；样式色经 editor HWND
            // 发 SCI_STYLEGETFORE 断言，见审查记录 T3 轮钩子说明）
            char lexerBuf[32] = {0};
            SendMessageW(sci, SCI_GETLEXERLANGUAGE, 0,
                         reinterpret_cast<LPARAM>(lexerBuf));
            lexer = lexerBuf;
        }
        if (const core::LanguageEntry* lang = core::effectiveLanguage(*doc)) {
            language = std::string(lang->id);
        }
        json += "    {\"name\": \"" + JsonEscape(core::wideToUtf8(doc->displayName())) +
                "\", \"url\": \"" + JsonEscape(core::wideToUtf8(doc->url().wstring())) +
                "\", \"uid\": \"" + JsonEscape(doc->uid()) +
                "\", \"cursor\": " + std::to_string(doc->cursorPosition()) +
                ", \"fromDocumentList\": " + (doc->fromDocumentList() ? "true" : "false") +
                ", \"modified\": " + (doc->modified() ? "true" : "false") +
                ", \"editor\": " + editorHwnd +
                ", \"language\": \"" + JsonEscape(language) +
                "\", \"lexer\": \"" + JsonEscape(lexer) +
                "\", \"content\": \"" + JsonEscape(doc->content()) + "\"}";
        if (i + 1 < docs.size()) json += ",";
        json += "\n";
    }
    json += "  ],\n  \"activeIndex\": " + std::to_string(activeIndex) + ",\n";
    if (ListIoSelftestActive()) {
        const bool importedSample = active && g_importedWatches.contains(active->uid())
                                 && g_fileWatch.currentSample(*active).has_value();
        json += "  \"listIo\": {\"pending\": " +
                std::string(g_menuState.documentListOperation ? "true" : "false") +
                ", \"restoreRunning\": " + (g_menuState.documentListRestore ? "true" : "false") +
                ", \"restoreReferences\": " + std::to_string(
                    g_deferredListRestores.size() + g_postponedListRestores.size()) +
                ", \"restorePostponed\": " + std::to_string(g_postponedListRestores.size()) +
                ", \"restoreDraftConflicts\": " + std::to_string(g_listIoDraftConflicts) +
                ", \"restoreDraftHandoffs\": " + std::to_string(std::count_if(
                    g_deferredDraftHandoffs.begin(), g_deferredDraftHandoffs.end(),
                    [](const auto& handoff) { return !*handoff.retired; })) +
                ", \"restoreInFlight\": " + (g_deferredListWorker ? "true" : "false") +
                ", \"watchInFlight\": " + std::to_string(std::count_if(
                    g_importWatchInFlight.begin(), g_importWatchInFlight.end(),
                    [](const auto& job) { return !job.expired(); })) +
                ", \"watchUid\": \"" + JsonEscape(g_importWatchUid) + "\"" +
                ", \"watchGateArmed\": " + (g_watchTestArm ? "true" : "false") +
                ", \"confirmedPrompts\": " + std::to_string(g_listIoTestConfirmationCount) +
                ", \"activeWatchInitialized\": " + (importedSample ? "true" : "false") +
                ", \"notice\": \"" + JsonEscape(core::wideToUtf8(g_listIoTestNotice)) + "\"},\n";
    }
    json += "  \"darkTheme\": " + std::string(ui::IsDarkTheme() ? "true" : "false") +
            ",\n";
    // 文档列表面板采样（文档列表面板 e2e：TC-005 持久化往返断言 + 分隔条合成
    // 拖拽的坐标锚点；物理客户区坐标与既有 window/normal 口径一致）
    {
        const RECT panel = g_docList.panelRect();
        json += "  \"docList\": {\"visible\": " +
                std::string(g_docList.visible() ? "true" : "false") +
                ", \"width\": " + std::to_string(g_docList.widthLogical()) +
                ", \"items\": " + std::to_string(g_docList.count()) +
                ", \"active\": " + std::to_string(g_docList.activeIndex()) +
                ", \"left\": " + std::to_string(static_cast<int>(panel.left)) +
                ", \"top\": " + std::to_string(static_cast<int>(panel.top)) +
                ", \"right\": " + std::to_string(static_cast<int>(panel.right)) +
                ", \"bottom\": " + std::to_string(static_cast<int>(panel.bottom)) +
                "},\n";
    }
    // 编辑区字体采样（字体 e2e：TC-050~063 对话框应用/会话持久化往返断言；
    // family 为 UTF-8 归一枚举拼写，size 为整数 pt）
    json += "  \"font\": {\"family\": \"" + JsonEscape(g_font.family) +
            "\", \"size\": " + std::to_string(g_font.sizePt) + "},\n";
    // 弹窗状态采样（弹窗非模态化 e2e 断言）：uiLocked=UiLocked()（仅模态确认框/
    // 系统文件对话框/菜单 tracking），mainEnabled=主窗口 IsWindowEnabled，
    // modal=g_dialogHost 是否在显示，notice/noticeQueued=非模态提示在显示/排队
    // 数，search/font/numbering=三个非模态工具对话框是否打开
    json += "  \"dialogs\": {\"uiLocked\": " + std::string(UiLocked() ? "true" : "false") +
            ", \"mainEnabled\": " + std::string(IsWindowEnabled(g_mainWindow) ? "true" : "false") +
            ", \"modal\": " + std::string(g_dialogHost.active() ? "true" : "false") +
            ", \"notice\": " + std::string(g_noticeHost.active() ? "true" : "false") +
            ", \"noticeQueued\": " + std::to_string(g_noticeHost.queuedCountForTest()) +
            ", \"search\": " + std::string(g_searchDialog.active() ? "true" : "false") +
            ", \"font\": " + std::string(g_fontDialog.active() ? "true" : "false") +
            ", \"numbering\": " + std::string(g_numberingDialog.active() ? "true" : "false") +
            "},\n";
    RECT wr{};
    if (g_headless && g_lastNormal.width > 0) {
        // --headless：主窗口停泊离屏（启动期 -32000；会话几何恢复后重停泊到
        // (320,20000)），实时 GetWindowRect 是停泊坐标——
        // dump 改报 g_lastNormal（WM_MOVE/WM_SIZE 持续同步的逻辑几何；会话
        // 恢复场景即「恢复的几何」），会话 e2e 几何断言口径保持不变
        wr.left = g_lastNormal.x;
        wr.top = g_lastNormal.y;
        wr.right = g_lastNormal.x + g_lastNormal.width;
        wr.bottom = g_lastNormal.y + g_lastNormal.height;
    } else {
        GetWindowRect(g_mainWindow, &wr);
    }
    json += "  \"window\": {\"x\": " + std::to_string(wr.left) +
            ", \"y\": " + std::to_string(wr.top) +
            ", \"width\": " + std::to_string(wr.right - wr.left) +
            ", \"height\": " + std::to_string(wr.bottom - wr.top) +
            ", \"maximized\": " + (IsZoomed(g_mainWindow) ? "true" : "false") + "},\n";
    json += "  \"normal\": {\"x\": " + std::to_string(g_lastNormal.x) +
            ", \"y\": " + std::to_string(g_lastNormal.y) +
            ", \"width\": " + std::to_string(g_lastNormal.width) +
            ", \"height\": " + std::to_string(g_lastNormal.height) +
            ", \"maximized\": " + (g_lastMaximized ? "true" : "false") + "}\n}\n";

    const std::filesystem::path out(g_selftestDumpPath);
    const std::filesystem::path tmp = out;
    auto tmpStr = tmp.wstring() + L".tmp";
    {
        std::ofstream f(tmpStr, std::ios::binary | std::ios::trunc);
        f << json;
    }
    MoveFileExW(tmpStr.c_str(), out.wstring().c_str(), MOVEFILE_REPLACE_EXISTING);
}

// ---------------------------------------------------------------------------
// DPI
// ---------------------------------------------------------------------------

void EnablePerMonitorV2Awareness() {
    // manifest 已声明 PerMonitorV2（src/qcnote.manifest 经 .rc 嵌入），此处运行时
    // 再设一次双保险。动态解析而非静态导入：exe 不出现该符号依赖。
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    const auto fn = reinterpret_cast<SetProcessDpiAwarenessContextFn>(::GetProcAddress(
        ::GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (fn) {
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
}

// ---------------------------------------------------------------------------
// 无边框窗口机制
// ---------------------------------------------------------------------------

// WM_NCCALCSIZE：客户区扩展到整窗（详见 M1 注释：创建期 FALSE 形态、最大化夹回工作区）
LRESULT HandleNcCalcSize(HWND hwnd, WPARAM wParam, LPARAM lParam) {
    if (!wParam) {
        RECT windowRect{};
        GetWindowRect(hwnd, &windowRect);
        *reinterpret_cast<RECT*>(lParam) = windowRect;  // 客户区 = 整窗
        return 0;
    }
    auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
    if (IsZoomed(hwnd)) {
        HMONITOR mon = MonitorFromRect(&params->rgrc[0], MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            RECT& r = params->rgrc[0];
            if (r.left < mi.rcWork.left) r.left = mi.rcWork.left;
            if (r.top < mi.rcWork.top) r.top = mi.rcWork.top;
            if (r.right > mi.rcWork.right) r.right = mi.rcWork.right;
            if (r.bottom > mi.rcWork.bottom) r.bottom = mi.rcWork.bottom;
        }
    }
    return 0;
}

// WM_NCHITTEST：屏幕坐标 → 客户坐标后复用 TitleBar 纯函数，叠加 Tab 条接管
LRESULT HandleNcHitTest(HWND hwnd, LPARAM lParam) {
    POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    POINT c = pt;
    ScreenToClient(hwnd, &c);
    RECT client{};
    GetClientRect(hwnd, &client);
    SIZE size{client.right, client.bottom};
    const LRESULT hit = ui::ComputeCaptionHitTest(c, size, ui::WindowDpi(hwnd),
                                                  IsZoomed(hwnd) != FALSE);
    if (hit == HTCAPTION && g_tabs.hitInteractive(c)) {
        return HTCLIENT;
    }
    return hit;
}

void RestoreFromMaximizedAndDrag(HWND hwnd, POINT press);  // 定义见下

// 最大化时按住标题栏（需求 E1）：DragDetect 区分点击/拖动，拖动才还原+锚定
void HandleMaximizedCaptionPress(HWND hwnd, LPARAM pressLParam) {
    const POINT press{GET_X_LPARAM(pressLParam), GET_Y_LPARAM(pressLParam)};
    POINT client = press;
    ScreenToClient(hwnd, &client);
    if (!DragDetect(hwnd, client)) {
        g_titleBar.onNcMouseLeave();
        return;
    }
    RestoreFromMaximizedAndDrag(hwnd, press);
}

// 还原并锚定后继续系统拖拽（参考 Notepad++，详见 M1 注释）
void RestoreFromMaximizedAndDrag(HWND hwnd, POINT press) {
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    const int zoomedWidth = wr.right - wr.left;
    const double ratio =
        zoomedWidth > 0 ? static_cast<double>(press.x - wr.left) / zoomedWidth : 0.5;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    GetWindowPlacement(hwnd, &wp);
    const int normalWidth = wp.rcNormalPosition.right - wp.rcNormalPosition.left;

    POINT now{};
    GetCursorPos(&now);
    int x = now.x - static_cast<int>(ratio * normalWidth);
    int y = now.y;  // 顶边对齐光标（垂直锚定）

    HMONITOR mon = MonitorFromPoint(now, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (x + normalWidth <= mi.rcWork.left) x = mi.rcWork.left;
        if (x >= mi.rcWork.right) x = mi.rcWork.right - normalWidth;
        if (y < mi.rcWork.top) y = mi.rcWork.top;
    }

    ShowWindow(hwnd, SW_RESTORE);
    SetWindowPos(hwnd, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(now.x, now.y));
}

// 右键标题栏 / Shift+F10：弹出系统菜单（E1）
void ShowSystemMenu(HWND hwnd, POINT pt) {
    HMENU menu = GetSystemMenu(hwnd, FALSE);
    if (!menu) return;
    const bool zoomed = IsZoomed(hwnd) != FALSE;
    EnableMenuItem(menu, SC_RESTORE, MF_BYCOMMAND | (zoomed ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(menu, SC_MOVE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, SC_SIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    EnableMenuItem(menu, SC_MINIMIZE, MF_BYCOMMAND | MF_ENABLED);
    EnableMenuItem(menu, SC_MAXIMIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
}

// 窗口控制按钮按下开始（方案 A：标准 caption 按钮语义，松开才执行）：只记录
// 会话 + 按下视觉 + SetCapture，不执行动作——动作在捕获会话的 WM_LBUTTONUP
// 中收口。SetCapture 保证移动与最终松开全部投递本窗口（客户区消息形态），
// 物理松开事件必被本窗口消化，杜绝窗口销毁后 mouse-up 穿透到身后应用。
void BeginCaptionButtonPress(HWND hwnd, ui::CaptionButton button) {
    g_captionPress.begin(button);
    g_titleBar.setPressed(g_captionPress.visualButton());
    SetCapture(hwnd);
}

// 菜单按钮触发（维持 down 触发，与窗口控制按钮不同）：TrackPopupMenu 的模态
// 循环会消化物理松开事件，且按下不销毁窗口，无穿透风险；菜单自动化
//（verify-linenumbers 等 selftest 以 WM_NCLBUTTONDOWN(HTBORDER) 驱动）依赖此行为。
void TriggerMenuButton() {
    g_titleBar.setPressed(ui::CaptionButton::Menu);
    g_titleBar.performAction(ui::CaptionButton::Menu);
    // TrackPopupMenu 模态循环消化物理松开，不会走捕获会话的 WM_LBUTTONUP
    // 复位路径；菜单关闭后（含 ESC）在此显式清除 pressed 残留视觉。
    g_titleBar.setPressed(ui::CaptionButton::None);
}

// Win11：隐藏 DWM 自绘的 1px 系统窗口边线（与 E2 自绘边界线避免双线）
void SuppressDwmBorderLine(HWND hwnd) {
    const DWORD color = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &color, sizeof(color));
}

// ---------------------------------------------------------------------------
// 窗口过程
// ---------------------------------------------------------------------------

void CancelClientMouseTracking(HWND hwnd) noexcept {
    if (!g_trackingClientMouse) return;
    g_trackingClientMouse = false;
    TRACKMOUSEEVENT request{sizeof(request), TME_CANCEL | TME_LEAVE, hwnd, 0};
    TrackMouseEvent(&request);
}

void ClearClientHover() noexcept {
    if (!g_tabs.dragging()) g_tabs.onMouseLeave();
    g_toolbar.onMouseLeave();
    g_statusBar.onMouseLeave();
    g_welcome.onMouseLeave();
    g_docList.onMouseLeave();  // 分隔条/滑块拖拽不在 leave 路径取消
}

LRESULT CALLBACK MainWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_GETMINMAXINFO: {
        // 最小尺寸 800×500 逻辑按窗口 DPI 换算
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = ui::WindowDpi(hwnd);
        mmi->ptMinTrackSize.x = ui::Scale(ui::metrics::MinWindowWidth, dpi);
        mmi->ptMinTrackSize.y = ui::Scale(ui::metrics::MinWindowHeight, dpi);
        return 0;
    }
    case WM_CREATE: {
        g_mainWindow = hwnd;
        g_titleBar.attach(hwnd);
        SuppressDwmBorderLine(hwnd);
        // E5：创建即应用当前主题的系统表面属性（默认浅色；启动恢复深色时由
        // RestoreAtStartup 在显示前重设——自测/恢复路径统一经 ApplyThemeToWindowTree）
        ui::SetImmersiveDark(hwnd, ui::IsDarkTheme());
        ui::ApplyDarkExplorerThemeClass(hwnd, ui::IsDarkTheme());
        // M5 单实例：主实例在主窗口挂域标签（转发方按域匹配窗口；窗口销毁时
        // 系统自动回收属性）
        if (g_singleInstanceMutex) {
            platform::singleinstance::AttachDomainTag(hwnd, g_instanceDomainTag);
        }
        // —— 菜单系统 ——
        g_menuHost.onCommand = &RouteCommand;
        g_menuHost.onOpened = [] {};
        g_menuHost.onClosed = [] {};
        // --headless：主窗口停泊屏幕外（RestoreAtStartup 重停泊，最终复审应
        // 改-N1），菜单跳过工作区钳制随锚点留在屏幕外，否则子级被钳回屏幕内
        g_menuHost.setUnclampedForTest(g_headless);
        // A4：模态确认框退出 → 显示模态期间入队的非模态提示（宿主已恢复启用）
        g_dialogHost.onModalEnded = [] { g_noticeHost.drain(); };
        g_titleBar.onMenuButtonClicked = [] { OpenMainMenu(); };
        // —— Tab 条 + 欢迎页 ——
        g_tabs.attach(hwnd, &g_menuHost);
        g_tabs.onTabActivated = &OnTabActivated;
        g_tabs.onTabContextCommand = &OnTabContextCommand;
        // Tab 拖拽重排提交（DEC-001：拖拽全程仅本地预览，松手一次提交）：上抛
        // → 数据层 moveDocument 重排（活动文档指针不动，仅 emit documentsChanged
        // 一次）；既有订阅自动完成 Tab 整表重建（OnDocumentsChanged →
        // RefreshAllAfterDocumentsChanged）+ 会话 500ms 防抖落盘
        //（TriggerSessionSave）——本接线无需新增管线代码。
        g_tabs.onTabReordered = [](int from, int to) {
            g_docManager.moveDocument(static_cast<std::size_t>(from),
                                      static_cast<std::size_t>(to));
        };
        // —— 文档列表面板（与 Tab 条同源数据/同一右键命令路由）——
        g_docList.attach(hwnd, &g_menuHost);
        // 激活回调复用 OnTabActivated（manager.activate 幂等，同值点击安全短路）；
        // 右键命令回调与 Tab 右键完全同语义（语义/确认流程/锚点逻辑复用同一处
        // 理器；g_stCtx* 自测采样顺带兼容）
        g_docList.onDocActivated = &OnTabActivated;
        g_docList.onDocContextCommand = &OnTabContextCommand;
        // 宽度变化（拖拽实时/提交/Esc 与捕获丢失回退）：统一重布局编辑区/欢迎
        // 页 + 会话记忆（500ms 防抖；up 提交的最终一次 = 持久化时机）
        g_docList.onWidthChanged = [](int logicalWidth) {
            g_stDocListWidthCb = logicalWidth;  // 自测采样
            ++g_stDocListWidthCbCount;
            UpdateContentLayout(g_mainWindow);
            TriggerSessionSave();
        };
        g_welcome.attach(hwnd);
        g_welcome.setChromeInsets(ui::toolbar_metrics::Height, ui::statusbar_metrics::Height);
        g_welcome.onOpenClicked = [] { RouteCommand(ui::Command::OpenDialog); };
        // —— 工具栏 / 状态栏（E3）——
        g_toolbar.attach(hwnd);
        g_toolbar.onCommand = &RouteCommand;
        g_toolbar.setSaveEnabled(false);  // 初始无文档
        g_toolbar.setWrapEnabled(g_wordWrap);  // F2：启动态一致（会话恢复处会再同步）
        g_statusBar.attach(hwnd);
        // —— Scintilla 编辑器 ——
        g_editors.attach(hwnd);
        g_editors.onMouseMove = []() noexcept {
            // 客户区和非客户区滚动条都可能直接收到由列表进入的第一条 move。
            // 不依赖父窗先收到 WM_MOUSELEAVE；首次跨窗清理后只做列表轻量空操作。
            if (g_trackingClientMouse) {
                CancelClientMouseTracking(g_mainWindow);
                ClearClientHover();
            } else {
                g_docList.onMouseLeave();
            }
        };
        // g_editors.onUserEdited：内容事件订阅位（M4-B 草稿防抖经
        // DocumentManager.documentContentChanged 统一接线，此回调未使用；
        // SCN_MODIFIED 时光标尚未推进，此回调不做 UI 采样）
        // 状态栏刷新：光标路径（SCN_CHARADDED 即时 / SCN_UPDATEUI 空闲排队）
        g_editors.onCursorChanged = [](core::Document*) { RefreshStatusBar(); };
        // 选区同文高亮：选区变化（SCN_UPDATEUI 的 selChanged 判定，含选区集合
        // 数变化）→ 重算重绘；键入/撤销/重做后的选区翻转同样经此链路覆盖。
        // refresh 幂等：无选区/多光标/超阈值走清场分支
        g_editors.onSelectionChanged = [](core::Document*) {
            g_selectionHighlighter.refresh();
        };
        // M3-B：实例窗口创建/销毁 → 多光标子类化挂接（Alt+Click/触发键拦截）
        g_editors.onWindowCreated = [](HWND sci) { g_multiCursor.attachWindow(sci); };
        g_editors.onWindowDestroyed = [](HWND sci) { g_multiCursor.detachWindow(sci); };
        // 多光标集合重建后的状态栏刷新（键入/移动路径经 SCN_UPDATEUI 已覆盖）
        g_multiCursor.onSelectionsRebuilt = [](HWND) {
            RefreshStatusBar();
            // 选区同文高亮：多光标集合重建（Ctrl+D 追加 / Ctrl+Shift+L 全选 /
            // Esc 收缩）走的 SCI_SETSELECTION 不置 needUpdateUI、不发
            // SCN_UPDATEUI（Scintilla Editor::SetSelection 仅 QueueIdleWork），
            // 须在此直连刷新（TC-S05 收缩恢复）。refresh 幂等：多光标态清场、
            // 收缩后按当前选区重绘，与 SCN_UPDATEUI 链双触发安全
            g_selectionHighlighter.refresh();
        };
        // —— 查找替换（B5）——
        g_searchDialog.setClient(&g_searchClient);
        g_searchCtl.onChanged = [] {
            if (g_searchDialog.active()) g_searchDialog.refreshState();
        };
        // —— DocumentManager 事件接线（M2-B 核心；M4-B 会话/草稿挂点并入）——
        g_docManager.documentsChanged.subscribe([] { OnDocumentsChanged(); });
        g_docManager.activeDocumentChanged.subscribe([] { OnActiveDocumentChanged(); });
        g_docManager.documentModifiedChanged.subscribe(
            [](core::Document* doc) { OnDocumentModifiedChanged(doc); });
        g_docManager.documentSavedInPlace.subscribe([](const core::Document& doc) {
            if (PersistenceActive() && !g_restoring) g_drafts->onSavedInPlace(doc);
        });
        g_docManager.documentContentChanged.subscribe(
            [](core::Document* doc) { OnDocumentContentChanged(doc); });
        g_docManager.documentMetadataChanged.subscribe(
            [](core::Document* doc) { OnDocumentMetadataChanged(doc); });
        // 文档关闭（移除后、销毁前）：草稿「不保存」放弃清理 + 会话记忆 +
        // 外部改动检测快照清理（uid 遗留不泄漏，TC-011；与草稿清理同位置同
        // 前提——uid 仍可安全读；filewatch 独立于持久化，无条件执行）
        g_docManager.documentClosed.subscribe([](core::Document* doc) {
            if (PersistenceActive() && !g_restoring) g_drafts->onDocumentClosed(doc);
            g_fileWatch.forget(doc->uid());
            g_fileWatchLastUrl.erase(doc->uid());
            g_importedWatches.erase(doc->uid());
            if (g_importWatchUid == doc->uid()) DetachImportedWatch();
            g_startupTabPositions.erase(doc->uid());
            TriggerSessionSave();
        });
        // —— M4 防抖驱动定时器（200ms tick；会话 500ms / 草稿 1000ms 到期轮询）——
        SetTimer(hwnd, kTimerSessionFlush, 200, nullptr);
        // —— 外部文件改动检测轮询（timer 7；间隔 g_watchIntervalMs，默认 1000ms；
        //     仅正常模式与 filewatch 自测模式启动——其他自测模式不启动，防干扰
        //     既有自测语义；filewatch 模式需要本定时器驱动检测与阶段推进）——
        if (!SelftestModeActive() || g_selftestFileWatch || ListIoSelftestActive()) {
            SetTimer(hwnd, kTimerFileWatch, static_cast<UINT>(g_watchIntervalMs), nullptr);
        }
        // —— 初始布局（统一内容区布局：面板（默认隐藏）→ 编辑区 → 欢迎页）——
        UpdateContentLayout(hwnd);
        RefreshStatusBar();
        // M1 Tab 自测：mock 假 Tab（仅该模式；正常模式数据来自文档系统）
        if (g_selftestTabs) {
            g_tabs.addTab({L"未命名-1", true});
            g_tabs.addTab({L"readme.md", false});
            g_tabs.addTab({L"很长的中文文件名测试用例.txt", false});
            g_tabs.setActiveIndex(0);
        }
        return 0;
    }
    case WM_NCCALCSIZE:
        return HandleNcCalcSize(hwnd, wParam, lParam);
    case WM_NCHITTEST:
        return HandleNcHitTest(hwnd, lParam);
    case WM_NCPAINT:
        // 客户区 = 整窗（WM_NCCALCSIZE 返回 0），帧完全自绘/DWM 负责（E2）。
        // 跳过 DefWindowProc 的标准帧绘制：防止其按「系统想象的 NC 区域」重绘
        // 侵入客户区像素（状态栏条带贴窗口底缘，历史缺陷的兜底）
        return 0;
    case WM_NCACTIVATE:
        return DefWindowProcW(hwnd, msg, wParam, static_cast<LPARAM>(-1));
    case WM_ACTIVATE: {
        // 外部文件改动检测：非激活→激活翻转时立即检测一次（需求 3：不等下一
        // 轮 tick；恢复期/模态期间跳过——模态对话框打开中 WM_ACTIVATE 仍可能
        // 因 z 序切换到达）
        const bool wasActive = g_windowActive;
        g_windowActive = LOWORD(wParam) != WA_INACTIVE;
        if (g_windowActive && !wasActive && !g_restoring && !UiLocked()) {
            PollActiveDocumentNow();
        }
        // C3 失焦即写：草稿立即落盘（把强杀丢失窗口从「最后 1 秒防抖」压缩到
        // 「失焦前 1 秒」）；挂起中的会话一并冲刷
        if (LOWORD(wParam) == WA_INACTIVE && PersistenceActive() && !g_restoring) {
            g_drafts->flushNow();
            if (g_sessionDebounce.pending()) {
                g_sessionDebounce.cancel();
                PersistSessionNow();
            }
        }
        // 失活即清自绘组件悬停与 tooltip：模态对话框（打开/另存为/MessageBox
        // 等）期间 WM_MOUSEMOVE 不再到达主窗口，且 TrackMouseEvent 的
        // WM_MOUSELEAVE 为纯几何判定（对话框覆盖主窗口时光标仍在客户矩形
        // 内，不触发）——悬停高亮与 TOPMOST tooltip 会残留到对话框关闭后；
        // 切换其他程序同样适用
        if (LOWORD(wParam) == WA_INACTIVE) {
            CancelClientMouseTracking(hwnd);
            ClearClientHover();
        }
        InvalidateRect(hwnd, nullptr, FALSE);  // E2 边界线换色
        break;
    }
    case WM_NCLBUTTONDOWN:
        switch (static_cast<int>(wParam)) {
        case HTCAPTION:
            if (IsZoomed(hwnd)) {
                HandleMaximizedCaptionPress(hwnd, lParam);
                return 0;
            }
            break;
        case HTCLOSE:
            // 方案 A：按下只记录会话 + 捕获，不执行（松开才执行，防穿透）
            BeginCaptionButtonPress(hwnd, ui::CaptionButton::Close);
            return 0;
        case HTMINBUTTON:
            BeginCaptionButtonPress(hwnd, ui::CaptionButton::Minimize);
            return 0;
        case HTMAXBUTTON:
            BeginCaptionButtonPress(hwnd, ui::CaptionButton::MaximizeRestore);
            return 0;
        case HTBORDER:
            TriggerMenuButton();
            return 0;
        default:
            break;
        }
        break;
    case WM_NCLBUTTONUP:
        if (g_captionPress.active()) {
            // 防御路径：SetCapture 失败等异常情形下松开以 NC 形态到达——按
            // 屏幕坐标换算客户区后与捕获路径同款收口（先判定后释放捕获，
            // 见 WM_LBUTTONUP 会话分支注释）
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            const ui::CaptionButton fire = g_captionPress.complete(g_titleBar.hitButton(pt));
            if (GetCapture() == hwnd) ReleaseCapture();
            g_titleBar.endCaptureSession();
            if (fire != ui::CaptionButton::None) {
                g_titleBar.performAction(fire);
            }
            return 0;
        }
        g_titleBar.onLButtonUp();
        break;
    case WM_NCMOUSEMOVE:
        CancelClientMouseTracking(hwnd);
        g_titleBar.onNcMouseMove({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        ClearClientHover();
        break;
    case WM_NCMOUSELEAVE:
        g_titleBar.onNcMouseLeave();
        return 0;
    case WM_NOTIFY:
        // Scintilla 通知（SCN_MODIFIED/SCN_UPDATEUI）→ 编辑器组件
        if (g_editors.handleNotify(reinterpret_cast<const NMHDR*>(lParam))) {
            return 0;
        }
        break;
    case kMsgSelftestStage:
        RunMenuSelftestStage();
        return 0;
    case kMsgTabsSelftestStage:
        RunTabsSelftestStage();
        return 0;
    case kMsgDocSelftestStage:
        RunDocSelftestStage();
        return 0;
    case kMsgSearchSelftestStage:
        RunSearchSelftestStage();
        return 0;
    case kMsgThemeSelftestStage:
        RunThemeSelftestStage();
        return 0;
    case kMsgNumberingSelftestStage:
        RunNumberingSelftestStage();
        return 0;
    case kMsgFileWatchSelftestStage:
        // 外部文件改动检测自测阶段推进（--selftest-filewatch；阶段等待由
        // timer 7 tick 计数驱动，见 RunFileWatchSelftestStage 段注释）
        RunFileWatchSelftestStage();
        return 0;
    case kMsgDocListSelftestStage:
        // 文档列表面板自测阶段推进（--selftest-doclist；每阶段末 PostMessage
        // 下一段，见 RunDocListSelftestStage 段注释）
        RunDocListSelftestStage();
        return 0;
    case kMsgSelftestDump:
        // --selftest-dump 采样钩子（e2e 跨进程断言辅助；同步处理后文件即就绪）
        WriteSelftestDump();
        return 0;
    case kMsgListIoSelftest:
        if (!ListIoSelftestActive()) return 0;
        switch (wParam) {
        case 1:
        case 2:
            if (!g_menuState.documentListOperation) g_listIoTestAllow = wParam == 2;
            RouteCommand(ui::Command::OpenDocumentList);
            return 1;
        case 3:
            RouteCommand(ui::Command::SaveDocumentList);
            return 1;
        case 4:
            RouteCommand(ui::Command::CancelDocumentList);
            return 1;
        case 5: {
            if (g_watchTestGate) return 0;
            const HANDLE gate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!gate) return 0;
            g_watchTestGate = std::shared_ptr<void>(gate, [](void* h) { CloseHandle(h); });
            g_watchTestArm = true;
            return 1;
        }
        case 6:
            if (g_watchTestGate) SetEvent(g_watchTestGate.get());
            g_watchTestGate.reset();
            g_watchTestArm = false;
            return 1;
        case 7:
            RouteCommand(ui::Command::Save);
            return 1;
        case 8:
            RouteCommand(ui::Command::ReloadWithEncodingUtf8);
            return 1;
        case 9:
            if (g_restoreTestGate) SetEvent(g_restoreTestGate.get());
            g_restoreTestGate.reset();
            return 1;
        case 10:
            g_watchTestFailBody = true;
            return 1;
        case 11:
            g_watchTestFailBody = false;
            return 1;
        case 12:
            if (lParam < 0 || lParam > 2) return 0;
            g_listIoTestDraftChoice = static_cast<int>(lParam);
            return 1;
        case 13:
            if (UiLocked() || g_deferredListRestores.empty()) return 0;
            g_listIoTestOpenPath = g_deferredListRestores.front().entry.url;
            RouteCommand(ui::Command::OpenDialog);
            g_listIoTestOpenPath.reset();
            return 1;
        default: return 0;
        }
    case kMsgSelftestCommand:
        // e2e 命令触发钩子：仅 --headless 测试形态响应（真实运行窗口不被
        // 外部 WM_APP+7 驱动；e2e 全部以 --headless 启动——见常量处注释）
        if (!g_headless) return 0;
        switch (static_cast<int>(wParam)) {
        case 1: RouteCommand(ui::Command::NewDocument); break;      // = Ctrl+N
        case 2: CycleTab(+1); break;                                 // = Ctrl+Tab
        case 3: RouteCommand(ui::Command::CloseTab); break;         // = Ctrl+W
        case 4: RouteCommand(ui::Command::ToggleDarkTheme); break;  // = 菜单「深色主题」
        // 文档列表面板显隐（= 菜单「视图▸文档列表」同一 RouteCommand 路径；
        // 持久化 e2e 的 TC-005 UI 侧闭环用——headless 无法驱动真实菜单交互，
        // 经此钩子走等价命令路径；宽度调整经对主窗口合成鼠标消息拖拽分隔条）
        case 7: RouteCommand(ui::Command::ToggleDocList); break;
        // = 菜单「视图▸字体…」（headless e2e 经此钩子打开对话框，跨进程
        // WM_SETTEXT/Enter 驱动；--selftest-dump 的 font 段采样断言用）
        case 8: RouteCommand(ui::Command::SetFont); break;
        // 代码着色 T3：5=语言▸自动、6=语言▸纯文本（与菜单同一 RouteCommand
        // 路径）；100+i（i=0..20）=语言项 i（core 注册表/菜单顺序，如
        // 100=C、103=Java、106=Python、120=YAML）——headless 无法驱动真实
        // 键盘/菜单交互，语言切换 e2e（TC-003/004/005/007/010/013/016）经
        // 此钩子走等价命令路径
        case 5: RouteCommand(ui::Command::SelectLanguageAuto); break;
        case 6: RouteCommand(ui::Command::SelectLanguagePlainText); break;
        default:
            if (static_cast<int>(wParam) >= 100 &&
                static_cast<int>(wParam) < 100 + static_cast<int>(core::languageCount())) {
                RouteCommand(static_cast<ui::Command>(
                    static_cast<int>(ui::Command::SelectLanguageC) +
                    (static_cast<int>(wParam) - 100)));
            }
            break;
        }
        return 0;
    case WM_COPYDATA: {
        // M5 单实例转发到达（D1）：只校验入队 + 投递消化消息，立即返回 TRUE——
        // 转发方 SendMessageTimeout 快速解除阻塞，实际打开在消息循环消化
        const auto* cds = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (platform::singleinstance::IsForwardPayload(cds)) {
            if (auto paths = platform::singleinstance::DecodeForwardPayload(cds->lpData,
                                                                           cds->cbData)) {
                g_forwardedOpenQueue.insert(g_forwardedOpenQueue.end(),
                                            paths->begin(), paths->end());
            }
            PostMessageW(hwnd, kMsgDrainForwardedPaths, 0, 0);
            return TRUE;  // 空列表也投递（仅激活）；坏帧吞掉不落默认处理
        }
        break;  // 非本协议消息：默认处理
    }
    case kMsgDrainForwardedPaths:
        // 打开队列消化：模态对话框打开期间推迟（定时器重试，防对话框重入叠加）
        if (UiLocked() && !g_forwardedOpenQueue.empty()) {
            SetTimer(hwnd, kTimerForwardDrainRetry, 200, nullptr);
            return 0;
        }
        KillTimer(hwnd, kTimerForwardDrainRetry);
        if (!g_forwardedOpenQueue.empty()) {
            // 「打开文件」语义：去重激活已有标签 + 失败逐个弹错误框（非会话
            // 恢复的静默跳过；空队列 = 仅激活转发）
            const auto paths = std::exchange(g_forwardedOpenQueue, {});
            DoOpenPaths(paths);
        }
        // 前置主窗口（旧版 activationRequested 语义：最小化先还原 + 前置；
        // 不可见测试窗口跳过——无激活语义且防自动化扰动）
        if (!g_headless && !g_noActivate) {
            platform::singleinstance::ActivateMainWindow(hwnd);
        }
        return 0;
    case WM_MOUSEMOVE: {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (g_captionPress.active()) {
            // 按下会话捕获期间：移动以客户区消息形态到达（坐标可为负/窗外），
            // 重新命中测试维持/撤销按下视觉（拖离取消、拖回恢复），跳过
            // tabs/toolbar 等常规鼠标路由
            g_captionPress.update(g_titleBar.hitButton(pt));
            g_titleBar.setPressed(g_captionPress.visualButton());
            return 0;
        }
        // 无界面自动化只通过消息驱动，不能让真实桌面的光标位置触发立即 leave。
        if (!g_headless && !g_trackingClientMouse) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, hwnd, 0};
            g_trackingClientMouse = TrackMouseEvent(&t) != FALSE;
        }
        const UINT dpi = ui::WindowDpi(hwnd);
        const int capH = ui::Scale(ui::metrics::CaptionHeight, dpi);
        if (g_docList.draggingSplitter()) {
            // 面板分隔条拖拽路由优先（对齐 Tab 拖拽写法）：捕获期间持续送坐标
            //（可到面板外/编辑区上方/窗外），直接驱动调宽，跳过其余常规路由
            g_docList.onMouseMove(pt);
            return 0;
        }
        if (g_tabs.dragging()) {
            // 拖拽路由优先：捕获持续送坐标（光标可到条外/窗外），直接驱动拖拽，
            // 跳过下方 onMouseLeave 分支
            g_tabs.onMouseMove(pt);
        } else if (pt.y < capH) {
            g_tabs.onMouseMove(pt);  // Tab 悬停/tooltip
        } else {
            g_tabs.onMouseLeave();
        }
        // 面板可见即转发（面板悬停/tooltip/滑块拖拽持续驱动——捕获期间 pt 可在
        // 面板外，组件 onMouseMove 自判 hover/拖拽状态，拖拽态优先处理）
        if (g_docList.visible()) {
            g_docList.onMouseMove(pt);
        }
        g_toolbar.onMouseMove(pt);   // 工具栏按钮悬停/tooltip（命中自判）
        g_statusBar.onMouseMove(pt); // 状态栏路径 tooltip（命中自判）
        if (g_tabs.count() == 0 && pt.y >= capH) {
            g_welcome.onMouseMove(pt);  // 欢迎页按钮悬停（仅无文档时）
        }
        break;
    }
    case WM_MOUSELEAVE: {
        // 退出到子窗/非客户区会提前取消旧跟踪；若已快速返回并重新挂载，
        // 旧的队列 leave 不得清除新 hover（有效 leave 到达时跟踪已停止）。
        if (g_trackingClientMouse) {
            TRACKMOUSEEVENT current{sizeof(current), TME_QUERY, hwnd, 0};
            if (TrackMouseEvent(&current) && current.hwndTrack == hwnd &&
                (current.dwFlags & (TME_LEAVE | TME_NONCLIENT)) == TME_LEAVE) {
                return 0;
            }
        }
        g_trackingClientMouse = false;
        ClearClientHover();
        return 0;
    }
    case WM_CAPTURECHANGED:
        // 主窗口鼠标捕获被夺走/释放（lParam = 获得捕获的新窗口句柄，无需处理）
        // → 取消标题栏窗口控制按钮按下会话（弹窗/系统夺走捕获：清按下状态、
        // 不执行动作；本窗口自己 ReleaseCapture 收口时会话已先结束，此处 no-op）
        // 与 Tab 条拖拽（DEC-002：清状态回原位不回调；非拖拽态 no-op）与文档
        // 列表面板拖拽（回原宽经 onWidthChanged；非拖拽态 no-op）
        if (g_captionPress.active()) {
            g_captionPress.cancel();
            g_titleBar.endCaptureSession();
        }
        g_tabs.onCaptureChanged();
        g_docList.onCaptureChanged();
        return 0;
    case WM_LBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT client{};
        GetClientRect(hwnd, &client);
        const UINT dpi = ui::WindowDpi(hwnd);
        const int capH = ui::Scale(ui::metrics::CaptionHeight, dpi);
        if (pt.y < capH) {
            g_tabs.onLButtonDown(pt);  // 命中 Tab → 激活
            return 0;
        }
        const int toolbarBottom =
            capH + ui::Scale(ui::toolbar_metrics::Height, dpi);
        if (pt.y < toolbarBottom) {
            g_toolbar.onLButtonDown(pt);  // 工具栏按钮（命中自判）
            return 0;
        }
        // 文档列表面板：命中面板本体（条目/滚动条/分隔条/空白）即接管，不穿透
        // 到编辑区/欢迎页（DEC-008：面板区域点击整体归属面板）
        if (g_docList.visible() && g_docList.hitInteractive(pt)) {
            g_docList.onLButtonDown(pt);
            return 0;
        }
        if (g_tabs.count() == 0) {
            g_welcome.onLButtonDown(pt);  // 欢迎页「打开文件…」（A5）
            return 0;
        }
        break;  // 编辑区：Scintilla 子窗口自行处理
    }
    case WM_LBUTTONUP: {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (g_captionPress.active()) {
            // 按下会话的松开（捕获把物理松开重定向到本窗口，客户区消息形态）：
            // 先判定后释放捕获——ReleaseCapture 会同步派发 WM_CAPTURECHANGED，
            // 顺序颠倒会话会被其取消分支清掉导致动作永不执行；仍在原按钮上
            // 才执行动作（拖离取消语义），随后复位 NC hover 跟踪
            const ui::CaptionButton fire = g_captionPress.complete(g_titleBar.hitButton(pt));
            if (GetCapture() == hwnd) ReleaseCapture();
            g_titleBar.endCaptureSession();
            if (fire != ui::CaptionButton::None) {
                g_titleBar.performAction(fire);
            }
            return 0;
        }
        // 文档列表面板松手：无条件转发（捕获期间 up 可落在任意区域——面板外/
        // 编辑区上方；组件 no-op 安全）。面板交互全部在标题栏之下区域，与
        // captionPress（上方已收口）和 Tab 松手（拖拽/标题栏内）互不冲突；
        // 不提前 return——非面板路径的 Tab 收口照常执行
        if (g_docList.visible()) {
            g_docList.onLButtonUp(pt);  // 分隔条提交/滑块收口/清按下（no-op 安全）
        }
        const UINT dpi = ui::WindowDpi(hwnd);
        const int capH = ui::Scale(ui::metrics::CaptionHeight, dpi);
        // 拖拽中（捕获把松手重定向到主窗口，可发生在条外/编辑区上方）、滚动按钮
        // 连发按下中（同款捕获重定向）或标题栏 Tab 区内的纯点击松手（判定与
        // WM_LBUTTONDOWN 同款）→ 收口 TabStrip（提交拖拽 / 连发收口 / 清按下记录）；
        // 非拖拽且标题栏外不拦截——编辑区（Scintilla 子窗口）等维持既有
        // DefWindowProc 原路径。
        if (g_tabs.dragging() || g_tabs.scrollButtonPressed() || pt.y < capH) {
            g_tabs.onLButtonUp(pt);
            return 0;
        }
        break;
    }
    case WM_RBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (pt.y < ui::Scale(ui::metrics::CaptionHeight, ui::WindowDpi(hwnd))) {
            g_tabs.onRButtonDown(pt);  // 命中 Tab → 右键菜单（A3，不激活）
            return 0;
        }
        // 面板右键：命中面板本体（条目行）→ 面板右键菜单（复用 Tab 右键命令集，
        // 不激活被右键条目）；空白/滚动条区 no-op 消费（不穿透编辑区）
        if (g_docList.visible() && g_docList.hitInteractive(pt)) {
            g_docList.onRButtonDown(pt);
            return 0;
        }
        break;  // 编辑区右键：Scintilla（popup 已禁用，对齐旧版无右键菜单）
    }
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &pt);
        if (g_tabs.overflow() && pt.y >= 0 &&
            pt.y < ui::Scale(ui::metrics::CaptionHeight, ui::WindowDpi(hwnd))) {
            g_tabs.onMouseWheel(msg == WM_MOUSEHWHEEL, delta);
            return 0;
        }
        // 面板区域滚轮：面板内且组件消费（溢出滚动）→ 拦截；不消费（无溢出）
        // 走原路径（与 Tab 条同款「不消费不吞」约定）
        if (g_docList.visible()) {
            const RECT panel = g_docList.panelRect();
            if (pt.x >= panel.left && pt.x < panel.right && pt.y >= panel.top &&
                pt.y < panel.bottom && g_docList.onMouseWheel(delta)) {
                return 0;
            }
        }
        break;  // 编辑区滚轮：Scintilla 原生处理
    }
    case WM_KEYDOWN: {
        // 主窗口持有焦点时（无文档/欢迎页）的键盘处理；编辑器焦点时按键直达
        // Scintilla（窗口级快捷键经消息循环拦截）
        // 面板拖拽中 Esc 取消回原宽（消费即拦截；非拖拽态 no-op 不拦截）
        if (g_docList.onKeyDown(static_cast<UINT>(wParam))) {
            return 0;
        }
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (g_tabs.count() > 0) {
            if (g_tabs.onKeyDown(static_cast<UINT>(wParam), shift)) {
                return 0;
            }
        } else if (g_welcome.onKeyDown(static_cast<UINT>(wParam), shift)) {
            return 0;
        }
        break;
    }
    case WM_TIMER:
        if (wParam == kTimerListSessionRestore) {
            TickDeferredListRestore();
            return 0;
        }
        if (wParam == kTimerDocumentListIo) {
            TickDocumentListIo();
            return 0;
        }
        g_tabs.onTimer(static_cast<UINT_PTR>(wParam));
        g_toolbar.onTimer(static_cast<UINT_PTR>(wParam));
        g_statusBar.onTimer(static_cast<UINT_PTR>(wParam));
        g_docList.onTimer(static_cast<UINT_PTR>(wParam));  // tooltip 延迟（id 8，自忽略其他）
        // M5 转发队列消化重试：模态打开期间排队，空闲后重投消化消息
        if (wParam == kTimerForwardDrainRetry) {
            KillTimer(hwnd, kTimerForwardDrainRetry);
            PostMessageW(hwnd, kMsgDrainForwardedPaths, 0, 0);
            return 0;
        }
        // M4 防抖到期轮询（200ms tick）：草稿 1000ms / 会话 500ms（恢复期屏蔽）
        if (wParam == kTimerSessionFlush && PersistenceActive() && !g_restoring) {
            const long long now = NowMs();
            g_drafts->flushDue(now);
            if (g_sessionDebounce.flushDue(now)) PersistSessionNow();
        }
        // 外部文件改动检测轮询（timer 7）：恢复期/模态期间跳过检测（模态循环
        // 泵消息时 WM_TIMER 照常到达，UiLocked 防重入；showModal 内部的三选框
        // 重入即此场景）；filewatch 自测等待计数随生产 poll 同门推进——对话框
        // 打开期间不消耗等待轮数
        if (wParam == kTimerFileWatch && !g_restoring && !UiLocked()) {
            PollActiveDocumentNow();
            if (g_selftestFileWatch) FileWatchSelftestTick();
        }
        return 0;
    case WM_KILLFOCUS:
        g_tabs.onWindowKillFocus();
        g_docList.onWindowKillFocus();  // 拖拽取消收口 + 清悬停/tooltip
        break;
    case WM_SETCURSOR: {
        // 分隔条 hover/拖拽：左右调整光标（IDC_SIZEWE）。共享光标句柄 LoadCursor
        // 一次缓存（进程生命周期有效，无需销毁）；其余走 DefWindowProc（窗口类
        // 默认箭头）。坐标经 GetCursorPos + ScreenToClient（lParam 只带命中码）
        if (wParam == reinterpret_cast<WPARAM>(hwnd) && LOWORD(lParam) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (g_docList.visible() &&
                (g_docList.hitSplitter(pt) || g_docList.draggingSplitter())) {
                static const HCURSOR sizeWe = LoadCursorW(nullptr, IDC_SIZEWE);
                if (sizeWe) {
                    SetCursor(sizeWe);
                    return TRUE;
                }
            }
        }
        break;
    }
    case WM_CONTEXTMENU: {
        const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const bool keyboard = (pt.x == -1 && pt.y == -1);
        POINT c = pt;
        ScreenToClient(hwnd, &c);
        const ui::TitleBarLayout layout = g_titleBar.layout();
        const bool onButton = ui::CaptionButtonAt(layout, c) != ui::CaptionButton::None;
        const bool onTab =
            !keyboard && c.y >= 0 && c.y < layout.captionHeight && g_tabs.hitTab(c) >= 0;
        const bool inCaption =
            (keyboard || (c.y >= 0 && c.y < layout.captionHeight)) && !onButton && !onTab;
        if (inCaption) {
            POINT menuPt = pt;
            if (keyboard) {
                RECT wr{};
                GetWindowRect(hwnd, &wr);
                menuPt = {wr.left + 10, wr.top + 10};
            }
            ShowSystemMenu(hwnd, menuPt);
            return 0;
        }
        break;  // 编辑区：Scintilla（无右键菜单，SCI_USEPOPUP NONE）
    }
    case WM_DPICHANGED: {
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        g_titleBar.onDpiChanged();
        g_tabs.onDpiChanged();
        g_docList.onDpiChanged();  // 仅字体/测量缓存失效；几何由随后 WM_SIZE →
                                   // UpdateContentLayout（layout 入参为 DPI 唯一
                                   // 权威）重算
        // Scintilla 经 WM_DPICHANGED_AFTERPARENT 自行重测字体；布局经 WM_SIZE 重排
        // 行号边宽度按新字体重测（PostMessage 延迟一拍：保证子窗口字体已就绪）
        PostMessageW(hwnd, kMsgRefreshLineNumbers, 0, 0);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case kMsgRefreshLineNumbers:
        g_editors.refreshLineNumberWidths();
        return 0;
    case WM_SIZE:
        g_tabs.onLayoutChanged();
        // 统一内容区布局（面板/编辑区/欢迎页按新尺寸与 DPI 重排——含
        // WM_DPICHANGED 后的 WM_SIZE 重入路径）
        UpdateContentLayout(hwnd);
        // M4 会话：normal 几何仅在非最大化态记录（最大化期间保持上次 Windowed
        // 几何，「还原」回到最大化前尺寸）；最大化标志随状态迁移更新
        if (wParam == SIZE_MAXIMIZED) {
            if (!g_lastMaximized) {
                g_lastMaximized = true;
                TriggerSessionSave();
            }
        } else if (wParam != SIZE_MINIMIZED && !IsZoomed(hwnd)) {
            RECT wr{};
            GetWindowRect(hwnd, &wr);
            bool changed = g_lastNormal.width != wr.right - wr.left ||
                           g_lastNormal.height != wr.bottom - wr.top;
            g_lastNormal.width = wr.right - wr.left;
            g_lastNormal.height = wr.bottom - wr.top;
            if (g_lastMaximized) {
                g_lastMaximized = false;
                changed = true;
            }
            if (changed) TriggerSessionSave();
        }
        return 0;
    case WM_MOVE: {
        // 位置记录与 WM_SIZE 同门：仅 Windowed 态（最大化/最小化期间的移动
        // 不是 normal 几何）
        if (!IsZoomed(hwnd) && !IsIconic(hwnd)) {
            const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            if (g_lastNormal.x != x || g_lastNormal.y != y) {
                g_lastNormal.x = x;
                g_lastNormal.y = y;
                TriggerSessionSave();
            }
        }
        return 0;
    }
    case WM_CLOSE:
        // C4 热退出：无模态对话框打开时直接退出免提示（未保存修改经草稿保留，
        // 下次启动恢复）；模态期间拒绝关闭
        if (UiLocked()) return 0;
        EndDocumentListWork();
        StopDeferredListRestore();
        DetachImportedWatch();
        if (g_watchTestGate) SetEvent(g_watchTestGate.get());
        if (PersistenceActive()) {
            g_drafts->flushNow();  // 挂起草稿立即落盘（含防抖未到期的键入）
            g_sessionDebounce.cancel();
            PersistSessionNow();
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1;  // 背景由 WM_PAINT 全覆盖绘制，禁系统擦除防闪白
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT client{};
        GetClientRect(hwnd, &client);
        // 组装顺序：标题栏底色/按钮 → Tab 条 → 工具栏 → 文档列表面板 → 欢迎页
        //（无文档；内容区已左内缩，不覆盖面板）→ 状态栏 → E2 边界线最后画。
        // 编辑区由 Scintilla 子窗口自绘（WS_CLIPCHILDREN 保证父窗口绘制不覆盖
        // 子窗口）；面板不可见时 paint no-op（欢迎页/编辑区铺满全内容区）
        //
        // 面板绘制隔离：TitleBar::paint 第一步以 contentBackground 直填整个客户区
        //（编辑区是子窗口被 WS_CLIPCHILDREN 裁掉，面板是唯一裸露在父窗口绘制下
        // 的内容区自绘组件）——不隔离则每次 WM_PAINT 先把面板清成内容区底色、再由
        // 面板 BitBlt 画回，两步间的空白帧即悬停/滚动时的闪烁，面板自身的内存 DC
        // 双缓冲消除不了外部清底。故面板可见时在标题栏/Tab/工具栏绘制期间把面板
        // 矩形排除出剪裁区，随后恢复完整更新区由面板独占绘制（其 BitBlt 覆盖整个
        // 面板矩形；后续欢迎页已左内缩、状态栏仅条带、边界线最后画均不触碰面板）。
        // SaveDC 失败时不隔离（退化为可闪但终态正确）
        const int saved = SaveDC(dc);
        if (saved > 0 && g_docList.visible()) {
            const RECT panel = g_docList.panelRect();
            if (panel.right > panel.left && panel.bottom > panel.top) {
                ExcludeClipRect(dc, panel.left, panel.top, panel.right, panel.bottom);
            }
        }
        g_titleBar.paint(dc, client, g_windowActive, IsZoomed(hwnd) != FALSE);
        g_tabs.paint(dc);
        g_toolbar.paint(dc, client);
        if (saved > 0) {
            RestoreDC(dc, saved);  // 恢复完整更新区：面板由下方 paint 独占绘制
        }
        g_docList.paint(dc);
        if (g_tabs.count() == 0) {
            g_welcome.paint(dc, client);
        }
        g_statusBar.paint(dc, client);
        g_titleBar.paintWindowBorder(dc, client, g_windowActive, IsZoomed(hwnd) != FALSE);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        // 幂等兜底：owned 非模态窗口已由系统先行销毁（各自 WM_DESTROY 静默清理，
        // active_ 已为假），此处应为 no-op；仅防御性收口
        g_searchDialog.close();
        g_numberingDialog.close();
        g_fontDialog.close();
        g_noticeHost.close();
        EndDocumentListWork();
        StopDeferredListRestore();
        DetachImportedWatch();
        if (g_watchTestGate) SetEvent(g_watchTestGate.get());
        g_editors.detach();
        g_toolbar.detach();
        g_statusBar.detach();
        g_tabs.detach();
        g_docList.detach();
        g_welcome.detach();
        g_titleBar.detach();
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR cmdLine, int nCmdShow) {
    // DPI 感知必须最先设置（先于任何窗口创建与 DC 查询）
    EnablePerMonitorV2Awareness();
    // 自动化验证参数解析 + 启动位置参数（D2）
    ParseSelftestArg(cmdLine);
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i < argc; ++i) {
                const std::wstring arg = argv[i];
                if (arg.rfind(L"--userdir=", 0) == 0) {
                    // 测试钩子（仅 e2e 隔离用）：重定向用户根目录，防止自动化
                    // 验证污染真实 %LOCALAPPDATA%\qcnote（便携判定不受影响）。
                    // 同时派生单实例互斥量域（M5）：不同 userdir = 不同域
                    g_userDirOverride = arg.substr(10);
                } else if (arg.rfind(L"--selftest-dump=", 0) == 0) {
                    // 测试钩子：启用 kMsgSelftestDump 状态采样（输出 JSON 到该路径）
                    g_selftestDumpPath = arg.substr(16);
                } else if (arg == L"--headless") {
                    // 测试钩子：不显示窗口（消息直投/几何断言不受影响），
                    // 并把窗口停泊到离屏坐标——弹出菜单/对话框以主窗口为锚，
                    // 停泊保证它们也渲染在屏幕外，自动化全程零可见元素
                    g_headless = true;
                } else if (arg.starts_with(L"--selftest-list-io=")) {
                    constexpr std::wstring_view prefix = L"--selftest-list-io=";
                    g_listIoSelftestDir = arg.substr(prefix.size());
                } else if (arg == L"--selftest-list-persist") {
                    g_listIoTestPersist = true;
                } else if (arg == L"--selftest-list-hold-restore") {
                    g_listIoTestHoldRestore = true;
                } else if (arg.rfind(L"--watch-interval-ms=", 0) == 0) {
                    // 外部文件改动检测轮询间隔（测试钩子；默认 1000ms）：正值
                    // 直接采用（filewatch 自测需要短值如 50 加速推进），≤0/
                    // 非法/超界回退默认（解析失败 _wtoi 返回 0 → 回退）
                    constexpr wchar_t kWatchPrefix[] = L"--watch-interval-ms=";
                    const int parsed = _wtoi(arg.c_str() + wcslen(kWatchPrefix));
                    if (parsed >= 1 && parsed <= 60000) {
                        g_watchIntervalMs = parsed;
                    }
                } else if (arg == L"--noactivate") {
                    // 测试钩子：SW_SHOWNOACTIVATE 显示（不抢前台焦点；metrics 用）
                    g_noActivate = true;
                } else if (arg == L"--no-shell-prompt") {
                    // 测试钩子（M5）：跳过首启右键菜单提示（不读不写注册表）
                    g_noShellPrompt = true;
                } else if (arg.rfind(L"--selftest-shell-register=", 0) == 0) {
                    constexpr wchar_t kPrefix[] = L"--selftest-shell-register=";
                    g_shellHookOp = ShellHookOp::Register;
                    g_shellHookSuffix = arg.substr(wcslen(kPrefix));
                } else if (arg.rfind(L"--selftest-shell-unregister=", 0) == 0) {
                    constexpr wchar_t kPrefix[] = L"--selftest-shell-unregister=";
                    g_shellHookOp = ShellHookOp::Unregister;
                    g_shellHookSuffix = arg.substr(wcslen(kPrefix));
                } else if (arg.rfind(L"--selftest-shell-query=", 0) == 0) {
                    constexpr wchar_t kPrefix[] = L"--selftest-shell-query=";
                    g_shellHookOp = ShellHookOp::Query;
                    g_shellHookSuffix = arg.substr(wcslen(kPrefix));
                } else if (!arg.empty() && arg[0] != L'-') {
                    // 位置参数 = 待打开文件（D2）。引号包裹由 CommandLineToArgvW
                    // 剥离；相对路径按当前目录绝对化（旧版 QUrl::fromUserInput
                    // 语义）——转发与会话去重都需要绝对形态
                    g_initialPaths.push_back(
                        platform::singleinstance::AbsolutizeForOpen(
                            std::filesystem::path(arg)));
                }
            }
            LocalFree(argv);
        }
    }

    // —— M5 shell 集成测试钩子（TC-I11）：临时键名注入执行后立即退出——
    // 不创建窗口、不参与单实例、不触碰会话（生产键全程不读写）
    if (g_shellHookOp != ShellHookOp::None) {
        platform::shell::Config cfg;
        cfg.menuKeyName = L"qcnote-selftest-" + g_shellHookSuffix;
        cfg.markerRoot = L"Software\\qcnote-selftest-" + g_shellHookSuffix;
        platform::shell::ShellIntegration shell(cfg);
        std::wstring error;
        switch (g_shellHookOp) {
        case ShellHookOp::Register:
            // 与生产首启「添加」等价：写菜单 + 首启标记
            return shell.applyContextMenuChoice(true, ExePathOf(), &error) ? 0 : 1;
        case ShellHookOp::Unregister:
            return shell.unregisterContextMenu(&error) ? 0 : 1;
        case ShellHookOp::Query:
            return shell.isRegistered() ? 0 : 1;
        default:
            return 0;
        }
    }

    // —— M5 单实例（D1）：自测模式不参与；测试钩子启动（--headless/--noactivate
    // 且无 --userdir）不参与（tools/ 冒烟/指标脚本形态——避免与同机真实实例
    // 基础域互相干扰）；--headless+--userdir（e2e 形态）按 userdir 域参与 ——
    if (!SelftestModeActive() &&
        (!g_userDirOverride.empty() || (!g_headless && !g_noActivate))) {
        g_instanceDomainTag =
            platform::singleinstance::DomainTag(g_userDirOverride.wstring());
        SetLastError(ERROR_SUCCESS);
        g_singleInstanceMutex = CreateMutexW(
            nullptr, FALSE,
            platform::singleinstance::MutexName(g_userDirOverride.wstring()).c_str());
        if (g_singleInstanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            // 已有主实例：转发命令行（空列表 = 仅激活，旧版语义）→ 成功即以
            // 退出码 0 结束；失败（窗口枚举不到/发送超时）降级独立启动，不阻断
            CloseHandle(g_singleInstanceMutex);
            g_singleInstanceMutex = nullptr;
            if (platform::singleinstance::TryForwardToPrimary(
                    g_initialPaths, g_instanceDomainTag, kMainWindowClass)) {
                return 0;
            }
            // 降级实例不持锁不挂域标签：后续二次启动仍只会命中真实主实例
        }
        // CreateMutex 失败（极罕见）：无锁独立运行（D1 降级），启动不中断
    }

    // —— M4-B 落点解析（DEC-014：便携 = exe 旁标记；否则 %LOCALAPPDATA%\qcnote；
    // --userdir 覆写用户根目录仅测试钩子）+ 草稿管理器构造 ——
    {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        const std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();
        g_paths = g_userDirOverride.empty()
                      ? core::SessionManager::resolvePaths(exeDir)
                      : core::SessionManager::resolvePaths(exeDir, g_userDirOverride);
        g_drafts = std::make_unique<core::DraftCacheManager>(
            g_paths.draftsDir, [] { return NowMs(); });
    }

    // Scintilla 以静态库形式链入：必须先注册其窗口类，进程内才能创建 Scintilla 控件
    if (!Scintilla_RegisterClasses(hInstance)) {
        MessageBoxW(nullptr, L"Scintilla 窗口类注册失败", L"qcnote", MB_ICONERROR);
        return 1;
    }

    // 图标从 exe 资源加载（qcnote.rc 嵌入的多尺寸 ico）
    const HICON bigIcon = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(kIconResourceId), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    const HICON smallIcon = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(kIconResourceId), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;  // 尺寸变化整窗重绘（自绘窗口必需）
    wc.lpfnWndProc = MainWindowProc;
    wc.hInstance = hInstance;
    wc.hIcon = bigIcon;
    wc.hIconSm = smallIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;  // 背景由 WM_PAINT 绘制（WM_ERASEBKGND 返回 1）
    wc.lpszClassName = kMainWindowClass;
    if (!RegisterClassExW(&wc)) {
        return 1;
    }

    // 保留完整 WS_OVERLAPPEDWINDOW（系统缩放边框/DWM 阴影/Snap/Alt+Space）；
    // WS_CLIPCHILDREN：Scintilla 子窗口区域从父窗口绘制中裁除（防闪烁/防覆盖）。
    // M4-B：窗口初始不可见——恢复几何/文档后再 ShowWindow（避免几何跳变）
    const UINT primaryDpi = ui::WindowDpi(nullptr);
    HWND hwnd = CreateWindowExW(
        0, kMainWindowClass, L"qcnote", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        ui::Scale(kInitialWidthLogical, primaryDpi), ui::Scale(kInitialHeightLogical, primaryDpi),
        nullptr, nullptr, hInstance, nullptr);
    if (!hwnd) {
        return 1;
    }

    // --headless 离屏停泊（恢复/自测逻辑之前）：弹出层/对话框以主窗口几何为
    // 锚，停泊到 -32000 保证它们也出现在屏幕外；TOOLWINDOW 扩展样式去掉任务
    // 栏按钮；恢复流程（RestoreAtStartup）应用会话几何后会重新停泊到等价离屏
    // 点（最终复审应改-N1，见该处注释），自测路径保持本停泊不变
    if (g_headless) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                          GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_TOOLWINDOW);
        SetWindowPos(hwnd, nullptr, -32000, -32000, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                         SWP_FRAMECHANGED);
    }

    if (PersistenceActive()) {
        // M4-B 启动恢复（会话文档/几何 → 显示 → 草稿 → 冲突决策；含 ShowWindow）
        RestoreAtStartup(hwnd);
    } else {
        // 自测模式：不恢复会话/草稿，保持 M1~M3 自测语义（mock 数据不被污染）。
        // --headless（自测路径）：窗口「可见但离屏」——部分自测断言依赖焦点
        // 语义（GetFocus/SetFocus 要求窗口可见），故用 TOOLWINDOW（无任务栏
        // 按钮）+ 离屏坐标 + SW_SHOWNOACTIVATE（不激活不抢前台）：对 Windows
        // 可见、对用户不可见、全程零前台抢占；弹出层锚点随之离屏
        if (g_headless) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            // 未激活窗口线程内无焦点（自测的焦点断言需要）——同线程显式
            // SetFocus：不激活窗口、不触发前台抢占
            SetFocus(hwnd);
        } else if (g_noActivate) {
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(hwnd, nCmdShow);
        }
        UpdateWindow(hwnd);
    }

    // 启动位置参数打开（D2；恢复完成后叠加打开——旧版 openPendingUrls 时序；
    // 事件接线已在 WM_CREATE 完成）。filewatch/doclist 自测自建场景文件，
    // 不消费位置参数
    if (!g_initialPaths.empty() && !g_selftestMenu && !g_selftestTabs &&
        !g_selftestSearch && !g_selftestTheme && !g_selftestNumbering &&
        !g_selftestFileWatch && !g_selftestDocList) {
        DoOpenPaths(g_initialPaths);
    }

    // —— M5 shell 集成首启提示（D3；旧版语义：首启**询问**而非自动注册）——
    // 时序对齐旧版：会话恢复 + 启动参数打开完成后再弹；自动化形态
    //（自测模式/--headless/--noactivate/--no-shell-prompt）一律跳过——不读不写
    // 注册表，杜绝测试机首启弹框（模态会锁 WM_CLOSE）与真实键污染
    if (!SelftestModeActive() && !g_headless && !g_noActivate && !g_noShellPrompt) {
        platform::shell::ShellIntegration shell;  // 生产默认键
        if (shell.contextMenuPromptNeeded()) {
            ui::DialogSpec spec;
            spec.title = L"添加右键菜单";
            spec.message = L"是否将「用 qcnote 打开」加入资源管理器右键菜单？";
            spec.buttons.push_back({L"添加", 1, true});
            spec.buttons.push_back({L"不添加", 2, false});
            spec.escId = 2;  // Esc 视为「不添加」（旧版 closePolicy Escape → onRejected）
            const int choice = g_dialogHost.showModal(hwnd, spec);
            std::wstring error;
            if (!shell.applyContextMenuChoice(choice == 1, ExePathOf(), &error)) {
                ShowErrorDialog(L"右键菜单设置失败", error);
            }
        }
    }

    if (g_selftestMenu) {
        PostMessageW(hwnd, kMsgSelftestStage, 0, 0);
    } else if (g_selftestTabs) {
        PostMessageW(hwnd, kMsgTabsSelftestStage, 0, 0);
    } else if (g_selftestDoc) {
        PostMessageW(hwnd, kMsgDocSelftestStage, 0, 0);
    } else if (g_selftestSearch) {
        PostMessageW(hwnd, kMsgSearchSelftestStage, 0, 0);
    } else if (g_selftestTheme) {
        PostMessageW(hwnd, kMsgThemeSelftestStage, 0, 0);
    } else if (g_selftestNumbering) {
        PostMessageW(hwnd, kMsgNumberingSelftestStage, 0, 0);
    } else if (g_selftestFileWatch) {
        PostMessageW(hwnd, kMsgFileWatchSelftestStage, 0, 0);
    } else if (g_selftestDocList) {
        PostMessageW(hwnd, kMsgDocListSelftestStage, 0, 0);
    }

    StartDeferredListRestore(hwnd); // 窗口和主循环就绪；此前不提交清单来源的文件 I/O。
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // 分发前拦截（窗口级快捷键 + 拖拽 Esc；焦点在非模态对话框内时按 A6
        // 归属不处理）——与自测泵 PumpUntil 共用同一套逻辑
        if (PreDispatchMessage(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
