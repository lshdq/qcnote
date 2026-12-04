// qcnote Scintilla 编辑器组件（M2-B）：每 Document 一个 Scintilla 子窗口实例。
//
// 方案选型（对比单实例+状态序列化，任务 M2-B 决策）：
//   A. 每 Document 一个 Scintilla 子窗口，切换=ShowWindow 显隐——撤销历史、
//      滚动位置、光标、选区全部天然按文档保留（Notepad++ 同款多实例做法；
//      撤销栈跨文档克隆在 Scintilla 中不可行，SCI_SAVEPOINT/undo 无法复制）。
//      空窗口开销约 100~300KB/实例，多笔记场景可接受（验收：10 文档 ≤30MB）。
//   B. 单实例+切换时序列化内容/光标/滚动——撤销历史丢失，违背旧版
//      「切换标签不丢失未保存内容 + 撤销栈」语义。
//   选 A。旧 QML 版为每文档一个 TextArea（delegate 不销毁），语义一致。
//
// 内容同步（DEC-010：UTF-8 字节流直通，SC_CP_UTF8 下 Scintilla 位置即文档
// 字节偏移，零换算）：
//   打开/重载/遮蔽重载 → SCI_SETTEXT（loading 抑制回写）；
//   用户编辑 SCN_MODIFIED（字符级 insert/delete）→ 增量回写 Document 内容
//   （insert 用通知的 text/length，delete 按 position+length 删除；避免大文档
//   全量 SCI_GETTEXT 回写）；
//   光标移动 SCN_UPDATEUI → doc->setCursorPosition 回写（会话数据源）+ 状态栏刷新。
//   防环：applying_ 标志标识「本次 Document 变更源自编辑器」，组装层据此跳过
//   documentContentChanged 的反向回灌（仅 saveAs 遮蔽/编码重载等外部变化才回灌）。
//
// 字体：默认 Consolas 11pt（旧 QML AppTheme.fontFamilyMono + font.pointSize 11
// 同值），可经 setFont 全局切换（需求-字体设置；会话 [editor] fontName/fontSize
// 驱动，所有实例共享）。Scintilla 的 pt→px 换算用 DpiForWindow（SurfaceGDI::
// Init），PMv2 下自动随窗口 DPI 缩放，WM_DPICHANGED_AFTERPARENT 由 Scintilla
// 自行重测字体——本层不做手动字体换算。族名 UTF-8 直通（SurfaceGDI 经
// UTF16FromUTF8 转换）；中文经 GDI font-linking 回退（技术保持默认 GDI）。
//
// 换行：全局开关（旧 QML SessionManager.wordWrap 全局、所有文档共享；
// EditorArea.qml 注释「跟随全局设置」实证），新实例继承当前模式。
//
// 行号：同款全局开关（默认显示），margin 0 固定 SC_MARGIN_NUMBER 类型，
// 宽度按行数位数自适应（SCI_TEXTWIDTH 按 STYLE_LINENUMBER 字体实测，
// 最少 3 位预留）加左边距 LineNumberPaddingX（数字右对齐，多出宽度落在
// 数字左侧）；正文左内边距经 SCI_SETMARGINLEFT 同为 LineNumberPaddingX；
// 数字与正文之间为 margin 1 间隙边（宽 GutterRightGapX）。
// 行号区整块（margin 0 + margin 1）底色为 gutterBackground——与正文区
// contentBackground 形成色差；行号数字用 textSecondary（比正文淡一档）。margin 1
// 显式接管 Scintilla 默认的 16 物理px 符号边
//（ViewStyle 构造函数默认；项目无标记/书签功能），改为 SC_MARGIN_COLOUR 纯
// 色块 + mask 0，底色经 SCI_SETMARGINBACKN 设定。
// 关闭行号时两边宽度均置 0、左内边距恢复默认 1（行号区完全消失，编辑区占满）。
// 宽度重算触发点：行数变化（SCN_MODIFIED linesAdded）/开关切换/缩放/
// 装载，以及主窗口 WM_DPICHANGED（跨 DPI 屏拖动，见 refreshLineNumberWidths）。
#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "core/document.h"

namespace core {
struct LanguageEntry;  // core/syntax.h 语言注册表条目（本头仅指针引用）
}

namespace editor {

// —— 尺寸/配置 token（逻辑单位；字体 pt 由 Scintilla 按 DPI 自换算）——
namespace editor_metrics {

constexpr int FontPt = 11;      // Consolas 11pt（旧 QML 同值）
constexpr int TabWidth = 4;     // Tab 宽 4 等宽字符（旧 QML tabStopDistance=advance("0000")）
constexpr int CaretSlopX = 20;  // 光标水平边缘留白（CARET_SLOP 距离，逻辑像素）
constexpr int LineNumberPaddingX = 4;  // 行号左右边距（左边距加在边宽、右边距经
                                        // SCI_SETMARGINLEFT；逻辑像素，DPI 缩放）
constexpr int GutterRightGapX = 8;      // 行号与正文之间的间隙边宽（margin 1；与行号边
                                        // 同为 gutterBackground 底色；逻辑像素，DPI 缩放）

}  // namespace editor_metrics

// —— 编辑区字体（需求-字体设置）——
// 默认 Consolas 11pt；可经 EditorHost::setFont 全局切换（所有已建实例即时
// 生效，新实例经 configure 继承），由会话 [editor] fontName/fontSize 驱动。
// 族名为 UTF-8——Scintilla 5 的 SurfaceGDI 经 UTF16FromUTF8 转换后交给 GDI，
// 中文族名无需本层再转 UTF-16；中文显示仍经 GDI font-linking 回退
constexpr const char* kDefaultFontFamily = "Consolas";

/// 编辑区字体规格（全局唯一；全局语义与 wordWrap/lineNumbers 一致）
struct FontSpec {
    std::string family;               // UTF-8 族名（setFont 防御空值回退默认）
    int sizePt = editor_metrics::FontPt;  // 整数 pt（≤0 防御回退默认；不钳上限）
    bool operator==(const FontSpec&) const = default;
};

// —— 查找高亮 indicator 序号（容器区 8..31；0..7 留给词法器、32..35 为
// Scintilla IME 内部使用，均避开）——
constexpr int kIndicatorSearchMatch = 8;    // 全部匹配底色（ROUNDBOX + alpha）
constexpr int kIndicatorSearchCurrent = 9;  // 当前匹配描边（BOX）
// 选区相同文本高亮底色（需求-选区相同文本高亮；ROUNDBOX + selectionBackground
// 色 + 0x55 alpha，约 1/3 透明度与选区实底区分）。配置在 applyThemeColors，
// 绘制在 SelectionHighlighter（src/editor/selectionhighlighter.h）
constexpr int kIndicatorSelectionOccurrence = 10;

// —— Scintilla margin 槽位分配（每实例固定，见 configure）——
constexpr int kMarginLineNumber = 0;  // 行号边（SC_MARGIN_NUMBER；宽度随行数位数自适应 + 左边距 P）
constexpr int kMarginGutterGap = 1;   // 行号/正文间隙边（SC_MARGIN_COLOUR，整列全高以
                                       // gutterBackground 填充；接管 Scintilla 默认符号边）

// SetWindowSubclass 子类 id（进程内唯一即可）：编辑器子窗口边缘命中透传
//（F6）。与 multicursorcontroller.cpp 的 kSubclassId（0x51431101 'QC1\1'）
// 区分，两套子类化在同一 Scintilla 子窗口上并存。
constexpr UINT_PTR kEdgeHitSubclassId = 0x51431102;  // 'QC1\2'

// 状态栏采样（活动文档的编辑器几何状态）
struct EditorStatus {
    int line = 0;               // 1 起（SCN 通知后采样）
    int column = 0;             // 1 起，字符列（非字节列；中文 1 字符 = 1 列）
    long long selectedChars = 0; // 选区字符数（0 = 无选区；多选区 = 各选区合计，B4）
    long long totalChars = 0;   // 文档总字符数
    int cursorCount = 1;        // 光标数（B4：SCI_GETSELECTIONS，>1 状态栏「光标 ×N」）
};

class EditorHost {
public:
    EditorHost() = default;
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    EditorHost& operator=(const EditorHost&) = delete;

    void attach(HWND parent);
    void detach();  // 销毁全部子窗口（须在 DocumentManager 析构前调用）

    // —— 文档生命周期（组装层在 documentsChanged/activeDocumentChanged 驱动）——
    void addDocument(core::Document* doc);        // 创建实例并装载当前内容（幂等）
    void removeDocument(core::Document* doc);     // 销毁实例
    // 实例集合与管理器文档列表对齐（新增建实例、消失销毁；活动文档显隐不变）
    void syncToDocuments(const std::vector<core::Document*>& docs);
    void setActiveDocument(core::Document* doc);  // 显隐切换 + 焦点移交

    // 外部内容变化（saveAs 遮蔽重载/按编码重载）→ 重装文本（撤销栈按外部
    // 覆盖语义清空），光标取 doc->cursorPosition 钳制到新长度
    void reloadFromDocument(core::Document* doc);

    // —— 语言着色装配（代码着色 T3）——
    // 按文档当前生效语言（core::effectiveLanguageForColoring：手动优先 +
    // 扩展名识别 + 16MB 阈值【DEC-005】）装配/卸载该文档实例的词法器：
    //   有语言 → CreateLexerByName → SCI_SETILEXER → 按注册表关键词分组
    //   SCI_SETKEYWORDS（空组跳过）→ 按样式槽映射表逐槽 SCI_STYLESETFORE
    //   （core::SyntaxToken → ui::SyntaxTokenColor 取当前主题色）→ 全文重着色；
    //   无语言（纯文本/超阈值/未命名）→ 卸词法器并恢复默认单色渲染。
    // 幂等：语言未变化时零开销短路（metadata 事件高频触发的防御）。
    // 组装层接线：onMetadataChanged（url/displayName/手动语言变化）→ 本方法；
    // 打开/重载路径的装配在 loadFromDocument 尾部统一完成（force 重着色）
    void setLanguage(core::Document* doc);

    void markSaved(core::Document* doc);  // 保存成功：SCI_SETSAVEPOINT（辅助语义）

    // 本次 Document 内容变化是否源自编辑器回写（组装层防回灌判定）
    bool isApplying(core::Document* doc) const { return applying_ == doc; }

    // —— 视图 ——
    void setWordWrap(bool wrap);  // 全局（旧版语义：所有文档共享）
    bool wordWrap() const { return wordWrap_; }
    void setLineNumbers(bool on);  // 全局（同款语义：所有文档共享；默认显示）
    bool lineNumbers() const { return lineNumbers_; }
    // 回车自动缩进全局开关（默认开启，会话驱动）：仅落标志，SCN_CHARADDED
    //（'\n'）处理时读取判定——无 Scintilla 消息需要重发，开关即生效
    void setAutoIndent(bool on);
    bool autoIndent() const { return autoIndent_; }
    // 编辑区字体全局切换（需求-字体设置；会话驱动，所有已建实例即时生效，
    // 新实例经 configure 继承 font_）。防御：空族名/非正字号回退默认；与
    // 当前值相同则短路（对话框重复确定零开销）。撤销历史/光标/选区不受
    // 影响（仅样式重设），着色文档槽位色在样式传播后重放
    void setFont(const FontSpec& spec);
    const FontSpec& font() const { return font_; }
    // DPI 变化后重算全部实例行号边宽度：跨屏拖动时 Scintilla 子窗口经
    // WM_DPICHANGED_AFTERPARENT 按新 DPI 重测字体，但 zoom 不变、不发
    // SCN_ZOOM，行号宽（SCI_TEXTWIDTH 固定像素）不会自愈——主窗口
    // WM_DPICHANGED 延迟一拍（PostMessage）调用本方法补触发
    void refreshLineNumberWidths();

    // —— 主题（E5）：全部已创建实例按 CurrentPalette 重设配色并重绘 ——
    // 滚动条暗色：实例窗口切换 DarkMode_Explorer 视觉样式类（Win11 深色滚动
    // 条；Win10 无该类时静默回退浅色滚动条）+ FRAMECHANGED 触发非客户区重绘
    void retheme();

    // —— 布局 ——
    void layout(const RECT& contentRect);  // WM_SIZE/DPI 变化后重排全部实例

    void focusActive();                     // 焦点到活动编辑器（无则不动）
    HWND activeWindow() const;              // 活动编辑器窗口（无文档为 nullptr）

    // —— 通知（父窗口 WM_NOTIFY 转发；返回是否为本组件实例的消息）——
    bool handleNotify(const NMHDR* hdr);

    // 状态采样（doc 的编辑器当前光标/选区/字符数；无实例返回零值）
    EditorStatus statusOf(const core::Document* doc) const;

    // 测试钩子：文档对应实例窗口（自动化驱动 WM_CHAR/SCI 消息）
    HWND windowForTest(const core::Document* doc) const;

    // —— 挂接点（组装层）——
    std::function<void(core::Document*)> onUserEdited;   // 用户编辑已回写 Document
    std::function<void(core::Document*)> onCursorChanged; // 光标/选区变化（状态栏刷新）
    // 主选区端点变化时触发（SCN_UPDATEUI 的 selChanged 判定，onCursorChanged
    // 保底逻辑并存、行为不变）。选区同文高亮挂点：组装层接
    // SelectionHighlighter::refresh（选区移动/取消/撤销重做后实时更新高亮）
    std::function<void(core::Document*)> onSelectionChanged;
    // 实例窗口创建/销毁（M3-B：组装层挂多光标子类化等按窗口处理的组件）
    std::function<void(HWND)> onWindowCreated;
    std::function<void(HWND)> onWindowDestroyed;
    // 客户区和非客户区鼠标移动的轻量旁路通知，不拦截 Scintilla 消息。
    void (*onMouseMove)() noexcept = nullptr;

private:
    struct Entry {
        core::Document* doc = nullptr;
        HWND hwnd = nullptr;
        bool loading = false;  // 程序化装载期间抑制 SCN_MODIFIED 回写
        // 上次装配的生效语言（nullptr = 纯文本/未装配；注册表为静态数组，
        // 指针稳定可作身份比较）。语言未变时 setLanguage 零开销短路（metadata
        // 事件每次光标移动都触发，实际重装配仅语言翻转时发生）
        const core::LanguageEntry* lastLanguage = nullptr;
        // 上次 SCN_UPDATEUI 采样的主选区端点（-1 = 未采样）。光标位置不变而
        // 选区端点变化（如查找匹配末端恰落在当前光标处）时，metadata 链不会
        // 触发，需凭此差值直连一次状态栏刷新（F3b 保底，见 handleNotify）
        LRESULT lastSelStart = -1;
        LRESULT lastSelEnd = -1;
        // 上次采样的选区集合数（-1 = 未采样）：多光标 Esc 收缩可保持主选区端点
        // 不变而数量 2→1（multicursorCollapse 保留最末选区），仅凭端点差值判不
        // 出变化；选区同文高亮（需求-选区相同文本高亮）需要该翻转触发恢复重绘
        //（TC-S05），见 handleNotify 的 selChanged 判定
        LRESULT lastSelCount = -1;
    };

    Entry* find(core::Document* doc);
    Entry* find(HWND hwnd);
    const Entry* find(const core::Document* doc) const;
    HWND createEditor();
    void configure(HWND sci, UINT dpi) const;
    // 行号区几何：开启态行号边按行数位数实测加宽（最少 3 位）+ 左边距
    // LineNumberPaddingX，间隙边取 GutterRightGapX，正文左内边距经
    // SCI_SETMARGINLEFT 取 LineNumberPaddingX；关闭态两边宽 0、左内边距恢复
    // 默认 1；三项均与当前值相同才跳过（常规键入零冗余重设）
    void updateLineNumberWidth(HWND sci) const;
    // 字体应用到单实例（setFont 与后续扩展共用；configure 自身在
    // applyThemeColors 之前已设字体，不走本方法）：STYLE_DEFAULT 设字体/
    // 字号 → applyThemeColors（STYLECLEARALL 把默认样式含字体传播到全槽位）→
    // 有词法实例重放 applyLexerStyleColors（防着色槽被清空后丢色）→
    // updateLineNumberWidth（字体度量变化，不依赖 SCN_ZOOM）→ 强制重绘
    void applyFont(HWND sci);
    // 主题相关配色（configure 与 retheme 共用；字体/策略等与主题无关的项不重设）
    static void applyThemeColors(HWND sci);
    // 语言着色装配核心（代码着色 T3）：计算生效语言并按需装配/卸载（含
    // lastLanguage 变化检测）；force = 装载/重载路径（文本已整体替换，样式
    // 须重算——有词法时无条件全文重着色）
    void applyLanguage(Entry& e, bool force);
    // 词法器装配（applyLanguage 的「有语言」分支，Change 检测已由调用方完成）：
    // 全槽位复位默认单色（applyThemeColors——清上一语言的残留槽位色）→
    // SETILEXER → 关键词分组注入 → 样式槽映射着色 → 全文 Colourise
    static void assembleLexer(HWND sci, const core::LanguageEntry& lang);
    // 样式槽映射表逐槽着色（SETILEXER 后与 retheme 重放着色共用：词法器与
    // 关键词不动，只重设颜色；映射表外槽位不设色——applyThemeColors 的
    // STYLECLEARALL 已使其落默认样式）
    static void applyLexerStyleColors(HWND sci, const core::LanguageEntry& lang);
    // 回车自动缩进（SCN_CHARADDED '\n' 后调用）：为每个光标所在新行行首插入
    // 上一行前导空白并推进选区；幂等（Scintilla NewLine 对多光标在全部插入
    // 完成后逐个发 SCN_CHARADDED，重放通知时各行已补齐即跳过）
    void applyEnterIndent(HWND sci);
    void loadFromDocument(Entry& e);

    HWND parent_ = nullptr;
    std::vector<Entry> entries_;
    core::Document* active_ = nullptr;
    core::Document* applying_ = nullptr;  // 编辑器回写进行中（防回灌标志）
    bool wordWrap_ = false;
    bool lineNumbers_ = true;  // 行号显示全局开关（默认显示；宽度随行数自适应）
    bool autoIndent_ = true;   // 回车自动缩进全局开关（默认开启；键入路径读取）
    FontSpec font_{kDefaultFontFamily, editor_metrics::FontPt};  // 全局字体（会话驱动）
    RECT contentRect_{};
};

}  // namespace editor
