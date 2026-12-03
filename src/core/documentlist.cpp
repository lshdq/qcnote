#include "core/documentlist.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <new>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "core/encoding.h"

namespace core {
namespace {

using Json = nlohmann::json;
constexpr char kFormat[] = "qcnote-document-list";
constexpr int kVersion = 1;
constexpr std::size_t kMaxPathUnits = 32767;

bool equalsIgnoreCase(std::wstring_view first, std::wstring_view second) {
    return CompareStringOrdinal(first.data(), static_cast<int>(first.size()),
                                second.data(), static_cast<int>(second.size()), TRUE) == CSTR_EQUAL;
}

bool isUnc(std::wstring_view path) {
    return path.starts_with(L"\\\\");
}

bool isDosDevice(std::wstring_view component) {
    auto base = component.substr(0, component.find(L'.'));
    while (!base.empty() && base.back() == L' ')
        base.remove_suffix(1);
    for (const auto name : {L"CON", L"NUL", L"PRN", L"AUX", L"CONIN$", L"CONOUT$"}) {
        if (equalsIgnoreCase(base, name))
            return true;
    }
    return base.size() == 4
        && (equalsIgnoreCase(base.substr(0, 3), L"COM")
            || equalsIgnoreCase(base.substr(0, 3), L"LPT"))
        && std::wstring_view(L"123456789¹²³").find(base.back()) != std::wstring_view::npos;
}

bool isName(std::wstring_view component) {
    return !component.empty() && component.size() <= 255
        && component.back() != L' ' && component.back() != L'.'
        && !std::any_of(component.begin(), component.end(), [](wchar_t ch) {
               return ch < 32 || std::wstring_view(L"<>:\"|?*").find(ch) != std::wstring_view::npos;
           });
}

struct Handle {
    explicit Handle(HANDLE handle) : value(handle) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    HANDLE value;
};

StorageError error(StorageErrorKind kind, std::wstring message) {
    return {kind, std::move(message)};
}

std::wstring systemError(std::wstring message, DWORD code) {
    return std::move(message) + L"（Windows 错误码 " + std::to_wstring(code) + L"）";
}

std::optional<std::filesystem::path> listFilePath(const std::filesystem::path& path) {
    auto normalized = normalizeDocumentListPath(path);
    if (!normalized || !equalsIgnoreCase(normalized->extension().native(), kDocumentListExtension))
        return std::nullopt;
    return normalized;
}

std::expected<std::string, StorageError> readListBytes(const std::filesystem::path& source) {
    const Handle file(CreateFileW(source.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file.value == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        return std::unexpected(error(StorageErrorKind::OpenFailed,
                                    systemError(L"无法打开文档列表", code)));
    }
    if (GetFileType(file.value) != FILE_TYPE_DISK)
        return std::unexpected(error(StorageErrorKind::OpenFailed, L"文档列表不是普通磁盘文件。"));
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.value, &size)) {
        const DWORD code = GetLastError();
        return std::unexpected(error(StorageErrorKind::OpenFailed,
                                    systemError(L"无法获取文档列表大小", code)));
    }
    if (size.QuadPart < 0 || size.QuadPart > static_cast<LONGLONG>(kDocumentListMaxBytes))
        return std::unexpected(error(StorageErrorKind::OpenFailed, L"文档列表超过 1 MiB。"));

    // 多读 1 字节：不把发生变化的文件截断当成一份完整清单。
    std::string bytes(static_cast<std::size_t>(size.QuadPart) + 1, '\0');
    DWORD count{};
    if (!ReadFile(file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)) {
        const DWORD code = GetLastError();
        return std::unexpected(error(StorageErrorKind::OpenFailed,
                                    systemError(L"无法读取文档列表", code)));
    }
    if (count != size.QuadPart)
        return std::unexpected(error(StorageErrorKind::OpenFailed, L"文档列表大小在读取时发生变化。"));
    bytes.resize(count);
    return bytes;
}

// 用句柄删除本次 CREATE_NEW 的对象；不关闭后按路径重开或删除，以免误碰并发创建物。
struct TempListFile {
    explicit TempListFile(HANDLE handle) : file(handle) {}
    ~TempListFile() { if (!finished && file.value != INVALID_HANDLE_VALUE) discard(); }
    bool setPendingDeletion(bool remove) {
        FILE_DISPOSITION_INFO disposition{static_cast<BOOLEAN>(remove)};
        if (!SetFileInformationByHandle(file.value, FileDispositionInfo,
                                        &disposition, sizeof(disposition)))
            return false;
        pendingDeletion = remove;
        return true;
    }
    bool discard() { return pendingDeletion || setPendingDeletion(true); }
    Handle file;
    bool pendingDeletion = false;
    bool finished = false;
};

std::expected<void, StorageError> publishList(const std::filesystem::path& destination,
                                             const std::string& bytes, std::stop_token stop) {
    const auto cancelled = [] { return error(StorageErrorKind::WriteFailed, L"已取消保存文档列表。"); };
    if (stop.stop_requested())
        return std::unexpected(cancelled());
    if (GetFileAttributesW(destination.c_str()) != INVALID_FILE_ATTRIBUTES)
        return std::unexpected(error(StorageErrorKind::AlreadyExists, L"列表文件已存在，请另选文件名。"));

    // 使用同一目录、同一句柄的重命名（不覆盖、不复制回退）。
    const auto& name = destination.native();
    const auto nameBytes = name.size() * sizeof(wchar_t);
    const auto infoBytes = sizeof(FILE_RENAME_INFO) + nameBytes;
    auto buffer = std::make_unique<std::byte[]>(infoBytes);
    auto* rename = new (buffer.get()) FILE_RENAME_INFO{};
    rename->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(buffer.get() + offsetof(FILE_RENAME_INFO, FileName), name.data(), nameBytes);

    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || StringFromGUID2(guid, id, 40) == 0)
        return std::unexpected(error(StorageErrorKind::WriteFailed, L"无法生成列表临时文件名。"));
    const auto temporary = destination.parent_path() / (std::wstring(L".qcnote-list-") + id + L".tmp");
    TempListFile temp(CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr));
    if (temp.file.value == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        return std::unexpected(error(StorageErrorKind::WriteFailed,
                                    systemError(L"无法独占创建列表临时文件", code)));
    }
    const auto fail = [&](StorageError failure) -> std::expected<void, StorageError> {
        if (!temp.discard())
            failure.message += L"\n无法清理本次临时文件：" + temporary.native();
        return std::unexpected(std::move(failure));
    };
    // 正常写入期间设为关闭即删除；即使进程在等待写/刷新时退出，系统关闭
    // 独占句柄也能清理。提交前才清掉标记，失败则重新按句柄删除。
    if (!temp.setPendingDeletion(true)) {
        const DWORD code = GetLastError();
        return fail(error(StorageErrorKind::WriteFailed, systemError(L"无法保护列表临时文件", code)));
    }

    DWORD count{};
    if (!WriteFile(temp.file.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)) {
        const DWORD code = GetLastError();
        return fail(error(StorageErrorKind::WriteFailed, systemError(L"无法写入列表临时文件", code)));
    }
    if (count != bytes.size())
        return fail(error(StorageErrorKind::WriteFailed, L"列表临时文件未完全写入。"));
    if (!FlushFileBuffers(temp.file.value)) {
        const DWORD code = GetLastError();
        return fail(error(StorageErrorKind::WriteFailed, systemError(L"无法刷新列表临时文件", code)));
    }
    // 此处为取消截止点。进入不可撤销的 Win32 重命名后，取消不能回滚目标。
    if (stop.stop_requested())
        return fail(cancelled());
    if (!temp.setPendingDeletion(false)) {
        const DWORD code = GetLastError();
        return fail(error(StorageErrorKind::WriteFailed, systemError(L"无法准备列表提交", code)));
    }
    if (stop.stop_requested())
        return fail(cancelled());
    if (!SetFileInformationByHandle(temp.file.value, FileRenameInfo, rename,
                                    static_cast<DWORD>(infoBytes))) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS
            || GetFileAttributesW(destination.c_str()) != INVALID_FILE_ATTRIBUTES)
            return fail(error(StorageErrorKind::AlreadyExists, L"列表文件已存在，请另选文件名。"));
        return fail(error(StorageErrorKind::WriteFailed,
                          systemError(L"无法提交新列表文件", code)));
    }
    temp.finished = true;
    return {};
}

} // namespace

std::optional<std::filesystem::path> normalizeDocumentListPath(const std::filesystem::path& input,
                                                               bool allowRelative) {
    auto path = std::filesystem::path(input).make_preferred();
    if (path.empty() || path.native().size() > kMaxPathUnits
        || path.native().find(L'\0') != std::wstring::npos)
        return std::nullopt;
    if (allowRelative && !path.is_absolute()) {
        std::error_code ec;
        path = std::filesystem::absolute(path, ec).make_preferred();
        if (ec || path.native().size() > kMaxPathUnits)
            return std::nullopt;
    }

    const auto text = std::wstring_view(path.native());
    std::wstring root;
    std::size_t offset{};
    if (isUnc(text)) {
        const auto serverEnd = text.find(L'\\', 2);
        if (serverEnd == std::wstring_view::npos)
            return std::nullopt;
        const auto shareEnd = text.find(L'\\', serverEnd + 1);
        if (shareEnd == std::wstring_view::npos)
            return std::nullopt;
        const auto server = text.substr(2, serverEnd - 2);
        const auto share = text.substr(serverEnd + 1, shareEnd - serverEnd - 1);
        // “?”、“.” 等名称空间前缀不满足普通服务器名；拒绝重定向设备共享。
        if (!isName(server) || !isName(share) || equalsIgnoreCase(share, L"PIPE")
            || equalsIgnoreCase(share, L"MAILSLOT") || equalsIgnoreCase(share, L"IPC$"))
            return std::nullopt;
        offset = shareEnd + 1;
    } else {
        const auto letter = [](wchar_t ch) { return (ch >= L'A' && ch <= L'Z')
                                                   || (ch >= L'a' && ch <= L'z'); };
        if (text.size() < 3 || !letter(text[0]) || text[1] != L':' || text[2] != L'\\')
            return std::nullopt;
        offset = 3;
    }
    root = text.substr(0, offset);

    std::vector<std::wstring_view> components;
    while (offset < text.size()) {
        const auto separator = text.find(L'\\', offset);
        const auto part = text.substr(offset, separator == std::wstring_view::npos
                                                   ? separator : separator - offset);
        const bool last = separator == std::wstring_view::npos;
        if (part == L"..") {
            if (last || components.empty())
                return std::nullopt;
            components.pop_back(); // 不允许退到 drive / UNC share 之上
        } else if (part == L"." || part.empty()) {
            if (last)
                return std::nullopt;
        } else {
            if (!isName(part) || isDosDevice(part))
                return std::nullopt;
            components.push_back(part);
        }
        if (last)
            break;
        offset = separator + 1;
    }
    if (text.back() == L'\\' || components.empty())
        return std::nullopt;
    for (const auto part : components) {
        root.append(part);
        root.push_back(L'\\');
    }
    root.pop_back();
    return std::filesystem::path(std::move(root));
}

std::filesystem::path documentListIoPath(const std::filesystem::path& normalized) {
    const auto& name = normalized.native();
    return isUnc(name) ? std::filesystem::path(L"\\\\?\\UNC\\" + name.substr(2))
                       : std::filesystem::path(L"\\\\?\\" + name);
}

bool DocumentList::hasUncPaths() const {
    return std::any_of(m_paths.begin(), m_paths.end(),
                       [](const auto& path) { return isUnc(path.native()); });
}

std::expected<DocumentList, StorageError> DocumentList::read(const std::filesystem::path& source) {
    const auto file = listFilePath(source);
    if (!file)
        return std::unexpected(error(StorageErrorKind::InvalidUrl, L"请选择有效的 .qcnote-list 文件。"));
    const auto bytes = readListBytes(documentListIoPath(*file));
    if (!bytes)
        return std::unexpected(bytes.error());
    // JSON 解析器将字节 NUL 视作 EOF；先拒绝原始 NUL，另在条目校验时拒绝转义 NUL。
    if (bytes->find('\0') != std::string::npos || !isValidUtf8(*bytes))
        return std::unexpected(error(StorageErrorKind::DecodeFailed, L"文档列表不是有效的 UTF-8 JSON。"));

    const auto invalid = [] {
        return std::unexpected(error(StorageErrorKind::DecodeFailed, L"文档列表格式无效。"));
    };
    struct InvalidStructure {};
    struct TooManyEntries {};
    bool seenFormat = false, seenVersion = false, seenPaths = false;
    bool pathsKey = false;
    std::size_t entryCount = 0;
    try {
        // 限制深度与条目数（构造 JSON 树时即拦截），拒绝重复/未知键。
        const Json parsed = Json::parse(*bytes, [&](int depth, Json::parse_event_t event, Json& value) {
            using Event = Json::parse_event_t;
            if ((event == Event::object_start && depth != 0)
                || (event == Event::array_start && (depth != 1 || !pathsKey)))
                throw InvalidStructure{};
            if (event == Event::key) {
                const auto& key = value.get_ref<const std::string&>();
                pathsKey = key == "paths";
                bool* seen = key == "format" ? &seenFormat : key == "version" ? &seenVersion
                                             : pathsKey ? &seenPaths : nullptr;
                if (!seen || *seen)
                    throw InvalidStructure{};
                *seen = true;
            } else if (event == Event::value && depth == 2 && ++entryCount > kDocumentListMaxEntries)
                throw TooManyEntries{};
            return true;
        }, false);
        if (!parsed.is_object() || !seenFormat || !seenVersion || !seenPaths
            || parsed["format"] != kFormat || !parsed["version"].is_number_integer()
            || !parsed["paths"].is_array())
            return invalid();
        if (parsed["version"] != kVersion)
            return std::unexpected(error(StorageErrorKind::DecodeFailed, L"不支持此文档列表版本。"));
        const auto& paths = parsed["paths"];

        DocumentList list;
        list.m_paths.reserve(paths.size());
        for (const auto& value : paths) {
            if (!value.is_string())
                return invalid();
            auto path = normalizeDocumentListPath(
                std::filesystem::path(utf8ToWide(value.get_ref<const std::string&>())));
            if (!path)
                return std::unexpected(error(StorageErrorKind::InvalidUrl,
                    L"列表第 " + std::to_wstring(list.m_paths.size() + 1) + L" 项的文件路径无效。"));
            list.m_paths.push_back(std::move(*path));
        }
        return list;
    } catch (const InvalidStructure&) {
        return invalid();
    } catch (const TooManyEntries&) {
        return std::unexpected(error(StorageErrorKind::DecodeFailed, L"文档列表超过 512 个条目。"));
    }
}

std::expected<void, StorageError> writeDocumentList(
    const std::filesystem::path& destination, const std::vector<std::filesystem::path>& paths,
    std::stop_token stop) {
    const auto file = listFilePath(destination);
    if (!file)
        return std::unexpected(error(StorageErrorKind::InvalidUrl, L"请使用 .qcnote-list 扩展名。"));
    if (paths.empty() || paths.size() > kDocumentListMaxEntries)
        return std::unexpected(error(StorageErrorKind::WriteFailed, L"列表必须包含 1 至 512 个文件路径。"));

    // schema 固定；由现有 JSON 库负责每个路径的转义，以便边序列化边限制总字节。
    std::string bytes = Json{{"format", kFormat}, {"version", kVersion}}.dump();
    bytes.pop_back();
    bytes += ",\"paths\":[\n";
    for (const auto& raw : paths) {
        if (stop.stop_requested())
            return std::unexpected(error(StorageErrorKind::WriteFailed, L"已取消保存文档列表。"));
        const auto path = normalizeDocumentListPath(raw, true);
        if (!path)
            return std::unexpected(error(StorageErrorKind::InvalidUrl, L"有文档的文件路径无法写入列表。"));
        const auto utf8 = wideToUtf8(path->native());
        if (utf8ToWide(utf8) != path->native())
            return std::unexpected(error(StorageErrorKind::EncodingFailed, L"有文档的文件路径不是有效的 Unicode。"));
        const auto entry = Json(utf8).dump();
        if (&raw != &paths.front())
            bytes += ",\n";
        if (bytes.size() + entry.size() + 4 > kDocumentListMaxBytes)
            return std::unexpected(error(StorageErrorKind::WriteFailed, L"文档列表超过 1 MiB。"));
        bytes += entry;
    }
    bytes += "\n]}\n";
    return publishList(documentListIoPath(*file), bytes, stop);
}

} // namespace core
