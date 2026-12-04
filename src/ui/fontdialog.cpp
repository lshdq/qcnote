// 字体对话框实现。窗口骨架（WS_POPUP + CS_SAVEBITS/CS_DROPSHADOW + Win11
// 圆角 + 把手拖动 + 边界约束 + DPI/双主题）与 ui/numberingdialog.cpp 同模式
//（本任务有意复制骨架而非抽取公共基类，见需求「非目标」）；字体/大小两行为
// 原生 COMBOBOX（CBS_DROPDOWN）：下拉窗口（系统顶层弹出）、输入前缀定位、
// 点击/滚动、鼠标捕获与指针行为全部由系统接管；对话框仅子类化两内嵌编辑框
// 处理流转键（Enter/Esc/Tab/收起态 ↑↓）。非模态：open() 立即返回、不禁用
// 宿主，结果经回调交付，生命周期约定见头文件注释。
#include "ui/fontdialog.h"

#include <windowsx.h>

#include <dwmapi.h>

#include <algorithm>
#include <cwchar>

#include "ui/theme.h"

namespace ui {

namespace {

constexpr wchar_t kFontDialogClassName[] = L"QcnoteFontDialog";
constexpr int kFontComboId = 100;  // 字体组合框（沿用原输入框 ID，e2e 定位）
constexpr int kSizeComboId = 101;  // 字号组合框
constexpr UINT_PTR kEditSubclassId = 0x51431104;  // 内嵌编辑框子类化 id（'QC2'）

// 大小预设档位（与系统字体对话框一致）
const std::vector<std::wstring>& SizePresets() {
    static const std::vector<std::wstring> kPresets{
        L"8",  L"9",  L"10", L"11", L"12", L"14", L"16", L"18",
        L"20", L"22", L"24", L"26", L"28", L"36", L"48", L"72",
    };
    return kPresets;
}

// 读取窗口文本（组合框 = 内嵌编辑框文本；无固定上限）：WM_GETTEXTLENGTH 先
// 量长再动态取，超长输入（粘贴大段文本）不截断
std::wstring WindowTextContent(HWND hwnd) {
    if (!hwnd) return {};
    const int len = static_cast<int>(SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, 0));
    if (len <= 0) return {};
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int copied = static_cast<int>(SendMessageW(hwnd, WM_GETTEXT,
                                                     static_cast<WPARAM>(len + 1),
                                                     reinterpret_cast<LPARAM>(text.data())));
    text.resize(static_cast<std::size_t>(copied < 0 ? 0 : copied));
    return text;
}

// 组合框创建/重排参考总高 = 编辑区高 + 可见行 × 列表行高 + 上下边框（设备
// 像素）。本机 Win11 实测：收起态组合框窗口高由系统按「编辑区行高 + 系统边框
//（约 6px 设备像素，不随 DPI 缩放）」管理，下拉列表高由 CB_SETMINVISIBLE ×
// 列表行高驱动——此参考值仅作为创建/SetWindowPos 的名义高度传入，实际几何在
// layoutCombo 中经行高设置归一。
int ComboTotalHeight(UINT dpi) {
    return Scale(fontdialog_metrics::EditHeight, dpi) +
           fontdialog_metrics::DropdownRows *
               Scale(fontdialog_metrics::DropdownRowHeight, dpi) +
           2;  // 列表上下各 1px 边框
}

// uxtheme SetWindowTheme 动态解析：exe 与单测目标不新增 uxtheme.lib 链接依赖
//（与 theme.cpp ApplyDarkExplorerThemeClass / WindowDpi 同模式；系统必有
// uxtheme.dll，失败静默）。本 TU 自持解析与主题类字串，不复用 theme.cpp。
using SetWindowThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
SetWindowThemeFn ComboSetWindowThemeFn() {
    static const auto fn = reinterpret_cast<SetWindowThemeFn>(
        reinterpret_cast<void*>(::GetProcAddress(
            ::GetModuleHandleW(L"uxtheme.dll"), "SetWindowTheme")));
    return fn;
}

// 组合框主题（DEC-021）：深色套非公开主题类 DarkMode_CFD（组合框整体，含内嵌
// 编辑框与按钮）；浅色置空恢复系统默认。类不存在（Win10 1809 前旧系统）时
// SetWindowTheme 返回错误、视觉保持默认——静默回退，无副作用。
void ApplyComboTheme(HWND combo, bool dark) {
    if (!combo) return;
    if (const SetWindowThemeFn fn = ComboSetWindowThemeFn()) {
        fn(combo, dark ? L"DarkMode_CFD" : nullptr, nullptr);
    }
}

// 下拉列表窗口主题：套 DarkMode_Explorer（深色滚动条/高亮等系统表面，与既有
// EDIT 换肤同口径）。失败静默（个别系统版本下拉仍为浅色——DEC-021 已知限制）。
void ApplyListDarkTheme(HWND list) {
    if (!list) return;
    if (const SetWindowThemeFn fn = ComboSetWindowThemeFn()) {
        fn(list, L"DarkMode_Explorer", nullptr);
    }
}

// ComboLBox 归属查找上下文（visible = 线程内当前可见的 ComboLBox）
struct ComboListFinder {
    HWND visible = nullptr;
};

BOOL CALLBACK ComboListEnumProc(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<ComboListFinder*>(lp);
    wchar_t cls[32] = {};
    if (GetClassNameW(hwnd, cls, 32) == 0 || lstrcmpW(cls, L"ComboLBox") != 0) {
        return TRUE;
    }
    if (IsWindowVisible(hwnd)) {
        ctx->visible = hwnd;
        return FALSE;  // 命中提前结束
    }
    return TRUE;
}

// 组合框下拉列表窗口定位。本机 Win11 实测：ComboLBox 不是组合框的子窗口
//（组合框子窗口里只有内嵌 EDIT），而是线程级顶层弹出窗口，且无 owner
//（GetWindow(GW_OWNER) == nullptr，系统未建立与组合框的归属链）。同一时刻
// 至多一个下拉展开（组合框互斥：展开另一个会先收起当前），故按「线程内当前
// 可见的 ComboLBox」归属不会误认。查找顺序：① 子窗口兜底（防御历史/其他
// 实现形态）；② EnumThreadWindows 取可见者。全部失败返回 nullptr：调用方
// 静默跳过主题套用，不崩溃、不弹错。
HWND FindComboListWindow(HWND combo) {
    if (!combo || !IsWindow(combo)) return nullptr;
    if (HWND child = FindWindowExW(combo, nullptr, L"ComboLBox", nullptr)) return child;
    ComboListFinder ctx;
    EnumThreadWindows(GetCurrentThreadId(), ComboListEnumProc,
                      reinterpret_cast<LPARAM>(&ctx));
    return ctx.visible;
}

// CB_INITSTORAGE 预分配 + 逐项 CB_ADDSTRING：字体为枚举序（不区分大小写升序）、
// 字号为预设序；不加 CBS_SORT（保持来源排序）
void FillCombo(HWND combo, const std::vector<std::wstring>& items) {
    if (!combo) return;
    const int count = static_cast<int>(items.size());
    if (count > 0) {
        SendMessageW(combo, CB_INITSTORAGE, static_cast<WPARAM>(count),
                     static_cast<WPARAM>(count) * 64);
    }
    for (const std::wstring& item : items) {
        SendMessageW(combo, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(item.c_str()));
    }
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

// 前置声明（定义见窗口过程一节；open 安装子类化时使用；ui 命名空间——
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
// 打开 / 关闭（非模态）
// ---------------------------------------------------------------------------

FontDialog::~FontDialog() {
    // 析构防御：仍 active（宿主尚未销毁即析构）→ 先移除子类化，再静默销毁
    //（WM_DESTROY 释放资源；不回调——对象正在消亡）
    if (active_ && hwnd_ && IsWindow(hwnd_)) {
        if (fontEdit_ && IsWindow(fontEdit_)) {
            RemoveWindowSubclass(fontEdit_, FontEditSubclassProc, kEditSubclassId);
        }
        if (sizeEdit_ && IsWindow(sizeEdit_)) {
            RemoveWindowSubclass(sizeEdit_, FontEditSubclassProc, kEditSubclassId);
        }
        DestroyWindow(hwnd_);
    }
    releaseResources();
}

// 资源唯一释放点：WM_DESTROY（窗口已不存在，内嵌编辑框随组合框销毁，不可
// 再 RemoveWindowSubclass）与 finish 幂等兜底共用。句柄全部置空
void FontDialog::releaseResources() {
    hwnd_ = nullptr;
    fontCombo_ = sizeCombo_ = nullptr;
    fontEdit_ = sizeEdit_ = nullptr;
    if (titleFont_) { DeleteObject(titleFont_); titleFont_ = nullptr; }
    if (bodyFont_) { DeleteObject(bodyFont_); bodyFont_ = nullptr; }
    previewFont_.reset(nullptr);
    active_ = false;
    owner_ = nullptr;
}

void FontDialog::open(HWND owner, const FontSelection& prefill,
                      std::function<void(bool accepted, const FontSelection& sel)> onClosed) {
    if (!owner || !IsWindow(owner) || !RegisterFontDialogClass()) {
        return;
    }
    if (active_) {
        // 重复 open：不重建、不覆盖用户输入、不替换回调；置前并聚焦字体框
        if (hwnd_ && IsWindow(hwnd_)) {
            SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            setFocusItem(fontdialog_metrics::FocusFontEdit, false);
        }
        return;
    }
    active_ = true;
    onClosed_ = std::move(onClosed);
    dpi_ = WindowDpi(owner);
    hoverItem_ = pressedItem_ = -1;
    focusVisible_ = false;
    statusText_.clear();
    statusIsError_ = false;
    enChangeGuard_ = 0;
    families_ = EnumerateFontFamilies();  // 每次打开枚举一次（毫秒级）
    // 预填当前生效字体（防御钳制字号到合法范围）
    previewFamily_ = prefill.family.empty() ? std::wstring(L"Consolas") : prefill.family;
    previewSizePt_ = std::clamp(prefill.sizePt, fontdialog_metrics::FontSizeMin,
                                fontdialog_metrics::FontSizeMax);

    titleFont_ = CreateFontW(-Scale(fontdialog_metrics::TitlePixelSize, dpi_), 0,
                             0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    bodyFont_ = CreateFontW(-Scale(fontdialog_metrics::BodyPixelSize, dpi_), 0, 0,
                            0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    rebuildPreviewFont();

    buildLayout();

    // 默认位置：宿主客户区居中（对话框惯例；每次打开复位）
    RECT ownerRect{};
    GetWindowRect(owner, &ownerRect);
    POINT pos{};
    pos.x = ownerRect.left + ((ownerRect.right - ownerRect.left) - width_) / 2;
    pos.y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - height_) / 2;
    const RECT initial = clampDialogRect({pos.x, pos.y, pos.x + width_, pos.y + height_});

    // 非模态：不禁用宿主
    owner_ = owner;
    hwnd_ = CreateWindowExW(0, kFontDialogClassName, L"qcnote", WS_POPUP,
                            initial.left, initial.top, width_, height_, owner_, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) {
        // 创建失败：释放已建字体，回到未打开态
        releaseResources();
        onClosed_ = nullptr;
        return;
    }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    DWORD corner = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    SetImmersiveDark(hwnd_, IsDarkTheme());  // 深色主题下弹出层 DWM 表面随动

    // 字体/大小组合框（原生 COMBOBOX；下拉为系统顶层弹出窗口，创建高度即含
    // 下拉区的总高，未展开时可见部分仅编辑区行）
    const auto createCombo = [&](int id, const RECT& r) {
        HWND combo = CreateWindowExW(
            0, L"COMBOBOX", nullptr,
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | CBS_DROPDOWN |
                CBS_AUTOHSCROLL | CBS_NOINTEGRALHEIGHT,
            r.left, r.top, r.right - r.left, ComboTotalHeight(dpi_), hwnd_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (combo) {
            SendMessageW(combo, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
            ApplyComboTheme(combo, IsDarkTheme());  // 深色 DarkMode_CFD（DEC-021）
        }
        return combo;
    };
    fontCombo_ = createCombo(kFontComboId, fontComboRect_);
    sizeCombo_ = createCombo(kSizeComboId, sizeComboRect_);
    layoutCombo(fontCombo_, fontComboRect_);  // 行高/几何随 DPI 归一
    layoutCombo(sizeCombo_, sizeComboRect_);

    // 内嵌编辑框（系统创建组合框时生成）：子类化流转键（FontEditSubclassProc）
    fontEdit_ = FindWindowExW(fontCombo_, nullptr, L"Edit", nullptr);
    sizeEdit_ = FindWindowExW(sizeCombo_, nullptr, L"Edit", nullptr);
    SetWindowSubclass(fontEdit_, FontEditSubclassProc, kEditSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(sizeEdit_, FontEditSubclassProc, kEditSubclassId,
                      reinterpret_cast<DWORD_PTR>(this));

    // 填充列表项（枚举族 / 字号预设；来源已排序，不加 CBS_SORT）
    FillCombo(fontCombo_, families_);
    FillCombo(sizeCombo_, SizePresets());

    // 程序性预填（CBN_EDITCHANGE 抑制：打开时下拉不展开，TC-034 口径）
    setEditText(fontCombo_, previewFamily_);
    setEditText(sizeCombo_, std::to_wstring(previewSizePt_));

    ShowWindow(hwnd_, SW_SHOW);
    setFocusItem(fontdialog_metrics::FocusFontEdit, false);
    SendMessageW(fontEdit_, EM_SETSEL, 0, -1);  // 全选便于直接重输
    // 自动化注入：创建/显示/焦点就位后同步触发随即返回。onOpened 内同步
    // close() 必须安全——其后不再访问 hwnd_ 及任何窗口句柄
    if (onOpened) onOpened();
}

void FontDialog::close() {
    finish(false, FontSelection{});  // 取消语义：accepted=false（sel 不写回）
}

// 用户关闭序列：先取出回调（回调内可能再次 open），结束拖动 → 移除内嵌编辑
// 框子类化（仍有效）→ DestroyWindow（WM_DESTROY 释放资源）→ 幂等兜底 → 状态
// 复位 → 激活归还 → 最后触发回调（对象完全回到未打开态后）
void FontDialog::finish(bool accepted, const FontSelection& sel) {
    if (!active_) return;
    const HWND owner = owner_;
    std::function<void(bool, const FontSelection&)> cb = std::move(onClosed_);
    onClosed_ = nullptr;
    if (dragging_) endDrag();
    if (fontEdit_ && IsWindow(fontEdit_)) {
        RemoveWindowSubclass(fontEdit_, FontEditSubclassProc, kEditSubclassId);
    }
    if (sizeEdit_ && IsWindow(sizeEdit_)) {
        RemoveWindowSubclass(sizeEdit_, FontEditSubclassProc, kEditSubclassId);
    }
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    releaseResources();  // 幂等兜底：active_=false、owner_=nullptr、句柄置空
    if (owner && IsWindow(owner)) SetActiveWindow(owner);
    if (cb) cb(accepted, sel);
}

void FontDialog::onThemeChanged() {
    if (!active_ || !hwnd_ || !IsWindow(hwnd_)) return;
    SetImmersiveDark(hwnd_, IsDarkTheme());
    collapseDropdowns();  // 系统下拉列表窗口的主题在展开时套用，先收起避免浅色残留
    ApplyComboTheme(fontCombo_, IsDarkTheme());
    ApplyComboTheme(sizeCombo_, IsDarkTheme());
    RedrawWindow(hwnd_, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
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

    header_ = {0, 0, width_, 1 + S(m::PaddingTop) + titleH};
    int y = header_.bottom + S(m::SectionSpacing);

    // 字体行（标签 + 组合框；矩形 = 标签列右缘 → 对话框右内边距。组合框窗口
    // 总高含下拉区，未展开可见部分 = 编辑区行高，行距按此行高推进）
    fontLabel_ = {padH, y, padH + S(m::LabelWidth), y + editH};
    fontComboRect_ = {padH + S(m::LabelWidth), y, width_ - padH, y + editH};
    y += editH + S(m::RowSpacing);

    // 大小行
    sizeLabel_ = {padH, y, padH + S(m::LabelWidth), y + editH};
    sizeComboRect_ = {padH + S(m::LabelWidth), y, width_ - padH, y + editH};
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
// 组合框辅助 / 预览联动
// ---------------------------------------------------------------------------

void FontDialog::setEditText(HWND combo, const std::wstring& text) {
    ++enChangeGuard_;  // 程序性写入不触发预览/展开（CBN_EDITCHANGE 抑制）
    SetWindowTextW(combo, text.c_str());  // 组合框文本 = 内嵌编辑框文本
    --enChangeGuard_;
}

void FontDialog::layoutCombo(HWND combo, const RECT& r) {
    if (!combo) return;
    // 先设几何后设行高：本机实测 SetWindowPos 会让组合框按当前字体重算编辑区
    // 行高（重置此前 CB_SETITEMHEIGHT(-1) 的值），行高设置必须落在其后；下拉
    // 可见行数经 CB_SETMINVISIBLE 声明（系统按 行数 × 列表行高 定下拉列表高）
    SetWindowPos(combo, nullptr, r.left, r.top, r.right - r.left,
                 ComboTotalHeight(dpi_), SWP_NOZORDER | SWP_NOACTIVATE);
    SendMessageW(combo, CB_SETMINVISIBLE, fontdialog_metrics::DropdownRows, 0);
    SendMessageW(combo, CB_SETITEMHEIGHT, 0,
                 Scale(fontdialog_metrics::DropdownRowHeight, dpi_));
    SendMessageW(combo, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1),
                 Scale(fontdialog_metrics::EditHeight, dpi_));
}

void FontDialog::collapseDropdowns() {
    for (HWND combo : {fontCombo_, sizeCombo_}) {
        if (combo && IsWindow(combo) && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0)) {
            SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
        }
    }
}

void FontDialog::previewFromEdits() {
    // 未安装族名 GDI 按名称映射兜底（确定时才校验并报错）
    const std::wstring fam = WindowTextContent(fontCombo_);
    if (!fam.empty()) previewFamily_ = fam;
    int v = 0;
    std::wstring err;
    if (ParseFontSize(WindowTextContent(sizeCombo_), v, err)) previewSizePt_ = v;
    rebuildPreviewFont();
    if (hwnd_) InvalidateRect(hwnd_, &previewRect_, FALSE);
}

void FontDialog::previewFromSelection(HWND combo) {
    const int idx = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (idx < 0) return;
    const int len = static_cast<int>(SendMessageW(combo, CB_GETLBTEXTLEN,
                                                  static_cast<WPARAM>(idx), 0));
    if (len < 0 || len > 1024) return;
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int copied = static_cast<int>(SendMessageW(
        combo, CB_GETLBTEXT, static_cast<WPARAM>(idx),
        reinterpret_cast<LPARAM>(text.data())));
    if (copied < 0) return;
    text.resize(static_cast<std::size_t>(copied));
    if (combo == fontCombo_) {
        previewFamily_ = text;
    } else if (combo == sizeCombo_) {
        int v = 0;
        std::wstring err;
        if (ParseFontSize(text, v, err)) previewSizePt_ = v;
    } else {
        return;  // 非本对话框控件（防御）
    }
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

// ---------------------------------------------------------------------------
// 动作与校验
// ---------------------------------------------------------------------------

void FontDialog::accept() {
    // 校验顺序：字体 → 大小（与「焦点回首个非法框」口径一致）；文本取组合框
    //（GetWindowText 等价于内嵌编辑框文本）。校验通过 → finish(true) 销毁窗口
    // 并回调；非法 → 状态行错误、不关闭
    const std::wstring famText = WindowTextContent(fontCombo_);
    const std::optional<std::wstring> canonical = CanonicalFontFamily(famText);
    if (!canonical) {
        statusText_ = L"字体「" + famText + L"」未安装，请从列表中选择";
        statusIsError_ = true;
        collapseDropdowns();  // 防御：收起可能仍展开的下拉
        setFocusItem(fontdialog_metrics::FocusFontEdit, false);
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    int size = 0;
    std::wstring err;
    if (!ParseFontSize(WindowTextContent(sizeCombo_), size, err)) {
        statusText_ = err;
        statusIsError_ = true;
        collapseDropdowns();
        setFocusItem(fontdialog_metrics::FocusSizeEdit, false);
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    accepted_.family = *canonical;  // 提交采用枚举拼写
    accepted_.sizePt = size;
    finish(true, accepted_);  // 确定：销毁窗口 → onClosed(true, accepted_)
}

void FontDialog::activateButton(int idx) {
    namespace m = fontdialog_metrics;
    if (idx < 0 || idx >= m::ButtonCount) return;
    if (idx == m::ButtonOk) {
        accept();
    } else {
        close();  // 取消：onClosed(false, …)，设置不写回
    }
}

// ---------------------------------------------------------------------------
// 焦点流转
// ---------------------------------------------------------------------------

void FontDialog::setFocusItem(int idx, bool showVisual) {
    focusItem_ = idx;
    focusVisible_ = showVisual;
    if (idx == fontdialog_metrics::FocusFontEdit && fontCombo_) {
        SetFocus(fontCombo_);  // 组合框自行把焦点交给内嵌编辑框
    } else if (idx == fontdialog_metrics::FocusSizeEdit && sizeCombo_) {
        SetFocus(sizeCombo_);
    } else if (hwnd_) {
        SetFocus(hwnd_);  // 按钮为虚拟焦点（对话框窗口持有键盘焦点）
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void FontDialog::moveFocus(int delta) {
    // 0/1 组合框、2/3 按钮；循环：字体框 → 大小框 → 确定 → 取消
    int next = focusItem_ + delta;
    if (next < fontdialog_metrics::FocusFontEdit) next = fontdialog_metrics::FocusCancel;
    if (next > fontdialog_metrics::FocusCancel) next = fontdialog_metrics::FocusFontEdit;
    setFocusItem(next, true);
}

// ---------------------------------------------------------------------------
// 内嵌编辑框子类化
// ---------------------------------------------------------------------------

// 内嵌编辑框子类化（ui 命名空间可见性经由类 friend 声明）：拦截流转键——
// Enter/Esc/Tab 与收起态 ↑↓——以及可打印字符/退格的 WM_CHAR（键入文本维护 +
// CB_FINDSTRING 系统前缀定位，见 onEditChar：原生展开态自动补全会把匹配项
// 整词填入并全选，实测逐字键入 "Con" 时第二个字符会把已补全文本整段替换成
// 单字符、前缀串无法成立）；展开态 ↑↓ 与 PgUp/PgDn/Home/End、滚轮、鼠标全部
// 放行原生（系统列表导航/捕获）。其余按键与控制字符透传原生。
LRESULT CALLBACK FontEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                      UINT_PTR /*id*/, DWORD_PTR ref) {
    if (msg == WM_CHAR) {
        const wchar_t ch = static_cast<wchar_t>(wp);
        if (ch == L'\r' || ch == L'\t' || ch == L'\x1b') {
            return 1;  // Enter/Tab/Esc 的字符消息：键动作已在 WM_KEYDOWN 拦截
        }
        auto* self = reinterpret_cast<FontDialog*>(ref);
        if (self && (ch == L'\b' || ch >= L' ')) {
            self->onEditChar(hwnd, ch);
            return 1;
        }
        // 其余控制字符透传（编辑框忽略，不影响文本）
    } else if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        auto* self = reinterpret_cast<FontDialog*>(ref);
        if (msg == WM_SYSKEYDOWN && wp == VK_F4) {
            // Alt+F4：Esc 语义关闭（决策 A10）。内嵌编辑框位于组合框内，组合框
            // 控件默认过程不把该键透传到 DefWindowProc（实测不产生 WM_CLOSE），须
            // 显式处理；展开中的下拉先收起（同 Esc 路径），再同步销毁窗口
            if (self) {
                const HWND combo = hwnd == self->fontEdit_ ? self->fontCombo_ : self->sizeCombo_;
                if (combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0)) {
                    SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
                }
                self->close();  // 同步销毁窗口：其后不再访问 self
            }
            return 1;
        }
        if (self) {
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const HWND combo = hwnd == self->fontEdit_ ? self->fontCombo_ : self->sizeCombo_;
            const bool dropped = combo && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0;
            switch (wp) {
            case VK_RETURN:
                // 展开 = 收起高亮（对话框不关）；收起 = 确定校验
                if (dropped) SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
                else self->accept();
                return 1;
            case VK_ESCAPE:
                // 展开 = 仅收起；收起 = 取消
                if (dropped) SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
                else self->close();
                return 1;
            case VK_TAB:
                // 收起并循环流转焦点
                if (dropped) SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
                self->moveFocus(shift ? -1 : 1);
                return 1;
            case VK_DOWN:
            case VK_UP:
                // 收起态 = 展开并吞掉（系统把焦点/导航交给下拉）；展开态放行
                // 原生（系统移动列表高亮）
                if (!dropped) {
                    SendMessageW(combo, CB_SHOWDROPDOWN, TRUE, 0);
                    return 1;
                }
                break;
            default:
                break;  // PgUp/PgDn/Home/End 及其余按键全部放行原生
            }
        }
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}
// ---------------------------------------------------------------------------
// 内嵌编辑框键入（WM_CHAR 拦截路径）
// ---------------------------------------------------------------------------

// 可打印字符/退格的键入处理：在编辑区当前文本上维护插入/替换/退格（选区与
// 光标经 EM_GETSEL/EM_SETSEL），再用 CB_FINDSTRING 做系统前缀定位——只移动
// 列表高亮（CB_SETCURSEL），不过滤列表项、不改键入文本（与需求「系统前缀
// 匹配、不再子串过滤」一致；对比原生行为：展开态自动补全把匹配项整词填入并
// 全选，逐字键入的前缀串无法成立，故此路径自管理文本）。仅此键入字符路径
// 保持旧下拉口径：有匹配 → DEC-020 自动展开显示定位高亮；无匹配 → 不展开/
// 自动收起。粘贴/剪切/Del/撤销/IME 等非键入路径（CBN_EDITCHANGE）仅按编辑
// 区文本刷新预览、不动展开状态——展开时系统会把编辑区文本重同步为高亮项
//（实测），自动展开会覆盖粘贴内容并干扰 IME 组合。程序性写回经
// enChangeGuard_ 抑制 CBN_EDITCHANGE（预览由本函数经 previewFromSelection
// 直出到高亮项拼写，避免按未安装前缀兜底）。
void FontDialog::onEditChar(HWND edit, wchar_t ch) {
    const HWND combo = edit == fontEdit_ ? fontCombo_ : sizeCombo_;
    if (!combo || !IsWindow(combo)) return;
    const std::wstring text = WindowTextContent(combo);
    DWORD start = 0, end = 0;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                 reinterpret_cast<LPARAM>(&end));
    start = std::min<DWORD>(start, static_cast<DWORD>(text.size()));
    end = std::min<DWORD>(end, static_cast<DWORD>(text.size()));
    std::wstring next;
    LONG caret = 0;
    if (ch == L'\b') {
        if (start != end) {
            next = text.substr(0, start) + text.substr(end);
            caret = static_cast<LONG>(start);
        } else if (start > 0) {
            next = text.substr(0, start - 1) + text.substr(start);
            caret = static_cast<LONG>(start) - 1;
        } else {
            return;  // 行首退格：文本无变化，不触发键入路径
        }
    } else {
        next = text.substr(0, start) + std::wstring(1, ch) + text.substr(end);
        caret = static_cast<LONG>(start) + 1;
    }
    const bool droppedBefore =
        SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0;
    // 写回键入文本并复位光标（guard 抑制 CBN_EDITCHANGE；组合框内部对
    // EN_CHANGE 的自动补全若触发，会在下方定位后回写键入文本复位）
    setEditText(combo, next);
    SendMessageW(edit, EM_SETSEL, caret, caret);
    // 系统前缀定位（CB_FINDSTRING 不区分大小写、只定位不改文本）
    const int idx = next.empty()
        ? -1
        : static_cast<int>(SendMessageW(combo, CB_FINDSTRING,
                                        static_cast<WPARAM>(-1),
                                        reinterpret_cast<LPARAM>(next.c_str())));
    if (idx >= 0) {
        ++enChangeGuard_;  // CB_SETCURSEL 回写编辑区文本的 EN_CHANGE 抑制（防御）
        SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(idx), 0);
        --enChangeGuard_;
        if (WindowTextContent(combo) != next) {
            // CB_SETCURSEL 把匹配项文本写进了编辑区：复位为键入文本（保持逐字
            // 键入流，实测行为见 FontEditSubclassProc 注释）
            setEditText(combo, next);
            SendMessageW(edit, EM_SETSEL, caret, caret);
        }
        previewFromSelection(combo);  // 预览随高亮项实时更新（枚举拼写）
    }
    // 展开收口：有匹配未展开 → 自动展开（DEC-020）；无匹配已展开 → 自动收起
    //（空列表展开无意义，与旧过滤口径一致）。展开时系统会把编辑区文本重同步为
    // 高亮项（整词全选，本机实测）——需再次复位为键入文本并恢复光标
    if (!droppedBefore && idx >= 0) {
        SendMessageW(combo, CB_SHOWDROPDOWN, TRUE, 0);
        if (WindowTextContent(combo) != next) {
            setEditText(combo, next);
            SendMessageW(edit, EM_SETSEL, caret, caret);
        }
    } else if (droppedBefore && idx < 0) {
        SendMessageW(combo, CB_SHOWDROPDOWN, FALSE, 0);
    }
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
    case WM_COMMAND: {
        // 原生组合框通知：CBN_EDITCHANGE(5) = 非 WM_CHAR 的编辑变化路径（粘贴/
        // 剪切/Del/撤销/IME 组合串中间态；程序性写入经 enChangeGuard_ 抑制）→
        // 仅按编辑区文本刷新预览、不自动展开——展开时系统会把编辑区文本重同步
        // 为高亮项（实测，粘贴内容可能被旧高亮项覆盖），且展开会干扰 IME 组合；
        // DEC-020 自动展开仅保留在 onEditChar 键入字符路径。CBN_SELCHANGE(1) =
        // 列表高亮变化 → 预览按高亮项；CBN_DROPDOWN(7) = 即将展开 → 给系统下拉
        // 列表窗口套深色主题；CBN_CLOSEUP(8) = 收起 → 无动作（编辑区文本已由
        // 系统同步为高亮/取消项）
        const int code = HIWORD(wp);
        const HWND combo = reinterpret_cast<HWND>(lp);
        switch (code) {
        case CBN_EDITCHANGE:
            if (enChangeGuard_ == 0) {
                previewFromEdits();
            }
            break;
        case CBN_SELCHANGE:
            previewFromSelection(combo);
            break;
        case CBN_DROPDOWN:
            ApplyListDarkTheme(FindComboListWindow(combo));
            break;
        case CBN_CLOSEUP:
        default:
            break;
        }
        return 0;
    }
    case WM_DPICHANGED:
        handleDpiChanged(HIWORD(wp) != 0 ? HIWORD(wp) : LOWORD(wp));
        return 0;
    case WM_MOUSEMOVE: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int hover = -1;  // 2/3 按钮（下拉/定位交互已全部交给系统组合框）
        for (int i = 0; i < m::ButtonCount; ++i) {
            if (PtInRect(&buttons_[i], pt)) hover = i + 2;
        }
        if (hover != hoverItem_) {
            hoverItem_ = hover;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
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
        if (dragging_) {
            endDrag();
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
    case WM_CAPTURECHANGED:
        // 捕获被系统剥夺（按钮按下/标题拖动中切走）：收口按钮/拖动状态即可；
        // 下拉的鼠标捕获归系统下拉列表窗口（不经对话框），收起由系统自行处理
        if (dragging_) dragging_ = false;
        if (pressedItem_ >= 2) pressedItem_ = -1;
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const UINT vk = static_cast<UINT>(wp);
        if (msg == WM_SYSKEYDOWN && vk == VK_F4) {
            // Alt+F4（窗口自身持焦点时经此分支）：交 DefWindowProc → SC_CLOSE 异步
            // 投递 WM_CLOSE → Esc 语义（决策 A10）。焦点在内嵌编辑框时不经过此
            // 分支——EDIT 子类化过程显式 close()（组合框控件默认过程不透传该键，
            // 见 FontEditSubclassProc）
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (vk == VK_ESCAPE) {
            collapseDropdowns();  // 防御（按钮焦点时下拉应已被系统收起）
            close();  // 同步销毁窗口：其后不再访问 this
        } else if (vk == VK_RETURN) {
            if (focusItem_ >= m::FocusOk) activateButton(focusItem_ - m::FocusOk);  // 可能同步关闭
            else accept();  // 防御路径（键盘焦点正常在内嵌编辑框子类化内拦截）
        } else if (vk == VK_SPACE) {
            if (focusItem_ >= m::FocusOk) activateButton(focusItem_ - m::FocusOk);
        } else if (vk == VK_TAB) {
            collapseDropdowns();
            moveFocus(shift ? -1 : 1);
        }
        return 0;
    }
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_CLOSE:
        close();  // Alt+F4/系统关闭：Esc 语义（同步销毁，其后不再访问 this）
        return 0;
    case WM_ACTIVATEAPP:
        if (wp == 0) {
            // 应用失活：结束拖动并收起展开中的下拉（恢复激活时无额外动作，
            // 状态即收起后的干净态）
            if (dragging_) endDrag();
            collapseDropdowns();
        }
        return 0;
    case WM_DESTROY:
        // 自身 close 发起或宿主退出（系统先销毁 owned 窗口；内嵌编辑框已随之
        // 销毁，不可再 RemoveWindowSubclass）：静默释放资源，不回调、不 SetFocus
        releaseResources();
        onClosed_ = nullptr;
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
    // 展开中的下拉在 DPI 变化时收起（几何失效；预览随新 DPI 重建）
    collapseDropdowns();
    dpi_ = newDpi;
    // 重建标题/正文字体（组合框沿用正文字体；预览字体按新 DPI 重建）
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
    SendMessageW(fontCombo_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(sizeCombo_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    rebuildPreviewFont();

    buildLayout();
    // 组合框重排（行高与几何随新 DPI）
    layoutCombo(fontCombo_, fontComboRect_);
    layoutCombo(sizeCombo_, sizeComboRect_);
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

HWND FontDialog::droppedComboForTest() const {
    for (HWND combo : {fontCombo_, sizeCombo_}) {
        if (combo && IsWindow(combo) && SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0)) {
            return combo;
        }
    }
    return nullptr;
}

bool FontDialog::listVisibleForTest() const {
    return droppedComboForTest() != nullptr;
}

int FontDialog::listSelectedForTest() const {
    const HWND combo = droppedComboForTest();
    return combo ? static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0)) : -1;
}

int FontDialog::listItemCountForTest() const {
    const HWND combo = droppedComboForTest();
    return combo ? static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0)) : -1;
}

std::wstring FontDialog::listItemForTest(int index) const {
    const HWND combo = droppedComboForTest();
    if (!combo || index < 0) return {};
    const int len = static_cast<int>(SendMessageW(
        combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0));
    if (len < 0) return {};
    std::wstring text(static_cast<std::size_t>(len) + 1, L'\0');
    const int copied = static_cast<int>(SendMessageW(
        combo, CB_GETLBTEXT, static_cast<WPARAM>(index),
        reinterpret_cast<LPARAM>(text.data())));
    text.resize(copied < 0 ? 0 : static_cast<std::size_t>(copied));
    return text;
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

    // 行标签（输入框边框/焦点环由原生组合框按系统主题自绘）
    SetTextColor(mem, ToColorRef(pal.textSecondary));
    RECT l1 = fontLabel_, l2 = sizeLabel_;
    DrawTextW(mem, L"字体：", -1, &l1, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
    DrawTextW(mem, L"大小：", -1, &l2, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);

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
