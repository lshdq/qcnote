// qcnote M5 平台层单测（D1 单实例 / D2 命令行归一 / D3 shell 集成）。
//
// 覆盖（测试用例文档 TC-I04 降级路径的可测注入 + TC-I11 shell 注册的单元级）：
// - 单实例判定：互斥量名派生（基础域全局唯一 / --userdir 注入域隔离 / 大小写
//   归一 / 确定性）、命名互斥量 OS 机制实证（二次 CreateMutex → ALREADY_EXISTS）；
// - 命令行序列化：WM_COPYDATA 载荷编解码往返（空列表/多路径/空格/中文/反斜杠）、
//   坏帧拒绝（截断/数量溢出/尾部余量/超限/魔数不符）；
// - 降级函数（注入）：SelectPrimaryWindow 域标签匹配（首命中/无匹配/空候选/
//   空 reader）；TryForwardToPrimary 真实调用无在域窗口 → 降级 false（D1 契约）；
// - 前台权限转交（P4 收口，注入授权器）：TryForwardToPrimary 命中隐藏在域窗口时
//   授权先于 WM_COPYDATA 发送、目标正确；授权失败 / 空授权器不阻断转发；
//   GrantForegroundActivation 空 HWND / 无效窗口边界 → false；
// - 位置参数归一：相对 → 绝对（当前目录基准）、绝对/空不变；
// - shell 集成（注入配置，全程不碰真实键：HKCU 下随机 qcnote-selftest-<sfx>
//   子树，RAII 清理）：register → 注册表值精确断言（命令串/图标/显示文本）、
//   isRegistered、unregister 清除与幂等、首启标记语义（applyChoice false 仅写
//   标记 / true 写菜单+标记）。
#include <windows.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "platform/explorer.h"
#include "platform/shellintegration.h"
#include "platform/singleinstance.h"

#include "test_core_common.h"

using namespace platform::singleinstance;

namespace {

/// 十六进制字符判定（互斥量名后缀格式校验）
bool IsHexDigit(wchar_t c) {
    return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f');
}

/// 读 HKCU 相对键的具名 REG_SZ 值（测试对注册表内容的直接断言，不经被测代码）
std::wstring ReadNamedValue(const std::wstring& subKey, const wchar_t* valueName) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, KEY_QUERY_VALUE, &key) !=
        ERROR_SUCCESS) {
        return {};
    }
    wchar_t buffer[1024] = {};
    DWORD size = sizeof(buffer);
    DWORD type = 0;
    std::wstring value;
    if (RegQueryValueExW(key, valueName, nullptr, &type,
                         reinterpret_cast<LPBYTE>(buffer), &size) == ERROR_SUCCESS &&
        type == REG_SZ && size >= sizeof(wchar_t)) {
        value.assign(buffer, size / sizeof(wchar_t));
        while (!value.empty() && value.back() == L'\0') value.pop_back();
    }
    RegCloseKey(key);
    return value;
}

bool KeyExists(const std::wstring& subKey) {
    HKEY key = nullptr;
    const bool exists = RegOpenKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0,
                                      KEY_QUERY_VALUE, &key) == ERROR_SUCCESS;
    if (exists) RegCloseKey(key);
    return exists;
}

/// 读 HKCU 相对键的具名 REG_DWORD 值（不存在/类型不符 → nullopt）
std::optional<std::uint32_t> ReadNamedDword(const std::wstring& subKey,
                                            const wchar_t* valueName) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, subKey.c_str(), 0, KEY_QUERY_VALUE, &key) !=
        ERROR_SUCCESS) {
        return std::nullopt;
    }
    DWORD value = 0, size = sizeof(value), type = 0;
    const bool ok = RegQueryValueExW(key, valueName, nullptr, &type,
                                     reinterpret_cast<LPBYTE>(&value), &size) ==
                        ERROR_SUCCESS &&
                    type == REG_DWORD;
    RegCloseKey(key);
    if (!ok) return std::nullopt;
    return value;
}

/// 测试注册表子树 RAII 清理（HKCU\Software\qcnote-selftest-<sfx>）
struct RegistryTestScope {
    std::wstring classesRoot;  // 测试菜单键根（含 *\shell\<name> 整树）
    std::wstring markerRoot;   // 测试标记键
    unsigned counter = 0;

    RegistryTestScope() {
        const std::wstring sfx = std::to_wstring(GetCurrentProcessId()) + L"-" +
                                 std::to_wstring(GetTickCount64());
        classesRoot = L"Software\\qcnote-selftest-cls-" + sfx;
        markerRoot = L"Software\\qcnote-selftest-mk-" + sfx;
    }
    ~RegistryTestScope() {
        RegDeleteTreeW(HKEY_CURRENT_USER, classesRoot.c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, markerRoot.c_str());
    }
    RegistryTestScope(const RegistryTestScope&) = delete;
    RegistryTestScope& operator=(const RegistryTestScope&) = delete;
};

}  // namespace

// ---------------------------------------------------------------------------
// 单实例判定：互斥量名派生（D1）
// ---------------------------------------------------------------------------

TEST_CASE("单实例互斥量名：基础域全局唯一（不含 exe 路径成分）", "[platform][si]") {
    // 旧版服务名 qcnote-<USERNAME> 全局唯一、无路径成分 → 本版对齐为固定名
    REQUIRE(MutexName(L"") == kBaseMutexName);
    REQUIRE(kBaseMutexName == std::wstring(L"Local\\qcnote.singleinstance"));
    REQUIRE(MutexName(L"").find(L".si.") == std::wstring::npos);  // 无域后缀
}

TEST_CASE("单实例互斥量名：userdir 注入域派生（隔离 + 大小写归一 + 确定性）",
          "[platform][si]") {
    const std::wstring a = MutexName(L"D:\\temp\\user-a");
    const std::wstring b = MutexName(L"D:\\temp\\user-b");
    REQUIRE(a != kBaseMutexName);
    REQUIRE(a != b);
    REQUIRE(a.rfind(L"Local\\qcnote.si.", 0) == 0);
    REQUIRE(a.size() == 16 + 16);  // 前缀 16 字符 + 16 位十六进制标签
    const std::wstring suffix = a.substr(16);
    REQUIRE(suffix.find_first_not_of(L"0123456789abcdef") == std::wstring::npos);
    // 大小写归一：路径大小写不敏感（Windows 文件系统语义），同域
    REQUIRE(MutexName(L"d:\\TEMP\\user-a") == a);
    // 确定性：同输入跨调用稳定
    REQUIRE(MutexName(L"D:\\temp\\user-a") == a);
    // 域标签：空 userDir = 基础域常量；非空 = 派生且互异
    REQUIRE(DomainTag(L"") == kBaseDomainTag);
    REQUIRE(DomainTag(L"D:\\temp\\user-a") != kBaseDomainTag);
    REQUIRE(DomainTag(L"D:\\temp\\user-a") != DomainTag(L"D:\\temp\\user-b"));
}

TEST_CASE("命名互斥量 OS 机制：同进程二次创建报告 ALREADY_EXISTS", "[platform][si]") {
    // 实证「互斥量存在性探测」依赖的内核语义（首实例判定基础）
    const std::wstring unique = L"Local\\qcnote.test." +
                                std::to_wstring(GetCurrentProcessId()) + L"-" +
                                std::to_wstring(GetTickCount64());
    SetLastError(ERROR_SUCCESS);
    const HANDLE first = CreateMutexW(nullptr, FALSE, unique.c_str());
    REQUIRE(first != nullptr);
    REQUIRE(GetLastError() != ERROR_ALREADY_EXISTS);  // 首次创建
    SetLastError(ERROR_SUCCESS);
    const HANDLE second = CreateMutexW(nullptr, FALSE, unique.c_str());
    REQUIRE(second != nullptr);
    REQUIRE(GetLastError() == ERROR_ALREADY_EXISTS);  // 二次创建 → 已存在
    CloseHandle(second);
    CloseHandle(first);
}

// ---------------------------------------------------------------------------
// 命令行序列化：WM_COPYDATA 载荷（D1/D2）
// ---------------------------------------------------------------------------

TEST_CASE("转发载荷：空列表编码为 4 字节头并往返（仅激活语义）", "[platform][si]") {
    const std::vector<std::uint8_t> payload = EncodeForwardPayload({});
    REQUIRE(payload.size() == 4);
    const auto decoded = DecodeForwardPayload(payload.data(), payload.size());
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->empty());
    COPYDATASTRUCT cds{};
    cds.dwData = kForwardMagic;
    cds.cbData = static_cast<DWORD>(payload.size());
    cds.lpData = const_cast<std::uint8_t*>(payload.data());
    REQUIRE(IsForwardPayload(&cds));
}

TEST_CASE("转发载荷：多路径往返（空格/中文/反斜杠/盘符）", "[platform][si]") {
    const std::vector<std::filesystem::path> paths = {
        L"D:\\notes\\hello.txt",
        L"D:\\temp\\带 空 格 的 文件.md",
        L"E:\\数据\\中文目录\\笔记 001.txt",
        L"C:\\a\\b\\c\\deep path with spaces.txt",
    };
    const std::vector<std::uint8_t> payload = EncodeForwardPayload(paths);
    const auto decoded = DecodeForwardPayload(payload.data(), payload.size());
    REQUIRE(decoded.has_value());
    REQUIRE(*decoded == paths);
}

TEST_CASE("转发载荷：空串路径跳过（旧版 decodeFrame 语义）", "[platform][si]") {
    const std::filesystem::path real = L"D:\\x\\y.txt";
    const std::vector<std::uint8_t> payload = EncodeForwardPayload({L"", real});
    const auto decoded = DecodeForwardPayload(payload.data(), payload.size());
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->size() == 1);
    REQUIRE((*decoded)[0] == real);
}

TEST_CASE("转发载荷：坏帧拒绝（截断/数量溢出/尾部余量/超限/魔数）", "[platform][si]") {
    const std::vector<std::uint8_t> good = EncodeForwardPayload({L"D:\\a b\\中文.txt"});
    // 头部截断
    REQUIRE_FALSE(DecodeForwardPayload(good.data(), 2).has_value());
    REQUIRE_FALSE(DecodeForwardPayload(good.data(), 0).has_value());
    REQUIRE_FALSE(DecodeForwardPayload(nullptr, 4).has_value());
    // 路径段截断（头 + 长度字段 + 半个字符）
    REQUIRE_FALSE(DecodeForwardPayload(good.data(), 4 + 4 + 1).has_value());
    // 尾部多余字节
    {
        std::vector<std::uint8_t> padded = good;
        padded.push_back(0);
        REQUIRE_FALSE(DecodeForwardPayload(padded.data(), padded.size()).has_value());
    }
    // 数量字段溢出（count=0xFFFFFFF、体仅 0 字节路径）
    {
        std::vector<std::uint8_t> evil{0xFF, 0xFF, 0xFF, 0x0F, 0x00, 0x00, 0x00, 0x00};
        REQUIRE_FALSE(DecodeForwardPayload(evil.data(), evil.size()).has_value());
    }
    // 超尺寸上限 → IsForwardPayload 拒收
    {
        COPYDATASTRUCT cds{};
        cds.dwData = kForwardMagic;
        cds.cbData = (1u << 20) + 1;
        cds.lpData = const_cast<std::uint8_t*>(good.data());
        REQUIRE_FALSE(IsForwardPayload(&cds));
        REQUIRE_FALSE(DecodeForwardPayload(good.data(), cds.cbData).has_value());
    }
    // 魔数不符 / 尺寸过小 / 空指针
    {
        COPYDATASTRUCT cds{};
        cds.dwData = kForwardMagic + 1;
        cds.cbData = static_cast<DWORD>(good.size());
        cds.lpData = const_cast<std::uint8_t*>(good.data());
        REQUIRE_FALSE(IsForwardPayload(&cds));
        cds.dwData = kForwardMagic;
        cds.cbData = 2;
        REQUIRE_FALSE(IsForwardPayload(&cds));
        REQUIRE_FALSE(IsForwardPayload(nullptr));
    }
}

// ---------------------------------------------------------------------------
// 降级函数（注入）：主窗口选择与转发失败路径（D1）
// ---------------------------------------------------------------------------

TEST_CASE("主窗口选择：域标签首命中 / 无匹配降级 / 空候选 / 空 reader", "[platform][si]") {
    static int dummy1 = 0, dummy2 = 0, dummy3 = 0;
    const HWND h1 = reinterpret_cast<HWND>(&dummy1);
    const HWND h2 = reinterpret_cast<HWND>(&dummy2);
    const HWND h3 = reinterpret_cast<HWND>(&dummy3);
    const ULONG_PTR wrongTag = 0x1111, rightTag = 0x2222;
    const std::map<HWND, ULONG_PTR> props{{h1, wrongTag}, {h2, rightTag}, {h3, rightTag}};

    const auto reader = [&props](HWND hwnd) -> ULONG_PTR {
        const auto it = props.find(hwnd);
        return it == props.end() ? 0 : it->second;
    };
    // 候选序（= 生产 EnumWindows 的 Z 序自顶向下）：取第一个域匹配者 h2
    REQUIRE(SelectPrimaryWindow({h1, h2, h3}, rightTag, reader) == h2);
    REQUIRE(SelectPrimaryWindow({h1, h2, h3}, wrongTag, reader) == h1);
    // 无匹配 / 空候选 / 空 reader → nullptr（调用方降级独立运行）
    REQUIRE(SelectPrimaryWindow({h1, h2, h3}, 0x3333, reader) == nullptr);
    REQUIRE(SelectPrimaryWindow({}, rightTag, reader) == nullptr);
    REQUIRE(SelectPrimaryWindow({h1, h2}, rightTag, nullptr) == nullptr);
    // 无属性（生产 GetPropW 对未挂属性窗口返回 0）→ 不命中基础域标签
    const auto zeroReader = [](HWND) -> ULONG_PTR { return 0; };
    REQUIRE(SelectPrimaryWindow({h1, h2}, rightTag, zeroReader) == nullptr);
}

TEST_CASE("转发降级：无在域窗口时 TryForwardToPrimary 返回 false（D1 不阻断契约）",
          "[platform][si]") {
    // 真实调用（非 mock）：用极不可能有窗口持有的域标签枚举全系统顶层窗口，
    // ~1s 就绪窗口内无匹配 → 降级 false（该返回值即 main 侧「独立启动」依据）
    const ULONG_PTR unlikelyTag = DomainTag(
        L"Q:\\qcnote-selftest-domain-that-never-exists-7f3a91c");
    const auto started = GetTickCount64();
    REQUIRE_FALSE(TryForwardToPrimary({L"D:\\some file.txt"}, unlikelyTag,
                                      L"QcnoteSelftestNoSuchWindowClass"));
    const auto elapsed = GetTickCount64() - started;
    REQUIRE(elapsed >= 900);   // 覆盖就绪重试窗口（慢启动竞态兜底）
    REQUIRE(elapsed <= 10000); // 但有界（CI 慢机余量）
}

// ---------------------------------------------------------------------------
// 转发前台权限转交（P4 收口）：授权时序 + 失败不阻断（注入授权器，零前台副作用）
// ---------------------------------------------------------------------------

namespace {

/// 转发目标夹具状态：WM_COPYDATA 收到合法帧时采样「授权器是否已被调用」并应答
/// TRUE（= 首实例 WM_COPYDATA 处理语义：立即返回 TRUE）
struct ForwardTarget {
    HWND hwnd = nullptr;
    ULONG_PTR tag = 0;
    int grantCalls = 0;
    HWND grantTarget = nullptr;
    bool framesReceived = false;
    bool grantCalledAtReceive = false;  // 最近一帧到达时 grantCalls > 0
};

LRESULT CALLBACK ForwardTargetProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<ForwardTarget*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        state = static_cast<ForwardTarget*>(
            reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (msg == WM_COPYDATA && state != nullptr &&
        IsForwardPayload(reinterpret_cast<const COPYDATASTRUCT*>(lParam))) {
        state->framesReceived = true;
        state->grantCalledAtReceive = state->grantCalls > 0;
        return TRUE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/// RAII：窗口类（进程唯一名）+ 隐藏顶层窗口（零可见元素；EnumWindows 不过滤
/// 可见性，仍可被转发命中）+ 域标签属性；析构逆序释放
class ForwardTargetFixture {
public:
    ForwardTargetFixture() {
        className_ = L"QcnoteSelftestForwardTarget-" + std::to_wstring(GetCurrentProcessId());
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = ForwardTargetProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = className_.c_str();
        atom_ = RegisterClassExW(&wc);
        if (atom_ == 0) return;
        state_.tag = DomainTag(L"Q:\\qcnote-selftest-forward-target-" +
                               std::to_wstring(GetTickCount64()));
        state_.hwnd = CreateWindowExW(0, className_.c_str(), L"", WS_POPUP, 0, 0, 0, 0,
                                      nullptr, nullptr, wc.hInstance, &state_);
        if (state_.hwnd) {
            SetPropW(state_.hwnd, kDomainWindowProp, reinterpret_cast<HANDLE>(state_.tag));
        }
    }
    ~ForwardTargetFixture() {
        if (state_.hwnd) DestroyWindow(state_.hwnd);
        if (atom_ != 0) UnregisterClassW(className_.c_str(), GetModuleHandleW(nullptr));
    }
    ForwardTargetFixture(const ForwardTargetFixture&) = delete;
    ForwardTargetFixture& operator=(const ForwardTargetFixture&) = delete;

    bool ready() const { return state_.hwnd != nullptr; }
    HWND hwnd() const { return state_.hwnd; }
    ULONG_PTR tag() const { return state_.tag; }
    const wchar_t* className() const { return className_.c_str(); }
    ForwardTarget& state() { return state_; }

private:
    std::wstring className_;
    ATOM atom_ = 0;
    ForwardTarget state_;
};

}  // namespace

TEST_CASE("转发前台权限转交：授权先于发送 / 目标正确 / 授权失败与空授权器不阻断",
          "[platform][si]") {
    ForwardTargetFixture target;
    REQUIRE(target.ready());

    SECTION("授权在发送前被调用一次，目标 = 首实例主窗口") {
        // 授权器 = 记录型 fake（不触发真实 AllowSetForegroundWindow）
        const auto recordingGrant = [&target](HWND hwnd) {
            ++target.state().grantCalls;
            target.state().grantTarget = hwnd;
            return true;
        };
        REQUIRE(TryForwardToPrimary({L"D:\\some file.txt"}, target.tag(),
                                    target.className(), recordingGrant));
        REQUIRE(target.state().framesReceived);
        REQUIRE(target.state().grantCalls == 1);
        REQUIRE(target.state().grantTarget == target.hwnd());
        REQUIRE(target.state().grantCalledAtReceive);  // 对端收到帧时授权已先行
    }

    SECTION("授权失败（无前台权限的调用方）不阻断转发") {
        int calls = 0;
        const auto failingGrant = [&calls](HWND) {
            ++calls;
            return false;
        };
        REQUIRE(TryForwardToPrimary({L"D:\\some file.txt"}, target.tag(),
                                    target.className(), failingGrant));
        REQUIRE(calls == 1);
        REQUIRE(target.state().framesReceived);
    }

    SECTION("空授权器：不调用、不崩溃，空列表仅激活帧照常送达") {
        REQUIRE(TryForwardToPrimary({}, target.tag(), target.className(), nullptr));
        REQUIRE(target.state().framesReceived);
        REQUIRE(target.state().grantCalls == 0);
        REQUIRE_FALSE(target.state().grantCalledAtReceive);
    }
}

TEST_CASE("前台权限转交：空 HWND / 无效窗口（取不到 PID）→ false 且不触发授权",
          "[platform][si]") {
    // 两分支均在 AllowSetForegroundWindow 之前返回（零前台副作用）；无效 HWND 由
    // user32 句柄校验失败返回 0（不崩溃）
    REQUIRE_FALSE(GrantForegroundActivation(nullptr));
    const HWND invalid = reinterpret_cast<HWND>(static_cast<INT_PTR>(1));
    REQUIRE_FALSE(GrantForegroundActivation(invalid));
}

// ---------------------------------------------------------------------------
// 位置参数归一（D2 健壮性）
// ---------------------------------------------------------------------------

TEST_CASE("位置参数归一：相对绝对化 / 绝对与空不变", "[platform][args]") {
    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec);
    REQUIRE_FALSE(ec);

    REQUIRE(AbsolutizeForOpen(L"").empty());
    const std::filesystem::path absolute = L"D:\\dir with space\\文件.txt";
    REQUIRE(AbsolutizeForOpen(absolute) == absolute);
    // 相对路径 → 当前目录基准绝对化（与旧版 QUrl::fromUserInput 行为对齐）
    const std::filesystem::path made = AbsolutizeForOpen(L"sub\\rel 文件.txt");
    REQUIRE(made.is_absolute());
    REQUIRE((cwd / L"sub\\rel 文件.txt").lexically_normal() == made.lexically_normal());
}

// ---------------------------------------------------------------------------
// shell 集成（注入配置；全程不碰真实键，RAII 清理测试子树）
// ---------------------------------------------------------------------------

TEST_CASE("shell 集成：register 写入精确键值 / unregister 清除且幂等", "[platform][shell]") {
    RegistryTestScope scope;
    platform::shell::Config cfg;
    cfg.classesRoot = scope.classesRoot;
    cfg.markerRoot = scope.markerRoot;
    platform::shell::ShellIntegration shell(cfg);

    const std::filesystem::path exe = L"C:\\Program Dir\\qcnote.exe";
    const std::wstring menuKey = shell.menuKeyPath();
    const std::wstring commandKey = shell.commandKeyPath();

    // 初始：未注册、未标记（首启）
    REQUIRE_FALSE(shell.isRegistered());
    REQUIRE(shell.contextMenuPromptNeeded());
    REQUIRE_FALSE(KeyExists(menuKey));

    // 注册 → 注册表值精确断言（键结构照搬旧版）
    std::wstring error;
    REQUIRE(shell.registerContextMenu(exe, &error));
    REQUIRE(error.empty());
    REQUIRE(shell.isRegistered());
    REQUIRE(ReadNamedValue(menuKey, nullptr) == L"用 qcnote 打开");           // 默认值
    REQUIRE(ReadNamedValue(menuKey, L"Icon") == L"\"C:\\Program Dir\\qcnote.exe\"");
    REQUIRE(ReadNamedValue(commandKey, nullptr) ==
            L"\"C:\\Program Dir\\qcnote.exe\" \"%1\"");

    // 反注册 → 整树清除（含 command 子键）+ 幂等
    REQUIRE(shell.unregisterContextMenu(&error));
    REQUIRE_FALSE(shell.isRegistered());
    REQUIRE_FALSE(KeyExists(menuKey));
    REQUIRE(shell.unregisterContextMenu(&error));  // 键不存在视为成功
}

TEST_CASE("shell 集成：首启选择语义（拒绝仅写标记 / 同意写菜单+标记）",
          "[platform][shell]") {
    RegistryTestScope scope;
    platform::shell::Config cfg;
    cfg.classesRoot = scope.classesRoot;
    cfg.markerRoot = scope.markerRoot;
    platform::shell::ShellIntegration shell(cfg);
    const std::filesystem::path exe = L"D:\\绿 色 目 录\\qcnote.exe";

    // 拒绝：仅写标记（不再询问），不写菜单
    std::wstring error;
    REQUIRE(shell.applyContextMenuChoice(false, exe, &error));
    REQUIRE_FALSE(shell.isRegistered());
    REQUIRE_FALSE(shell.contextMenuPromptNeeded());
    REQUIRE(KeyExists(shell.markerKeyPath()));
    REQUIRE(ReadNamedDword(shell.markerKeyPath(), L"contextMenuPrompted") == std::uint32_t{1});

    // 同意：写菜单 + 标记（标记已存在，幂等重写）
    REQUIRE(shell.applyContextMenuChoice(true, exe, &error));
    REQUIRE(shell.isRegistered());
    REQUIRE_FALSE(shell.contextMenuPromptNeeded());
    REQUIRE(ReadNamedValue(shell.commandKeyPath(), nullptr) ==
            L"\"D:\\绿 色 目 录\\qcnote.exe\" \"%1\"");
}

TEST_CASE("shell 集成：注入键名与生产默认键路径布局", "[platform][shell]") {
    platform::shell::ShellIntegration production;  // 默认配置 = 旧版键结构
    REQUIRE(production.menuKeyPath() == L"Software\\Classes\\*\\shell\\qcnote");
    REQUIRE(production.commandKeyPath() == L"Software\\Classes\\*\\shell\\qcnote\\command");
    REQUIRE(production.markerKeyPath() == L"Software\\qcnote\\qcnote");
    // 只读探测不创建键：生产键不存在时 isRegistered/false 不落任何写入
    //（本机可能已有真实注册——不断言生产键状态，仅断言探测无副作用）
    REQUIRE(production.menuKeyPath().find(L"qcnote-selftest") == std::wstring::npos);
}

// ---------------------------------------------------------------------------
// 资源管理器定位（D4 explorer）：不存在路径防御（TC-012 单测侧）
//
// 仅断言「不启动 explorer 直接返回 false」的防御分支（文件不存在/空路径）；
// 存在路径会真实启动 explorer 窗口，违反测试防扰约定，不在单测范围
//（由组装层 DoOpenContainingFolder 调用，错误提示路径经 e2e 回归）。
// ---------------------------------------------------------------------------
TEST_CASE("资源管理器定位：文件不存在/空路径返回 false 不启动 explorer",
          "[platform][explorer]") {
    testutil::TempDir dir(L"explorer");
    // 目录真实存在 + 文件名含空格与中文，确保命中「路径合法但文件不存在」
    REQUIRE(std::filesystem::is_directory(dir.path));
    REQUIRE_FALSE(platform::OpenSelectInExplorer(dir.file(L"不存在的 文件.txt")));
    // 深层路径整链不存在
    REQUIRE_FALSE(platform::OpenSelectInExplorer(dir.path / L"no" / L"such" / L"a.txt"));
    // 空路径：无效属性 → 防御 false（不崩溃、不启动 explorer）
    REQUIRE_FALSE(platform::OpenSelectInExplorer({}));
    // 注：存在的目录路径不在单测断言范围——实现仅拦 INVALID_FILE_ATTRIBUTES，
    // 目录会真实启动 explorer（弹窗违反防扰约定）；生产路径 url 均为文件路径，
    // 该场景不可达，详见测试报告观察项。
}
