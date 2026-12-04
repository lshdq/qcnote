#include "editor/selectionhighlighter.h"

#include "Scintilla.h"
#include "core/document.h"
#include "core/searchengine.h"
#include "editor/scintillaedit.h"

namespace editor {

namespace {

// 文档字节数上限（决策 A3）：超过不高亮（防止大文档每次选区变化全量扫描
// 卡顿；阈值以实测调整）。Scintilla 位置 = UTF-8 字节偏移（DEC-010），与
// Document::content() 字节口径直接一致，无需换算。
constexpr int kMaxDocumentBytes = 4 * 1024 * 1024;

auto send(HWND sci, UINT msg, WPARAM w = 0, LPARAM l = 0) {
    return ::SendMessageW(sci, msg, w, l);
}

}  // namespace

void SelectionHighlighter::bind(core::Document* doc, HWND sci) {
    doc_ = doc;
    sci_ = sci;
    clear();
    matchCount_ = 0;
    skipped_ = true;
    overflowed_ = false;
    drawCapped_ = false;
    // 重绑即按当前选区重绘（对齐 SearchController::bind 的 restartSearch 语义：
    // 文档对象变化按新文档重算）。标签切换时 Scintilla 实例选区保持不变，不会
    // 再来 selChanged 事件，新实例高亮必须由 bind 自行恢复（TC-S08）；nullptr
    // 重绑时 refresh 走无窗口分支清场，安全幂等
    refresh();
}

void SelectionHighlighter::setSuspended(bool on) {
    if (suspended_ == on)
        return;  // 重复设置零开销（对话框高频开关路径）
    suspended_ = on;
    if (on) {
        clear();  // 打开期间立即清，防与查找高亮叠加
    } else {
        refresh();  // 关闭恢复：按当前选区重绘
    }
}

void SelectionHighlighter::clear() {
    if (!sci_)
        return;
    const int len = static_cast<int>(send(sci_, SCI_GETLENGTH, 0, 0));
    send(sci_, SCI_SETINDICATORCURRENT, kIndicatorSelectionOccurrence, 0);
    send(sci_, SCI_INDICATORCLEARRANGE, 0, static_cast<LPARAM>(len));
}

void SelectionHighlighter::refresh() {
    matchCount_ = 0;
    skipped_ = true;
    overflowed_ = false;
    drawCapped_ = false;
    // 无文档/无窗口/暂停：仅清（clear 内部自防御空 sci_）
    if (!sci_ || !doc_ || suspended_) {
        clear();
        return;
    }
    // 多光标（选区 >1）不高亮（需求边界：多光标同文高亮为非目标）
    if (send(sci_, SCI_GETSELECTIONS, 0, 0) != 1) {
        clear();
        return;
    }
    const int selStart = static_cast<int>(send(sci_, SCI_GETSELECTIONSTART, 0, 0));
    const int selEnd = static_cast<int>(send(sci_, SCI_GETSELECTIONEND, 0, 0));
    const std::string& content = doc_->content();
    // 文档过大：不高亮（决策 A3）。先清——上一文档/上一次的高亮不留残影
    if (static_cast<int>(content.size()) > kMaxDocumentBytes) {
        clear();
        return;
    }
    const core::SelectionOccurrenceResult r =
        core::selectionOccurrences(content, selStart, selEnd);
    matchCount_ = static_cast<int>(r.matches.size());
    skipped_ = r.skipped;
    overflowed_ = r.overflowed;
    // 先清 indicator 10 全范围再重画：选区移动/内容变化后的旧高亮在此一并清除
    clear();
    // 溢出（>10000）或跳过（空白/非法/过长选区）：不绘制（决策 A3/DEC-004 同款）
    if (r.overflowed || r.skipped)
        return;
    // 绘制上限（决策 A8）：匹配数超 kMaxDrawOccurrences 时清空后不绘制，
    // 保拖拽流畅（计数与 overflowed/skipped 语义不变）
    if (r.matches.size() > static_cast<std::size_t>(kMaxDrawOccurrences)) {
        drawCapped_ = true;
        return;
    }
    send(sci_, SCI_SETINDICATORCURRENT, kIndicatorSelectionOccurrence, 0);
    for (const core::SearchMatch& m : r.matches) {
        send(sci_, SCI_INDICATORFILLRANGE, static_cast<WPARAM>(m.start),
             static_cast<LPARAM>(m.length));
    }
}

}  // namespace editor