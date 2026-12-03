// Scintilla source code edit control
/** @file PositionCache.cxx
 ** Classes for caching layout information.
 **/
// Copyright 1998-2007 by Neil Hodgson <neilh@scintilla.org>
// The License.txt file describes the conditions under which this software may be distributed.

#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cmath>

#include <stdexcept>
#include <utility>
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <set>
#include <optional>
#include <algorithm>
#include <iterator>
#include <memory>
#include <mutex>

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ILoader.h"
#include "ILexer.h"

#include "Debugging.h"
#include "Geometry.h"
#include "Platform.h"

#include "CharacterType.h"
#include "CharacterCategoryMap.h"
#include "Position.h"
#include "UniqueString.h"
#include "SplitVector.h"
#include "Partitioning.h"
#include "RunStyles.h"
#include "ContractionState.h"
#include "CellBuffer.h"
#include "KeyMap.h"
#include "Indicator.h"
#include "LineMarker.h"
#include "Style.h"
#include "ViewStyle.h"
#include "CharClassify.h"
#include "Decoration.h"
#include "CaseFolder.h"
#include "Document.h"
#include "UniConversion.h"
#include "DBCS.h"
#include "Selection.h"
#include "PositionCache.h"

using namespace Scintilla;
using namespace Scintilla::Internal;

void BidiData::Resize(size_t maxLineLength_) {
	stylesFonts.resize(maxLineLength_ + 1);
	widthReprs.resize(maxLineLength_ + 1);
}

void XPositions::SetSize(size_t size) {
	positions = std::make_unique<XWidth[]>(size);
}

void XPositions::Clear(size_t size) {
	std::fill(&positions[0], &positions[size], 0.0f);
}

void XPositions::SetWidthMean(XYPOSITION characterWidthMean_) noexcept {
	characterWidthMean = characterWidthMean_;
}

XWidth XPositions::GetValue(Sci::Position index) const noexcept {
	return positions[index];
}

void XPositions::SetPosition(int index, XYPOSITION position) noexcept {
	// When position is an integer, inaccuracy in the scaling then reverse scaling may produce
	// a value that is close to but just below the original integer.
	// Some text drawing APIs, like Win32 GDI will truncate which is a significant difference.
	// If this will occur, force the scaled value to the nearest float above.
	const XYPOSITION expected = characterWidthMean * index;
	const XWidth scaled = static_cast<XWidth>(position - expected);
	const XYPOSITION scaledBack = scaled + expected;
	if ((position > scaledBack) && (std::floor(position) > std::floor(scaledBack))) {
		// Nudge scaled larger
		positions[index] = nextafterf(scaled, scaled + 1.0f);
	} else {
		positions[index] = scaled;
	}
}

void XPositions::SetValue(int index, XWidth width) const noexcept {
	positions[index] = width;
}

XWidth *XPositions::PositionsFor(int index) const noexcept {
	return &positions[index];
}

XYPOSITION XPositions::GetPosition(Sci::Position index) const noexcept {
	return positions[index] + (characterWidthMean * static_cast<XYPOSITION>(index));
}

XYPOSITION XPositions::GetWidth(Sci::Position end, Sci::Position start) const noexcept {
	return GetPosition(end) - GetPosition(start);
}

Interval XPositions::Span(int start, int end) const noexcept {
	return { GetPosition(start), GetPosition(end) };
}

Interval XPositions::SpanByte(int index) const noexcept {
	return Span(index, index + 1);
}

LineLayout::LineLayout(Sci::Line lineNumber_, int maxLineLength_) :
	lineNumber(lineNumber_) {
	Resize(maxLineLength_);
}

void LineLayout::Resize(int maxLineLength_) {
	if (maxLineLength_ > maxLineLength) {
		const size_t lineAllocation = maxLineLength_ + 1;
		chars = std::make_unique<char[]>(lineAllocation);
		styles = std::make_unique<unsigned char []>(lineAllocation);
		// Extra position allocated as sometimes the Windows
		// GetTextExtentExPoint API writes an extra element.
		SetSize(lineAllocation + 1);
		lineStarts.reset();
		bidiData.reset();
		lenLineStarts = 0;
		maxLineLength = maxLineLength_;
	}
}

void LineLayout::ReSet(Sci::Line lineNumber_, Sci::Position maxLineLength_) {
	lineNumber = lineNumber_;
	Resize(static_cast<int>(maxLineLength_));
	lines = 0;
	Invalidate(ValidLevel::invalid);
}

void LineLayout::EnsureBidiData() {
	if (!bidiData) {
		bidiData = std::make_unique<BidiData>();
		bidiData->Resize(maxLineLength);
	}
}

void LineLayout::ClearPositions() {
	Clear(maxLineLength + 2);
}

void LineLayout::Invalidate(ValidLevel validity_) noexcept {
	validity = std::min(validity, validity_);
}

Sci::Line LineLayout::LineNumber() const noexcept {
	return lineNumber;
}

bool LineLayout::CanHold(Sci::Line lineDoc, int lineLength_) const noexcept {
	return (lineNumber == lineDoc) && (lineLength_ <= maxLineLength);
}

int LineLayout::LineStart(int line) const noexcept {
	if (line <= 0) {
		return 0;
	} else if ((line >= lines) || !lineStarts) {
		return numCharsInLine;
	} else {
		return lineStarts[line];
	}
}

int LineLayout::LineLength(int line) const noexcept {
	if (!lineStarts) {
		return numCharsInLine;
	} else if (line >= lines - 1) {
		return numCharsInLine - lineStarts[line];
	} else {
		return lineStarts[line + 1] - lineStarts[line];
	}
}

int LineLayout::LineLastVisible(int line, Scope scope) const noexcept {
	if (line < 0) {
		return 0;
	} else if ((line >= lines-1) || !lineStarts) {
		return scope == Scope::visibleOnly ? numCharsBeforeEOL : numCharsInLine;
	} else {
		return lineStarts[line+1];
	}
}

Range LineLayout::SubLineRange(int subLine, Scope scope) const noexcept {
	return Range(LineStart(subLine), LineLastVisible(subLine, scope));
}

bool LineLayout::InLine(int offset, int line) const noexcept {
	return ((offset >= LineStart(line)) && (offset < LineStart(line + 1))) ||
		((offset == numCharsInLine) && (line == (lines-1)));
}

int LineLayout::SubLineFromPosition(int posInLine, PointEnd pe) const noexcept {
	if (lines <= 1 || (posInLine >= numCharsBeforeEOL)) {
		return lines - 1;
	}

	// Return subline not start of next for PointEnd::subLineEnd
	posInLine -= FlagSet(pe, PointEnd::subLineEnd) ? 1 : 0;
	int line = 1;
	for (; line < lines; line++) {
		if (lineStarts[line] > posInLine) {
			break;
		}
	}

	return line - 1;
}

void LineLayout::AddLineStart(Sci::Position start) {
	lines++;
	if (lines >= lenLineStarts) {
		const int newMaxLines = (lines * 2) + 4;
		std::unique_ptr<int[]> newLineStarts = std::make_unique<int[]>(newMaxLines);
		if (lenLineStarts) {
			std::copy(lineStarts.get(), lineStarts.get() + lenLineStarts, newLineStarts.get());
		}
		lineStarts = std::move(newLineStarts);
		lenLineStarts = newMaxLines;
	}
	lineStarts[lines] = static_cast<int>(start);
}

void LineLayout::SetBracesHighlight(ForwardRange rangeLine, const Sci::Position braces[],
                                    char bracesMatchStyle, int xHighlight, bool ignoreStyle) {
	if (!ignoreStyle && rangeLine.ContainsCharacter(braces[0])) {
		const Sci::Position braceOffset = braces[0] - rangeLine.First();
		bracePreviousStyles[0] = styles[braceOffset];
		styles[braceOffset] = bracesMatchStyle;
	}
	if (!ignoreStyle && rangeLine.ContainsCharacter(braces[1])) {
		const Sci::Position braceOffset = braces[1] - rangeLine.First();
		bracePreviousStyles[1] = styles[braceOffset];
		styles[braceOffset] = bracesMatchStyle;
	}
	if ((braces[0] >= rangeLine.First() && braces[1] <= rangeLine.Last()) ||
	        (braces[1] >= rangeLine.First() && braces[0] <= rangeLine.Last())) {
		xHighlightGuide = xHighlight;
	}
}

void LineLayout::RestoreBracesHighlight(ForwardRange rangeLine, const Sci::Position braces[], bool ignoreStyle) {
	if (!ignoreStyle && rangeLine.ContainsCharacter(braces[0])) {
		const Sci::Position braceOffset = braces[0] - rangeLine.First();
		styles[braceOffset] = bracePreviousStyles[0];
	}
	if (!ignoreStyle && rangeLine.ContainsCharacter(braces[1])) {
		const Sci::Position braceOffset = braces[1] - rangeLine.First();
		styles[braceOffset] = bracePreviousStyles[1];
	}
	xHighlightGuide = 0;
}

int LineLayout::FindBefore(XYPOSITION x, Range range) const noexcept {
	Sci::Position lower = range.start;
	Sci::Position upper = range.end;
	do {
		const Sci::Position middle = (upper + lower + 1) / 2; 	// Round high
		const XYPOSITION posMiddle = GetPosition(middle);
		if (x < posMiddle) {
			upper = middle - 1;
		} else {
			lower = middle;
		}
	} while (lower < upper);
	return static_cast<int>(lower);
}


int LineLayout::FindPositionFromX(XYPOSITION x, Range range, bool charPosition) const noexcept {
	int pos = FindBefore(x, range);
	while (pos < range.end) {
		if (charPosition) {
			if (x < (GetPosition(pos + 1))) {
				return pos;
			}
		} else {
			if (x < ((GetPosition(pos) + GetPosition(pos + 1)) / 2)) {
				return pos;
			}
		}
		pos++;
	}
	return static_cast<int>(range.end);
}

Point LineLayout::PointFromPosition(int posInLine, int lineHeight, PointEnd pe) const noexcept {
	Point pt;
	for (int subLine = 0; subLine < lines; subLine++) {
		const Range rangeSubLine = SubLineRange(subLine, Scope::visibleOnly);
		if (posInLine >= rangeSubLine.start) {
			pt.y = static_cast<XYPOSITION>(subLine*lineHeight);
			if (posInLine <= rangeSubLine.end) {
				pt.x = GetWidth(posInLine, rangeSubLine.start);
				if (rangeSubLine.start != 0)	// Wrapped lines may be indented
					pt.x += wrapIndent;
				if (FlagSet(pe, PointEnd::subLineEnd))	// Return end of first subline not start of next
					break;
			} else if (FlagSet(pe, PointEnd::lineEnd) && (subLine == (lines-1))) {
				pt.x = GetWidth(numCharsInLine, rangeSubLine.start);
				if (rangeSubLine.start != 0)	// Wrapped lines may be indented
					pt.x += wrapIndent;
			}
		} else {
			break;
		}
	}
	return pt;
}

XYPOSITION LineLayout::XInLine(Sci::Position index) const noexcept {
	// For positions inside line return value from positions
	// For positions after line return last position + 1.0
	if (index <= numCharsInLine) {
		return GetPosition(index);
	}
	return GetPosition(numCharsInLine) + 1.0;
}

int LineLayout::EndLineStyle() const noexcept {
	return styles[std::max(numCharsBeforeEOL - 1, 0)];
}

int LineLayout::LastStyle() const noexcept {
	return styles[numCharsInLine];
}

// qcnote 局部补丁：中文感知折行（见 docs/决策项/决策记录-自动换行中文感知折行-20261203111152.md）
// 字符分类：ASCII 显式判定；非 ASCII 用 CategoriseCharacter 的一般类别，
// Po 中的中文/全角标点与连字符类显式列集，Lo 按 CJK 区间判为 Ideo。
WrapCharClass Scintilla::Internal::WrapClassOf(int ch) noexcept {
	if (ch <= 0) {
		return WrapCharClass::Space;	// 防御：无效值按空白处理（IsBreakSpace 同域）
	}
	if (ch < 0x80) {
		if (IsBreakSpace(ch)) {
			return WrapCharClass::Space;	// 空格/Tab/C0 控制符
		}
		switch (ch) {
		case '(':
		case '[':
		case '{':
			return WrapCharClass::Open;
		case ')':
		case ']':
		case '}':
		case '!':
		case '?':
		case '%':
		case ';':
		case ':':
		case '/':
		case '\\':
			return WrapCharClass::Close;
		case '.':
		case ',':
		case '\'':
		case '"':
		case '-':
			return WrapCharClass::Infix;
		default:
			break;
		}
		if (((ch >= '0') && (ch <= '9')) ||
			((ch >= 'A') && (ch <= 'Z')) ||
			((ch >= 'a') && (ch <= 'z')) ||
			(ch == '_')) {
			return WrapCharClass::Word;
		}
		return WrapCharClass::Neutral;	// 其余 ASCII 符号
	}
	switch (ch) {
	case 0x2010:	// ‐ hyphen
	case 0x2011:	// ‑ non-breaking hyphen
	case 0xFF0D:	// － fullwidth hyphen-minus
		return WrapCharClass::Infix;
	case 0x00B0:	// ° degree sign
	case 0x2025:	// ‥ two dot leader
	case 0x2026:	// … horizontal ellipsis
	case 0x2030:	// ‰ per mille sign
	case 0x2031:	// ‱ per ten thousand sign
	case 0x3001:	// 、ideographic comma
	case 0x3002:	// 。ideographic full stop
	case 0xFF01:	// ！fullwidth exclamation mark
	case 0xFF05:	// ％fullwidth percent sign
	case 0xFF0C:	// ，fullwidth comma
	case 0xFF0E:	// ．fullwidth full stop
	case 0xFF1A:	// ：fullwidth colon
	case 0xFF1B:	// ；fullwidth semicolon
	case 0xFF1F:	// ？fullwidth question mark
	case 0xFF0F:	// ／fullwidth solidus
	case 0xFF3C:	// ＼fullwidth reverse solidus
	case 0xFF61:	// ｡halfwidth ideographic full stop
	case 0xFF64:	// ､halfwidth ideographic comma
		return WrapCharClass::Close;
	default:
		break;
	}
	switch (CategoriseCharacter(ch)) {
	case ccPs:
	case ccPi:
		return WrapCharClass::Open;
	case ccPe:
	case ccPf:
		return WrapCharClass::Close;
	case ccMn:
	case ccMc:
	case ccMe:
		return WrapCharClass::Glue;	// 组合变音符
	case ccCf:
		return WrapCharClass::Glue;	// 含 ZWJ U+200D、U+FEFF
	case ccZs:
		return WrapCharClass::Space;	// 含 U+00A0、U+3000
	case ccNd:
	case ccNl:
	case ccNo:
	case ccPc:
	case ccLu:
	case ccLl:
	case ccLt:
	case ccLm:
		return WrapCharClass::Word;
	case ccLo:
		// CJK 区间内的 Lo 为表意文字；区间外（其他语言的表意/字母文字）按 Word
		if (((ch >= 0x1100) && (ch <= 0x11FF)) ||	// 谚文字母
			((ch >= 0x2E80) && (ch <= 0x9FFF)) ||	// 部首/汉字/假名/注音
			((ch >= 0xA960) && (ch <= 0xA97F)) ||	// 谚文字母扩展 A
			((ch >= 0xAC00) && (ch <= 0xD7FF)) ||	// 谚文音节
			((ch >= 0xF900) && (ch <= 0xFAFF)) ||	// CJK 兼容表意文字
			((ch >= 0xFF66) && (ch <= 0xFF9F)) ||	// 半角片假名
			((ch >= 0x20000) && (ch <= 0x3FFFF))) {	// CJK 扩展 B~
			return WrapCharClass::Ideo;
		}
		return WrapCharClass::Word;
	default:
		return WrapCharClass::Neutral;
	}
}

// qcnote 局部补丁：中文感知折行（见 docs/决策项/决策记录-自动换行中文感知折行-20261203111152.md）
// 相邻两字 A|B 的断行判定，按需求判定表规则 1–11 先命中先生效；
// 规则 1 扩展：A 是 ZWJ（U+200D）同样不断（emoji ZWJ 序列不在 ZWJ 之后拆开）。
bool Scintilla::Internal::CanWrapBreakBetween(int chPrev, int chNext) noexcept {
	if (chPrev == 0x200D) {
		return false;	// 规则 1：ZWJ 两侧均不断（emoji 序列不在 ZWJ 后拆开）
	}
	const WrapCharClass a = WrapClassOf(chPrev);
	const WrapCharClass b = WrapClassOf(chNext);
	if (b == WrapCharClass::Glue) {
		return false;	// 规则 1：A 是 ZWJ 或 B 是 Glue → 不断
	}
	if (b == WrapCharClass::Space) {
		return false;	// 规则 2：行首不留空白
	}
	if (a == WrapCharClass::Space) {
		return true;	// 规则 3：空白之后可断
	}
	if (a == WrapCharClass::Open) {
		return false;	// 规则 4：开符号不留行尾
	}
	if (b == WrapCharClass::Close) {
		return false;	// 规则 5：闭符号不出现在行首
	}
	if (a == WrapCharClass::Infix) {
		return !((b == WrapCharClass::Word) || (b == WrapCharClass::Ideo));	// 规则 6
	}
	if (b == WrapCharClass::Infix) {
		return !((a == WrapCharClass::Word) || (a == WrapCharClass::Ideo));	// 规则 7
	}
	if ((a == WrapCharClass::Ideo) || (b == WrapCharClass::Ideo)) {
		return true;	// 规则 8：中文贴右边缘
	}
	if ((a == WrapCharClass::Word) && (b == WrapCharClass::Word)) {
		return false;	// 规则 9：英文/数字整体不拆
	}
	if ((a == WrapCharClass::Word) && (b == WrapCharClass::Open)) {
		return false;	// 规则 10：如 foo(
	}
	return true;	// 规则 11：其余可断
}

void LineLayout::WrapLine(const Document *pdoc, Sci::Position posLineStart, Wrap wrapState, XYPOSITION wrapWidth) {
	// Document wants document positions but simpler to work in line positions
	// so take care of adding and subtracting line start in a lambda.
	auto CharacterBoundary = [=](Sci::Position i, int moveDir) noexcept -> Sci::Position {
		return pdoc->NextPosition(i + posLineStart, moveDir) - posLineStart;
	};
	lines = 0;
	// Calculate line start positions based upon width.
	Sci::Position lastLineStart = 0;
	XYPOSITION startOffset = wrapWidth;
	Sci::Position p = 0;
	while (p < numCharsInLine) {
		while (p < numCharsInLine && GetPosition(p + 1) < startOffset) {
			p++;
		}
		if (p < numCharsInLine) {
			// backtrack to find lastGoodBreak
			Sci::Position lastGoodBreak = p;
			// Try moving to start of last character
			if (p > 0) {
				lastGoodBreak = pdoc->MovePositionOutsideChar(p + posLineStart, -1) - posLineStart;
			}
			bool foundBreak = false;
			if (wrapState != Wrap::Char) {
				// qcnote 局部补丁：中文感知折行（见 docs/决策项/决策记录-自动换行中文感知折行-20261203111152.md）
				// 超长 Word/Infix 串：右边缘断点落在连续「Word/Infix」串内部、且该串在整行
				// 范围内按码点计数超过 WrapLongTokenChars 时，直接在右边缘断开（串完整放得下
				// 时不拆，仍交给下方回溯）。向两侧各扫到第 WrapLongTokenChars+1 个字符即止。
				if (wrapState == Wrap::Word) {
					if ((lastLineStart < lastGoodBreak) && (lastGoodBreak < numCharsInLine)) {
						const WrapCharClass classPrev = WrapClassOf(pdoc->GetCharacterAndWidth(
							CharacterBoundary(lastGoodBreak, -1) + posLineStart, nullptr));
						const WrapCharClass classNext = WrapClassOf(pdoc->GetCharacterAndWidth(
							lastGoodBreak + posLineStart, nullptr));
						const bool inToken =
							((classPrev == WrapCharClass::Word) || (classPrev == WrapCharClass::Infix)) &&
							((classNext == WrapCharClass::Word) || (classNext == WrapCharClass::Infix));
						if (inToken) {
							int tokenChars = 0;
							Sci::Position pos = lastGoodBreak;
							while (pos > 0) {
								const Sci::Position start = CharacterBoundary(pos, -1);
								const WrapCharClass cls = WrapClassOf(pdoc->GetCharacterAndWidth(start + posLineStart, nullptr));
								if ((cls != WrapCharClass::Word) && (cls != WrapCharClass::Infix)) {
									break;
								}
								tokenChars++;
								if (tokenChars > WrapLongTokenChars) {
									break;
								}
								pos = start;
							}
							if (tokenChars <= WrapLongTokenChars) {
								pos = lastGoodBreak;
								while (pos < numCharsInLine) {
									const WrapCharClass cls = WrapClassOf(pdoc->GetCharacterAndWidth(pos + posLineStart, nullptr));
									if ((cls != WrapCharClass::Word) && (cls != WrapCharClass::Infix)) {
										break;
									}
									tokenChars++;
									if (tokenChars > WrapLongTokenChars) {
										break;
									}
									pos = CharacterBoundary(pos, 1);
								}
							}
							if (tokenChars > WrapLongTokenChars) {
								foundBreak = true;	// lastGoodBreak 保持为右边缘断点
							}
						}
					}
					if (!foundBreak) {
						// 按相邻字符判定表向左回溯找最近的合法断点；样式边界不再作为断点。
						// 字符解码必须传码点起始位置（前一字起始经 CharacterBoundary 回退，pos-1 是尾字节）。
						Sci::Position pos = lastGoodBreak;
						int chNext = pdoc->GetCharacterAndWidth(pos + posLineStart, nullptr);
						while (pos > lastLineStart) {
							const Sci::Position prevStart = CharacterBoundary(pos, -1);
							const int chPrev = pdoc->GetCharacterAndWidth(prevStart + posLineStart, nullptr);
							if (CanWrapBreakBetween(chPrev, chNext)) {
								break;
							}
							chNext = chPrev;
							pos = prevStart;
						}
						if (pos > lastLineStart) {
							lastGoodBreak = pos;
							foundBreak = true;
						}
					}
				} else {
					// Wrap::WhiteSpace：保持上游「空白之后」判定（样式边界保留原样）
					Sci::Position pos = lastGoodBreak;
					while (pos > lastLineStart) {
						// style boundary and space
						if (wrapState != Wrap::WhiteSpace && (styles[pos - 1] != styles[pos])) {
							break;
						}
						if (IsBreakSpace(chars[pos - 1]) && !IsBreakSpace(chars[pos])) {
							break;
						}
						pos = CharacterBoundary(pos, -1);
					}
					if (pos > lastLineStart) {
						lastGoodBreak = pos;
						foundBreak = true;
					}
				}
			}
			if (!foundBreak) {
				// qcnote 局部补丁：中文感知折行——回退时循环回退，直到断点后不再是闭符号/
				// 粘连 Infix；退后段内无字符则不退（保证至少一个字符）
				while ((wrapState == Wrap::Word) && (lastLineStart < lastGoodBreak) && (lastGoodBreak < numCharsInLine)) {
					const WrapCharClass classNext = WrapClassOf(pdoc->GetCharacterAndWidth(
						lastGoodBreak + posLineStart, nullptr));
					bool retreat = (classNext == WrapCharClass::Close);
					if (!retreat && (classNext == WrapCharClass::Infix)) {
						const WrapCharClass classPrev = WrapClassOf(pdoc->GetCharacterAndWidth(
							CharacterBoundary(lastGoodBreak, -1) + posLineStart, nullptr));
						retreat = (classPrev == WrapCharClass::Word) || (classPrev == WrapCharClass::Ideo);
					}
					if (!retreat) {
						break;
					}
					const Sci::Position retreated = CharacterBoundary(lastGoodBreak, -1);
					if (retreated <= lastLineStart) {
						break;
					}
					lastGoodBreak = retreated;
				}
				if (CpUtf8 == pdoc->dbcsCodePage) {
					// Go back before a base character, commonly a letter as modifiers are after the letter they modify
					const Sci::Position afterWrap = CharacterBoundary(lastGoodBreak, 1);
					std::string_view svWithoutLast(&chars[lastLineStart], afterWrap - lastLineStart);
					if (DiscardLastCombinedCharacter(svWithoutLast) && !svWithoutLast.empty()) {
						lastGoodBreak = lastLineStart + static_cast<Sci::Position>(svWithoutLast.length());
					}
				}
				if (lastGoodBreak == lastLineStart) {
					// Ensure at least one character on line.
					lastGoodBreak = CharacterBoundary(lastGoodBreak, 1);
				}
			}
			AddLineStart(lastGoodBreak);
			lastLineStart = lastGoodBreak;
			startOffset = GetPosition(lastLineStart);
			// take into account the space for start wrap mark and indent
			startOffset += wrapWidth - wrapIndent;
			p = lastLineStart + 1;
		}
	}
	lines++;
}

void LineLayout::CalculatePositions(Sci::Line line, const TabStopProvider &tsp, const ViewStyle &vstyle) noexcept {
	XYPOSITION widthAccurate = 0.0;
	// Calculate accurate width of whole line
	for (int i = 0; i < numCharsInLine; i++) {
		const XWidth widthChar = GetValue(i);
		widthAccurate += widthChar;
		if (chars[i] == '\t' && vstyle.tabDrawMode != TabDrawMode::ControlChar) {
			widthAccurate = tsp.NextTabstopPos(line, widthAccurate, vstyle.tabWidth);
		}
	}
	SetWidthMean(widthAccurate / (numCharsInLine ? numCharsInLine : 1));

	// Accumulate absolute positions from widths and expand tabs
	XYPOSITION xPosition = 0.0;
	for (int i = 0; i < numCharsInLine; i++) {
		const XWidth widthChar = GetValue(i);
		SetPosition(i, xPosition);
		xPosition += widthChar;
		if (chars[i] == '\t' && vstyle.tabDrawMode != TabDrawMode::ControlChar) {
			xPosition = tsp.NextTabstopPos(line, xPosition, vstyle.tabWidth);
		}
	}
	SetPosition(numCharsInLine, xPosition);

	const bool lastSegItalics = (numCharsBeforeEOL > 0) &&
		(chars[numCharsBeforeEOL - 1] != ' ') &&
		vstyle.styles[styles[numCharsBeforeEOL - 1]].italic;

	// Small hack to make lines that end with italics not cut off the edge of the last character
	if (lastSegItalics) {
		SetPosition(numCharsInLine, xPosition + vstyle.lastSegItalicsOffset);
	}

}

ScreenLine::ScreenLine(
	const LineLayout *ll_,
	int subLine,
	const ViewStyle &vs,
	XYPOSITION width_,
	int tabWidthMinimumPixels_) :
	ll(ll_),
	start(ll->LineStart(subLine)),
	len(ll->LineLength(subLine)),
	width(width_),
	height(static_cast<float>(vs.lineHeight)),
	ctrlCharPadding(vs.ctrlCharPadding),
	tabWidth(vs.tabWidth),
	tabWidthMinimumPixels(tabWidthMinimumPixels_) {
}

ScreenLine::~ScreenLine() = default;

std::string_view ScreenLine::Text() const {
	return std::string_view(&ll->chars[start], len);
}

size_t ScreenLine::Length() const {
	return len;
}

size_t ScreenLine::RepresentationCount() const {
	return std::count_if(&ll->bidiData->widthReprs[start],
		&ll->bidiData->widthReprs[start + len],
		[](XYPOSITION w) noexcept { return w > 0.0f; });
}

XYPOSITION ScreenLine::Width() const {
	return width;
}

XYPOSITION ScreenLine::Height() const {
	return height;
}

XYPOSITION ScreenLine::TabWidth() const {
	return tabWidth;
}

XYPOSITION ScreenLine::TabWidthMinimumPixels() const {
	return static_cast<XYPOSITION>(tabWidthMinimumPixels);
}

const Font *ScreenLine::FontOfPosition(size_t position) const {
	return ll->bidiData->stylesFonts[start + position].get();
}

XYPOSITION ScreenLine::RepresentationWidth(size_t position) const {
	return ll->bidiData->widthReprs[start + position];
}

XYPOSITION ScreenLine::TabPositionAfter(XYPOSITION xPosition) const {
	return (std::floor((xPosition + TabWidthMinimumPixels()) / TabWidth()) + 1) * TabWidth();
}

bool SignificantLines::LineMayCache(Sci::Line line) const noexcept {
	switch (level) {
	case LineCache::None:
		return false;
	case LineCache::Caret:
		return line == lineCaret;
	case LineCache::Page:
		return (std::abs(line - lineCaret) < linesOnScreen) ||
			((line >= lineTop) && (line <= (lineTop + linesOnScreen)));
	case LineCache::Document:
	default:
		return true;
	}
}

LineLayoutCache::LineLayoutCache() :
	level(LineCache::None),
	maxValidity(LineLayout::ValidLevel::invalid), styleClock(-1) {
}

LineLayoutCache::~LineLayoutCache() = default;

namespace {

constexpr size_t AlignUp(size_t value, size_t alignment) noexcept {
	return (((value - 1) / alignment) + 1) * alignment;
}

constexpr size_t alignmentLLC = 20;

constexpr bool GraphicASCII(char ch) noexcept {
	return ch >= ' ' && ch <= '~';
}

bool AllGraphicASCII(std::string_view text) {
	return std::all_of(text.cbegin(), text.cend(), GraphicASCII);
}

}


size_t LineLayoutCache::EntryForLine(Sci::Line line) const noexcept {
	switch (level) {
	case LineCache::None:
	case LineCache::Caret:
		return 0;
	case LineCache::Page:
		return 1 + (line % (cache.size() - 1));
	case LineCache::Document:
		return line;
	}
	return 0;
}

void LineLayoutCache::AllocateForLevel(Sci::Line linesOnScreen, Sci::Line linesInDoc) {
	size_t lengthForLevel = 0;
	if (level == LineCache::Caret) {
		lengthForLevel = 1;
	} else if (level == LineCache::Page) {
		lengthForLevel = AlignUp(linesOnScreen + 1, alignmentLLC);
	} else if (level == LineCache::Document) {
		lengthForLevel = AlignUp(linesInDoc, alignmentLLC);
	}

	if (lengthForLevel != cache.size()) {
		maxValidity = LineLayout::ValidLevel::lines;
		cache.resize(lengthForLevel);
		// Cache::none -> no entries
		// Cache::caret -> 1 entry can take any line
		// Cache::document -> entry per line so each line in correct entry after resize
		if (level == LineCache::Page) {
			// Cache::page -> locates lines in particular entries which may be incorrect after
			// a resize so move them to correct entries.
			for (size_t i = 1; i < cache.size();) {
				size_t increment = 1;
				if (cache[i]) {
					const size_t posForLine = EntryForLine(cache[i]->LineNumber());
					if (posForLine != i) {
						if (cache[posForLine]) {
							if (EntryForLine(cache[posForLine]->LineNumber()) == posForLine) {
								// [posForLine] already holds line that is in correct place
								cache[i].reset();	// This line has nowhere to go so reset it.
							} else {
								std::swap(cache[i], cache[posForLine]);
								increment = 0;
								// Don't increment as newly swapped in value may have to move
							}
						} else {
							cache[posForLine] = std::move(cache[i]);
						}
					}
				}
				i += increment;
			}

#ifdef CHECK_LLC
			for (size_t i = 1; i < cache.size(); i++) {
				if (cache[i]) {
					PLATFORM_ASSERT(EntryForLine(cache[i]->LineNumber()) == i);
				}
			}
#endif
		}
	}
	PLATFORM_ASSERT(cache.size() == lengthForLevel);
}

void LineLayoutCache::Deallocate() noexcept {
	maxValidity = LineLayout::ValidLevel::invalid;
	cache.clear();
}

void LineLayoutCache::Invalidate(LineLayout::ValidLevel validity_) noexcept {
	if (maxValidity > validity_) {
		maxValidity = validity_;
		for (const std::shared_ptr<LineLayout> &ll : cache) {
			if (ll) {
				ll->Invalidate(validity_);
			}
		}
	}
}

void LineLayoutCache::SetLevel(LineCache level_) noexcept {
	if (level != level_) {
		level = level_;
		maxValidity = LineLayout::ValidLevel::invalid;
		cache.clear();
	}
}

std::shared_ptr<LineLayout> LineLayoutCache::Retrieve(Sci::Line lineNumber, Sci::Line lineCaret, int maxChars, int styleClock_,
                                      Sci::Line linesOnScreen, Sci::Line linesInDoc) {
	AllocateForLevel(linesOnScreen, linesInDoc);
	if (styleClock != styleClock_) {
		Invalidate(LineLayout::ValidLevel::checkTextAndStyle);
		styleClock = styleClock_;
	}
	maxValidity = LineLayout::ValidLevel::lines;
	size_t pos = 0;
	if (level == LineCache::Page) {
		// If first entry is this line then just reuse it.
		if (!(cache[0] && (cache[0]->LineNumber() == lineNumber))) {
			const size_t posForLine = EntryForLine(lineNumber);
			if (lineNumber == lineCaret) {
				// Use position 0 for caret line.
				if (cache[0]) {
					// Another line is currently in [0] so move it out to its normal position.
					// Since it was recently the caret line its likely to be needed soon.
					const size_t posNewForEntry0 = EntryForLine(cache[0]->LineNumber());
					if (posForLine == posNewForEntry0) {
						std::swap(cache[0], cache[posNewForEntry0]);
					} else {
						cache[posNewForEntry0] = std::move(cache[0]);
					}
				}
				if (cache[posForLine] && (cache[posForLine]->LineNumber() == lineNumber)) {
					// Caret line is currently somewhere else so move it to [0].
					cache[0] = std::move(cache[posForLine]);
				}
			} else {
				pos = posForLine;
			}
		}
	} else if (level == LineCache::Document) {
		pos = lineNumber;
	}

	if (pos < cache.size()) {
		if (!cache[pos] || !cache[pos]->CanHold(lineNumber, maxChars)) {
			cache[pos] = std::make_shared<LineLayout>(lineNumber, maxChars);
		}
#ifdef CHECK_LLC
		// Expensive check that there is only one entry for any line number
		std::vector<bool> linesInCache(linesInDoc);
		for (const auto &entry : cache) {
			if (entry) {
				PLATFORM_ASSERT(!linesInCache[entry->LineNumber()]);
				linesInCache[entry->LineNumber()] = true;
			}
		}
#endif
		return cache[pos];
	}

	// Only reach here for level == Cache::none
	return std::make_shared<LineLayout>(lineNumber, maxChars);
}

namespace {

// Simply pack the (maximum 4) character bytes into an int
constexpr unsigned int KeyFromString(std::string_view charBytes) noexcept {
	PLATFORM_ASSERT(charBytes.length() <= 4);
	constexpr int byteMultiplier = 0x100;
	unsigned int k=0;
	for (const unsigned char uc : charBytes) {
		k = (k * byteMultiplier) + uc;
	}
	return k;
}

constexpr unsigned int representationKeyCrLf = KeyFromString("\r\n");

const char *const repsC0[] = {
	"NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL",
	"BS", "HT", "LF", "VT", "FF", "CR", "SO", "SI",
	"DLE", "DC1", "DC2", "DC3", "DC4", "NAK", "SYN", "ETB",
	"CAN", "EM", "SUB", "ESC", "FS", "GS", "RS", "US"
};

const char *const repsC1[] = {
	"PAD", "HOP", "BPH", "NBH", "IND", "NEL", "SSA", "ESA",
	"HTS", "HTJ", "VTS", "PLD", "PLU", "RI", "SS2", "SS3",
	"DCS", "PU1", "PU2", "STS", "CCH", "MW", "SPA", "EPA",
	"SOS", "SGCI", "SCI", "CSI", "ST", "OSC", "PM", "APC"
};

}

namespace Scintilla::Internal {

const char *ControlCharacterString(unsigned char ch) noexcept {
	if (ch < std::size(repsC0)) {
		return repsC0[ch];
	}
	return "BAD";
}


void Hexits(char *hexits, int ch) noexcept {
	constexpr int hexDivisor = 0x10;
	hexits[0] = 'x';
	hexits[1] = "0123456789ABCDEF"[ch / hexDivisor];
	hexits[2] = "0123456789ABCDEF"[ch % hexDivisor];
	hexits[3] = 0;
}

}

void SpecialRepresentations::SetRepresentation(std::string_view charBytes, std::string_view value) {
	if ((charBytes.length() <= 4) && (value.length() <= Representation::maxLength)) {
		const unsigned int key = KeyFromString(charBytes);
		const bool inserted = mapReprs.insert_or_assign(key, Representation(value)).second;
		if (inserted) {
			// New entry so increment for first byte
			const unsigned char ucStart = charBytes.empty() ? 0 : charBytes[0];
			startByteHasReprs[ucStart]++;
			maxKey = std::max(key, maxKey);
			if (key == representationKeyCrLf) {
				crlf = true;
			}
		}
	}
}

void SpecialRepresentations::SetRepresentationAppearance(std::string_view charBytes, RepresentationAppearance appearance) {
	if (charBytes.length() <= 4) {
		const unsigned int key = KeyFromString(charBytes);
		const MapRepresentation::iterator it = mapReprs.find(key);
		if (it == mapReprs.end()) {
			// Not present so fail
			return;
		}
		it->second.appearance = appearance;
	}
}

void SpecialRepresentations::SetRepresentationColour(std::string_view charBytes, ColourRGBA colour) {
	if (charBytes.length() <= 4) {
		const unsigned int key = KeyFromString(charBytes);
		const MapRepresentation::iterator it = mapReprs.find(key);
		if (it == mapReprs.end()) {
			// Not present so fail
			return;
		}
		it->second.appearance = it->second.appearance | RepresentationAppearance::Colour;
		it->second.colour = colour;
	}
}

void SpecialRepresentations::ClearRepresentation(std::string_view charBytes) {
	if (charBytes.length() <= 4) {
		const unsigned int key = KeyFromString(charBytes);
		const MapRepresentation::iterator it = mapReprs.find(key);
		if (it != mapReprs.end()) {
			mapReprs.erase(it);
			const unsigned char ucStart = charBytes.empty() ? 0 : charBytes[0];
			startByteHasReprs[ucStart]--;
			if (key == maxKey && startByteHasReprs[ucStart] == 0) {
				maxKey = mapReprs.empty() ? 0 : mapReprs.crbegin()->first;
			}
			if (key == representationKeyCrLf) {
				crlf = false;
			}
		}
	}
}

const Representation *SpecialRepresentations::GetRepresentation(std::string_view charBytes) const {
	const unsigned int key = KeyFromString(charBytes);
	if (key > maxKey) {
		return nullptr;
	}
	const MapRepresentation::const_iterator it = mapReprs.find(key);
	if (it != mapReprs.end()) {
		return &(it->second);
	}
	return nullptr;
}

const Representation *SpecialRepresentations::RepresentationFromCharacter(std::string_view charBytes) const {
	if (charBytes.length() <= 4) {
		const unsigned char ucStart = charBytes.empty() ? 0 : charBytes[0];
		if (!startByteHasReprs[ucStart])
			return nullptr;
		return GetRepresentation(charBytes);
	}
	return nullptr;
}

void SpecialRepresentations::Clear() {
	mapReprs.clear();
	constexpr unsigned short none = 0;
	std::fill(startByteHasReprs, std::end(startByteHasReprs), none);
	maxKey = 0;
	crlf = false;
}

void SpecialRepresentations::SetDefaultRepresentations(int dbcsCodePage) {
	Clear();

	// C0 control set
	for (size_t j = 0; j < std::size(repsC0); j++) {
		const char c[2] = { static_cast<char>(j), 0 };
		SetRepresentation(std::string_view(c, 1), repsC0[j]);
	}
	SetRepresentation("\x7f", "DEL");

	// C1 control set
	// As well as Unicode mode, ISO-8859-1 should use these
	if (CpUtf8 == dbcsCodePage) {
		for (size_t j = 0; j < std::size(repsC1); j++) {
			const char c1[3] = { '\xc2',  static_cast<char>(0x80 + j), 0 };
			SetRepresentation(c1, repsC1[j]);
		}
		SetRepresentation("\xe2\x80\xa8", "LS");
		SetRepresentation("\xe2\x80\xa9", "PS");
	}

	// Invalid as single bytes in multi-byte encodings
	if (dbcsCodePage) {
		constexpr int dbcsMin = 0x80;
		constexpr int dbcsMax = 0xFF;
		for (int k = dbcsMin; k <= dbcsMax; k++) {
			if ((CpUtf8 == dbcsCodePage) || !IsDBCSValidSingleByte(dbcsCodePage, k)) {
				const char hiByte[2] = { static_cast<char>(k), 0 };
				char hexits[4];
				Hexits(hexits, k);
				SetRepresentation(hiByte, hexits);
			}
		}
	}
}

void BreakFinder::Insert(Sci::Position val) {
	const int posInLine = static_cast<int>(val);
	if (posInLine > nextBreak) {
		const std::vector<int>::iterator it = std::lower_bound(selAndEdge.begin(), selAndEdge.end(), posInLine);
		if (it == selAndEdge.end()) {
			selAndEdge.push_back(posInLine);
		} else if (*it != posInLine) {
			selAndEdge.insert(it, 1, posInLine);
		}
	}
}

BreakFinder::BreakFinder(const LineLayout *ll_, const Selection *psel, ForwardRange lineRange_, Sci::Position posLineStart,
	XYPOSITION xStart, BreakFor breakFor, const Document *pdoc_, const SpecialRepresentations *preprs_, const ViewStyle *pvsDraw) :
	ll(ll_),
	lineRange(lineRange_),
	nextBreak(static_cast<int>(lineRange_.First())),
	saeCurrentPos(0),
	saeNext(0),
	subBreak(-1),
	pdoc(pdoc_),
	encodingFamily(pdoc_->CodePageFamily()),
	preprs(preprs_) {

	// Search for first visible break
	// First find the first visible character
	if (xStart > 0.0f)
		nextBreak = ll->FindBefore(xStart, Range(lineRange));
	// Now back to a style break
	while ((nextBreak > lineRange.First()) && (ll->styles[nextBreak] == ll->styles[nextBreak - 1])) {
		nextBreak--;
	}

	if (FlagSet(breakFor, BreakFor::Selection)) {
		const SelectionSegment segmentLine(posLineStart, posLineStart + lineRange.Last());
		for (size_t r=0; r<psel->Count(); r++) {
			const SelectionSegment portion = psel->Range(r).Intersect(segmentLine);
			if (!portion.Empty()) {
				Insert(portion.start.Position() - posLineStart);
				Insert(portion.end.Position() - posLineStart);
			}
		}
		// On the curses platform, the terminal is drawing its own caret, so add breaks around the
		// caret in the main selection in order to help prevent the selection from being drawn in
		// the caret's cell.
		if (FlagSet(pvsDraw->caret.style, CaretStyle::Curses) && !psel->RangeMain().Empty()) {
			const Sci::Position caretPos = psel->RangeMain().caret.Position();
			const Sci::Position anchorPos = psel->RangeMain().anchor.Position();
			if (caretPos < anchorPos) {
				const Sci::Position nextPos = pdoc->MovePositionOutsideChar(caretPos + 1, 1);
				Insert(nextPos - posLineStart);
			} else if (caretPos > anchorPos && pvsDraw->DrawCaretInsideSelection(false, false)) {
				const Sci::Position prevPos = pdoc->MovePositionOutsideChar(caretPos - 1, -1);
				if (prevPos > anchorPos)
					Insert(prevPos - posLineStart);
			}
		}
	}
	if (FlagSet(breakFor, BreakFor::Foreground) && pvsDraw->indicatorsSetFore) {
		for (const IDecoration *deco : pdoc->decorations->View()) {
			if (pvsDraw->indicators[deco->Indicator()].OverridesTextFore()) {
				Sci::Position startPos = deco->EndRun(posLineStart);
				while (startPos < (posLineStart + lineRange.Last())) {
					Insert(startPos - posLineStart);
					startPos = deco->EndRun(startPos);
				}
			}
		}
	}
	Insert(ll->edgeColumn);
	Insert(lineRange.Last());
	saeNext = (!selAndEdge.empty()) ? selAndEdge[0] : -1;
}

BreakFinder::~BreakFinder() noexcept = default;

TextSegment BreakFinder::Next() {
	if (subBreak < 0) {
		const int prev = nextBreak;
		const Representation *repr = nullptr;
		while (nextBreak < lineRange.Last()) {
			int charWidth = 1;
			const char * const chars = &ll->chars[nextBreak];
			const unsigned char ch = chars[0];
			bool characterStyleConsistent = true;	// All bytes of character in same style?
			if (!UTF8IsAscii(ch) && encodingFamily != EncodingFamily::eightBit) {
				if (encodingFamily == EncodingFamily::unicode) {
					charWidth = UTF8DrawBytes(chars, lineRange.Last() - nextBreak);
				} else {
					charWidth = pdoc->DBCSDrawBytes(std::string_view(chars, lineRange.Last() - nextBreak));
				}
				for (int trail = 1; trail < charWidth; trail++) {
					if (ll->styles[nextBreak] != ll->styles[nextBreak + trail]) {
						characterStyleConsistent = false;
					}
				}
			}
			if (!characterStyleConsistent) {
				if (nextBreak == prev) {
					// Show first character representation bytes since it has inconsistent styles.
					charWidth = 1;
				} else {
					// Return segment before nextBreak but allow to be split up if too long
					// If not split up, next call will hit the above 'charWidth = 1;' and display bytes.
					break;
				}
			}
			repr = nullptr;
			if (preprs->MayContain(ch)) {
				// Special case \r\n line ends if there is a representation
				if (ch == '\r' && preprs->ContainsCrLf() && chars[1] == '\n') {
					charWidth = 2;
				}
				repr = preprs->GetRepresentation(std::string_view(chars, charWidth));
			}
			if (((nextBreak > 0) && (ll->styles[nextBreak] != ll->styles[nextBreak - 1])) ||
					repr ||
					(nextBreak == saeNext)) {
				while ((nextBreak >= saeNext) && (saeNext < lineRange.Last())) {
					saeCurrentPos++;
					saeNext = static_cast<int>((saeCurrentPos < selAndEdge.size()) ? selAndEdge[saeCurrentPos] : lineRange.Last());
				}
				if ((nextBreak > prev) || repr) {
					// Have a segment to report
					if (nextBreak == prev) {
						nextBreak += charWidth;
					} else {
						repr = nullptr;	// Optimize -> should remember repr
					}
					break;
				}
			}
			nextBreak += charWidth;
		}

		const int lengthSegment = nextBreak - prev;
		if (lengthSegment < lengthStartSubdivision) {
			return TextSegment(prev, lengthSegment, repr);
		}
		subBreak = prev;
	}

	// Splitting up a long run from prev to nextBreak in lots of approximately lengthEachSubdivision.
	const int startSegment = subBreak;
	const int remaining = nextBreak - startSegment;
	int lengthSegment = remaining;
	if (lengthSegment > lengthEachSubdivision) {
		lengthSegment = static_cast<int>(pdoc->SafeSegment(std::string_view(&ll->chars[startSegment], lengthEachSubdivision)));
	}
	if (lengthSegment < remaining) {
		subBreak += lengthSegment;
	} else {
		subBreak = -1;
	}
	return TextSegment(startSegment, lengthSegment);
}

bool BreakFinder::More() const noexcept {
	return (subBreak >= 0) || (nextBreak < lineRange.Last());
}

// If next byte is a low-ASCII control character with representation, set its width to the cached
// value and return true so no segment is added to the vector.
bool BreakFinder::SetNextSingleByteWidth(const SingleByteWidths &singles) noexcept {
	const XWidth widthChar = singles[static_cast<unsigned char>(ll->chars[nextBreak])];
	if ((subBreak < 0) && (widthChar > 0)) {
		ll->SetValue(nextBreak, widthChar);
		nextBreak++;
		return true;
	}
	return false;
}

class PositionCacheEntry {
	uint16_t styleNumber = 0;
	uint16_t len = 0;
	uint16_t clock = 0;
	bool unicode = false;
	std::unique_ptr<XYPOSITION[]> positions;
public:
	PositionCacheEntry() noexcept;
	// Copy constructor not currently used, but needed for being element in std::vector.
	PositionCacheEntry(const PositionCacheEntry &);
	PositionCacheEntry(PositionCacheEntry &&) noexcept = default;
	// Deleted so PositionCacheEntry objects can not be assigned.
	void operator=(const PositionCacheEntry &) = delete;
	void operator=(PositionCacheEntry &&) = delete;
	~PositionCacheEntry();
	void Set(unsigned int styleNumber_, bool unicode_, std::string_view sv, const XYPOSITION *positions_, uint16_t clock_);
	void Clear() noexcept;
	bool Retrieve(unsigned int styleNumber_, bool unicode_, std::string_view sv, XYPOSITION *positions_) const noexcept;
	static size_t Hash(unsigned int styleNumber_, bool unicode_, std::string_view sv) noexcept;
	[[nodiscard]] bool NewerThan(const PositionCacheEntry &other) const noexcept;
	void ResetClock() noexcept;
};

class PositionCache : public IPositionCache {
	std::vector<PositionCacheEntry> pces{ positionCacheDefaultSize };
	std::mutex mutex;
	uint16_t clock = 1;
	bool allClear = true;
public:
	PositionCache();
	// Deleted so PositionCache objects can not be copied.
	PositionCache(const PositionCache &) = delete;
	PositionCache(PositionCache &&) = delete;
	void operator=(const PositionCache &) = delete;
	void operator=(PositionCache &&) = delete;
	~PositionCache() override = default;

	void Clear() noexcept override;
	void SetSize(size_t size_) override;
	[[nodiscard]] size_t GetSize() const noexcept override;
	void MeasureWidths(Surface *surface, const ViewStyle &vstyle, unsigned int styleNumber,
		bool unicode, std::string_view sv, XYPOSITION *positions, bool needsLocking) override;
};

PositionCacheEntry::PositionCacheEntry() noexcept = default;

// Copy constructor not currently used, but needed for being element in std::vector.
PositionCacheEntry::PositionCacheEntry(const PositionCacheEntry &other) :
	styleNumber(other.styleNumber), len(other.len), clock(other.clock), unicode(other.unicode) {
	if (other.positions) {
		const size_t lenData = len + (len / sizeof(XYPOSITION)) + 1;
		positions = std::make_unique<XYPOSITION[]>(lenData);
		memcpy(positions.get(), other.positions.get(), lenData * sizeof(XYPOSITION));
	}
}

void PositionCacheEntry::Set(unsigned int styleNumber_, bool unicode_, std::string_view sv,
	const XYPOSITION *positions_, uint16_t clock_) {
	Clear();
	styleNumber = static_cast<uint16_t>(styleNumber_);
	len = static_cast<uint16_t>(sv.length());
	clock = clock_;
	unicode = unicode_;
	if (sv.data() && positions_) {
		positions = std::make_unique<XYPOSITION[]>(len + (len / sizeof(XYPOSITION)) + 1);
		for (unsigned int i=0; i<len; i++) {
			positions[i] = positions_[i];
		}
		memcpy(&positions[len], sv.data(), sv.length());
	}
}

PositionCacheEntry::~PositionCacheEntry() {
	Clear();
}

void PositionCacheEntry::Clear() noexcept {
	positions.reset();
	styleNumber = 0;
	len = 0;
	clock = 0;
}

bool PositionCacheEntry::Retrieve(unsigned int styleNumber_, bool unicode_, std::string_view sv, XYPOSITION *positions_) const noexcept {
	if ((styleNumber == styleNumber_) && (unicode == unicode_) && (len == sv.length()) &&
		(memcmp(&positions[len], sv.data(), sv.length())== 0)) {
		for (unsigned int i=0; i<len; i++) {
			positions_[i] = positions[i];
		}
		return true;
	}
	return false;
}

size_t PositionCacheEntry::Hash(unsigned int styleNumber_, bool unicode_, std::string_view sv) noexcept {
	const size_t h1 = std::hash<std::string_view>{}(sv);
	const size_t h2 = std::hash<unsigned int>{}(styleNumber_);
	return h1 ^ (h2 << 1) ^ static_cast<size_t>(unicode_);
}

bool PositionCacheEntry::NewerThan(const PositionCacheEntry &other) const noexcept {
	return clock > other.clock;
}

void PositionCacheEntry::ResetClock() noexcept {
	if (clock > 0) {
		clock = 1;
	}
}

PositionCache::PositionCache() = default;

void PositionCache::Clear() noexcept {
	if (!allClear) {
		for (PositionCacheEntry &pce : pces) {
			pce.Clear();
		}
	}
	clock = 1;
	allClear = true;
}

void PositionCache::SetSize(size_t size_) {
	Clear();
	pces.resize(size_);
}

size_t PositionCache::GetSize() const noexcept {
	return pces.size();
}

void PositionCache::MeasureWidths(Surface *surface, const ViewStyle &vstyle, unsigned int styleNumber,
	bool unicode, std::string_view sv, XYPOSITION *positions, bool needsLocking) {
	const Style &style = vstyle.styles[styleNumber];
	if (style.monospaceASCII) {
		if (AllGraphicASCII(sv)) {
			const XYPOSITION monospaceCharacterWidth = style.monospaceCharacterWidth;
			for (size_t i = 0; i < sv.length(); i++) {
				positions[i] = monospaceCharacterWidth * static_cast<XYPOSITION>(i+1);
			}
			return;
		}
	}

	constexpr size_t maxCachedLength = 40;
	size_t probe = pces.size();	// Out of bounds
	if ((!pces.empty()) && (sv.length() < maxCachedLength)) {
		// Only store short strings in the cache so it doesn't churn with
		// long comments with only a single comment.

		// Two way associative: try two probe positions.
		const size_t hashValue = PositionCacheEntry::Hash(styleNumber, unicode, sv);
		probe = hashValue % pces.size();
		std::unique_lock<std::mutex> guard(mutex, std::defer_lock);
		if (needsLocking) {
			guard.lock();
		}
		if (pces[probe].Retrieve(styleNumber, unicode, sv, positions)) {
			return;
		}
		const size_t probe2 = (hashValue * 37) % pces.size();
		if (pces[probe2].Retrieve(styleNumber, unicode, sv, positions)) {
			return;
		}
		// Not found. Choose the oldest of the two slots to replace
		if (pces[probe].NewerThan(pces[probe2])) {
			probe = probe2;
		}
	}

	const Font *fontStyle = style.font.get();
	if (unicode) {
		surface->MeasureWidthsUTF8(fontStyle, sv, positions);
	} else {
		surface->MeasureWidths(fontStyle, sv, positions);
	}
	if (probe < pces.size()) {
		// Store into cache
		std::unique_lock<std::mutex> guard(mutex, std::defer_lock);
		if (needsLocking) {
			guard.lock();
		}
		clock++;
		constexpr uint16_t clockMax = 60'000;
		if (clock > clockMax) {
			// Since there are only 16 bits for the clock, wrap it round and
			// reset all cache entries so none get stuck with a high clock.
			for (PositionCacheEntry &pce : pces) {
				pce.ResetClock();
			}
			clock = 2;
		}
		allClear = false;
		pces[probe].Set(styleNumber, unicode, sv, positions, clock);
	}
}

std::unique_ptr<IPositionCache> Scintilla::Internal::CreatePositionCache() {
	return std::make_unique<PositionCache>();
}
