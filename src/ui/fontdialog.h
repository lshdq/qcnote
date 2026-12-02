// qcnote 字体对话框（编辑区字体与字号设置，子任务 B）：复用 NumberingDialog
// 的窗口/模态循环/把手拖动/边界约束/DPI/主题换肤骨架（本任务有意复制骨架而
// 非抽取公共基类——见需求「非目标」，保留为后续重构项）。
//
// 控件方案（对齐 NumberingDialog）：
// - 字体/大小输入框 = 原生 EDIT 子控件（IME/读屏原生支持），子类化拦截
//   ↑/↓/Enter/Esc/Tab/PgUp/PgDn/Home/End 驱动下拉列表与确定/取消；文字色/
//   背景经 WM_CTLCOLOREDIT 换肤；1px 边框/accent 焦点环由父窗口自绘。
// - ▼ 按钮 = 自绘（展开/收起对应下拉列表）。
// - 下拉列表 = ui::DropdownList 子窗口（类名 QcnoteDropdownList）：输入框
//   输入经 EN_CHANGE 触发不区分大小写子串过滤并展开、首项高亮；列表高亮
//   移动实时更新预览；展开期间对话框 SetCapture 自身，列表外按下 = 收起并
//   吞掉该次点击（不触发按钮、不改焦点项）。
// - 预览框 = 自绘：按当前族名/字号绘制两行示例文本（像素高 = pt×dpi/72），
//   超宽裁剪不滚动；CreateFontW 的 HFONT RAII，族名/字号/DPI 变化重建。
// - 状态行 = 确定时校验错误文本（error 色；文本即用户可读错误线索）。
//
// 校验（确定时，顺序字体 → 大小；非法 → 状态行错误 + 不关闭 + 焦点回首个
// 非法框）：族名经 CanonicalFontFamily 不区分大小写匹配，提交用枚举拼写；
// 字号 6–72 整数（前后空白容忍）。
//
// 布局（宽 440 逻辑像素，宿主客户区居中，每次打开复位默认位置）：
//   标题「字体」/ 字体行（标签+输入框+▼）/ 大小行 / 预览框 / 状态行 /
//   按钮行（确定[默认] 取消）
//
// 键盘流转：Tab/Shift+Tab 收起列表并循环 字体框 → 大小框 → 确定 → 取消；
// Enter = 提交列表高亮项（列表展开时）或确定（焦点在按钮则触发该按钮）；
// Esc = 仅收起列表（展开时）或取消；PgUp/PgDn/Home/End 列表展开时作用于
// 列表、收起时放行 EDIT 原生行为。
#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui/dropdownlist.h"

namespace ui {

namespace fontdialog_metrics {

constexpr int FontSizeMin = 6;
constexpr int FontSizeMax = 72;

constexpr int Width = 440;             // 逻辑宽
constexpr int PaddingH = 24;
constexpr int PaddingTop = 20;
constexpr int TitlePixelSize = 14;
constexpr int BodyPixelSize = 12;
constexpr int EditHeight = 28;
constexpr int RowSpacing = 8;
constexpr int SectionSpacing = 12;
constexpr int LabelWidth = 52;         // 「字体：」「大小：」标签列宽
constexpr int DropButtonWidth = 24;    // ▼ 按钮宽（逻辑像素）
constexpr int DropButtonGap = 4;       // ▼ 与输入框间距
constexpr int PreviewHeight = 64;      // 预览框高
constexpr int PreviewPadding = 10;     // 预览文本内缩
constexpr int ListGap = 2;             // 列表与所属行间距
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

// 焦点项（0/1 输入框、2/3 按钮；Tab 循环顺序即此编号顺序）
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

    // 模态显示；预填 sel；true = 确定并写回（族名为枚举拼写）；false = 取消/
    // Esc（sel 不被写回）
    bool showModal(HWND owner, FontSelection& sel);

    bool active() const { return active_; }

    // —— 测试钩子（对齐 NumberingDialog 命名惯例）——
    HWND dialogWindowForTest() const { return hwnd_; }
    HWND fontEditForTest() const { return fontEdit_; }
    HWND sizeEditForTest() const { return sizeEdit_; }
    RECT buttonRectForTest(int index) const;               // 0=确定 1=取消
    const std::wstring& statusTextForTest() const { return statusText_; }
    bool listVisibleForTest() const;                       // 任一下拉列表展开
    int listSelectedForTest() const;                       // 展开列表高亮下标（-1 无）
    int listItemCountForTest() const;                      // 展开列表项数（-1 无）
    std::wstring listItemForTest(int index) const;         // 展开列表第 index 项
    std::function<void()> onOpened;                        // 自动化注入（打开后、循环前）

private:
    static LRESULT CALLBACK DialogWndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    // 展开的列表（互斥：同一时刻至多一个）
    enum class OpenList { None, Font, Size };

    void buildLayout();
    void paint();
    void close();
    void endDrag();
    RECT clampDialogRect(RECT r) const;
    void accept();               // 确定：校验 → 写回关闭 / 报错不关闭
    void activateButton(int idx);  // 按钮/键盘触发统一出口
    void setFocusItem(int idx, bool showFocusVisual);
    void moveFocus(int delta);
    void setEditText(HWND edit, const std::wstring& text);  // 抑制 EN_CHANGE 的程序性写入
    void applyFilter(OpenList which);   // 输入文本 → 过滤 + 展开 + 首项高亮
    void expandList(OpenList which);    // 展开（过滤 + 高亮当前输入对应项）
    void openDropdown(OpenList which);  // 计算几何并展开（互斥）
    void hideList();                    // 收起（含捕获收口 + 预览回退输入框）
    void commitList(OpenList which);    // 提交高亮项到输入框并收起
    void previewFromSelection();        // 预览 = 展开列表高亮项
    void previewFromText();             // 预览 = 两输入框当前值
    void rebuildPreviewFont();
    void handleDpiChanged(UINT newDpi);
    DropdownList& listFor(OpenList which);
    OpenList listForEdit(HWND edit) const;
    void forwardToList(UINT msg, WPARAM wp, LPARAM lp);  // 捕获期鼠标/滚轮转发
    // EDIT 子类化键动作（Enter/Esc/↑↓ 语义见类注释）
    void onEditVertical(bool isFontEdit, int delta);
    void onEditEnter(bool isFontEdit);
    void onEditEscape();
    bool forwardWheelToOpenList(int delta);

    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND fontEdit_ = nullptr;
    HWND sizeEdit_ = nullptr;
    DropdownList fontList_;
    DropdownList sizeList_;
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
    HBRUSH editBkBrush_ = nullptr;
    UINT dpi_ = 96;
    bool active_ = false;
    bool done_ = false;
    bool result_ = false;       // showModal 返回值（确定 true）
    bool dragging_ = false;
    POINT dragOrigin_{};
    int hoverItem_ = -1;    // 2/3 按钮、4/5 ▼（与 focusItem 低两档同轴）
    int pressedItem_ = -1;
    int focusItem_ = 0;     // 0/1 输入框、2/3 按钮
    bool focusVisible_ = false;
    bool statusIsError_ = false;
    bool captured_ = false;       // 列表展开期间对话框自身 SetCapture
    bool forwardedPress_ = false; // 本次按下已转发列表（抬起需转发收口）
    int enChangeGuard_ = 0;       // >0 时程序性 SetWindowText 不触发过滤
    OpenList openList_ = OpenList::None;
    RECT openListRect_{};         // 展开列表矩形（对话框客户区坐标，转发坐标换算）
    FontSelection accepted_{};    // 确定时暂存（showModal 返回前写回调用方 sel）
    std::vector<std::wstring> families_;  // 每次 showModal 枚举一次
    std::wstring previewFamily_;  // 预览有效族名（列表高亮实时驱动）
    int previewSizePt_ = 11;      // 预览有效字号
    std::wstring statusText_;
    // 布局（设备像素）
    RECT header_{}, fontLabel_{}, fontEditRect_{}, fontDropRect_{};
    RECT sizeLabel_{}, sizeEditRect_{}, sizeDropRect_{};
    RECT previewRect_{}, statusRect_{}, buttons_[2]{};
    int width_ = 0, height_ = 0;

    // EDIT 子类化过程需要触发列表/确定/焦点循环（见 fontdialog.cpp）
    friend LRESULT CALLBACK FontEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp,
                                                 LPARAM lp, UINT_PTR id,
                                                 DWORD_PTR ref);
};

}  // namespace ui
