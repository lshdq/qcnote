// 选区相同文本高亮（需求-选区相同文本高亮）：按当前选区在全文绘制与选区
// 内容相同的出现（indicator 10）。匹配口径在 core::selectionOccurrences 纯函数
// （决策 U1/A2/A3：不区分大小写；完整 ASCII 单词整词、否则子串；防护阈值）。
//
// 生命周期对齐 SearchController / MultiCursorController：bind 活动文档，
// 组装层经 EditorHost::onSelectionChanged（SCN_UPDATEUI selChanged）触发
// refresh；键入/撤销/重做后的选区翻转同样经此链路覆盖；外部内容变化
//（saveAs 遮蔽重载/编码重载/外部重载）经组装层 OnDocumentContentChanged
//（DocumentManager::documentContentChanged 订阅）触发 refresh；多光标集合重建
//（SCI_SETSELECTION 不发 SCN_UPDATEUI）经 MultiCursorController::
// onSelectionsRebuilt 直连 refresh。查找对话框打开期间 setSuspended(true) 暂停并
// 清高亮（挂起于 open() 成功后、A11），关闭后恢复。
// 高亮仅经 indicator 绘制，不进撤销历史、不改变文档 modified 状态。
// 绘制上限（决策 A8）：匹配数超过 kMaxDrawOccurrences 时清空后不绘制，
// 保拖拽流畅（计数与 overflowed/skipped 语义不变，drawCapped() 标记本状
// 态）。
#pragma once

#include <windows.h>

namespace core {
class Document;
}

namespace editor {

// 绘制上限（决策 A8）：Scintilla SCI_INDICATORFILLRANGE 逐段填充约 O(k²)，
// 1MB 文档约 5000 处匹配绘制约 7ms，超出上限不绘制以保拖拽流畅
constexpr int kMaxDrawOccurrences = 2000;

class SelectionHighlighter {
public:
    /// 活动文档重绑（nullptr 清空状态与高亮；对齐 SearchController::bind）
    void bind(core::Document* doc, HWND sci);

    /// 查找对话框打开期间暂停（决策 A3：避免与查找 indicator 8/9 叠加）：
    /// true 即清高亮（状态保留）；false 恢复按当前选区重绘
    void setSuspended(bool on);

    /// 按当前选区重算并绘制/清除（选区变化、内容变化、文档切换后调用）
    void refresh();

    /// 清 indicator 10 全范围（不动匹配状态缓存）
    void clear();

    // —— 测试钩子（最近一次 refresh 的结果快照）——
    int matchCount() const { return matchCount_; }
    bool skipped() const { return skipped_; }
    bool overflowed() const { return overflowed_; }
    /// 因超过 kMaxDrawOccurrences 绘制上限而未绘制（决策 A8）
    bool drawCapped() const { return drawCapped_; }

private:
    core::Document* doc_ = nullptr;
    HWND sci_ = nullptr;
    bool suspended_ = false;
    int matchCount_ = 0;
    bool skipped_ = true;
    bool overflowed_ = false;
    bool drawCapped_ = false;
};

}  // namespace editor