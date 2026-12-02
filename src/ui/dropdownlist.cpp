// 通用自绘下拉列表实现。窗口为对话框子窗口（WS_CHILD，无激活语义）；绘制
// 双缓冲一次 BitBlt、仅可见行落笔；滚动条（箭头/轨道/比例滑块）自绘，颜色
// 全部来自主题 token；滚动数学纯函数见头文件（供单测直测）。
//
// 捕获约定：对话框列表展开期间自身 SetCapture，按下命中列表矩形时经
// SendMessage 转发——此时列表**不得** SetCapture（会打断对话框捕获链），
// 仅在无其他窗口捕获（系统直接投递场景）时才自捕获处理按下后拖出抬起。
#include "ui/dropdownlist.h"

#include <windowsx.h>

#include <algorithm>

#include "ui/theme.h"

namespace ui {

namespace {

constexpr wchar_t kClassName[] = L"QcnoteDropdownList";

bool RegisterDropdownListClass() {
    static bool registered = false;
    if (registered) return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &DropdownList::WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kClassName;
    registered = RegisterClassExW(&wc) != 0;
    return registered;
}

// 滚动条箭头字形（实心三角形，形状线索；对齐 doclist drawArrowGlyph）
void drawArrowGlyph(HDC dc, const RECT& btn, bool up, COLORREF color) {
    const int w = btn.right - btn.left;
    const int h = btn.bottom - btn.top;
    if (w <= 0 || h <= 0) return;
    const LONG cx = (btn.left + btn.right) / 2;
    const LONG cy = (btn.top + btn.bottom) / 2;
    const LONG s = static_cast<LONG>(std::max(2, std::min(w, h) / 3));
    POINT pts[3]{};
    if (up) {
        pts[0] = {cx, cy - s};
        pts[1] = {cx - s, cy + s};
        pts[2] = {cx + s, cy + s};
    } else {
        pts[0] = {cx, cy + s};
        pts[1] = {cx - s, cy - s};
        pts[2] = {cx + s, cy - s};
    }
    HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ old = SelectObject(dc, brush);
    Polygon(dc, pts, 3);
    SelectObject(dc, old);
    DeleteObject(brush);
}

}  // namespace

// ---------------------------------------------------------------------------
// 滚动数学纯函数
// ---------------------------------------------------------------------------

int ClampScrollOffset(int offset, int visibleRows, int rowCount) {
    // 空列表 / 可见行 0：偏移无意义，安全返回 0（TC-022 口径，不越界不除零）
    if (visibleRows <= 0 || rowCount <= 0) return 0;
    const int maxOffset = std::max(0, rowCount - visibleRows);
    return std::clamp(offset, 0, maxOffset);
}

int EnsureRowVisible(int offset, int visibleRows, int rowCount, int index) {
    const int rows = std::max(visibleRows, 0);
    if (rows <= 0 || rowCount <= 0) return 0;  // 空列表 / 可见行 0：返回 0
    if (index < offset) return ClampScrollOffset(index, rows, rowCount);
    if (index >= offset + rows) {
        return ClampScrollOffset(index - rows + 1, rows, rowCount);
    }
    return ClampScrollOffset(offset, rows, rowCount);
}

int ComputeVisibleRows(int itemHeightPx, int availableHeightPx, int maxRows) {
    if (itemHeightPx <= 0 || availableHeightPx <= 0 || maxRows <= 0) return 0;
    return std::min(maxRows, availableHeightPx / itemHeightPx);
}

// ---------------------------------------------------------------------------
// 生命周期
// ---------------------------------------------------------------------------

DropdownList::~DropdownList() {
    destroy();
}

bool DropdownList::create(HWND parent) {
    if (!parent || !IsWindow(parent)) return false;
    if (hwnd_) return true;  // 幂等：已挂到宿主则不再创建
    if (!RegisterDropdownListClass()) return false;
    // 子窗口、初始隐藏；WS_EX_NOACTIVATE 防御性声明（子窗口本无激活语义）
    hwnd_ = CreateWindowExW(WS_EX_NOACTIVATE, kClassName, nullptr, WS_CHILD,
                            0, 0, 0, 0, parent, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
    if (!hwnd_) return false;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    return true;
}

void DropdownList::destroy() {
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    visible_ = false;
    clearPressState();
    hoverRow_ = -1;
}

void DropdownList::clearPressState() {
    pressedRow_ = -1;
    sbPressed_ = SbPart::None;
    thumbDrag_ = false;
}

// ---------------------------------------------------------------------------
// 数据与滚动状态机
// ---------------------------------------------------------------------------

void DropdownList::setItems(std::vector<std::wstring> items) {
    items_ = std::move(items);
    // 替换数据即重置选中/滚动（选中首项；空列表 -1 无选中）
    selected_ = items_.empty() ? -1 : 0;
    scrollOffset_ = 0;
    hoverRow_ = -1;
    clearPressState();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

int DropdownList::itemCount() const {
    return static_cast<int>(items_.size());
}

const std::wstring& DropdownList::itemAt(int index) const {
    static const std::wstring kEmpty;
    if (index < 0 || index >= itemCount()) return kEmpty;
    return items_[static_cast<std::size_t>(index)];
}

int DropdownList::selected() const {
    return selected_;
}

void DropdownList::setSelected(int index) {
    if (items_.empty()) return;  // 空列表保持无选中（-1）
    const int clamped = std::clamp(index, 0, itemCount() - 1);
    if (clamped == selected_) return;
    selected_ = clamped;
    ensureRowVisible(selected_);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
    if (onSelectionChanged) onSelectionChanged(selected_);
}

void DropdownList::moveSelection(int delta) {
    if (items_.empty()) return;
    setSelected(selected_ + delta);
}

void DropdownList::pageMove(int dir) {
    moveSelection(dir * std::max(1, layout().visibleRows));
}

void DropdownList::moveToEnd(bool home) {
    if (items_.empty()) return;
    setSelected(home ? 0 : itemCount() - 1);
}

int DropdownList::maxScroll() const {
    return std::max(0, itemCount() - std::max(1, layout().visibleRows));
}

void DropdownList::setScrollOffset(int offset) {
    const int clamped = ClampScrollOffset(offset, layout().visibleRows, itemCount());
    if (clamped == scrollOffset_) return;
    scrollOffset_ = clamped;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void DropdownList::ensureRowVisible(int index) {
    scrollOffset_ = EnsureRowVisible(scrollOffset_, layout().visibleRows,
                                     itemCount(), index);
}

void DropdownList::onWheel(int delta) {
    if (items_.empty()) return;
    // 滚轮 3 行/格：高亮跟随滚动（onSelectionChanged 驱动对话框实时预览）
    moveSelection(delta > 0 ? -dropdownlist_metrics::WheelRowsPerDelta
                            : dropdownlist_metrics::WheelRowsPerDelta);
}

// ---------------------------------------------------------------------------
// 显示
// ---------------------------------------------------------------------------

void DropdownList::show(RECT rect) {
    if (!hwnd_) return;
    SetWindowPos(hwnd_, HWND_TOP, rect.left, rect.top,
                 rect.right - rect.left, rect.bottom - rect.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    visible_ = true;
}

void DropdownList::hide() {
    if (!hwnd_) return;
    // 不残留鼠标捕获（hide 收口；含滑块拖拽/按下行捕获）
    if (GetCapture() == hwnd_) ReleaseCapture();
    ShowWindow(hwnd_, SW_HIDE);
    visible_ = false;
    clearPressState();
    hoverRow_ = -1;
    sbHover_ = SbPart::None;
}

// ---------------------------------------------------------------------------
// 几何与命中
// ---------------------------------------------------------------------------

DropdownList::Layout DropdownList::layout() const {
    Layout g;
    if (!hwnd_) return g;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    g.clientW = rc.right - rc.left;
    g.clientH = rc.bottom - rc.top;
    const UINT dpi = WindowDpi(hwnd_);
    g.rowHeight = Scale(dropdownlist_metrics::RowHeight, dpi);
    g.visibleRows = ComputeVisibleRows(g.rowHeight, g.clientH,
                                       dropdownlist_metrics::MaxVisibleRows);
    const int sbW = Scale(dropdownlist_metrics::ScrollBarWidth, dpi);
    const int btnH = Scale(dropdownlist_metrics::ScrollButtonHeight, dpi);
    g.hasScrollbar = itemCount() > std::max(1, g.visibleRows);
    if (g.hasScrollbar && sbW < g.clientW) {
        g.scrollbar = {rc.right - sbW, rc.top, rc.right, rc.bottom};
        g.sbUp = {g.scrollbar.left, g.scrollbar.top, g.scrollbar.right,
                  g.scrollbar.top + std::min(btnH, g.clientH / 2)};
        g.sbDown = {g.scrollbar.left, g.scrollbar.bottom - std::min(btnH, g.clientH / 2),
                    g.scrollbar.right, g.scrollbar.bottom};
        g.sbTrack = {g.scrollbar.left, g.sbUp.bottom, g.scrollbar.right, g.sbDown.top};
        // 比例滑块（最小高钳制，位置按 offset/maxScroll 比例；最大偏移就地
        // 计算——不得调用 maxScroll()，其内部再调 layout() 会相互递归溢栈）
        const int trackH = g.sbTrack.bottom - g.sbTrack.top;
        if (trackH > 0) {
            const int contentRows = itemCount();
            int thumbH = ::MulDiv(trackH, std::max(1, g.visibleRows), contentRows);
            thumbH = std::max(thumbH, Scale(dropdownlist_metrics::ThumbMinHeight, dpi));
            if (thumbH > trackH) thumbH = trackH;
            const int range = std::max(1, trackH - thumbH);
            const int maxOff = std::max(1, std::max(0, contentRows - std::max(1, g.visibleRows)));
            const int thumbTop = g.sbTrack.top +
                                 ::MulDiv(range, std::clamp(scrollOffset_, 0, maxOff), maxOff);
            g.sbThumb = {g.scrollbar.left + 1, thumbTop, g.scrollbar.right - 1,
                         thumbTop + thumbH};
        } else {
            g.sbThumb = g.sbTrack;
        }
    }
    return g;
}

int DropdownList::rowAt(POINT pt) const {
    const Layout g = layout();
    if (g.rowHeight <= 0) return -1;
    const int listRight = g.hasScrollbar ? g.scrollbar.left : g.clientW;
    if (pt.x < 0 || pt.x >= listRight || pt.y < 0 || pt.y >= g.clientH) return -1;
    const int row = pt.y / g.rowHeight + scrollOffset_;
    return (row >= 0 && row < itemCount()) ? row : -1;
}

DropdownList::SbPart DropdownList::sbHitTest(POINT pt) const {
    const Layout g = layout();
    if (!g.hasScrollbar) return SbPart::None;
    if (PtInRect(&g.sbUp, pt)) return SbPart::Up;
    if (PtInRect(&g.sbDown, pt)) return SbPart::Down;
    if (PtInRect(&g.sbThumb, pt)) return SbPart::Thumb;
    if (PtInRect(&g.sbTrack, pt)) return SbPart::Track;
    return SbPart::None;
}

void DropdownList::startLeaveTrack() {
    if (leaveTracked_) return;
    TRACKMOUSEEVENT tme{};
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = hwnd_;
    if (TrackMouseEvent(&tme)) leaveTracked_ = true;
}

// ---------------------------------------------------------------------------
// 窗口过程
// ---------------------------------------------------------------------------

LRESULT CALLBACK DropdownList::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<DropdownList*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
    return self->proc(hwnd, msg, wp, lp);
}

LRESULT DropdownList::proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint();
        return 0;
    case WM_MOUSEMOVE: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (thumbDrag_ && sbPressed_ == SbPart::Thumb) {
            // 滑块拖拽：光标位移按轨道比例换算 offset
            const Layout g = layout();
            const int trackH = g.sbTrack.bottom - g.sbTrack.top;
            const int thumbH = g.sbThumb.bottom - g.sbThumb.top;
            const int range = std::max(1, trackH - thumbH);
            const int dy = static_cast<int>(pt.y) - static_cast<int>(thumbDragStartPt_.y);
            setScrollOffset(thumbDragStartOffset_ +
                            ::MulDiv(dy, std::max(1, maxScroll()), range));
            return 0;
        }
        const SbPart part = sbHitTest(pt);
        const int row = part == SbPart::None ? rowAt(pt) : -1;
        if (part != sbHover_ || row != hoverRow_) {
            sbHover_ = part;
            hoverRow_ = row;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        startLeaveTrack();
        return 0;
    }
    case WM_LBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        // 不 SetFocus：键盘焦点保持在对话框 EDIT（↓/Enter 经子类化驱动列表），
        // 点击列表只影响鼠标高亮/提交，不转移焦点
        const SbPart part = sbHitTest(pt);
        if (part != SbPart::None) {
            sbPressed_ = part;
            if (!GetCapture()) SetCapture(hwnd);
            const Layout g = layout();
            if (part == SbPart::Up) {
                setScrollOffset(scrollOffset_ - 1);
            } else if (part == SbPart::Down) {
                setScrollOffset(scrollOffset_ + 1);
            } else if (part == SbPart::Track) {
                // 轨道点击 = 翻页（点滑块上方上翻、下方下翻）
                setScrollOffset(pt.y < g.sbThumb.top
                                    ? scrollOffset_ - std::max(1, g.visibleRows)
                                    : scrollOffset_ + std::max(1, g.visibleRows));
            } else {  // Thumb：记锚点开始拖拽
                thumbDrag_ = true;
                thumbDragStartPt_ = pt;
                thumbDragStartOffset_ = scrollOffset_;
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int row = rowAt(pt);
        if (row >= 0) {
            pressedRow_ = row;
            // 对话框捕获链存在（列表展开场景）时不得抢捕获，按下+抬起均由
            // 对话框转发；无捕获（系统直接投递）时自捕获处理拖出抬起
            if (!GetCapture()) SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (sbPressed_ != SbPart::None) {
            clearPressState();
            if (GetCapture() == hwnd) ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int row = rowAt(pt);
        if (pressedRow_ >= 0 && row == pressedRow_) {
            // 单击项：选中并回调（提交/收起由对话框在回调里完成）
            pressedRow_ = -1;
            setSelected(row);
            if (GetCapture() == hwnd) ReleaseCapture();
            if (onItemClicked) onItemClicked(row);
            return 0;
        }
        pressedRow_ = -1;
        if (GetCapture() == hwnd) ReleaseCapture();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        // 系统把滚轮直接投递到列表子窗口的第二路；焦点在 EDIT 时由对话框转发
        onWheel(GET_WHEEL_DELTA_WPARAM(wp));
        return 0;
    }
    case WM_MOUSELEAVE:
        leaveTracked_ = false;
        hoverRow_ = -1;
        sbHover_ = SbPart::None;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_CAPTURECHANGED:
        // 捕获被夺（外部收口）：按下/拖拽状态全部失效
        clearPressState();
        return 0;
    case WM_DESTROY:
        if (GetCapture() == hwnd) ReleaseCapture();  // 窗口销毁撤销捕获
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

void DropdownList::drawScrollbar(HDC dc, const Layout& g) const {
    const ThemePalette& pal = CurrentPalette();
    // 轨道底（含箭头区）：hover 半透明叠加（比列表底深一档的浅轨道）
    HBRUSH tb = CreateSolidBrush(ToColorRef(BlendOver(pal.contentBackground, pal.hover)));
    FillRect(dc, &g.scrollbar, tb);
    DeleteObject(tb);

    // 上下箭头：hover/pressed 叠加 + 三角字形（到边界时字形 textDisabled）
    const auto drawButton = [&](const RECT& btn, bool up, SbPart part, bool atEdge) {
        if (sbHover_ == part || sbPressed_ == part) {
            const uint32_t overlay = sbPressed_ == part ? pal.pressed : pal.hover;
            HBRUSH b = CreateSolidBrush(ToColorRef(
                BlendOver(BlendOver(pal.contentBackground, pal.hover), overlay)));
            FillRect(dc, &btn, b);
            DeleteObject(b);
        }
        const COLORREF glyph =
            atEdge ? ToColorRef(pal.textDisabled)
                   : ToColorRef((sbHover_ == part || sbPressed_ == part) ? pal.textPrimary
                                                                         : pal.textSecondary);
        drawArrowGlyph(dc, btn, up, glyph);
    };
    drawButton(g.sbUp, true, SbPart::Up, scrollOffset_ <= 0);
    drawButton(g.sbDown, false, SbPart::Down, scrollOffset_ >= maxScroll());

    // 比例滑块：拖拽中 accent（即时反馈）；hover 加深；普通 pressed 预合成
    uint32_t thumbColor = BlendOver(pal.contentBackground, pal.pressed);
    if (sbPressed_ == SbPart::Thumb) {
        thumbColor = pal.accent;
    } else if (sbHover_ == SbPart::Thumb) {
        thumbColor = BlendOver(BlendOver(pal.contentBackground, pal.pressed), pal.hover);
    }
    HBRUSH thb = CreateSolidBrush(ToColorRef(thumbColor));
    FillRect(dc, &g.sbThumb, thb);
    DeleteObject(thb);
}

void DropdownList::paint() {
    if (!hwnd_) return;
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd_, &ps);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    const ThemePalette& pal = CurrentPalette();
    const UINT dpi = WindowDpi(hwnd_);
    const Layout g = layout();

    // 内存 DC 双缓冲，一次 BitBlt（避免可见行/滚动条分步绘制的闪烁）
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
    const HGDIOBJ oldBmp = SelectObject(mem, bmp);

    HBRUSH bg = CreateSolidBrush(ToColorRef(pal.contentBackground));
    RECT all{0, 0, w, h};
    FillRect(mem, &all, bg);
    DeleteObject(bg);

    SetBkMode(mem, TRANSPARENT);
    if (font_) SelectObject(mem, font_);

    // 仅绘制可见行 [offset, offset+rows)
    const int textInset = Scale(dropdownlist_metrics::ItemPaddingH, dpi);
    const int rowsRight = g.hasScrollbar ? g.scrollbar.left : w;
    const int first = scrollOffset_;
    const int last = std::min(itemCount(), first + std::max(1, g.visibleRows));
    for (int i = first; i < last; ++i) {
        const int rel = i - first;
        RECT row{0, rel * g.rowHeight, rowsRight, (rel + 1) * g.rowHeight};
        const bool sel = i == selected_;
        const bool hovered = i == hoverRow_ && !thumbDrag_;
        // 选中行高亮与弹出菜单键盘选中同语义（hover token 预合成）；悬停同色
        if (sel || hovered) {
            HBRUSH hb = CreateSolidBrush(ToColorRef(BlendOver(pal.contentBackground, pal.hover)));
            FillRect(mem, &row, hb);
            DeleteObject(hb);
        }
        SetTextColor(mem, ToColorRef(sel ? pal.textPrimary : pal.textSecondary));
        RECT text{row.left + textInset, row.top, row.right - textInset, row.bottom};
        DrawTextW(mem, itemAt(i).c_str(), -1, &text,
                  DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
    }

    if (g.hasScrollbar) drawScrollbar(mem, g);

    // 1px 外框（border token）
    HBRUSH border = CreateSolidBrush(ToColorRef(pal.border));
    RECT top{0, 0, w, Scale(dropdownlist_metrics::FrameWidth, dpi)};
    RECT bottom{0, h - Scale(dropdownlist_metrics::FrameWidth, dpi), w, h};
    RECT left{0, 0, Scale(dropdownlist_metrics::FrameWidth, dpi), h};
    RECT right{w - Scale(dropdownlist_metrics::FrameWidth, dpi), 0, w, h};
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
