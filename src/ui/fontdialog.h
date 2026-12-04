// qcnote 字体对话框（编辑区字体与字号设置，子任务 B）：复用 NumberingDialog
// 的窗口/把手拖动/边界约束/DPI/主题换肤骨架（本任务有意复制骨架而非抽取
// 公共基类——见需求「非目标」，保留为后续重构项）。
//
// 非模态（需求-弹窗非模态化，U1）：open(owner, prefill, onClosed) 立即返回、
// 不禁用宿主；确定 → onClosed(true, sel)（族名为枚举拼写），取消/Esc →
// onClosed(false, …) 不生效。生命周期 Closed →(open)→ Open →(close 或
// WM_DESTROY)→ Closed，active_ 为唯一状态位：用户动作 close() 销毁窗口
//（WM_DESTROY 为唯一资源释放点）→ 状态复位 → 最后触发回调（按值捕获、回调
// 内不得运行嵌套消息循环）；WM_DESTROY 由宿主退出触发时静默释放、不回调。
// 重复 open（已打开）：不重建、不覆盖输入、不替换回调，置前并聚焦首个输入框。
//
// 控件方案（原生组合框）：
// - 字体/大小两行 = 原生 COMBOBOX 子控件（CBS_DROPDOWN | CBS_AUTOHSCROLL |
//   CBS_NOINTEGRALHEIGHT，控件 ID 100/101 供 e2e 定位）：下拉为系统顶层弹出
//   窗口（不被对话框裁剪、不被其他子控件覆盖）、输入前缀定位、点击项/列表外
//   点击收起、滚动条、鼠标捕获与指针行为全部由系统接管。列表项 = 枚举族
//（已按不区分大小写升序）/ 字号预设，不加 CBS_SORT。
// - 流转键 = 子类化两组合框的内嵌编辑框（FindWindowExW 取 "Edit" 子窗口）：
//   Enter = 展开则收起（对话框不关）、否则确定校验；Esc = 展开则收起、否则
//   取消；Tab/Shift+Tab = 收起并循环焦点 字体框 → 大小框 → 确定 → 取消；
//   收起态 ↑/↓ = 展开；展开态 ↑↓/PgUp/PgDn/Home/End 与滚轮全部放行原生。
// - 键入定位与自动展开（DEC-020）：可打印字符/退格的 WM_CHAR 由子类化拦截，
//   自管理编辑区文本（保留键入前缀）+ CB_FINDSTRING 系统前缀定位（只移动列
//   表高亮，不过滤项）+ 有匹配未展开则自动展开；粘贴/剪切/撤销/IME 等其他
//   编辑路径经 CBN_EDITCHANGE（enChangeGuard_ 抑制程序性写入）仅刷新预览、
//   不自动展开（DEC-024：展开时系统会把编辑区重同步为旧高亮项，且干扰 IME）。
// - 深色主题（DEC-021）：组合框套非公开主题类 DarkMode_CFD；CBN_DROPDOWN 时
//   对系统下拉列表窗口（线程级顶层 ComboLBox，无 owner，按线程内唯一
//   可见者归属）套
//   DarkMode_Explorer——与 theme.cpp ApplyDarkExplorerThemeClass 同口径的
//   uxtheme 动态解析，字串本 TU 自持；失败静默回退系统浅色（已知限制）。
// - 预览框 = 自绘：按当前族名/字号绘制两行示例文本（像素高 = pt×dpi/72），
//   超宽裁剪不滚动；CreateFontW 的 HFONT RAII，族名/字号/DPI 变化重建。
//   预览实时联动：CBN_SELCHANGE 按列表高亮项、CBN_EDITCHANGE 按编辑框文本。
// - 状态行 = 确定时校验错误文本（error 色；文本即用户可读错误线索）。
//
// 校验（确定时，顺序字体 → 大小；非法 → 状态行错误 + 不关闭 + 焦点回首个
// 非法框）：族名经 CanonicalFontFamily 不区分大小写匹配，提交用枚举拼写；
// 字号 6–72 整数（前后空白容忍）。
//
// 布局（宽 440 逻辑像素，宿主客户区居中，每次打开复位默认位置）：
//   标题「字体」/ 字体行（标签+组合框）/ 大小行 / 预览框 / 状态行 /
//   按钮行（确定[默认] 取消）
//
// 键盘流转：Tab/Shift+Tab 收起下拉并循环 字体框 → 大小框 → 确定 → 取消；
// Enter = 收起高亮（下拉展开时）或确定（焦点在按钮则触发该按钮）；
// Esc = 仅收起下拉（展开时）或取消。
#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ui {

namespace fontdialog_metrics {

constexpr int FontSizeMin = 6;
constexpr int FontSizeMax = 72;

constexpr int Width = 440;             // 逻辑宽
constexpr int PaddingH = 24;
constexpr int PaddingTop = 20;
constexpr int TitlePixelSize = 14;
constexpr int BodyPixelSize = 12;
constexpr int EditHeight = 28;         // 组合框可见部分（编辑区）行高（逻辑像素）
constexpr int DropdownRowHeight = 26;  // 组合框下拉列表行高（逻辑像素，随 DPI）
constexpr int DropdownRows = 12;       // 下拉可见行数（系统列表窗口自带滚动条）
constexpr int RowSpacing = 8;
constexpr int SectionSpacing = 12;
constexpr int LabelWidth = 52;         // 「字体：」「大小：」标签列宽
constexpr int PreviewHeight = 64;      // 预览框高
constexpr int PreviewPadding = 10;     // 预览文本内缩
constexpr int StatusHeight = 18;
constexpr int ButtonHeight = 32;
constexpr int ButtonMinWidth = 88;
constexpr int ButtonSpacing = 8;
constexpr int ButtonsToBottom = 20;
constexpr int KeepWidth = 80;          // 拖动边界约束（把手最小保留宽）

// 按钮序（0 起从左到右）
constexpr int ButtonOk = 0;      // 确定（默认按钮）
constexpr int ButtonCancel = 1;  // 取消
constexpr int ButtonCount = 2;

// 焦点项（0/1 组合框、2/3 按钮；Tab 循环顺序即此编号顺序）
constexpr int FocusFontEdit = 0;
constexpr int FocusSizeEdit = 1;
constexpr int FocusOk = 2;
constexpr int FocusCancel = 3;

}  // namespace fontdialog_metrics

// 当前选择（打开预填 / 确定写回）
struct FontSelection {
    std::wstring family;
    int sizePt = 11;
    bool operator==(const FontSelection&) const = default;
};

// 已安装字体族：去重、升序（不区分大小写主序、区分大小写次序，稳定全序）、
// 排除 '@' 前缀竖排字体。每次调用重新枚举（毫秒级）。
std::vector<std::wstring> EnumerateFontFamilies();

// 族名是否已安装（不区分大小写）
bool IsFontFamilyInstalled(std::wstring_view family);

// 枚举拼写归一：不区分大小写匹配已安装族 → 返回枚举到的拼写；未安装 → nullopt
std::optional<std::wstring> CanonicalFontFamily(std::wstring_view family);

// 字号解析：前后空白容忍的纯整数、范围 [FontSizeMin, FontSizeMax]；成功写
// outSizePt 并清空 errorText；失败置 errorText =「大小须为 6 到 72 的整数」
// 且不写 outSizePt。'+11' / 小数 / 非数字均非法（防溢出：累积超上限即失败）。
bool ParseFontSize(std::wstring_view text, int& outSizePt, std::wstring& errorText);

class FontDialog {
public:
    FontDialog() = default;
    ~FontDialog();

    FontDialog(const FontDialog&) = delete;
    FontDialog& operator=(const FontDialog&) = delete;

    // 非模态打开（预填 prefill）：立即返回，宿主保持可用。确定 →
    // onClosed(true, sel)（族名为枚举拼写，字号已校验）；取消/Esc →
    // onClosed(false, FontSelection{})。已打开时重复 open：不重建、不覆盖输入、
    // 不替换回调，置前并聚焦字体框。
    void open(HWND owner, const FontSelection& prefill,
              std::function<void(bool accepted, const FontSelection& sel)> onClosed);

    // 用户关闭（取消语义：accepted=false；幂等）。未打开时 no-op。
    void close();

    bool active() const { return active_; }
    HWND hwnd() const { return hwnd_; }  // 组装层判定键盘归属（A6）/自测定位

    // 主题切换（组装层 ApplyThemeToWindowTree 调用；仅 active 时有效）：
    // DWM 沉浸式暗色 + 收起下拉 + 两个组合框主题类（DarkMode_CFD）+ 整窗重绘
    void onThemeChanged();

    // —— 测试钩子（对齐 NumberingDialog 命名惯例）——
    HWND dialogWindowForTest() const { return hwnd_; }
    HWND fontComboForTest() const { return fontCombo_; }  // 字体组合框（ID 100）
    HWND sizeComboForTest() const { return sizeCombo_; }  // 字号组合框（ID 101）
    HWND fontEditForTest() const { return fontEdit_; }    // 字体组合框内嵌编辑框
    HWND sizeEditForTest() const { return sizeEdit_; }    // 字号组合框内嵌编辑框
    RECT buttonRectForTest(int index) const;               // 0=确定 1=取消
    const std::wstring& statusTextForTest() const { return statusText_; }
    bool listVisibleForTest() const;                       // 任一组合框处于展开态
    int listSelectedForTest() const;                       // 展开中组合框 CB_GETCURSEL（-1 无）
    int listItemCountForTest() const;                      // 展开中组合框 CB_GETCOUNT（-1 无）
    std::wstring listItemForTest(int index) const;         // 展开中组合框第 index 项
    std::function<void()> onOpened;                        // 自动化注入（创建/显示/焦点就位后同步
                                                          // 触发随即返回；内部同步 close() 安全）

private:
    static LRESULT CALLBACK DialogWndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void buildLayout();
    void paint();
    void finish(bool accepted, const FontSelection& sel);  // 用户关闭序列（销毁 → 回调）
    void endDrag();
    void releaseResources();  // 资源唯一释放点（WM_DESTROY）+ close 幂等兜底
    RECT clampDialogRect(RECT r) const;
    void accept();                 // 确定：校验 → 关闭并回调 / 报错不关闭
    void activateButton(int idx);  // 按钮/键盘触发统一出口
    void setFocusItem(int idx, bool showFocusVisual);
    void moveFocus(int delta);
    void setEditText(HWND combo, const std::wstring& text);  // 抑制 CBN_EDITCHANGE 的程序性写入
    void onEditChar(HWND edit, wchar_t ch);  // 内嵌编辑框 WM_CHAR：键入文本维护 + 系统前缀定位
    void layoutCombo(HWND combo, const RECT& r);  // 行高/几何随 DPI（创建与 DPI 重建共用）
    void collapseDropdowns();  // 收起两组合框展开中的下拉（防御/失活/DPI 收口）
    void previewFromEdits();               // 预览 = 两组合框编辑区文本（CBN_EDITCHANGE）
    void previewFromSelection(HWND combo); // 预览 = 组合框列表高亮项（CBN_SELCHANGE）
    void rebuildPreviewFont();
    void handleDpiChanged(UINT newDpi);
    HWND droppedComboForTest() const;      // 展开中的组合框（互斥；无则 nullptr）

    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND fontCombo_ = nullptr;  // 字体组合框（原生 COMBOBOX，ID 100）
    HWND sizeCombo_ = nullptr;  // 字号组合框（ID 101）
    HWND fontEdit_ = nullptr;   // 字体组合框内嵌编辑框（系统生成；子类化流转键）
    HWND sizeEdit_ = nullptr;   // 字号组合框内嵌编辑框
    HFONT titleFont_ = nullptr;
    HFONT bodyFont_ = nullptr;
    // 预览 HFONT：族名/字号/DPI 变化频繁重建 → 局部 RAII 包装兜底释放
    struct ScopedPreviewFont {
        HFONT font = nullptr;
        ScopedPreviewFont() = default;
        void reset(HFONT f) {
            if (font) DeleteObject(font);
            font = f;
        }
        ~ScopedPreviewFont() {
            if (font) DeleteObject(font);
        }
        ScopedPreviewFont(const ScopedPreviewFont&) = delete;
        ScopedPreviewFont& operator=(const ScopedPreviewFont&) = delete;
    } previewFont_;
    UINT dpi_ = 96;
    bool active_ = false;      // 唯一状态位
    std::function<void(bool accepted, const FontSelection& sel)> onClosed_;  // 关闭回调
    bool dragging_ = false;
    POINT dragOrigin_{};
    int hoverItem_ = -1;    // 2/3 按钮
    int pressedItem_ = -1;
    int focusItem_ = 0;     // 0/1 组合框、2/3 按钮
    bool focusVisible_ = false;
    bool statusIsError_ = false;
    int enChangeGuard_ = 0;       // >0 时程序性 SetWindowText 不触发预览/展开
    FontSelection accepted_{};    // 确定时暂存（close 前经回调写回调用方）
    std::vector<std::wstring> families_;  // 每次 open 枚举一次
    std::wstring previewFamily_;  // 预览有效族名（列表高亮实时驱动）
    int previewSizePt_ = 11;      // 预览有效字号
    std::wstring statusText_;
    // 布局（设备像素；组合框矩形 = 标签列右缘到对话框右内边距）
    RECT header_{}, fontLabel_{}, fontComboRect_{};
    RECT sizeLabel_{}, sizeComboRect_{};
    RECT previewRect_{}, statusRect_{}, buttons_[2]{};
    int width_ = 0, height_ = 0;

    // 内嵌编辑框子类化过程需要触发确定/取消/焦点循环（见 fontdialog.cpp）
    friend LRESULT CALLBACK FontEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp,
                                                 LPARAM lp, UINT_PTR id,
                                                 DWORD_PTR ref);
};

}  // namespace ui

