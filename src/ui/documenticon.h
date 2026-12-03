// 标签与文档列表共用的文件类型图标。按显示文件名的最后一段扩展名分类，
// 不依赖路径、词法器或手动语言选择；文件名变化随下一次绘制生效。
#pragma once

#include <cstddef>
#include <initializer_list>
#include <string_view>

#include "theme.h"

namespace ui {

enum class DocumentIconKind { Generic, Markdown, Json, Source, Markup, Config, Log, Text };

inline DocumentIconKind ClassifyDocumentIcon(std::wstring_view name) noexcept {
    using Kind = DocumentIconKind;
    const auto dot = name.rfind(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || dot + 1 == name.size()) {
        return Kind::Generic;
    }
    const auto ext = name.substr(dot + 1);
    const auto matches = [ext](std::initializer_list<std::wstring_view> candidates) {
        for (auto candidate : candidates) {
            if (candidate.size() != ext.size()) continue;
            std::size_t i = 0;
            for (; i < ext.size(); ++i) {
                const auto ch = ext[i];
                const auto lower = (ch >= L'A' && ch <= L'Z') ? ch + (L'a' - L'A') : ch;
                if (lower != candidate[i]) break;
            }
            if (i == ext.size()) return true;
        }
        return false;
    };
    if (matches({L"md", L"markdown", L"mdown", L"mkd"})) return Kind::Markdown;
    if (matches({L"json", L"jsonc", L"json5", L"jsonl", L"ndjson"})) return Kind::Json;
    if (matches({L"html", L"htm", L"xhtml", L"xml", L"svg", L"xsl", L"xslt",
                 L"css", L"scss", L"less", L"vue", L"svelte"})) return Kind::Markup;
    if (matches({L"ini", L"cfg", L"conf", L"config", L"yaml", L"yml", L"toml",
                 L"properties", L"env", L"editorconfig"})) return Kind::Config;
    if (matches({L"log", L"trace", L"out"})) return Kind::Log;
    if (matches({L"txt", L"text", L"csv", L"tsv"})) return Kind::Text;
    if (matches({L"c", L"h", L"cc", L"cpp", L"cxx", L"hpp", L"hxx", L"hh",
                 L"inl", L"cs", L"java", L"kt", L"kts", L"go", L"rs", L"py", L"pyw",
                 L"js", L"jsx", L"mjs", L"cjs", L"ts", L"tsx", L"mts", L"cts",
                 L"lua", L"php", L"rb", L"swift", L"sql", L"sh", L"bash", L"zsh",
                 L"ps1", L"psm1", L"psd1", L"bat", L"cmd", L"cmake"})) return Kind::Source;
    return Kind::Generic;
}

namespace document_icon_metrics {
inline constexpr int Size = 14;  // DIP
inline constexpr int LabelGap = 4;
}  // namespace document_icon_metrics

inline RECT DocumentIconRect(int left, const RECT& row, UINT dpi) {
    const int size = Scale(document_icon_metrics::Size, dpi);
    const LONG top = row.top + (row.bottom - row.top - size) / 2;
    return {left, top, left + size, top + size};
}

// 14 DIP 方框内的矢量描边。每类有独立轮廓/符号，颜色仅辅助识别。
inline void DrawDocumentIcon(HDC dc, const RECT& bounds, UINT dpi, DocumentIconKind kind,
                             const ThemePalette& palette) {
    using Kind = DocumentIconKind;
    const int size = bounds.right - bounds.left;
    if (!dc || size < 4 || bounds.bottom - bounds.top < size) return;

    uint32_t color = palette.textSecondary;
    switch (kind) {
    case Kind::Markdown: color = palette.accent; break;
    case Kind::Json:     color = palette.syntaxKey; break;
    case Kind::Source:   color = palette.syntaxKeyword; break;
    case Kind::Markup:   color = palette.syntaxTag; break;
    case Kind::Config:   color = palette.syntaxType; break;
    case Kind::Log:      color = palette.syntaxNumber; break;
    default: break;
    }

    const int width = Scale(1, dpi);
    const HPEN pen = CreatePen(PS_SOLID, width > 0 ? width : 1, ToColorRef(color));
    if (!pen) return;
    const HGDIOBJ old = SelectObject(dc, pen);
    if (old && old != HGDI_ERROR) {
        const auto stroke = [&]<std::size_t N>(const POINT (&path)[N]) {
            POINT points[N]{};
            for (std::size_t i = 0; i < N; ++i) {
                points[i] = {bounds.left + MulDiv(path[i].x, size - 1, 13),
                             bounds.top + MulDiv(path[i].y, size - 1, 13)};
            }
            Polyline(dc, points, static_cast<int>(N));
        };
        switch (kind) {
        case Kind::Markdown:  // M 与向下箭头
            stroke({{1, 10}, {1, 3}, {4, 6}, {7, 3}, {7, 10}});
            stroke({{10, 3}, {10, 10}});
            stroke({{8, 8}, {10, 10}, {12, 8}});
            break;
        case Kind::Json:  // 花括号
            stroke({{5, 1}, {3, 2}, {3, 5}, {1, 6}, {3, 7}, {3, 11}, {5, 12}});
            stroke({{8, 1}, {10, 2}, {10, 5}, {12, 6}, {10, 7}, {10, 11}, {8, 12}});
            break;
        case Kind::Source:  // 尖括号和斜线
            stroke({{4, 3}, {1, 6}, {4, 9}});
            stroke({{8, 2}, {5, 11}});
            stroke({{9, 3}, {12, 6}, {9, 9}});
            break;
        case Kind::Markup:  // 网页窗口
            stroke({{1, 2}, {12, 2}, {12, 11}, {1, 11}, {1, 2}});
            stroke({{1, 5}, {12, 5}});
            stroke({{3, 8}, {8, 8}});
            break;
        case Kind::Config:  // 滑杆
            stroke({{1, 4}, {12, 4}});
            stroke({{4, 2}, {4, 6}});
            stroke({{1, 9}, {12, 9}});
            stroke({{9, 7}, {9, 11}});
            break;
        case Kind::Log:  // 时间序列波形
            stroke({{1, 8}, {3, 8}, {5, 3}, {7, 10}, {9, 6}, {12, 6}});
            stroke({{1, 12}, {12, 12}});
            break;
        case Kind::Text:
        case Kind::Generic:  // 折角纸张；文本有行，通用为空白
            stroke({{2, 1}, {8, 1}, {11, 4}, {11, 12}, {2, 12}, {2, 1}});
            stroke({{8, 1}, {8, 4}, {11, 4}});
            if (kind == Kind::Text) {
                stroke({{4, 7}, {9, 7}});
                stroke({{4, 9}, {7, 9}});
            }
            break;
        }
        SelectObject(dc, old);
    }
    DeleteObject(pen);
}

}  // namespace ui
