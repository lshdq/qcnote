// 字体对话框实现。窗口骨架（WS_POPUP + CS_SAVEBITS/CS_DROPSHADOW + Win11
// 圆角 + 模态循环 + 把手拖动 + 边界约束 + DPI/双主题）与 ui/numberingdialog.cpp
// 同模式（本任务有意复制骨架而非抽取公共基类，见需求「非目标」）；输入框为
// 原生 EDIT 子控件（换肤见头文件注释）；下拉列表为 DropdownList 子窗口。
#include "ui/fontdialog.h"

#include <windowsx.h>

#include <dwmapi.h>

#include <algorithm>
#include <cwchar>

#include "ui/theme.h"

namespace ui {

namespace {

constexpr wchar_t kFontDialogClassName[] = L"QcnoteFontDialog";
constexpr int kFontEditId = 100;
constexpr int kSizeEditId = 101;
constexpr UINT_PTR kEditSubclassId = 0x51431104;  // 'QC2\4'

// 大小预设档位（与系统字体对话框一致）
const std::vector<std::wstring>& SizePresets() {
    static const std::vector<std::wstring> kPresets{
        L"8",  L"9",  L"10", L"11", L"12", L"14", L"16", L"18",
        L"20", L"22", L"24", L"26", L"28", L"36", L"48", L"72",
    };
    return kPresets;
}

// 读取 EDIT 全文（无固定上限）：WM_GETTEXTLENGTH 先量长再动态取，超长输入
//（粘贴大段文本）不截断
std::wstring EditTextContent(HWND edit) {
    if (!edit) return {};
    const int len = static_cast<int>(SendMessageW(edit, WM_GETTEXTLENGTH, 0, 0));
    if (len <= 0) return {};
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int copied = static_cast<int>(SendMessageW(edit, WM_GETTEXT,
                                                     static_cast<WPARAM>(len + 1),
                                                     reinterpret_cast<LPARAM>(text.data())));
    text.resize(static_cast<std::size_t>(copied < 0 ? 0 : copied));
    return text;
}

// 不区分大小写子串匹配（needle 空串恒匹配 = 无过滤文本时显示全列表）
bool ContainsNoCase(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    const int n = static_cast<int>(needle.size());
    const int last = static_cast<int>(hay.size()) - n;
    if (last < 0) return false;
    for (int i = 0; i <= last; ++i) {
        if (_wcsnicmp(hay.c_str() + i, needle.c_str(), n) == 0) return true;
    }
    return false;
}

// ▼ 按钮字形（实心小三角，形状线索；与滚动条箭头字形同款）
void drawDropGlyph(HDC dc, const RECT& btn, COLORREF color) {
    const int w = btn.right - btn.left;
    const int h = btn.bottom - btn.top;
    if (w <= 0 || h <= 0) return;
    const LONG cx = (btn.left + btn.right) / 2;
    const LONG cy = (btn.top + btn.bottom) / 2;
    const LONG s = static_cast<LONG>(std::max(2, std::min(w, h) / 4));
    const POINT pts[3]{{cx - s, cy - s / 2}, {cx + s, cy - s / 2}, {cx, cy + s}};
    HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ old = SelectObject(dc, brush);
    Polygon(dc, pts, 3);
    SelectObject(dc, old);
    DeleteObject(brush);
}

bool RegisterFontDialogClass() {
    static bool registered = false;
    if (registered) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_SAVEBITS | CS_DROPSHADOW;
    wc.lpfnWndProc = &FontDialog::DialogWndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kFontDialogClassName;
    registered = RegisterClassExW(&wc) != 0;
    return registered;
}

}  // namespace

// 前置声明（定义见窗口过程一节；showModal 安装子类化时使用；ui 命名空间——
// 与类内 friend 声明同一实体，不能落入匿名 namespace）
LRESULT CALLBACK FontEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR ref);

// ---------------------------------------------------------------------------
// 字体枚举 / 族名校验 / 字号解析（纯函数，不依赖对话框窗口）
// ---------------------------------------------------------------------------

std::vector<std::wstring> EnumerateFontFamilies() {
    std::vector<std::wstring> names;
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    if (HDC dc = GetDC(nullptr)) {
        const auto proc = [](const LOGFONTW* lpelfe, const TEXTMETRICW*, DWORD,
                             LPARAM lp) -> int {
            auto* out = reinterpret_cast<std::vector<std::wstring>*>(lp);
            // 排除空名与 '@' 前缀竖排字体（需求：不提供竖排族名）
            if (lpelfe && lpelfe->lfFaceName[0] != L'\0' && lpelfe->lfFaceName[0] != L'@') {
                out->push_back(lpelfe->lfFaceName);
            }
            return 1;  // 继续枚举
        };
        EnumFontFamiliesExW(dc, &lf, proc, reinterpret_cast<LPARAM>(&names), 0);
        ReleaseDC(nullptr, dc);
    }
    // 排序：主序不区分大小写（用户可读升序），次序区分大小写（稳定全序）；
    // 随后按不区分大小写去重（同一族经不同 charset/字重回调多次）
    const auto less = [](const std::wstring& a, const std::wstring& b) {
        const int c = _wcsicmp(a.c_str(), b.c_str());
        return c != 0 ? c < 0 : wcscmp(a.c_str(), b.c_str()) < 0;
    };
    std::sort(names.begin(), names.end(), less);
    names.erase(std::unique(names.begin(), names.end(),
                            [](const std::wstring& a, const std::wstring& b) {
                                return _wcsicmp(a.c_str(), b.c_str()) == 0;
                            }),
                names.end());
    return names;
}

std::optional<std::wstring> CanonicalFontFamily(std::wstring_view family) {
    if (family.empty()) return std::nullopt;
    const std::wstring needle(family);
    for (const std::wstring& name : EnumerateFontFamilies()) {
        if (_wcsicmp(name.c_str(), needle.c_str()) == 0) return name;
    }
    return std::nullopt;
}

bool IsFontFamilyInstalled(std::wstring_view family) {
    return CanonicalFontFamily(family).has_value();
}

bool ParseFontSize(std::wstring_view text, int& outSizePt, std::wstring& errorText) {
    const wchar_t kError[] = L"大小须为 6 到 72 的整数";
    // 前后 ASCII 空白容忍
    while (!text.empty() && (text.front() == L' ' || text.front() == L'\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == L' ' || text.back() == L'\t')) {
        text.remove_suffix(1);
    }
    if (text.empty()) {
        errorText.assign(kError);
        return false;
    }
    int value = 0;
    for (const wchar_t c : text) {
        // '+11'（前导加号）/ 小数 / 非数字 / 中间空白均非法（与编号对话框
        //「仅数字」口径一致）；累积超上限即失败（提前退出防整型溢出）
        if (c < L'0' || c > L'9') {
            errorText.assign(kError);
            return false;
        }
        value = value * 10 + (c - L'0');
        if (value > fontdialog_metrics::FontSizeMax) {
            errorText.assign(kError);
            return false;
        }
    }
    if (value < fontdialog_metrics::FontSizeMin) {
        errorText.assign(kError);
        return false;
    }
    outSizePt = value;
    errorText.clear();
    return true;
}

// ---------------------------------------------------------------------------
// 打开 / 模态循环
// ---------------------------------------------------------------------------

FontDialog::~FontDialog() {
    // 防御兜底（正常路径 showModal 出口已清理；对话框未走完即析构时释放）
    if (editBkBrush_) DeleteObject(editBkBrush_);
    if (titleFont_) DeleteObject(titleFont_);
    if (bodyFont_) DeleteObject(bodyFont_);
    previewFont_.reset(nullptr);
}

bool FontDialog::showModal(HWND owner, FontSelection& sel) {
    if (active_ || !owner || !IsWindow(owner) || !RegisterFontDialogClass()) {
        return false;
    }
    active_ = true;
    done_ = false;
    result_ = false;
    dpi_ = WindowDpi(owner);
    hoverItem_ = pressedItem_ = -1;
    focusVisible_ = false;
    statusText_.clear();
    statusIsError_ = false;
    openList_ = OpenList::None;
    captured_ = false;
    forwardedPress_ = false;
    enChangeGuard_ = 0;
    families_ = EnumerateFontFamilies();  // 每次打开枚举一次（毫秒级）
    // 预填当前生效字体（防御钳制字号到合法范围）
    previewFamily_ = sel.family.empty() ? std::wstring(L"Consolas") : sel.family;
    previewSizePt_ = std::clamp(sel.sizePt, fontdialog_metrics::FontSizeMin,
                                fontdialog_metrics::FontSizeMax);

    titleFont_ = CreateFontW(-Scale(fontdialog_metrics::TitlePixelSize, dpi_), 0,
                             0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    bodyFont_ = CreateFontW(-Scale(fontdialog_metrics::BodyPixelSize, dpi_), 0, 0,
                            0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    editBkBrush_ = CreateSolidBrush(ToColorRef(CurrentPalette().contentBackground));
    rebuildPreviewFont();

    buildLayout();

    // 默认位置：宿主客户区居中（对话框惯例；每次打开复位）
    RECT ownerRect{};
    GetWindowRect(owner, &ownerRect);
    POINT pos{};
    pos.x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width_) / 2;
    pos.y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height_) / 2;
    const RECT initial = clampDialogRect({pos.x, pos.y, pos.x + width_, pos.y + height_});

    EnableWindow(owner, FALSE);  // 模态：宿主禁用（编辑器/Tab/菜单不可达）
    owner_ = owner;
    hwnd_ = CreateWindowExW(0, kFontDialogClassName, L"qcnote", WS_POPUP,
                            initial.left, initial.top, width_, height_, owner_, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) {
        // 创建失败：回滚宿主使能并释放已建字体/画刷（与 showModal 出口一致）
        EnableWindow(owner, TRUE);
        if (titleFont_) { DeleteObject(titleFont_); titleFont_ = nullptr; }
        if (bodyFont_) { DeleteObject(bodyFont_); bodyFont_ = nullptr; }
        if (editBkBrush_) { DeleteObject(editBkBrush_); editBkBrush_ = nullptr; }
        previewFont_.reset(nullptr);
        owner_ = nullptr;
        active_ = false;
        return false;
    }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    DWORD corner = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetImmersiveDark(hwnd_, IsDarkTheme());  // 深色主题下弹出层 DWM 表面随动

    // 输入框（原生 EDIT；1px 内缩让父窗口外圈描边可见）
    const auto createEdit = [&](int id, const RECT& r) {
        HWND edit = CreateWindowExW(0, L"EDIT", nullptr,
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    r.left + 1, r.top + 1, r.right - r.left - 2,
                                    r.bottom - r.top - 2, hwnd_,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        if (edit) ApplyDarkExplorerThemeClass(edit, IsDarkTheme());
        return edit;
    };
    fontEdit_ = createEdit(kFontEditId, fontEditRect_);
    sizeEdit_ = createEdit(kSizeEditId, sizeEditRect_);
    SendMessageW(fontEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(sizeEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    // 程序性预填（EN_CHANGE 抑制：打开时列表不展开，TC-034 口径）
    setEditText(fontEdit_, previewFamily_);
    setEditText(sizeEdit_, std::to_wstring(previewSizePt_));

    // EDIT 子类化（dwRefData = this；键拦截见 FontEditSubclassProc）
    SetWindowSubclass(fontEdit_, FontEditSubclassProc, kEditSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(sizeEdit_, FontEditSubclassProc, kEditSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));

    // 下拉列表子窗口（初始隐藏）；回调在 showModal 每轮连接（lambda 捕 this）
    fontList_.create(hwnd_);
    sizeList_.create(hwnd_);
    fontList_.onSelectionChanged = [this](int) { previewFromSelection(); };
    sizeList_.onSelectionChanged = [this](int) { previewFromSelection(); };
    fontList_.onItemClicked = [this](int) { commitList(OpenList::Font); };
    sizeList_.onItemClicked = [this](int) { commitList(OpenList::Size); };

    ShowWindow(hwnd_, SW_SHOW);
    setFocusItem(fontdialog_metrics::FocusFontEdit, false);
    SendMessageW(fontEdit_, EM_SETSEL, 0, -1);  // 全选便于直接重输
    if (onOpened) onOpened();

    MSG msg{};
    while (!done_) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) PostQuitMessage(static_cast<int>(msg.wParam));  // WM_QUIT 透传
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (fontEdit_) RemoveWindowSubclass(fontEdit_, FontEditSubclassProc, kEditSubclassId);
    if (sizeEdit_) RemoveWindowSubclass(sizeEdit_, FontEditSubclassProc, kEditSubclassId);
    if (captured_ && GetCapture() == hwnd_) ReleaseCapture();
    captured_ = false;

    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
    fontEdit_ = sizeEdit_ = nullptr;
    fontList_.destroy();
    sizeList_.destroy();
    if (titleFont_) { DeleteObject(titleFont_); titleFont_ = nullptr; }
    if (bodyFont_) { DeleteObject(bodyFont_); bodyFont_ = nullptr; }
    if (editBkBrush_) { DeleteObject(editBkBrush_); editBkBrush_ = nullptr; }
    previewFont_.reset(nullptr);
    EnableWindow(owner_, TRUE);
    SetActiveWindow(owner_);
    owner_ = nullptr;
    active_ = false;
    if (result_) sel = accepted_;  // 确定：写回（取消不动调用方 sel）
    return result_;
}

void FontDialog::close() {
    if (dragging_) endDrag();
    done_ = true;
}

void FontDialog::endDrag() {
    if (dragging_ && hwnd_) ReleaseCapture();
    dragging_ = false;
}

RECT FontDialog::clampDialogRect(RECT r) const {
    if (!owner_) return r;
    RECT ownerRect{};
    GetWindowRect(owner_, &ownerRect);
    const int keepW = Scale(fontdialog_metrics::KeepWidth, dpi_);
    const int headerH = header_.bottom - header_.top;
    if (r.left < ownerRect.left) r.left = ownerRect.left;
    if (r.top < ownerRect.top) r.top = ownerRect.top;
    if (r.left > ownerRect.right - keepW) {
        r.left = std::max<LONG>(ownerRect.left, ownerRect.right - keepW);
    }
    if (r.top > ownerRect.bottom - headerH) {
        r.top = std::max<LONG>(ownerRect.top, ownerRect.bottom - headerH);
    }
    r.right = r.left + width_;
    r.bottom = r.top + height_;
    return r;
}

// ---------------------------------------------------------------------------
// 布局
// ---------------------------------------------------------------------------

void FontDialog::buildLayout() {
    namespace m = fontdialog_metrics;
    const auto S = [dpi = dpi_](int v) { return Scale(v, dpi); };
    width_ = S(m::Width);
    const int padH = S(m::PaddingH);
    const int titleH = S(m::TitlePixelSize + 6);
    const int editH = S(m::EditHeight);
    const int dropW = S(m::DropButtonWidth);
    const int dropGap = S(m::DropButtonGap);

    header_ = {0, 0, width_, 1 + S(m::PaddingTop) + titleH};
    int y = header_.bottom + S(m::SectionSpacing);

    // 字体行（标签 + 输入框 + ▼）
    fontLabel_ = {padH, y, padH + S(m::LabelWidth), y + editH};
    fontEditRect_ = {padH + S(m::LabelWidth), y,
                     width_ - padH - dropW - dropGap, y + editH};
    fontDropRect_ = {fontEditRect_.right + dropGap, y, width_ - padH, y + editH};
    y += editH + S(m::RowSpacing);

    // 大小行
    sizeLabel_ = {padH, y, padH + S(m::LabelWidth), y + editH};
    sizeEditRect_ = {padH + S(m::LabelWidth), y,
                     width_ - padH - dropW - dropGap, y + editH};
    sizeDropRect_ = {sizeEditRect_.right + dropGap, y, width_ - padH, y + editH};
    y += editH + S(m::SectionSpacing);

    // 预览框
    previewRect_ = {padH, y, width_ - padH, y + S(m::PreviewHeight)};
    y += S(m::PreviewHeight) + S(m::RowSpacing);

    // 状态行
    statusRect_ = {padH, y, width_ - padH, y + S(m::StatusHeight)};
    y += S(m::StatusHeight) + S(m::SectionSpacing);

    // 按钮行：右对齐，从右往左（取消在最右、确定在其左）
    static const wchar_t* kButtonLabels[m::ButtonCount] = {L"确定", L"取消"};
    const int btnH = S(m::ButtonHeight);
    int xRight = width_ - padH;
    for (int i = m::ButtonCount - 1; i >= 0; --i) {
        int textW = 0;
        if (HDC dc = GetDC(nullptr)) {
            const HGDIOBJ old = SelectObject(dc, bodyFont_ ? bodyFont_ : GetStockObject(SYSTEM_FONT));
            SIZE sz{};
            if (GetTextExtentPoint32W(dc, kButtonLabels[i], lstrlenW(kButtonLabels[i]), &sz)) {
                textW = sz.cx;
            }
            SelectObject(dc, old);
            ReleaseDC(nullptr, dc);
        }
        const int btnW = std::max(S(m::ButtonMinWidth), textW + S(24));
        buttons_[i] = {xRight - btnW, y, xRight, y + btnH};
        xRight -= btnW + S(m::ButtonSpacing);
    }
    y += btnH + S(m::ButtonsToBottom);
    height_ = y + 1;
}

// ---------------------------------------------------------------------------
// 列表 / 预览联动
// ---------------------------------------------------------------------------

DropdownList& FontDialog::listFor(OpenList which) {
    return which == OpenList::Font ? fontList_ : sizeList_;
}

FontDialog::OpenList FontDialog::listForEdit(HWND edit) const {
    return edit == fontEdit_ ? OpenList::Font : OpenList::Size;
}

void FontDialog::setEditText(HWND edit, const std::wstring& text) {
    ++enChangeGuard_;  // 程序性写入不触发过滤/展开（EN_CHANGE 抑制）
    SetWindowTextW(edit, text.c_str());
    --enChangeGuard_;
}

void FontDialog::applyFilter(OpenList which) {
    const std::wstring text =
        EditTextContent(which == OpenList::Font ? fontEdit_ : sizeEdit_);
    const std::vector<std::wstring>& source =
        which == OpenList::Font ? families_ : SizePresets();
    std::vector<std::wstring> filtered;
    filtered.reserve(source.size());
    for (const std::wstring& item : source) {
        if (ContainsNoCase(item, text)) filtered.push_back(item);
    }
    if (filtered.empty()) {
        // 无匹配：不展开/自动收起（空列表展开无意义；Enter 直达确定校验——
        // 未安装族名路径 TC-037 的口径）
        hideList();
        return;
    }
    DropdownList& list = listFor(which);
    list.setItems(std::move(filtered));
    list.setSelected(0);  // 过滤后首项高亮
    openDropdown(which);
    previewFromSelection();
}

void FontDialog::expandList(OpenList which) {
    // ↑/↓/▼ 展开 = 完整列表（浏览全部项）+ 高亮当前输入对应项（不区分大小写
    // 全等；无匹配保持首项）——过滤仅由输入（EN_CHANGE）触发，两条路径正交
    DropdownList& list = listFor(which);
    const std::vector<std::wstring>& source =
        which == OpenList::Font ? families_ : SizePresets();
    list.setItems(source);
    list.setSelected(0);
    openDropdown(which);
    const std::wstring text =
        EditTextContent(which == OpenList::Font ? fontEdit_ : sizeEdit_);
    for (int i = 0; i < list.itemCount(); ++i) {
        if (_wcsicmp(list.itemAt(i).c_str(), text.c_str()) == 0) {
            list.setSelected(i);
            break;
        }
    }
    previewFromSelection();
}

void FontDialog::openDropdown(OpenList which) {
    if (!hwnd_) return;
    if (openList_ != OpenList::None && openList_ != which) hideList();  // 互斥
    const RECT& editRect = which == OpenList::Font ? fontEditRect_ : sizeEditRect_;
    // 可见行数 = min(项数, 客户区剩余高度可容纳行数, 10)（ComputeVisibleRows）
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int rowH = Scale(dropdownlist_metrics::RowHeight, dpi_);
    const int top = editRect.bottom + Scale(fontdialog_metrics::ListGap, dpi_);
    const int avail = rc.bottom - top;
    const int rows = std::max(
        1, ComputeVisibleRows(rowH, avail, dropdownlist_metrics::MaxVisibleRows));
    const int right = width_ - Scale(fontdialog_metrics::PaddingH, dpi_);
    openListRect_ = {editRect.left, top, right, top + rows * rowH};
    listFor(which).setFont(bodyFont_);
    listFor(which).show(openListRect_);
    openList_ = which;
    // 展开期间对话框自身捕获：列表外按下 = 收起并吞掉（命中矩形则转发列表）
    if (!captured_) {
        SetCapture(hwnd_);
        captured_ = GetCapture() == hwnd_;
    }
    InvalidateRect(hwnd_, nullptr, FALSE);  // ▼ 按钮展开态刷新
}

void FontDialog::hideList() {
    if (openList_ == OpenList::None) return;
    listFor(openList_).hide();
    openList_ = OpenList::None;
    forwardedPress_ = false;
    if (captured_ && GetCapture() == hwnd_) ReleaseCapture();
    captured_ = false;
    previewFromText();  // 预览回退输入框当前值
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FontDialog::commitList(OpenList which) {
    DropdownList& list = listFor(which);
    const int idx = list.selected();
    if (idx >= 0) {
        // 提交高亮项到输入框（抑制 EN_CHANGE：收起状态不被过滤逻辑重开）
        setEditText(which == OpenList::Font ? fontEdit_ : sizeEdit_, list.itemAt(idx));
    }
    hideList();  // 预览回退输入框当前值（= 提交值）
}

void FontDialog::previewFromSelection() {
    if (openList_ == OpenList::Font) {
        const int idx = fontList_.selected();
        if (idx >= 0) previewFamily_ = fontList_.itemAt(idx);
    } else if (openList_ == OpenList::Size) {
        const int idx = sizeList_.selected();
        if (idx >= 0) {
            int v = 0;
            std::wstring err;
            if (ParseFontSize(sizeList_.itemAt(idx), v, err)) previewSizePt_ = v;
        }
    } else {
        return;  // 无展开不改预览（回退由 hideList → previewFromText 处理）
    }
    rebuildPreviewFont();
    if (hwnd_) InvalidateRect(hwnd_, &previewRect_, FALSE);
}

void FontDialog::previewFromText() {
    // 未安装族名 GDI 按名称映射兜底（确定时才校验并报错）
    const std::wstring fam = EditTextContent(fontEdit_);
    if (!fam.empty()) previewFamily_ = fam;
    int v = 0;
    std::wstring err;
    if (ParseFontSize(EditTextContent(sizeEdit_), v, err)) previewSizePt_ = v;
    rebuildPreviewFont();
    if (hwnd_) InvalidateRect(hwnd_, &previewRect_, FALSE);
}

void FontDialog::rebuildPreviewFont() {
    // 像素高 = round(pt × dpi / 72)（与 Scintilla pt→px 换算一致）
    const int px = ::MulDiv(previewSizePt_, static_cast<int>(dpi_), 72);
    previewFont_.reset(CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                   CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                   DEFAULT_PITCH | FF_DONTCARE, previewFamily_.c_str()));
}

bool FontDialog::forwardWheelToOpenList(int delta) {
    if (openList_ == OpenList::None) return false;
    listFor(openList_).onWheel(delta);
    return true;
}

void FontDialog::forwardToList(UINT msg, WPARAM wp, LPARAM lp) {
    if (openList_ == OpenList::None) return;
    POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    pt.x -= openListRect_.left;
    pt.y -= openListRect_.top;
    SendMessageW(listFor(openList_).hwndForTest(), msg, wp, MAKELPARAM(pt.x, pt.y));
}

// ---------------------------------------------------------------------------
// 动作与校验
// ---------------------------------------------------------------------------

void FontDialog::accept() {
    // 校验顺序：字体 → 大小（与「焦点回首个非法框」口径一致）
    const std::wstring famText = EditTextContent(fontEdit_);
    const std::optional<std::wstring> canonical = CanonicalFontFamily(famText);
    if (!canonical) {
        statusText_ = L"字体「" + famText + L"」未安装，请从列表中选择";
        statusIsError_ = true;
        hideList();
        setFocusItem(fontdialog_metrics::FocusFontEdit, false);
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    int size = 0;
    std::wstring err;
    if (!ParseFontSize(EditTextContent(sizeEdit_), size, err)) {
        statusText_ = err;
        statusIsError_ = true;
        hideList();
        setFocusItem(fontdialog_metrics::FocusSizeEdit, false);
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    accepted_.family = *canonical;  // 提交采用枚举拼写
    accepted_.sizePt = size;
    result_ = true;
    close();
}

void FontDialog::activateButton(int idx) {
    namespace m = fontdialog_metrics;
    if (idx < 0 || idx >= m::ButtonCount) return;
    if (idx == m::ButtonOk) {
        accept();
    } else {
        close();  // 取消：result_ 保持 false（sel 不写回）
    }
}

// ---------------------------------------------------------------------------
// 焦点流转
// ---------------------------------------------------------------------------

void FontDialog::setFocusItem(int idx, bool showVisual) {
    focusItem_ = idx;
    focusVisible_ = showVisual;
    if (idx == fontdialog_metrics::FocusFontEdit && fontEdit_) {
        SetFocus(fontEdit_);
    } else if (idx == fontdialog_metrics::FocusSizeEdit && sizeEdit_) {
        SetFocus(sizeEdit_);
    } else if (hwnd_) {
        SetFocus(hwnd_);  // 按钮为虚拟焦点（对话框窗口持有键盘焦点）
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FontDialog::moveFocus(int delta) {
    // 0/1 输入框、2/3 按钮；循环：字体框 → 大小框 → 确定 → 取消
    int next = focusItem_ + delta;
    if (next < fontdialog_metrics::FocusFontEdit) next = fontdialog_metrics::FocusCancel;
    if (next > fontdialog_metrics::FocusCancel) next = fontdialog_metrics::FocusFontEdit;
    setFocusItem(next, true);
}

// ---------------------------------------------------------------------------
// EDIT 子类化键动作
// ---------------------------------------------------------------------------

void FontDialog::onEditVertical(bool isFontEdit, int delta) {
    const OpenList which = isFontEdit ? OpenList::Font : OpenList::Size;
    if (openList_ == which) {
        listFor(which).moveSelection(delta);  // 已展开：移动高亮（钳制）
    } else {
        expandList(which);  // 未展开：展开并高亮当前输入对应项
    }
}

void FontDialog::onEditEnter(bool isFontEdit) {
    const OpenList which = isFontEdit ? OpenList::Font : OpenList::Size;
    if (openList_ == which) {
        commitList(which);  // 列表展开 = 提交高亮项并收起（对话框不关）
    } else {
        accept();  // 列表收起 = 确定
    }
}

void FontDialog::onEditEscape() {
    if (openList_ != OpenList::None) {
        hideList();  // 仅收起列表（对话框不关）
    } else {
        close();  // 取消
    }
}

// ---------------------------------------------------------------------------
// 窗口过程
// ---------------------------------------------------------------------------

// EDIT 子类化（ui 命名空间可见性经由类 friend 声明）：↑/↓/Enter/Esc/Tab 与
// PgUp/PgDn/Home/End（列表展开时）拦截转发对话框动作；其余按键（含 IME/编辑
// 行为）透传原生。
LRESULT CALLBACK FontEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR /*id*/, DWORD_PTR ref) {
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        auto* self = reinterpret_cast<FontDialog*>(ref);
        if (self) {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const bool isFont = hwnd == self->fontEdit_;
            switch (wp) {
            case VK_RETURN:
                self->onEditEnter(isFont);
                return 1;
            case VK_ESCAPE:
                self->onEditEscape();
                return 1;
            case VK_TAB:
                self->hideList();  // Tab 收起列表并流转
                self->moveFocus(shift ? -1 : 1);
                return 1;
            case VK_UP:
                self->onEditVertical(isFont, -1);
                return 1;
            case VK_DOWN:
                self->onEditVertical(isFont, +1);
                return 1;
            case VK_PRIOR:  // 列表展开时作用于列表；收起时放行 EDIT 原生行为
                if (self->openList_ != FontDialog::OpenList::None) {
                    self->listFor(self->openList_).pageMove(-1);
                    return 1;
                }
                break;
            case VK_NEXT:
                if (self->openList_ != FontDialog::OpenList::None) {
                    self->listFor(self->openList_).pageMove(+1);
                    return 1;
                }
                break;
            case VK_HOME:
                if (self->openList_ != FontDialog::OpenList::None) {
                    self->listFor(self->openList_).moveToEnd(true);
                    return 1;
                }
                break;
            case VK_END:
                if (self->openList_ != FontDialog::OpenList::None) {
                    self->listFor(self->openList_).moveToEnd(false);
                    return 1;
                }
                break;
            default:
                break;
            }
        }
    } else if (msg == WM_MOUSEWHEEL) {
        // 滚轮第一路：焦点在 EDIT 时转发展开列表（3 行/格；第二路为列表
        // 窗口 WM_MOUSEWHEEL 自处理）
        auto* self = reinterpret_cast<FontDialog*>(ref);
        if (self && self->openList_ != FontDialog::OpenList::None) {
            self->listFor(self->openList_).onWheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 1;
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK FontDialog::DialogWndProc(HWND hwnd, UINT msg, WPARAM wp,
                                           LPARAM lp) {
    auto* self = reinterpret_cast<FontDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->proc(hwnd, msg, wp, lp);
}

LRESULT FontDialog::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    namespace m = fontdialog_metrics;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint();
        return 0;
    case WM_CTLCOLOREDIT: {
        // EDIT 换肤：背景/文字色（主题）；边框/焦点环由父窗口 WM_PAINT 自绘
        const HDC dc = reinterpret_cast<HDC>(wp);
        SetBkColor(dc, ToColorRef(CurrentPalette().contentBackground));
        SetTextColor(dc, ToColorRef(CurrentPalette().textPrimary));
        if (editBkBrush_) return reinterpret_cast<LRESULT>(editBkBrush_);
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    }
    case WM_COMMAND: {
        // 输入过滤：EN_CHANGE（非程序性写入时）→ 按不区分大小写子串过滤并展开
        if (enChangeGuard_ == 0 && HIWORD(wp) == EN_CHANGE) {
            const int id = LOWORD(wp);
            if (id == kFontEditId) {
                applyFilter(OpenList::Font);
            } else if (id == kSizeEditId) {
                applyFilter(OpenList::Size);
            }
        }
        return 0;
    }
    case WM_DPICHANGED:
        handleDpiChanged(HIWORD(wp) != 0 ? HIWORD(wp) : LOWORD(wp));
        return 0;
    case WM_MOUSEMOVE: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (captured_ && openList_ != OpenList::None) {
            // 捕获期悬停转发列表：命中矩形内转发坐标更新列表 hover；
            // 移出矩形仅清除列表悬停（不收起列表——收起由按下路径决定）
            if (PtInRect(&openListRect_, pt)) {
                forwardToList(WM_MOUSEMOVE, wp, lp);
            } else {
                SendMessageW(listFor(openList_).hwndForTest(), WM_MOUSELEAVE, 0, 0);
            }
            return 0;
        }
        int hover = -1;  // 2/3 按钮、4/5 ▼（与 focusItem 低两档同轴）
        for (int i = 0; i < m::ButtonCount; ++i) {
            if (PtInRect(&buttons_[i], pt)) hover = i + 2;
        }
        if (PtInRect(&fontDropRect_, pt)) hover = 4;
        if (PtInRect(&sizeDropRect_, pt)) hover = 5;
        if (hover != hoverItem_) {
            hoverItem_ = hover;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (captured_ && openList_ != OpenList::None) {
            // 列表展开期：命中列表矩形转发；否则收起并吞掉该次点击
            //（不触发按钮、不改焦点项）
            if (PtInRect(&openListRect_, pt)) {
                forwardToList(WM_LBUTTONDOWN, wp, lp);
                forwardedPress_ = true;
            } else {
                hideList();
            }
            return 0;
        }
        if (PtInRect(&fontDropRect_, pt)) {
            pressedItem_ = 4;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (PtInRect(&sizeDropRect_, pt)) {
            pressedItem_ = 5;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        for (int i = 0; i < m::ButtonCount; ++i) {
            if (PtInRect(&buttons_[i], pt)) {
                pressedItem_ = i + 2;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
        }
        if (PtInRect(&header_, pt)) {  // 标题条拖动把手
            POINT cursor{};
            GetCursorPos(&cursor);
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            dragOrigin_ = {cursor.x - wr.left, cursor.y - wr.top};
            dragging_ = true;
            SetCapture(hwnd_);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (captured_ && openList_ != OpenList::None) {
            // 捕获期按下在列表内的抬起转发（单击项提交由列表回调收口）
            if (forwardedPress_ && PtInRect(&openListRect_, pt)) {
                forwardToList(WM_LBUTTONUP, wp, lp);
            }
            forwardedPress_ = false;
            return 0;
        }
        if (dragging_) {
            endDrag();
            return 0;
        }
        if (pressedItem_ >= 4) {  // ▼ 按钮：点击展开/收起
            const int idx = pressedItem_ - 4;
            pressedItem_ = -1;
            ReleaseCapture();
            const bool inDrop = (idx == 0 && PtInRect(&fontDropRect_, pt)) ||
                                (idx == 1 && PtInRect(&sizeDropRect_, pt));
            if (inDrop) {
                const OpenList which = idx == 0 ? OpenList::Font : OpenList::Size;
                if (openList_ == which) {
                    hideList();
                } else {
                    expandList(which);
                }
            } else {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (pressedItem_ >= 2) {
            const int idx = pressedItem_ - 2;
            pressedItem_ = -1;
            ReleaseCapture();
            if (PtInRect(&buttons_[idx], pt)) {
                activateButton(idx);
            } else {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        // 捕获期滚轮命中列表矩形 → 转发（焦点不在 EDIT 的兜底路径）
        if (captured_ && openList_ != OpenList::None) {
            const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (PtInRect(&openListRect_, pt)) {
                forwardWheelToOpenList(GET_WHEEL_DELTA_WPARAM(wp));
            }
            return 0;
        }
        break;
    }
    case WM_CAPTURECHANGED:
        // 捕获被系统剥夺（如模态中切走应用再切回）：先清捕获/转发守卫，再收起
        // 展开中的列表——展开态依赖「对话框持有捕获 + 列表外按下收起」的鼠标
        // 路由前提，捕获丢失后空白点击不再收口，必须在此收列表（含预览回退）。
        // hideList 的 ReleaseCapture 有 GetCapture()==hwnd_ 守卫：此时捕获已不
        // 属于本窗口，不会再入本分支（无递归）。
        if (dragging_) dragging_ = false;
        if (pressedItem_ >= 2) pressedItem_ = -1;
        forwardedPress_ = false;
        if (openList_ != OpenList::None) {
            captured_ = false;  // 先清守卫：hideList 不再尝试 ReleaseCapture
            hideList();
        } else {
            captured_ = false;
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const UINT vk = static_cast<UINT>(wp);
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (vk == VK_ESCAPE) {
            if (openList_ != OpenList::None) hideList();  // 防御（按钮焦点时列表应已收起）
            else close();
        } else if (vk == VK_RETURN) {
            if (focusItem_ >= m::FocusOk) activateButton(focusItem_ - m::FocusOk);
            else accept();  // 防御路径（键盘焦点正常在 EDIT 子类化内拦截）
        } else if (vk == VK_SPACE) {
            if (focusItem_ >= m::FocusOk) activateButton(focusItem_ - m::FocusOk);
        } else if (vk == VK_TAB) {
            hideList();
            moveFocus(shift ? -1 : 1);
        }
        return 0;
    }
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_CLOSE:
        close();  // Alt+F4/系统关闭：Esc 语义
        return 0;
    case WM_ACTIVATEAPP:
        if (wp == 0) {
            // 应用失活：结束拖动并收起展开中的列表（恢复激活时无额外动作，
            // 列表状态即收起后的干净态）
            if (dragging_) endDrag();
            hideList();
        }
        return 0;
    case WM_DESTROY:
        done_ = true;  // 窗口销毁：无条件结束模态循环（防御）
        return 0;
    default:
        if (msg >= WM_APP && msg <= WM_APP + 9) return 0;  // 测试通道兼容
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// DPI
// ---------------------------------------------------------------------------

void FontDialog::handleDpiChanged(UINT newDpi) {
    if (newDpi == 0) newDpi = 96;
    // 展开中的列表在 DPI 变化时收起（几何失效；预览随新 DPI 重建）
    hideList();
    dpi_ = newDpi;
    // 重建标题/正文字体（EDIT 与列表沿用正文字体；预览字体按新 DPI 重建）
    if (titleFont_) DeleteObject(titleFont_);
    if (bodyFont_) DeleteObject(bodyFont_);
    titleFont_ = CreateFontW(-Scale(fontdialog_metrics::TitlePixelSize, dpi_), 0,
                             0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    bodyFont_ = CreateFontW(-Scale(fontdialog_metrics::BodyPixelSize, dpi_), 0, 0,
                            0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    SendMessageW(fontEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(sizeEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    fontList_.setFont(bodyFont_);
    sizeList_.setFont(bodyFont_);
    rebuildPreviewFont();

    buildLayout();
    // EDIT 重排（创建时同款 1px 内缩）
    if (fontEdit_) {
        SetWindowPos(fontEdit_, nullptr, fontEditRect_.left + 1, fontEditRect_.top + 1,
                     fontEditRect_.right - fontEditRect_.left - 2,
                     fontEditRect_.bottom - fontEditRect_.top - 2,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (sizeEdit_) {
        SetWindowPos(sizeEdit_, nullptr, sizeEditRect_.left + 1, sizeEditRect_.top + 1,
                     sizeEditRect_.right - sizeEditRect_.left - 2,
                     sizeEditRect_.bottom - sizeEditRect_.top - 2,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (hwnd_) {
        SetWindowPos(hwnd_, nullptr, 0, 0, width_, height_,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

// ---------------------------------------------------------------------------
// 测试钩子
// ---------------------------------------------------------------------------

RECT FontDialog::buttonRectForTest(int index) const {
    if (index < 0 || index >= fontdialog_metrics::ButtonCount) return {};
    return buttons_[index];
}

bool FontDialog::listVisibleForTest() const {
    return openList_ != OpenList::None;
}

int FontDialog::listSelectedForTest() const {
    switch (openList_) {
    case OpenList::Font: return fontList_.selected();
    case OpenList::Size: return sizeList_.selected();
    case OpenList::None: break;
    }
    return -1;
}

int FontDialog::listItemCountForTest() const {
    switch (openList_) {
    case OpenList::Font: return fontList_.itemCount();
    case OpenList::Size: return sizeList_.itemCount();
    case OpenList::None: break;
    }
    return -1;
}

std::wstring FontDialog::listItemForTest(int index) const {
    switch (openList_) {
    case OpenList::Font: return fontList_.itemAt(index);
    case OpenList::Size: return sizeList_.itemAt(index);
    case OpenList::None: break;
    }
    return {};
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

void FontDialog::paint() {
    if (!hwnd_) return;
    namespace m = fontdialog_metrics;
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right, h = rc.bottom;
    const ThemePalette& pal = CurrentPalette();

    // 内存 DC 双缓冲，一次 BitBlt
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
    const HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(ToColorRef(pal.contentBackground));
    RECT all{0, 0, w, h};
    FillRect(mem, &all, bg);
    DeleteObject(bg);

    SetBkMode(mem, TRANSPARENT);

    // 标题（把手文本）
    const HGDIOBJ oldFont = SelectObject(mem, titleFont_);
    SetTextColor(mem, ToColorRef(pal.textPrimary));
    RECT titleRect = header_;
    titleRect.left = Scale(m::PaddingH, dpi_);
    titleRect.right = w - Scale(m::PaddingH, dpi_);
    titleRect.top += Scale(m::PaddingTop, dpi_);
    DrawTextW(mem, L"字体", -1, &titleRect,
              DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);

    SelectObject(mem, bodyFont_);
    const int focusRing = Scale(2, dpi_);

    // 输入框外圈：边框（border）/焦点环（accent）
    const auto drawEditFrame = [&](const RECT& r, bool focused) {
        HPEN pen = CreatePen(PS_SOLID, focused ? focusRing : 1,
                             ToColorRef(focused ? pal.accent : pal.border));
        const HGDIOBJ oldPen = SelectObject(mem, pen);
        const HGDIOBJ oldBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, r.left, r.top, r.right, r.bottom);
        SelectObject(mem, oldBrush);
        SelectObject(mem, oldPen);
        DeleteObject(pen);
    };
    drawEditFrame(fontEditRect_, focusItem_ == m::FocusFontEdit);
    drawEditFrame(sizeEditRect_, focusItem_ == m::FocusSizeEdit);

    // 行标签
    SetTextColor(mem, ToColorRef(pal.textSecondary));
    RECT l1 = fontLabel_, l2 = sizeLabel_;
    DrawTextW(mem, L"字体：", -1, &l1, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    DrawTextW(mem, L"大小：", -1, &l2, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

    // ▼ 按钮（hover/pressed 叠加 + 三角字形；展开态视为按下）
    const auto drawDrop = [&](const RECT& r, int hoverIdx, OpenList which) {
        const bool hovered = hoverItem_ == hoverIdx;
        const bool pressed = pressedItem_ == hoverIdx || openList_ == which;
        uint32_t fill = pal.contentBackground;
        if (pressed) fill = BlendOver(pal.contentBackground, pal.pressed);
        else if (hovered) fill = BlendOver(pal.contentBackground, pal.hover);
        HBRUSH fb = CreateSolidBrush(ToColorRef(fill));
        FillRect(mem, &r, fb);
        DeleteObject(fb);
        HPEN pen = CreatePen(PS_SOLID, 1, ToColorRef(pal.border));
        const HGDIOBJ oldPen = SelectObject(mem, pen);
        const HGDIOBJ oldBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, r.left, r.top, r.right, r.bottom);
        SelectObject(mem, oldBrush);
        SelectObject(mem, oldPen);
        DeleteObject(pen);
        drawDropGlyph(mem, r, ToColorRef(pal.textSecondary));
    };
    drawDrop(fontDropRect_, 4, OpenList::Font);
    drawDrop(sizeDropRect_, 5, OpenList::Size);

    // 预览框：1px border 环 + 两行示例文本（按当前族名/字号；超宽裁剪不滚动）
    {
        HPEN pen = CreatePen(PS_SOLID, 1, ToColorRef(pal.border));
        const HGDIOBJ oldPen = SelectObject(mem, pen);
        const HGDIOBJ oldBrush = SelectObject(mem, GetStockObject(NULL_BRUSH));
        Rectangle(mem, previewRect_.left, previewRect_.top,
                  previewRect_.right, previewRect_.bottom);
        SelectObject(mem, oldBrush);
        SelectObject(mem, oldPen);
        DeleteObject(pen);

        const int pad = Scale(m::PreviewPadding, dpi_);
        RECT inner{previewRect_.left + pad, previewRect_.top + pad,
                   previewRect_.right - pad, previewRect_.bottom - pad};
        if (previewFont_.font) SelectObject(mem, previewFont_.font);
        SetTextColor(mem, ToColorRef(pal.textPrimary));
        const int lineH = std::max(1, static_cast<int>(inner.bottom - inner.top) / 2);
        RECT line1{inner.left, inner.top, inner.right, inner.top + lineH};
        RECT line2{inner.left, inner.top + lineH, inner.right, inner.bottom};
        DrawTextW(mem, L"AaBbCcXxYyZz 0123456789", -1, &line1,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
        DrawTextW(mem, L"中文字体预览 汉字显示示例", -1, &line2,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(mem, bodyFont_);
    }

    // 状态行（错误文本 error 色——文本本身即错误线索，颜色仅辅助）
    SetTextColor(mem, ToColorRef(statusIsError_ ? pal.error : pal.textSecondary));
    RECT st = statusRect_;
    DrawTextW(mem, statusText_.c_str(), -1, &st,
              DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);

    // 按钮行
    static const wchar_t* kButtonLabels[m::ButtonCount] = {L"确定", L"取消"};
    for (int i = 0; i < m::ButtonCount; ++i) {
        const RECT& b = buttons_[i];
        const bool hovered = hoverItem_ == i + 2;
        const bool pressed = pressedItem_ == i + 2;
        const bool isDefault = (i == m::ButtonOk);
        uint32_t fill = pal.contentBackground;
        if (isDefault) {
            fill = pal.accent;
            if (pressed) fill = BlendOver(pal.accent, pal.pressed);
            else if (hovered) fill = BlendOver(pal.accent, pal.hover);
        } else {
            if (pressed) fill = BlendOver(pal.contentBackground, pal.pressed);
            else if (hovered) fill = BlendOver(pal.contentBackground, pal.hover);
        }
        HBRUSH fb = CreateSolidBrush(ToColorRef(fill));
        FillRect(mem, &b, fb);
        DeleteObject(fb);
        if (!isDefault) {
            HPEN pen = CreatePen(PS_SOLID, 1, ToColorRef(pal.border));
            HBRUSH border = CreateSolidBrush(ToColorRef(pal.border));
            const HGDIOBJ oldPen = SelectObject(mem, pen);
            const HGDIOBJ oldBrush = SelectObject(mem, border);
            Rectangle(mem, b.left, b.top, b.right, b.bottom);
            SelectObject(mem, oldBrush);
            SelectObject(mem, oldPen);
            DeleteObject(pen);
            DeleteObject(border);
        }
        SetTextColor(mem, ToColorRef(isDefault ? pal.onAccentForeground : pal.textPrimary));
        RECT tr = b;
        DrawTextW(mem, kButtonLabels[i], -1, &tr,
                  DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        // 键盘焦点环
        if (focusVisible_ && focusItem_ == i + 2) {
            HPEN pen = CreatePen(PS_SOLID, focusRing,
                                 ToColorRef(isDefault ? pal.onAccentForeground : pal.focus));
            const HGDIOBJ op = SelectObject(mem, pen);
            const HGDIOBJ ob = SelectObject(mem, GetStockObject(NULL_BRUSH));
            Rectangle(mem, b.left + 2, b.top + 2, b.right - 2, b.bottom - 2);
            SelectObject(mem, ob);
            SelectObject(mem, op);
            DeleteObject(pen);
        }
    }
    SelectObject(mem, oldFont);

    // 1px 边框（投影/圆角由 DWM 提供）
    HBRUSH border = CreateSolidBrush(ToColorRef(pal.border));
    RECT top{0, 0, w, 1}, bottom{0, h - 1, w, h}, left{0, 0, 1, h}, right{w - 1, 0, w, h};
    FillRect(mem, &top, border);
    FillRect(mem, &bottom, border);
    FillRect(mem, &left, border);
    FillRect(mem, &right, border);
    DeleteObject(border);

    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd_, &ps);
}

}  // namespace ui
