// qcnote 自绘基础对话框（M2-B，E4）：后续一切应用内弹窗的统一基座——
// M2 用例：打开/保存失败错误框、另存为遮蔽重载失败提示；
// M3 复用：查找替换对话框（顶部对齐 y≈96 经 defaultPos 覆写）；
// M4 复用：未保存三选确认、编码重载确认、草稿冲突汇总。
//
// 两种显示形态（需求-弹窗非模态化；决策 U1/A1/A4/A5）：
//   - showModal（决策类确认框，语义不变）：内嵌消息循环阻塞至用户选择，期间
//     禁用宿主（EnableWindow(FALSE)），并一并禁用宿主拥有的其他「可见、已启用、
//     不带 WS_EX_NOACTIVATE」弹层（A4：非模态工具对话框/提示框在模态期间不可
//     交互，保持「宿主不可交互」契约）；模态结束依次恢复宿主 → 兄弟弹层 →
//     激活归还 → onModalEnded（组装层借此显示模态期间入队的提示）。返回所选
//     按钮 id（Esc 返回 spec.escId；Enter 触发默认按钮）。
//   - show（提示类消息框，非模态）：立即返回、不禁用宿主；独立窗口类
//     QcnoteNoticeWindow（A5：与模态框共用窗口过程，类名独立可区分）。入口守卫：
//     无效 owner / 空按钮丢弃；同一实例已有提示在显示或宿主正被模态框禁用
//     （!IsWindowEnabled(owner)）时入队依次显示（不丢消息）；用户关闭（按钮/
//     Enter/Esc/WM_CLOSE）后触发 onClosed(result) 并 drain 队列（回调内再 show
//     不会重复显示）。show 时记录 GetFocus()，关闭时若仍有效则 SetFocus 还原。
//
// 生命周期（四类对话框共用约定）：Closed →(show/showModal/open)→ Open →
// (close 或 WM_DESTROY)→ Closed；active_ 是唯一状态位。两条清理路径：
//   - 用户动作 close()：结束拖动/捕获 → DestroyWindow（WM_DESTROY 为唯一资源
//     释放点，close 返回前幂等兜底）→ active_=false、owner_=nullptr → 最后触发
//     回调（对象完全回到未打开态后；回调内不得运行嵌套消息循环）；
//   - WM_DESTROY 由宿主退出触发（系统先销毁 owned 窗口）：幂等、静默释放资源
//     并清空队列，不回调、不 SetFocus、不 SetActiveWindow。
//
// E4 可拖动基础语义（完整版 M3/M4 随查找对话框细化的 clamp/复位策略在此定形）：
//   - 默认位置：宿主客户区居中（defaultPos 覆写，屏幕坐标）；
//   - 每次打开复位默认位置（旧 MovableDialog onAboutToShow 复位语义）；
//   - header 标题条为拖动把手：左键按住移动窗口；
//   - 边界约束（把手不丢失）：对话框左上角 clamp 在宿主窗口矩形内
//     [owner.left, owner.right - keepWidth] × [owner.top, owner.bottom - headerH]
//     ——把手整体始终留在宿主窗口内可抓回，弹窗身体允许右/下越界。
//
// 视觉：contentBackground 卡片 + 1px border 边线 + 圆角/投影
// （DWMWCP_ROUNDSMALL + CS_DROPSHADOW，同 MenuHost）；
// 按钮：默认（accent 底 + 白字）/普通（border 描边 + textPrimary），hover/pressed。
#pragma once

#include <windows.h>

#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ui {

namespace dialog_metrics {

constexpr int WidthDefault = 380;     // 逻辑宽（旧 QML MovableDialog width 380/440）
constexpr int PaddingH = 24;          // 卡片水平内边距（旧 Material padding 24）
constexpr int PaddingTop = 20;        // 标题区顶留白
constexpr int TitlePixelSize = 14;    // 标题字号（粗体）
constexpr int MessagePixelSize = 12;  // 正文字号（9pt）
constexpr int TitleToMessageGap = 12;
constexpr int MessageToButtonsGap = 20;
constexpr int ButtonHeight = 32;
constexpr int ButtonMinWidth = 88;
constexpr int ButtonSpacing = 8;
constexpr int ButtonsToBottom = 20;
constexpr int KeepWidth = 80;         // 拖动边界约束：把手最小保留宽（旧 QML keepWidth）

}  // namespace dialog_metrics

// 按钮描述：id 由调用方定义（如 1=确定 / 2=取消 / 3=不保存），返回值即所选 id
struct DialogButtonSpec {
    std::wstring text;
    int id = 0;
    bool isDefault = false;  // Enter 触发 + accent 主按钮视觉
};

struct DialogSpec {
    std::wstring title;       // header 标题（拖动把手文本）
    std::wstring message;     // 正文（\n 换行；自动按宽折行）
    std::vector<DialogButtonSpec> buttons;  // 至少 1 个；从左到右排布
    int escId = 0;            // Esc 关闭返回值（通常 = 取消类按钮 id；0 也合法）
    std::optional<POINT> defaultPos;  // 默认位置覆写（屏幕坐标；空 = 宿主居中）
    int widthLogical = dialog_metrics::WidthDefault;
};

// 对话框尺寸计算（纯函数，单测覆盖）：按消息文本测量高度
// （messageTextLines 为 DrawText 实测折行后的行数，由组件测量传入）。
int ComputeDialogHeight(int lineCount, UINT dpi);

// 模态期间禁用宿主拥有的其他可交互弹层（决策 A4 / A4b 共用助手）：
// 枚举本线程顶层窗口，凡 GW_OWNER == owner、可见、已启用、不带 WS_EX_NOACTIVATE
//（菜单/tooltip 弹层不参与键盘归属，排除）且不等于 except 的窗口 →
// EnableWindow(FALSE)，返回被禁用窗口列表（RestoreOwnedPopups 的入参）。
// DialogHost::showModal（决策类确认框）与组装层的系统文件对话框（打开/另存为/
// 重命名/文档列表）共用同一契约：「模态期间宿主及其弹层不可交互」。
// 已知限制：字体对话框下拉 ComboLBox 无 owner 不会被禁用（仅影响预览）。
std::vector<HWND> DisableOwnedPopups(HWND owner, HWND except);
// 恢复 DisableOwnedPopups 禁用的窗口（已销毁的跳过）；对空列表为空操作
void RestoreOwnedPopups(const std::vector<HWND>& disabled);

class DialogHost {
public:
    DialogHost() = default;
    ~DialogHost();

    DialogHost(const DialogHost&) = delete;
    DialogHost& operator=(const DialogHost&) = delete;

    // 模态显示（决策类确认框）：阻塞至按钮选择/Esc 关闭，返回所选按钮 id 或
    // escId。期间禁用宿主与宿主拥有的其他可交互弹层（A4），返回前依次恢复并
    // 归还激活；退出时触发 onModalEnded。同一实例正在显示时不重入（直接返回
    // escId）——模态确认框与非模态提示在生产中分属不同实例（g_dialogHost /
    // g_noticeHost，A1）。
    int showModal(HWND owner, const DialogSpec& spec);

    // 非模态提示：立即返回、不禁用宿主；用户关闭后 onClosed(result)。无效
    // owner / 空按钮丢弃；已有提示在显示或宿主被模态框禁用时入队。
    void show(HWND owner, const DialogSpec& spec, std::function<void(int id)> onClosed = {});

    // 用户关闭：Esc 语义（result = spec.escId），幂等。非模态提示 → 触发
    // onClosed(escId) 并 drain；模态框 → 等价于按 Esc 结束模态循环。
    void close();

    // 显示队列中的下一条提示：宿主仍被模态框禁用或仍在显示则等待下次调用
    //（组装层在 onModalEnded 与每次关闭后调用）。可重入：drain 期间的嵌套
    // 调用由外层循环继续。
    void drain();

    bool active() const { return active_; }
    HWND hwnd() const { return hwnd_; }

    // 主题切换（组装层 ApplyThemeToWindowTree 调用；仅 active 时有效）：
    // DWM 沉浸式暗色属性 + 整窗重绘（绘制层经 CurrentPalette 动态取色）。
    void onThemeChanged();

    // 自动化注入：窗口创建/显示/初始焦点就位后同步触发随即返回（可向 hwnd()
    // 投递键盘消息驱动）。onOpened 内同步 close() 安全（其后不再访问窗口）。
    std::function<void()> onOpened;
    // showModal 退出（含宿主销毁导致的循环终止，此时不触发）后触发：组装层
    // 接到非模态提示宿主的 drain，显示模态期间入队的提示。
    std::function<void()> onModalEnded;

    // —— 测试钩子 ——
    HWND dialogWindowForTest() const { return hwnd_; }
    int queuedCountForTest() const { return static_cast<int>(queue_.size()); }
    int lastResultForTest() const { return lastResult_; }

private:
    struct Layout {
        int width = 0, height = 0;
        RECT header{};                 // 拖动把手（标题文本区）
        RECT message{};
        std::vector<RECT> buttons;
        int defaultButton = -1;
    };
    // 非模态提示入队项（owner / 规格 / 关闭回调）
    struct Entry {
        HWND owner = nullptr;
        DialogSpec spec;
        std::function<void(int)> onClosed;
    };
    // 模态循环退出原因（收尾是否恢复宿主/弹层/触发 onModalEnded 的依据）
    enum class ExitReason { None, User, Quit, System };

    static LRESULT CALLBACK DialogWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    bool createDialog(HWND owner, const DialogSpec& spec, const wchar_t* className);
    void buildLayout();
    void paint();
    void close(int result);         // 窗口过程统一出口：模态 → 结束循环；提示 → finishNotice
    void finishNotice(int result);  // 非模态提示的用户关闭序列（销毁 → 回调 → drain）
    void showNotice(HWND owner, const DialogSpec& spec, std::function<void(int)> onClosed);
    void endDrag();
    void releaseResources();        // 资源唯一释放点（WM_DESTROY）+ close 幂等兜底
    RECT clampDialogRect(RECT r) const;

    HWND owner_ = nullptr;
    HWND hwnd_ = nullptr;
    DialogSpec spec_;
    Layout layout_;
    HFONT titleFont_ = nullptr;
    HFONT messageFont_ = nullptr;
    UINT dpi_ = 96;
    int result_ = 0;            // 当前/最近一次模态结果
    int lastResult_ = 0;        // 最近一次非模态提示的关闭结果（测试采样）
    bool active_ = false;       // 唯一状态位：模态或非模态窗口在显示
    bool modal_ = false;        // 当前显示的是模态（showModal）而非提示（show）
    bool selfDestroy_ = false;  // DestroyWindow 由自身 close 发起（WM_DESTROY 据此区分宿主退出）
    ExitReason exitReason_ = ExitReason::None;
    bool draining_ = false;     // drain 重入守卫
    bool dragging_ = false;      // header 拖动中（捕获状态）
    POINT dragOrigin_{};         // 拖动起点（屏幕坐标：光标 + 窗口左上）
    int hoverButton_ = -1;
    int pressedButton_ = -1;
    int focusButton_ = 0;        // 键盘焦点按钮（Tab 循环）
    bool focusVisible_ = false;  // 焦点环显示（Tab 按下后）
    // 非模态提示
    std::function<void(int)> onClosed_;  // 当前提示的关闭回调（已从队列取出）
    HWND prevFocus_ = nullptr;           // 提示显示前的键盘焦点（关闭时归还）
    std::deque<Entry> queue_;            // 待显示提示（FIFO）
    // 模态期间被 A4 禁用的宿主兄弟弹层（模态结束经 RestoreOwnedPopups 恢复）
    std::vector<HWND> disabledSiblings_;
};

}  // namespace ui
