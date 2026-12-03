// 自动换行中文感知折行（wrap 套件，TC-W-101..118 单元 / TC-W-201..203 集成）。
// 需求：docs/需求文档/需求-自动换行中文感知折行.md
// 用例：docs/测试用例/测试用例-自动换行中文感知折行.md
// 决策：docs/决策项/决策记录-自动换行中文感知折行-20261203111152.md
//
// 框架代码场景：直接调用 Scintilla 内部 WrapClassOf / CanWrapBreakBetween /
//   LineLayout::WrapLine，合成字宽（ASCII 每字 10px、非 ASCII 每字 20px），Document 为 UTF-8。
// 业务代码场景：隐藏的真实 Scintilla 窗口（WS_POPUP，从不 ShowWindow——无任务栏项、
//   不抢焦点，符合项目「测试防扰约定」），用 SCI_HOMEDISPLAY 读子行起点，宽度自校准。
// include 清单对齐 PositionCache.cxx（PositionCache.h 自身不带 include，依赖前置包含）。
#include <catch2/catch_test_macros.hpp>

#include <windows.h>

#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "Scintilla.h"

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

namespace {

// ---- 合成字宽约定（测试用例文档「框架代码场景」）----
constexpr float kAsciiWidth = 10.0f;	// ASCII 每字 10px
constexpr float kWideWidth = 20.0f;	// 非 ASCII（中文/全角等）每字 20px
// 恰满约定：合成字宽恰好等于行宽的字符按「放得下」处理。WrapLine 的判定是严格小于
//（GetPosition(p+1) < startOffset），而现实字体度量不会出现像素级恰好相等，这里统一
// 加 0.5px 余量表达「贴右边缘放满」。
constexpr double kFitEpsilon = 0.5;

int Utf8CharLength(unsigned char lead) noexcept {
	if (lead < 0x80) {
		return 1;
	}
	if ((lead & 0xE0) == 0xC0) {
		return 2;
	}
	if ((lead & 0xF0) == 0xE0) {
		return 3;
	}
	if ((lead & 0xF8) == 0xF0) {
		return 4;
	}
	return 1;	// 续字节（测试内容均为合法 UTF-8，不应出现）
}

// 解码 text[pos] 起的 UTF-8 码点
unsigned int CodePointAt(std::string_view text, size_t pos) noexcept {
	const auto *bytes = reinterpret_cast<const unsigned char *>(text.data()) + pos;
	const int len = Utf8CharLength(bytes[0]);
	unsigned int cp = bytes[0];
	if (len >= 2) {
		cp = ((cp & 0x1F) << 6) | (bytes[1] & 0x3F);
		if (len >= 3) {
			cp = ((bytes[0] & 0x0F) << 12) | ((bytes[1] & 0x3F) << 6) | (bytes[2] & 0x3F);
			if (len >= 4) {
				cp = ((bytes[0] & 0x07) << 18) | ((bytes[1] & 0x3F) << 12) | ((bytes[2] & 0x3F) << 6) | (bytes[3] & 0x3F);
			}
		}
	}
	return cp;
}

// pos 前一个字符的起始字节（pos 前一字节是续字节则继续向前走）
size_t PrevCharStart(std::string_view text, size_t pos) noexcept {
	size_t p = pos - 1;
	while (p > 0 && ((static_cast<unsigned char>(text[p]) & 0xC0) == 0x80)) {
		--p;
	}
	return p;
}

int CodePointCount(std::string_view text) noexcept {
	int count = 0;
	for (size_t i = 0; i < text.size();) {
		i += Utf8CharLength(static_cast<unsigned char>(text[i]));
		++count;
	}
	return count;
}

std::string Repeat(std::string_view unit, int times) {
	std::string s;
	s.reserve(unit.size() * static_cast<size_t>(times));
	for (int i = 0; i < times; ++i) {
		s += unit;
	}
	return s;
}

// 单行 UTF-8 Document + LineLayout 场景：合成绝对像素位置填入 XPositions
//（characterWidthMean 默认 0，SetValue(i, x) 即字节边界 i 的绝对位置；
// 多字节字符：首字节位置 = 字起点，各续字节之后的位置 = 字尾，与用例说明一致）。
struct WrapScene {
	std::unique_ptr<Document> doc;
	std::unique_ptr<LineLayout> ll;
	std::string text;

	int Lines() const noexcept {
		return ll->lines;
	}
	int Start(int subLine) const noexcept {
		return ll->LineStart(subLine);
	}
	void Wrap(Wrap wrapState, double nominalWidth) const {
		ll->WrapLine(doc.get(), 0, wrapState, nominalWidth + kFitEpsilon);
	}
};

WrapScene MakeScene(const std::string &text) {
	WrapScene scene;
	scene.text = text;
	scene.doc = std::make_unique<Document>(Scintilla::DocumentOption::Default);
	// Document 默认已是 CpUtf8（再设同值返回 false 表示「未变化」，非失败）
	scene.doc->SetDBCSCodePage(SC_CP_UTF8);
	scene.doc->InsertString(0, scene.text.data(), static_cast<Sci::Position>(scene.text.size()));
	const int len = static_cast<int>(scene.text.size());
	scene.ll = std::make_unique<LineLayout>(0, len);
	std::memcpy(scene.ll->chars.get(), scene.text.data(), static_cast<size_t>(len));
	std::memset(scene.ll->styles.get(), 0, static_cast<size_t>(len) + 1);
	scene.ll->numCharsInLine = len;
	scene.ll->numCharsBeforeEOL = len;
	Sci::Position i = 0;
	float x = 0.0f;
	while (i < len) {
		const int charLen = Utf8CharLength(static_cast<unsigned char>(scene.text[static_cast<size_t>(i)]));
		const float w = (charLen == 1) ? kAsciiWidth : kWideWidth;
		scene.ll->SetValue(static_cast<int>(i), x);
		for (int b = 1; b < charLen; ++b) {
			scene.ll->SetValue(static_cast<int>(i + b), x + w);
		}
		x += w;
		i += charLen;
	}
	scene.ll->SetValue(len, x);
	return scene;
}

// 断点 s 是否为段（段起点 ps）的右边缘断点（首个放不下的字符起始处，即回退分支断点）
bool IsEdgeBreak(const WrapScene &scene, int ps, int s, double nominalWidth) {
	const double budget = scene.ll->GetPosition(ps) + nominalWidth + kFitEpsilon;
	Sci::Position i = ps;
	while (i < scene.ll->numCharsInLine) {
		const int charLen = Utf8CharLength(static_cast<unsigned char>(scene.text[static_cast<size_t>(i)]));
		if (scene.ll->GetPosition(i + charLen) >= budget) {
			return i == s;
		}
		i += charLen;
	}
	return false;
}

}

// ---------------------------------------------------------------------------
// 框架代码场景（TC-W-101..118）
// ---------------------------------------------------------------------------

TEST_CASE("TC-W-101 字符分类表 WrapClassOf", "[wrap]") {
	// Space：空格 / Tab / U+00A0 / 全角空格 U+3000
	REQUIRE(WrapClassOf(0x20) == WrapCharClass::Space);
	REQUIRE(WrapClassOf(0x09) == WrapCharClass::Space);
	REQUIRE(WrapClassOf(0xA0) == WrapCharClass::Space);
	REQUIRE(WrapClassOf(0x3000) == WrapCharClass::Space);
	// Ideo：汉字 / 假名 / 谚文音节 / 半角片假名 / CJK 扩展 B
	REQUIRE(WrapClassOf(0x4E2D) == WrapCharClass::Ideo);	// 中
	REQUIRE(WrapClassOf(0x3042) == WrapCharClass::Ideo);	// あ
	REQUIRE(WrapClassOf(0xD55C) == WrapCharClass::Ideo);	// 한
	REQUIRE(WrapClassOf(0xFF71) == WrapCharClass::Ideo);	// ｱ
	REQUIRE(WrapClassOf(0x20000) == WrapCharClass::Ideo);
	// Word：字母 / 数字 / 下划线 / 非 CJK 字母 / 全角字母数字
	REQUIRE(WrapClassOf('a') == WrapCharClass::Word);
	REQUIRE(WrapClassOf('5') == WrapCharClass::Word);
	REQUIRE(WrapClassOf('_') == WrapCharClass::Word);
	REQUIRE(WrapClassOf(0xE9) == WrapCharClass::Word);	// é（Ll）
	REQUIRE(WrapClassOf(0xFF21) == WrapCharClass::Word);	// Ａ（Lu）
	REQUIRE(WrapClassOf(0xFF12) == WrapCharClass::Word);	// ２（Nd）
	// Open：ASCII 左括号 / Ps / Pi
	REQUIRE(WrapClassOf('(') == WrapCharClass::Open);
	REQUIRE(WrapClassOf(0xFF08) == WrapCharClass::Open);	// （
	REQUIRE(WrapClassOf(0x300C) == WrapCharClass::Open);	// 「
	REQUIRE(WrapClassOf(0x201C) == WrapCharClass::Open);	// “
	// Close：ASCII 右括号/!?% 等 / Pe / Pf / 中文常用 Po 集合
	REQUIRE(WrapClassOf(')') == WrapCharClass::Close);
	REQUIRE(WrapClassOf('!') == WrapCharClass::Close);
	REQUIRE(WrapClassOf('?') == WrapCharClass::Close);
	REQUIRE(WrapClassOf('%') == WrapCharClass::Close);
	REQUIRE(WrapClassOf(';') == WrapCharClass::Close);
	REQUIRE(WrapClassOf(':') == WrapCharClass::Close);
	REQUIRE(WrapClassOf('/') == WrapCharClass::Close);
	REQUIRE(WrapClassOf('\\') == WrapCharClass::Close);
	REQUIRE(WrapClassOf(0xFF09) == WrapCharClass::Close);	// ）（Pe）
	REQUIRE(WrapClassOf(0x201D) == WrapCharClass::Close);	// ”（Pf）
	REQUIRE(WrapClassOf(0x3001) == WrapCharClass::Close);	// 、
	REQUIRE(WrapClassOf(0x3002) == WrapCharClass::Close);	// 。
	REQUIRE(WrapClassOf(0xFF01) == WrapCharClass::Close);	// ！
	REQUIRE(WrapClassOf(0xFF0C) == WrapCharClass::Close);	// ，
	REQUIRE(WrapClassOf(0xFF0E) == WrapCharClass::Close);	// ．
	REQUIRE(WrapClassOf(0xFF1A) == WrapCharClass::Close);	// ：
	REQUIRE(WrapClassOf(0xFF1B) == WrapCharClass::Close);	// ；
	REQUIRE(WrapClassOf(0xFF1F) == WrapCharClass::Close);	// ？
	REQUIRE(WrapClassOf(0xFF05) == WrapCharClass::Close);	// ％
	REQUIRE(WrapClassOf(0x2030) == WrapCharClass::Close);	// ‰
	REQUIRE(WrapClassOf(0x2031) == WrapCharClass::Close);	// ‱
	REQUIRE(WrapClassOf(0x2025) == WrapCharClass::Close);	// ‥
	REQUIRE(WrapClassOf(0x2026) == WrapCharClass::Close);	// …
	REQUIRE(WrapClassOf(0xFF61) == WrapCharClass::Close);	// ｡
	REQUIRE(WrapClassOf(0xFF64) == WrapCharClass::Close);	// ､
	REQUIRE(WrapClassOf(0x00B0) == WrapCharClass::Close);	// °
	REQUIRE(WrapClassOf(0xFF0F) == WrapCharClass::Close);	// ／
	REQUIRE(WrapClassOf(0xFF3C) == WrapCharClass::Close);	// ＼
	// Infix：句点/逗号/引号/连字符及全角、Unicode 连字符
	REQUIRE(WrapClassOf('.') == WrapCharClass::Infix);
	REQUIRE(WrapClassOf(',') == WrapCharClass::Infix);
	REQUIRE(WrapClassOf('\'') == WrapCharClass::Infix);
	REQUIRE(WrapClassOf('"') == WrapCharClass::Infix);
	REQUIRE(WrapClassOf('-') == WrapCharClass::Infix);
	REQUIRE(WrapClassOf(0x2010) == WrapCharClass::Infix);	// ‐
	REQUIRE(WrapClassOf(0x2011) == WrapCharClass::Infix);	// ‑
	REQUIRE(WrapClassOf(0xFF0D) == WrapCharClass::Infix);	// －
	// Glue：组合符 / ZWJ / U+FEFF / 其他 Cf
	REQUIRE(WrapClassOf(0x0301) == WrapCharClass::Glue);	// 组合尖音符（Mn）
	REQUIRE(WrapClassOf(0x200D) == WrapCharClass::Glue);	// ZWJ（Cf）
	REQUIRE(WrapClassOf(0xFEFF) == WrapCharClass::Glue);	// BOM（Cf）
	// Neutral：其余符号 / emoji
	REQUIRE(WrapClassOf('+') == WrapCharClass::Neutral);
	REQUIRE(WrapClassOf('#') == WrapCharClass::Neutral);
	REQUIRE(WrapClassOf(0xFF0B) == WrapCharClass::Neutral);	// ＋（Sm）
	REQUIRE(WrapClassOf(0x1F600) == WrapCharClass::Neutral);	// 😀（So）
}

TEST_CASE("TC-W-102 相邻判定表 CanWrapBreakBetween", "[wrap]") {
	// 规则 1：B 是 Glue → 不断；反例：B 非 Glue 时可断（规则 8）
	REQUIRE_FALSE(CanWrapBreakBetween(0x4E2D, 0x0301));	// 中|组合符
	REQUIRE(CanWrapBreakBetween(0x4E2D, 'a'));
	// 规则 2：B 是 Space → 不断（行首不留空白）；反例：B 非 Space
	REQUIRE_FALSE(CanWrapBreakBetween('a', ' '));
	REQUIRE(CanWrapBreakBetween(0x4E2D, 0x4E2D));
	// 规则 3：A 是 Space → 断；反例：A 非 Space 时另按规则判定
	REQUIRE(CanWrapBreakBetween(' ', 0x4E2D));
	REQUIRE_FALSE(CanWrapBreakBetween('a', 'b'));	// 规则 9
	// 规则 4：A 是 Open → 不断（开符号不留行尾）；反例：A 非 Open 且 B 是 Ideo
	REQUIRE_FALSE(CanWrapBreakBetween(0xFF08, 0x4E2D));	// （|中
	REQUIRE(CanWrapBreakBetween(0x4E2D, 0xFF08));	// 中|（
	// 规则 5：B 是 Close → 不断（闭符号不出现在行首）；反例：B 非 Close 且 A 是 Ideo
	REQUIRE_FALSE(CanWrapBreakBetween(0x4E2D, 0xFF0C));	// 中|，
	REQUIRE(CanWrapBreakBetween(0xFF0C, 0x4E2D));	// ，|中
	// 规则 6：A 是 Infix，B 是 Word/Ideo 时不断，否则断
	//（注意「，」是 Close，.|，会先被规则 5 拦下返回 false，不能作规则 6 正例）
	REQUIRE_FALSE(CanWrapBreakBetween('.', 'a'));
	REQUIRE(CanWrapBreakBetween('.', 0xFF0B));	// .|＋（B 非 Word/Ideo）→ 断
	REQUIRE_FALSE(CanWrapBreakBetween('.', 0xFF0C));	// .|，→ 规则 5 优先，不断
	// 规则 7：B 是 Infix，A 是 Word/Ideo 时不断，否则断
	REQUIRE_FALSE(CanWrapBreakBetween('a', '.'));
	REQUIRE_FALSE(CanWrapBreakBetween(0x4E2D, '.'));	// 中|.（A Ideo → 不断）
	REQUIRE(CanWrapBreakBetween(0xFF0C, '.'));	// ，|.（A Close → 断）
	// 规则 8：A 或 B 是 Ideo → 断；反例：均非 Ideo
	REQUIRE(CanWrapBreakBetween(0x4E2D, 0x3042));	// 中|あ
	REQUIRE_FALSE(CanWrapBreakBetween('a', 'b'));
	// 规则 9：A、B 都是 Word → 不断；反例：A Word 且 B Ideo
	REQUIRE_FALSE(CanWrapBreakBetween('a', '1'));
	REQUIRE(CanWrapBreakBetween('a', 0x4E2D));
	// 规则 10：A 是 Word 且 B 是 Open → 不断；反例：A Ideo 且 B Open
	REQUIRE_FALSE(CanWrapBreakBetween('a', '('));
	REQUIRE(CanWrapBreakBetween(0x4E2D, '('));
	// 规则 11：其余 → 断；反例：命中前序规则的组合
	REQUIRE(CanWrapBreakBetween('+', 0xFF0B));	// Neutral|Neutral
	REQUIRE(CanWrapBreakBetween(0x1F600, 0x4E2D));	// 😀|中（B Ideo，规则 8）
	REQUIRE_FALSE(CanWrapBreakBetween(0xFF08, '('));	// Open|Open（规则 4）
}

TEST_CASE("TC-W-103 纯中文长行在右边缘折行", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 30));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 30);	// 每段 10 字（中文 3 字节，10 字恰贴 200px 边缘）
	REQUIRE(scene.Start(2) == 60);
}

TEST_CASE("TC-W-104 中文+空格+中文在边缘折行", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 5) + " " + Repeat("中", 24));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 28);	// 边缘（第 5 个「中」后），不是空格后的字节 16
	REQUIRE(scene.Start(2) == 58);
	REQUIRE(scene.text[15] == ' ');
}

TEST_CASE("TC-W-105 样式边界不再作为断点", "[wrap]") {
	auto scene = MakeScene(Repeat("中", 30));
	// 前 3 字节（首个「中」）着色为样式 1，其余 0：旧行为会在样式边界字节 3 折行
	std::memset(scene.ll->styles.get(), 0, static_cast<size_t>(scene.text.size()) + 1);
	scene.ll->styles[0] = 1;
	scene.ll->styles[1] = 1;
	scene.ll->styles[2] = 1;
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 30);	// 仍在边缘，不在字节 3（旧样式断点）
	REQUIRE(scene.Start(2) == 60);
}

TEST_CASE("TC-W-106 短英文单词整体下移", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + "hello" + Repeat("中", 10));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 24);	// hello 之前（8 中 × 3 字节）
	REQUIRE(scene.text[24] == 'h');
}

TEST_CASE("TC-W-107 数字串整体下移", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + "1.2.3" + Repeat("中", 10));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 24);	// 1.2.3 之前
	REQUIRE(scene.text[24] == '1');
}

TEST_CASE("TC-W-108 超过 20 字符的串在边缘断开", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + Repeat("a", 21) + Repeat("中", 10));
	scene.Wrap(Wrap::Word, 200.0);
	// 断点在右边缘、串内部（不在串首字节 24）。恰满的第 4 个 a（尾 200）放得下，
	// 边缘为第 5 个 a（起始字节 28）。
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 28);
	CHECK(scene.Start(1) > 24);
	CHECK(scene.Start(1) <= 24 + 21);
}

TEST_CASE("TC-W-109 恰好 20 字符的串不拆", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + Repeat("a", 20) + Repeat("中", 10));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 24);	// 整串下移
	REQUIRE(scene.text[24] == 'a');
}

TEST_CASE("TC-W-110 超长串完整放得下时整串下移", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + Repeat("a", 25) + " " + Repeat("中", 10));
	scene.Wrap(Wrap::Word, 415.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 24);	// 串完整放得下，整串下移（规则 2：B 为空白不断 → 回溯到串前的中英边界）
	REQUIRE(scene.text[24] == 'a');
}

// TC-W-110b：短单词+空格——词整体下移（非在词内边缘断开；旧行为会在边缘断开使下一行以空格开头）
TEST_CASE("TC-W-110b 短单词+空格整体下移", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + "hello" + " " + Repeat("中", 10));
	// 名义宽 210：hello（尾 210）恰好放得下，其后空格放不下——回溯按规则 2（空白）与
	// 规则 9（词内 Word|Word）拒绝边缘处边界后，回退到「中|hello」规则 8 边界，单词整体下移。
	scene.Wrap(Wrap::Word, 210.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 24);	// 断点在 hello 之前（短单词整体下移）
	REQUIRE(scene.text[24] == 'h');
}

TEST_CASE("TC-W-111 闭符号不出现在行首", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 9) + "，" + Repeat("中", 10));
	// 名义宽 190：9 个「中」（180px）放得下，「，」（尾 200）放不下——回溯遇规则 5
	//（B 为 Close 不断）拒绝「中|，」边界后，回退到「中|中」规则 8 边界，避免「，」行首。
	scene.Wrap(Wrap::Word, 190.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 24);
	// 下一子行以「中，」开头（「，」紧随其前的「中」下移，不出现在行首）
	REQUIRE(CodePointAt(scene.text, 24) == 0x4E2D);	// 中
	REQUIRE(CodePointAt(scene.text, 27) == 0xFF0C);	// ，
	// 性质：每个子行首字符都不是 Close
	for (int sub = 0; sub < scene.Lines(); ++sub) {
		const int s = scene.Start(sub);
		REQUIRE(WrapClassOf(static_cast<int>(CodePointAt(scene.text, static_cast<size_t>(s)))) != WrapCharClass::Close);
	}
}

TEST_CASE("TC-W-112 开符号不留在行尾", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 8) + "（" + Repeat("中", 10));
	// 名义宽 190：「（」（尾 180）放得下，其后「中」（尾 200）放不下——回溯遇规则 4
	//（A 为 Open 不断）拒绝「（|中」边界后，回退到「中|（」规则 8 边界，「（」不留在行尾。
	scene.Wrap(Wrap::Word, 190.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 24);
	// 下一子行以「（」开头（开符号行首合法；行尾不允许开符号）
	REQUIRE(CodePointAt(scene.text, 24) == 0xFF08);	// （
	// 性质：每个子行的末字符都不是 Open
	for (int sub = 0; sub < scene.Lines(); ++sub) {
		const int nextStart = (sub + 1 < scene.Lines()) ? scene.Start(sub + 1) : static_cast<int>(scene.text.size());
		REQUIRE(nextStart > scene.Start(sub));
		const size_t lastChar = PrevCharStart(scene.text, static_cast<size_t>(nextStart));
		REQUIRE(lastChar >= static_cast<size_t>(scene.Start(sub)));
		REQUIRE(WrapClassOf(static_cast<int>(CodePointAt(scene.text, lastChar))) != WrapCharClass::Open);
	}
}

TEST_CASE("TC-W-113 回退时多退一格", "[wrap]") {
	const auto scene = MakeScene(std::string("information.") + " Next");
	scene.Wrap(Wrap::Word, 110.0);
	REQUIRE(scene.Lines() == 2);
	REQUIRE(scene.Start(1) == 10);	// 第一段 informatio（10 字节）
	// 下一行不以句点开头（句点粘连其前的 n，退到 n 之前断开）
	REQUIRE(scene.text[10] == 'n');
}

TEST_CASE("TC-W-114 纯英文仍在空格处折行", "[wrap]") {
	const auto scene = MakeScene("The quick brown fox jumps over the lazy dog");
	scene.Wrap(Wrap::Word, 160.0);
	REQUIRE(scene.Lines() >= 2);
	for (int sub = 1; sub < scene.Lines(); ++sub) {
		const int s = scene.Start(sub);
		REQUIRE(scene.text[static_cast<size_t>(s) - 1] == ' ');	// 每个断点前一字符是空格
	}
}

TEST_CASE("TC-W-115 多字节字符不被拆开", "[wrap]") {
	// 组合尖音符、emoji ZWJ 序列成员、全角字符的混合行（每字 20px，宽 90 → 每行 4~5 字）
	const std::string text =
		"\xCE\xB1"	// 0 α（Word）
		"\xCC\xB1"	// 1 U+0301 组合尖音符（Glue）
		"中"	// 2 Ideo
		"\xF0\x9F\x98\x80"	// 3 😀（Neutral）
		"Ａ"	// 4 Word
		"，"	// 5 Close
		"あ"	// 6 Ideo
		"中"	// 7 Ideo
		"ａ"	// 8 Word（FF41）
		"Ｂ"	// 9 Word
		"中"	// 10 Ideo
		"。"	// 11 Close
		"ｃ"	// 12 Word
		"\xE2\x80\x8D"	// 13 ZWJ（Glue）
		"中"	// 14 Ideo
		"ｄ"	// 15 Word
		"，"	// 16 Close
		"え"	// 17 Ideo
		"中"	// 18 Ideo
		"％";	// 19 Close
	const auto scene = MakeScene(text);
	scene.Wrap(Wrap::Word, 90.0);
	REQUIRE(scene.Lines() == 6);
	REQUIRE(scene.Start(1) == 11);
	REQUIRE(scene.Start(2) == 23);
	REQUIRE(scene.Start(3) == 35);
	REQUIRE(scene.Start(4) == 44);
	REQUIRE(scene.Start(5) == 53);
	// 性质：每个起点都是码点边界（起点字节本身非 UTF-8 续字节）、起点前一字非 ZWJ、起点字非组合符
	for (int sub = 1; sub < scene.Lines(); ++sub) {
		const size_t s = static_cast<size_t>(scene.Start(sub));
		REQUIRE((static_cast<unsigned char>(text[s]) & 0xC0) != 0x80);	// 码点边界
		REQUIRE(CodePointAt(text, PrevCharStart(text, s)) != 0x200D);	// 前一字非 ZWJ
		REQUIRE(WrapClassOf(static_cast<int>(CodePointAt(text, s))) != WrapCharClass::Glue);	// 起点字非组合符
	}
}

TEST_CASE("TC-W-116 WhiteSpace/Char 模式行为不变", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 5) + " " + Repeat("中", 24));
	scene.Wrap(Wrap::WhiteSpace, 200.0);
	REQUIRE(scene.Start(1) == 16);	// 空格之后（上游空白判定）
	scene.Wrap(Wrap::Char, 200.0);
	REQUIRE(scene.Start(1) == 28);	// 按字断（Char 模式不回溯，落在右边缘字符起始处）
}

TEST_CASE("TC-W-117 多段折行性质", "[wrap]") {
	// 200 码点中英混排长行
	const char *units[] = {"中文混排", "Word", "123", "，", "test ", "41.5", "。", "data-"};
	std::string text;
	int count = 0;
	while (count < 200) {
		for (const char *u : units) {
			text += u;
			count += CodePointCount(u);
			if (count >= 200) {
				break;
			}
		}
	}
	const auto scene = MakeScene(text);
	scene.Wrap(Wrap::Word, 200.0);
	const int lines = scene.Lines();
	REQUIRE(lines >= 2);
	int prevStart = 0;
	for (int sub = 1; sub < lines; ++sub) {
		const int s = scene.Start(sub);
		REQUIRE(s > prevStart);	// 起点严格递增且非 0
		REQUIRE((static_cast<unsigned char>(text[static_cast<size_t>(s)]) & 0xC0) != 0x80);	// 码点边界（起点字节非续字节）
		// 相邻段宽不超宽度
		const double segWidth = scene.ll->GetPosition(s) - scene.ll->GetPosition(prevStart);
		REQUIRE(segWidth <= 200.0 + 0.6);
		// 段已贴边填满：全行内首个放不下的字符（相对段起点的字尾越过真实预算
		// nominal + kFitEpsilon）必须位于断点或其后——算法保证断点不晚于该边缘字符
		//（整词/整串下移时断点字符本身单独放得下是正常的）。
		Sci::Position scan = prevStart;
		Sci::Position firstNonFit = -1;
		while (scan < scene.ll->numCharsInLine) {
			const int len = Utf8CharLength(static_cast<unsigned char>(text[static_cast<size_t>(scan)]));
			const double endX = scene.ll->GetPosition(scan + len) - scene.ll->GetPosition(prevStart);
			if (endX >= 200.0 + kFitEpsilon) {
				firstNonFit = scan;
				break;
			}
			scan += len;
		}
		REQUIRE(firstNonFit >= s);
		// 每个断点满足相邻判定规则，或落在 Word/Infix 超长串内（前置条件；
		// >20 判定由 TC-W-108/109 专测），或为整段无合法断点时的右边缘回退断点
		const unsigned int prevCp = CodePointAt(text, PrevCharStart(text, static_cast<size_t>(s)));
		const unsigned int nextCp = CodePointAt(text, static_cast<size_t>(s));
		const bool legal = CanWrapBreakBetween(static_cast<int>(prevCp), static_cast<int>(nextCp));
		if (!legal) {
			const WrapCharClass clsPrev = WrapClassOf(static_cast<int>(prevCp));
			const WrapCharClass clsNext = WrapClassOf(static_cast<int>(nextCp));
			const bool inLongToken =
				((clsPrev == WrapCharClass::Word) || (clsPrev == WrapCharClass::Infix)) &&
				((clsNext == WrapCharClass::Word) || (clsNext == WrapCharClass::Infix));
			const bool edge = IsEdgeBreak(scene, prevStart, s, 200.0);
			REQUIRE((inLongToken || edge));
		}
		prevStart = s;
	}
	REQUIRE(prevStart < static_cast<int>(text.size()));	// 末段非空
}

TEST_CASE("TC-W-118 性能抽查：10 万字符单行折行", "[wrap]") {
	// 混合内容（CJK + 英文 + 数字 + 中文标点），宽 800，只计 WrapLine 耗时（无硬阈值，记录在报告）
	const std::string unit = "中文内容折行测试Word1234，";
	const int reps = (100000 + CodePointCount(unit) - 1) / CodePointCount(unit);
	const auto scene = MakeScene(Repeat(unit, reps));
	REQUIRE(CodePointCount(scene.text) >= 100000);
	const auto started = std::chrono::steady_clock::now();
	scene.Wrap(Wrap::Word, 800.0);
	const auto stopped = std::chrono::steady_clock::now();
	const double elapsedMs = std::chrono::duration<double, std::milli>(stopped - started).count();
	WARN("TC-W-118 wrap time " << elapsedMs << " ms（码点 " << CodePointCount(scene.text)
		<< "，字节 " << scene.text.size() << "，子行 " << scene.Lines() << "，宽 800px）");
	REQUIRE(scene.Lines() > 1000);
}

// ---- 补测（独立测试会话 2026-12-03）：回退分支与边界场景 ----

// TC-W-119：整段无合法断点时回退分支的循环回退（仅全角标点段）。
// 「中。，，」宽 79：边缘在第 2 个「，」（字节 9），所有相邻边界都命中规则 5
//（B 为 Close 不断），回溯无果 → 回退分支循环回退：9→6→3，到「中|。」边界时
// 再退将使段内无字符（retreated==段首）→ 停止。第一段「中」，第二段「。，，」
// 仍以 Close 开头——纯标点段无法完全避免 Close 行首（不可避免极限）。
TEST_CASE("TC-W-119 纯标点段回退：循环回退", "[wrap]") {
	const auto scene = MakeScene(std::string("中。，，"));
	scene.Wrap(Wrap::Word, 79.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 3);	// 循环回退：9→6→3（再退则段内无字符），第一段「中」
	// 性质：两段均非空（保证至少一个字符），第二段以「。」开头
	REQUIRE(CodePointAt(scene.text, 0) == 0x4E2D);
	REQUIRE(CodePointAt(scene.text, scene.Start(1)) == 0x3002);
}

// TC-W-120：回退分支 Infix 粘连（Ideo 前字）+「回退后段内无字符则不退」。
// 「中. Next」宽 25：边缘是「.」（字节 3，规则 7 因前字 Ideo 不断）→ 回溯无果 →
// 回退分支因前字为 Ideo 尝试多退一格，但退后段内无字符（retreated==段首）
// → 不退，按边缘断开，第一段保住 1 个字符（「中」），第二段以「. Next」开头。
TEST_CASE("TC-W-120 回退不退格：段内至少一字符", "[wrap]") {
	const auto scene = MakeScene(std::string("中. Next"));
	scene.Wrap(Wrap::Word, 25.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 3);	// 不退：第一段仅「中」（1 码点）
	REQUIRE(CodePointAt(scene.text, 0) == 0x4E2D);
}

// TC-W-121：Tab 参与折行（分类 Space）：新行为贴右边缘（28），
// 旧行为会在 Tab 后断（16，IsBreakSpace 断点）——验证分类与折行一致；
// 并补 U+3000 / U+00A0 的相邻判定（Zs 按空白走规则 2/3）。
TEST_CASE("TC-W-121 Tab 与全角空格按空白处理", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 5) + "\t" + Repeat("中", 24));
	scene.Wrap(Wrap::Word, 200.0);
	REQUIRE(scene.Lines() == 3);
	REQUIRE(scene.Start(1) == 28);	// 边缘，不是 Tab 后的字节 16（旧行为）
	// Zs：B 为空白不断（规则 2）、A 为空白可断（规则 3）
	REQUIRE_FALSE(CanWrapBreakBetween(0x4E2D, 0x3000));
	REQUIRE(CanWrapBreakBetween(0x3000, 0x4E2D));
	REQUIRE_FALSE(CanWrapBreakBetween(0x4E2D, 0xA0));
	REQUIRE(CanWrapBreakBetween(0xA0, 0x4E2D));
}

// TC-W-122：ZWJ 序列边界：规则 1 扩展后 ZWJ 两侧均不断（B 为 ZWJ 规则 1 不断；
// A 为 ZWJ 同样不断，emoji ZWJ 序列不在 ZWJ 之后拆开）。
// 场景 1「中」+😀+ZWJ+😀+「中」宽 65：ZWJ 尾 60 放得下、第二个 😀 尾 80 放不下——
// 回溯遇「😀|ZWJ」「ZWJ|😀」均不断，回退到「中|😀」规则 8 边界，emoji 序列整体下移。
// 场景 2（说明性）：ZWJ 序列位于段首且整段放不下时，只能在边缘拆开（不可避免），
// ZWJ 留在第一段行尾；起点仍为码点边界。
TEST_CASE("TC-W-122 ZWJ 序列边界", "[wrap]") {
	REQUIRE_FALSE(CanWrapBreakBetween(0x1F600, 0x200D));	// 😀|ZWJ 不断（规则 1：B 为 Glue）
	REQUIRE_FALSE(CanWrapBreakBetween(0x200D, 0x1F600));	// ZWJ|😀 不断（规则 1：A 为 ZWJ）
	const std::string text = "中" "\xF0\x9F\x98\x80" "\xE2\x80\x8D" "\xF0\x9F\x98\x80" "中";
	const auto scene = MakeScene(text);
	scene.Wrap(Wrap::Word, 65.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 3);	// 断在「中」之后，emoji 序列整体下移（旧规则会断在 ZWJ 后字节 7）
	REQUIRE((static_cast<unsigned char>(text[3]) & 0xC0) != 0x80);	// 码点边界
	const std::string text2 = "\xF0\x9F\x98\x80" "\xE2\x80\x8D" "\xF0\x9F\x98\x80" "中";
	const auto scene2 = MakeScene(text2);
	scene2.Wrap(Wrap::Word, 50.0);
	REQUIRE(scene2.Lines() >= 2);
	REQUIRE(scene2.Start(1) == 7);	// 断在第二个 😀 前（ZWJ 留在第一段行尾，不可避免）
	REQUIRE((static_cast<unsigned char>(text2[7]) & 0xC0) != 0x80);	// 码点边界
}

// TC-W-123：10 万纯英文无空格长串（单个超长 token）：每段都触发超长串分支，
// 向两侧扫描各至多 21 字符即提前终止，耗时与混合内容同量级（无硬阈值，记录用）。
TEST_CASE("TC-W-123 性能对照：10 万纯英文无空格", "[wrap]") {
	const auto scene = MakeScene(Repeat("a", 100000));
	const auto started = std::chrono::steady_clock::now();
	scene.Wrap(Wrap::Word, 800.0);
	const auto stopped = std::chrono::steady_clock::now();
	const double elapsedMs = std::chrono::duration<double, std::milli>(stopped - started).count();
	WARN("TC-W-123 pure-ascii wrap time " << elapsedMs << " ms（码点 " << CodePointCount(scene.text)
		<< "，子行 " << scene.Lines() << "，宽 800px）");
	REQUIRE(scene.Lines() > 1000);
}

// TC-W-124：极窄窗口（宽度不足一个字符）：每子行恰好一个完整字符，
// 不丢字、不拆多字节、不死循环（MovePositionOutsideChar + 至少一字符保证）。
TEST_CASE("TC-W-124 极窄窗口每段一字符", "[wrap]") {
	const auto scene = MakeScene(Repeat("中", 3));
	scene.Wrap(Wrap::Word, 15.0);
	REQUIRE(scene.Lines() == 4);	// 子行起点 0/3/6/9（LineStart(0) 恒 0，lines 含末次自增）
	REQUIRE(scene.Start(1) == 3);
	REQUIRE(scene.Start(2) == 6);
	REQUIRE(scene.Start(3) == 9);
	REQUIRE(CodePointAt(scene.text, 0) == 0x4E2D);
	REQUIRE(CodePointAt(scene.text, 3) == 0x4E2D);
	REQUIRE(CodePointAt(scene.text, 6) == 0x4E2D);
}

// TC-W-125：连续闭符号的循环回退。「information」。宽 130：information」（尾 130）
// 放得下、「。」（尾 150）放不下——回溯遇规则 5（B 为 Close）连环拒绝「n|」」「」|。」
// 边界后回溯无果 → 回退分支循环回退：14→11→10（断点后变为 n，停止）。
// 单次回退会得到 11，使「」。」一起出现在行首；循环回退后第二段以「n」。」开头。
TEST_CASE("TC-W-125 连续闭符号循环回退", "[wrap]") {
	const auto scene = MakeScene(std::string("information」。"));
	scene.Wrap(Wrap::Word, 130.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 10);	// 第一段 informatio（10 字节），第二段 n」。
	REQUIRE(scene.text[10] == 'n');
	REQUIRE(CodePointAt(scene.text, 11) == 0x300D);	// 」
	REQUIRE(CodePointAt(scene.text, 14) == 0x3002);	// 。
}

// TC-W-126（独立复测第 3 轮追加）：闭符号退格后遇粘连 Infix 继续退的组合路径。
// 「information.。」宽 135：边缘是「。」（字节 12），回溯遇规则 5/7 连环拒绝后
// 回溯无果 → 回退分支循环回退：12（断点后「。」Close）→ 11（断点后「.」为 Infix
// 且前一字 n 为 Word，粘连）→ 10（断点后变为 n，停止）。第一段 informatio，
// 第二段「n.。」——Infix 不与其粘连的前字拆开。单次回退会停在 11（第二段「.。」），
// 本用例区分两种实现。
TEST_CASE("TC-W-126 闭符号后粘连 Infix 连环退格", "[wrap]") {
	const auto scene = MakeScene(std::string("information.。"));
	scene.Wrap(Wrap::Word, 135.0);
	REQUIRE(scene.Lines() >= 2);
	REQUIRE(scene.Start(1) == 10);	// 循环回退 12→11→10；单次回退为 11
	REQUIRE(scene.text[10] == 'n');
	REQUIRE(scene.text[11] == '.');
	REQUIRE(CodePointAt(scene.text, 12) == 0x3002);	// 。
}

// ---------------------------------------------------------------------------
// 业务代码场景（TC-W-201..203）：隐藏的真实 Scintilla 窗口
// ---------------------------------------------------------------------------

// 隐藏的真实 Scintilla 窗口：WS_POPUP + 永不 ShowWindow（无任务栏项、不激活、
// 不抢焦点），符合项目防扰约定；用 SendMessage 驱动，宽度影响由自校准吸收。
class HiddenEditor {
public:
	HiddenEditor(int width, int height) : hInst(::GetModuleHandleW(nullptr)) {
		REQUIRE(Scintilla_RegisterClasses(hInst) != 0);
		hwnd = ::CreateWindowExW(0, L"Scintilla", nullptr, WS_POPUP, 0, 0, width, height,
			nullptr, nullptr, hInst, nullptr);
		REQUIRE(hwnd != nullptr);
		Send(SCI_SETCODEPAGE, SC_CP_UTF8);
		// 设置默认字体并触发真实字体创建，随后应用到全部样式
		Send(SCI_STYLESETFONT, STYLE_DEFAULT, reinterpret_cast<LPARAM>("Microsoft YaHei UI"));
		Send(SCI_STYLESETSIZE, STYLE_DEFAULT, 11);
		Send(SCI_STYLECLEARALL, 0, 0);
		Send(SCI_SETWRAPMODE, SC_WRAP_WORD, 0);
		Send(SCI_SETWRAPSTARTINDENT, 0, 0);
		Send(SCI_SETWRAPVISUALFLAGS, SC_WRAPVISUALFLAG_NONE, 0);
		Send(SCI_SETMARGINWIDTHN, 0, 0);	// 折行宽度 = 客户区宽（自校准吸收剩余误差）
	}
	~HiddenEditor() {
		if (hwnd) {
			::DestroyWindow(hwnd);
		}
		Scintilla_ReleaseResources();
	}
	HiddenEditor(const HiddenEditor &) = delete;
	HiddenEditor &operator=(const HiddenEditor &) = delete;

	LRESULT Send(UINT msg, WPARAM wp = 0, LPARAM lp = 0) const {
		return ::SendMessageW(hwnd, msg, wp, lp);
	}
	void SetText(const std::string &s) const {
		Send(SCI_SETTEXT, 0, reinterpret_cast<LPARAM>(s.c_str()));
		// 隐藏窗口不进入 Paint/Idle 路径，Editor::wrapWidth 不会被计算（SCI_WRAPCOUNT 恒 1）；
		// 直接派发 WM_PAINT 同步触发 WrapLines（消息直投窗口过程：不显示、不激活、无任务栏项）
		Send(WM_PAINT, 0, 0);
	}

private:
	HINSTANCE hInst;
	HWND hwnd = nullptr;
};

// 收集某文档行全部子行起点（文档字节偏移）：逐字符推进 + SCI_HOMEDISPLAY
std::vector<Sci::Position> SubLineStarts(const HiddenEditor &ed, Sci::Line line) {
	const Sci::Position lineStart = ed.Send(SCI_POSITIONFROMLINE, static_cast<WPARAM>(line));
	const Sci::Position lineEnd = ed.Send(SCI_GETLINEENDPOSITION, static_cast<WPARAM>(line));
	std::vector<Sci::Position> starts;
	Sci::Position current = -1;
	for (Sci::Position p = lineStart; p <= lineEnd;) {
		ed.Send(SCI_GOTOPOS, static_cast<WPARAM>(p));
		ed.Send(SCI_HOMEDISPLAY, 0, 0);
		const Sci::Position home = ed.Send(SCI_GETCURRENTPOS, 0, 0);
		if (home != current) {
			starts.push_back(home);
			current = home;
		}
		const Sci::Position after = ed.Send(SCI_POSITIONAFTER, static_cast<WPARAM>(p));
		if (after <= p) {
			// 文档末尾处 POSITIONAFTER 不再前进，防止死循环
			break;
		}
		p = after;
	}
	return starts;
}

// 读取文档位置 pos 处的 UTF-8 码点（经 SCI_GETCHARAT 按字节读取）
unsigned int DocCodePointAt(const HiddenEditor &ed, Sci::Position pos) {
	const auto byteAt = [&ed, pos](Sci::Position offset) -> unsigned int {
		return static_cast<unsigned int>(ed.Send(SCI_GETCHARAT, static_cast<WPARAM>(pos + offset)) & 0xFF);
	};
	const unsigned int b0 = byteAt(0);
	const int len = Utf8CharLength(static_cast<unsigned char>(b0));
	unsigned int cp = b0;
	if ((len >= 2) && ((byteAt(1) & 0xC0) == 0x80)) {
		cp = ((b0 & 0x1F) << 6) | (byteAt(1) & 0x3F);
		if ((len >= 3) && ((byteAt(2) & 0xC0) == 0x80)) {
			cp = ((b0 & 0x0F) << 12) | ((byteAt(1) & 0x3F) << 6) | (byteAt(2) & 0x3F);
			if ((len >= 4) && ((byteAt(3) & 0xC0) == 0x80)) {
				cp = ((b0 & 0x07) << 18) | ((byteAt(1) & 0x3F) << 12)
					| ((byteAt(2) & 0x3F) << 6) | (byteAt(3) & 0x3F);
			}
		}
	}
	return cp;
}

// pos 前一个字符的起始位置
Sci::Position DocPrevCharPos(const HiddenEditor &ed, Sci::Position pos) {
	Sci::Position p = pos - 1;
	while (p > 0) {
		const unsigned int b = static_cast<unsigned int>(ed.Send(SCI_GETCHARAT, static_cast<WPARAM>(p)) & 0xFF);
		if ((b & 0xC0) != 0x80) {
			break;
		}
		--p;
	}
	return p;
}

// 自校准：200 个「中」的第一子行字数 N（每字 3 字节）
int CalibratedCharsPerLine(const HiddenEditor &ed) {
	ed.SetText(Repeat("\xE4\xB8\xAD", 200));
	const auto starts = SubLineStarts(ed, 0);
	REQUIRE(starts.size() >= 3);
	const int perLineBytes = static_cast<int>(starts[1] - starts[0]);
	REQUIRE((perLineBytes % 3) == 0);
	const int n = perLineBytes / 3;
	REQUIRE(n >= 4);
	return n;
}

TEST_CASE("TC-W-201 真实窗口：英文单词/数字串整体下移", "[wrap]") {
	HiddenEditor ed(800, 600);
	const int n = CalibratedCharsPerLine(ed);

	SECTION("英文单词") {
		ed.SetText(Repeat("中", n - 1) + "abcdefgh" + Repeat("中", 10));
		const auto starts = SubLineStarts(ed, 0);
		REQUIRE(starts.size() >= 2);
		REQUIRE(starts[1] == 3 * (n - 1));	// 断点在单词之前（整串下移）
	}
	SECTION("数字串") {
		ed.SetText(Repeat("中", n - 1) + "12345678" + Repeat("中", 10));
		const auto starts = SubLineStarts(ed, 0);
		REQUIRE(starts.size() >= 2);
		REQUIRE(starts[1] == 3 * (n - 1));	// 断点在数字串之前
	}
}

TEST_CASE("TC-W-202 真实窗口：禁则（子行首无闭符号、子行尾无开符号）", "[wrap]") {
	HiddenEditor ed(800, 600);
	const int n = CalibratedCharsPerLine(ed);
	// 构造样本：第一行让「，」恰好是放不下的边缘字符（全角标点与「中」同宽，n+1 字必溢出），
	// 旧行为会在边缘断开使「，」出现在下一行行首；另附常规中英混排行。
	const std::string lineFill = Repeat("中", n) + "，" + Repeat("中", 2 * n);
	const std::string lineMixed = "测试（中文）Word1234，数字5678。结尾！";
	const std::string text = lineFill + "\n" + lineMixed + "\n" + lineFill + "\n";
	ed.SetText(text);

	const Sci::Line lineCount = ed.Send(SCI_GETLINECOUNT);
	for (Sci::Line ln = 0; ln < lineCount; ++ln) {
		const Sci::Position lineStart = ed.Send(SCI_POSITIONFROMLINE, static_cast<WPARAM>(ln));
		const Sci::Position lineEnd = ed.Send(SCI_GETLINEENDPOSITION, static_cast<WPARAM>(ln));
		if (lineStart == lineEnd) {
			continue;	// 末尾换行后的空行
		}
		const auto starts = SubLineStarts(ed, ln);
		REQUIRE(!starts.empty());
		for (Sci::Position s : starts) {
			// 子行首字符非 Close
			REQUIRE(WrapClassOf(static_cast<int>(DocCodePointAt(ed, s))) != WrapCharClass::Close);
		}
		for (size_t i = 0; i < starts.size(); ++i) {
			const Sci::Position nextStart = (i + 1 < starts.size()) ? starts[i + 1] : lineEnd;
			REQUIRE(nextStart > starts[i]);
			const Sci::Position lastChar = DocPrevCharPos(ed, nextStart);
			REQUIRE(lastChar >= starts[i]);
			// 子行末字符非 Open
			REQUIRE(WrapClassOf(static_cast<int>(DocCodePointAt(ed, lastChar))) != WrapCharClass::Open);
		}
	}
}

TEST_CASE("TC-W-203 真实窗口：超长串在边缘断开", "[wrap]") {
	HiddenEditor ed(800, 600);
	const int n = CalibratedCharsPerLine(ed);
	// 「中×(n-1) + a×21」：剩余宽度能放进若干个 a，边缘落在串内部
	ed.SetText(Repeat("中", n - 1) + Repeat("a", 21) + Repeat("中", 10));
	const auto starts = SubLineStarts(ed, 0);
	REQUIRE(starts.size() >= 2);
	const Sci::Position tokenStart = 3 * (n - 1);
	REQUIRE(starts[1] > tokenStart);	// 断点在串内部（大于串首）
	REQUIRE(starts[1] <= tokenStart + 21);	// 不超过串尾
}
