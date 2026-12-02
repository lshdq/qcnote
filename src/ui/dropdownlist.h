// qcnote 通用自绘下拉列表（字体对话框的字体族/大小两处复用）：作为对话框
// 的**子窗口**（非顶层弹出：无激活/焦点转移问题、受对话框客户区裁剪），
// 展开时显示、收起时隐藏。
//
// 设计要点：
// - 滚动数学（可见行数计算/偏移钳制/滚入可视区）为纯函数，无窗口依赖，
//   供单测直测（对齐 doclist 的 ComputeDocListGeometry 先例）。
// - 绘制：内存 DC 双缓冲一次 BitBlt；仅绘制可见行 [offset, offset+rows)；
//   选中行高亮 = hover token 与 contentBackground 预合成（与弹出菜单键盘
//   选中同语义，menu.cpp drawItemRow）；自绘滚动条（箭头/轨道/比例滑块，
//   滑块可拖拽），颜色全部来自主题 token，无溢出不绘制滚动条。
// - 鼠标由列表窗口自身处理；滚轮两路生效：焦点在 EDIT 时由对话框经
//   onWheel(delta) 转发，系统把滚轮直接投递到列表子窗口时由
//   WM_MOUSEWHEEL 自处理。
// - 行字体经 setFont(HFONT) 借用（不拥有、不删除——归对话框生命周期管）。
#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace ui {

namespace dropdownlist_metrics {

constexpr int RowHeight = 26;           // 行高（逻辑像素，经 Scale 换算）
constexpr int MaxVisibleRows = 10;      // 可见行数上限（受可用高度约束）
constexpr int ScrollBarWidth = 12;      // 滚动条宽（逻辑像素）
constexpr int ScrollButtonHeight = 14;  // 上下箭头按钮高（逻辑像素）
constexpr int ThumbMinHeight = 16;      // 滑块最小高（逻辑像素）
constexpr int WheelRowsPerDelta = 3;    // 滚轮 3 行/格
constexpr int ItemPaddingH = 10;        // 行文字左缩进（逻辑像素）
constexpr int FrameWidth = 1;           // 列表外框 1px（border token）

}  // namespace dropdownlist_metrics

// —— 滚动数学纯函数（不依赖窗口；空列表/可见行 0 安全返回 0，不越界不除零）——

// 偏移钳制到 [0, max(0, rowCount - visibleRows)]
int ClampScrollOffset(int offset, int visibleRows, int rowCount);

// 返回使 index 落入 [返回值, 返回值 + visibleRows) 的最小偏移：
// 向下越界 → index - visibleRows + 1；向上越界 → index；可视区内 → offset 原样
int EnsureRowVisible(int offset, int visibleRows, int rowCount, int index);

// 可见行数 = min(maxRows, availableHeight / itemHeight)；任一非正 → 0
int ComputeVisibleRows(int itemHeightPx, int availableHeightPx, int maxRows);

class DropdownList {
public:
    DropdownList() = default;
    ~DropdownList();

    DropdownList(const DropdownList&) = delete;
    DropdownList& operator=(const DropdownList&) = delete;

    // 作为 parent 的子窗口创建（初始隐藏）；已创建则幂等返回 true
    bool create(HWND parent);
    void destroy();

    // —— 数据 ——
    void setItems(std::vector<std::wstring> items);  // 替换并重置选中/滚动
    int itemCount() const;
    const std::wstring& itemAt(int index) const;     // 越界 → 空串
    int selected() const;                            // 无选中（空列表）→ -1
    void setSelected(int index);                     // 越界钳制并滚入可视区
    int scrollOffset() const { return scrollOffset_; }
    void moveSelection(int delta);                   // 钳制到 [0, n-1] 并滚入
    void pageMove(int dir);                          // dir=+1 下翻页 / -1 上翻页
    void moveToEnd(bool home);                       // true → 首项 / false → 末项

    // 行字体（借用，不拥有）
    void setFont(HFONT font) { font_ = font; }

    // —— 显示（rect 为父窗口客户区坐标）——
    void show(RECT rect);
    void hide();
    bool visible() const { return visible_; }

    // 滚轮入口：焦点在 EDIT 时由对话框转发；列表窗口 WM_MOUSEWHEEL 直达时自处理
    void onWheel(int delta);

    std::function<void(int)> onItemClicked;       // 单击项（按下+抬起同项）
    std::function<void(int)> onSelectionChanged;  // 选中高亮变化

    HWND hwndForTest() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    void paint();

    // 滚动条部件（命中测试与绘制共用）
    enum class SbPart { None, Up, Down, Track, Thumb };
    struct Layout {
        int rowHeight = 0;     // 物理像素行高
        int visibleRows = 0;
        int clientW = 0, clientH = 0;
        bool hasScrollbar = false;
        RECT scrollbar{}, sbUp{}, sbDown{}, sbTrack{}, sbThumb{};
    };
    Layout layout() const;
    int rowAt(POINT pt) const;
    SbPart sbHitTest(POINT pt) const;
    int maxScroll() const;
    void setScrollOffset(int offset);
    void ensureRowVisible(int index);
    void drawScrollbar(HDC dc, const Layout& g) const;
    void startLeaveTrack();
    void clearPressState();

    HWND hwnd_ = nullptr;
    std::vector<std::wstring> items_;
    int selected_ = -1;
    int scrollOffset_ = 0;
    HFONT font_ = nullptr;        // 借用（不拥有）
    bool visible_ = false;
    int hoverRow_ = -1;
    int pressedRow_ = -1;
    SbPart sbHover_ = SbPart::None;
    SbPart sbPressed_ = SbPart::None;
    bool thumbDrag_ = false;
    POINT thumbDragStartPt_{};    // 滑块拖拽锚点（客户区坐标）
    int thumbDragStartOffset_ = 0;
    bool leaveTracked_ = false;   // TrackMouseEvent 已登记
};

}  // namespace ui
