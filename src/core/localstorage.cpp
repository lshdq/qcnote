#include "core/localstorage.h"

#include <windows.h>
#include <objbase.h>

#include <array>
#include <climits>
#include <cstddef>
#include <cstring>
#include <memory>
#include <new>
#include <system_error>

#include "core/documentlist.h"

namespace core {

namespace {

struct CloseFile {
    void operator()(void* handle) const noexcept { CloseHandle(handle); }
};

/// GetLastError → 中文可读消息（系统消息表，回退错误码）
std::wstring lastWin32ErrorMessage(DWORD error) {
    wchar_t* buffer = nullptr;
    const DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), // 用户默认语言（中文系统为中文消息）
        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    const std::unique_ptr<wchar_t, decltype(&LocalFree)> owned(buffer, &LocalFree);
    std::wstring message = (len > 0 && buffer) ? std::wstring(buffer, len) : std::wstring();
    // 去掉尾部换行/空白（系统消息自带 \r\n）
    while (!message.empty() && iswspace(static_cast<wint_t>(message.back())))
        message.pop_back();
    if (message.empty())
        return L"错误码 " + std::to_wstring(error);
    return message;
}

StorageError makeError(StorageErrorKind kind, const std::wstring& message) {
    return StorageError{kind, message};
}

/// LF 内容 → CRLF 字节（单遍；内容契约为纯 LF，防御性把孤立 CR 也归一为换行）
std::string lfToCrlf(std::string_view content) {
    if (content.find('\n') == std::string_view::npos && content.find('\r') == std::string_view::npos)
        return std::string(content);
    std::string out;
    out.reserve(content.size() + content.size() / 8);
    for (std::size_t i = 0; i < content.size(); ++i) {
        const char c = content[i];
        if (c == '\n') {
            out += "\r\n";
        } else if (c == '\r') {
            if (i + 1 < content.size() && content[i + 1] == '\n')
                ++i; // 防御：CRLF 不重复（契约上不会出现）
            out += "\r\n";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

/// 读取成功后组装 LoadedData：换行探测 + LF 归一
LoadedData assembleLoaded(std::string text, TextEncoding encoding, bool hasBom) {
    LoadedData data;
    data.lineEnding = detectLineEnding(text);
    data.content = normalizeLineEndings(std::move(text));
    data.encoding = encoding;
    data.hasBom = hasBom;
    return data;
}

} // namespace

std::wstring LocalStorage::scheme() const {
    return L"file";
}

bool LocalStorage::supports(const std::filesystem::path& path) const {
    // 与 parseFileUrl 的拒绝口径一致：非 file scheme（http:// 等）与
    // file://host 网络主机形态一律不认领，留给对应 scheme 的存储
    return parseFileUrl(path.wstring()).has_value();
}

std::optional<std::wstring> uncShareScopeFromHandlePath(std::wstring_view name) {
    if (name.find(L'\0') != std::wstring_view::npos) return std::nullopt;
    const auto lowerAscii = [](wchar_t ch) {
        return ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch + (L'a' - L'A')) : ch;
    };
    auto folded = std::wstring(name);
    std::transform(folded.begin(), folded.end(), folded.begin(), lowerAscii);
    std::wstring_view relative(folded);
    if (relative.starts_with(L"\\\\?\\unc\\"))
        relative.remove_prefix(8);
    else if (relative.starts_with(L"\\\\"))
        relative.remove_prefix(2);
    else
        return std::nullopt;
    const auto serverEnd = relative.find(L'\\');
    if (serverEnd == std::wstring_view::npos) return std::nullopt;
    const auto shareEnd = relative.find(L'\\', serverEnd + 1);
    if (shareEnd == std::wstring_view::npos || shareEnd + 1 == relative.size()
        || relative[shareEnd + 1] == L'\\')
        return std::nullopt;
    const auto valid = [](std::wstring_view part) {
        return !part.empty() && part.back() != L' ' && part.back() != L'.'
            && part.find_first_of(L"/:?*\"<>|") == std::wstring_view::npos
            && std::none_of(part.begin(), part.end(), [](wchar_t ch) { return ch < 32; });
    };
    const auto share = relative.substr(serverEnd + 1, shareEnd - serverEnd - 1);
    if (!valid(relative.substr(0, serverEnd)) || !valid(share)
        || share == L"ipc$" || share == L"pipe" || share == L"mailslot")
        return std::nullopt;
    return std::wstring(L"\\\\?\\unc\\").append(relative.substr(0, shareEnd));
}

namespace {
constexpr DWORD kReadSharing = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
constexpr long long kEpochTicks = 116444736000000000LL;
std::optional<std::filesystem::path> extendedOrdinaryStoragePath(const std::filesystem::path& path);

StorageError fileReadError(const std::filesystem::path& path, DWORD code) {
    const auto kind = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND
        ? StorageErrorKind::NotFound : StorageErrorKind::OpenFailed;
    return makeError(kind, L"无法读取文件 " + path.native() + L"：" + lastWin32ErrorMessage(code));
}

std::wstring openedName(HANDLE file, DWORD volumeFlag) {
    const DWORD flags = FILE_NAME_OPENED | volumeFlag;
    std::array<wchar_t, 512> shortName{};
    const DWORD count = GetFinalPathNameByHandleW(file, shortName.data(),
                                                 static_cast<DWORD>(shortName.size()), flags);
    if (!count) return {};
    if (count >= shortName.size()) {
        std::wstring fullName(count, L'\0');
        const DWORD read = GetFinalPathNameByHandleW(file, fullName.data(), count, flags);
        if (!read || read >= count) return {};
        fullName.resize(read);
        return fullName;
    }
    return std::wstring(shortName.data(), count);
}

std::optional<LocalFileId> identityOf(HANDLE file) {
    FILE_ID_INFO data{};
    if (!GetFileInformationByHandleEx(file, FileIdInfo, &data, sizeof(data)))
        return std::nullopt;
    LocalFileId id;
    id.volume = data.VolumeSerialNumber;
    std::copy_n(data.FileId.Identifier, id.bytes.size(), id.bytes.begin());
    if (std::none_of(id.bytes.begin(), id.bytes.end(), [](auto byte) { return byte != 0; }))
        return std::nullopt;
    // 不以调用方原始拼写或盘符推测共享；SMB 不支持卷 GUID 时，从同一
    // 句柄的 opened DOS 名称确认 UNC server/share，仍需卷序列号和 File ID 同时相同。
    const auto resolved = openedName(file, VOLUME_NAME_GUID);
    const auto end = resolved.find(L'}');
    if (resolved.starts_with(L"\\\\?\\Volume{") && end != std::wstring::npos) {
        id.volumeScope = resolved.substr(0, end + 1);
        std::transform(id.volumeScope.begin(), id.volumeScope.end(), id.volumeScope.begin(),
                       [](wchar_t ch) { return ch >= L'A' && ch <= L'Z' ? ch + (L'a' - L'A') : ch; });
    } else {
        auto scope = uncShareScopeFromHandlePath(openedName(file, VOLUME_NAME_DOS));
        if (!scope) return std::nullopt;
        id.volumeScope = std::move(*scope);
    }
    return id;
}

std::optional<FileStatSample> sampleOf(const BY_HANDLE_FILE_INFORMATION& info) {
    const auto ticks = (static_cast<unsigned long long>(info.ftLastWriteTime.dwHighDateTime) << 32)
                       | info.ftLastWriteTime.dwLowDateTime;
    const auto size = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    if (ticks > LLONG_MAX || size > LLONG_MAX)
        return std::nullopt;
    return FileStatSample{true, (static_cast<long long>(ticks) - kEpochTicks) / 10000,
                          static_cast<long long>(size)};
}

std::expected<std::string, StorageError> readHandleBytes(HANDLE file,
    const std::filesystem::path& path, std::optional<FileStatSample> stat = {},
    std::stop_token stop = {}) {
    LARGE_INTEGER size{};
    if (stat) size.QuadPart = stat->size;
    else if (!GetFileSizeEx(file, &size)) return std::unexpected(fileReadError(path, GetLastError()));
    if (size.QuadPart < 0 || size.QuadPart > INT32_MAX)
        return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"文件超过读取大小上限。"));
    if (stop.stop_requested())
        return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"已取消读取。"));
    std::string raw(static_cast<std::size_t>(size.QuadPart), '\0');
    std::size_t offset = 0;
    while (offset < raw.size()) {
        if (stop.stop_requested())
            return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"已取消读取。"));
        const auto chunk = static_cast<DWORD>((std::min)(std::size_t{1} << 30, raw.size() - offset));
        DWORD count = 0;
        if (!ReadFile(file, raw.data() + offset, chunk, &count, nullptr))
            return std::unexpected(fileReadError(path, GetLastError()));
        if (count == 0)
            return std::unexpected(fileReadError(path, ERROR_HANDLE_EOF));
        offset += count;
    }
    return raw;
}
} // namespace

std::expected<std::string, StorageError>
LocalStorage::readRawBytes(const std::filesystem::path& path) const {
    if (path.empty())
        return std::unexpected(makeError(StorageErrorKind::InvalidUrl, L"不是有效的本地文件地址"));
    const auto extended = path.native().size() >= MAX_PATH ? extendedOrdinaryStoragePath(path)
                                                         : std::nullopt;
    const auto& ioPath = extended ? *extended : path;
    std::error_code ec;
    const auto status = std::filesystem::status(ioPath, ec);
    if (status.type() == std::filesystem::file_type::not_found)
        return std::unexpected(makeError(StorageErrorKind::NotFound, L"文件不存在：" + path.native()));
    if (std::filesystem::is_directory(status))
        return std::unexpected(makeError(StorageErrorKind::IsDirectory, L"目标是目录而不是文件：" + path.native()));
    const HANDLE file = CreateFileW(ioPath.c_str(), GENERIC_READ, kReadSharing,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::unexpected(fileReadError(path, GetLastError()));
    const std::unique_ptr<void, CloseFile> owned(file);
    if (GetFileType(file) != FILE_TYPE_DISK)
        return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"不是普通磁盘文件。"));
    return readHandleBytes(file, path);
}

static std::expected<LoadedData, StorageError> decodeFile(
    const std::filesystem::path& path, const std::string& bytes, std::optional<TextEncoding> forced) {
    if (!forced) {
        // 自动识别：BOM（权威）→ 严格 UTF-8 校验 → GBK
        const EncodingDetection detected = detectEncoding(bytes);
        if (detected.encoding == TextEncoding::Utf8) {
            // BOM 已由识别判定：显式剥离后解码（BOM 不进内容）
            const std::string_view body =
                detected.hasBom ? std::string_view(bytes).substr(3) : std::string_view(bytes);
            return assembleLoaded(sanitizeUtf8(body), TextEncoding::Utf8, detected.hasBom);
        }
    } else if (*forced == TextEncoding::Utf8) {
        // 强制 UTF-8：磁盘带 BOM 则剥离并记录（内容不含 BOM 字符）
        const bool hasBom = bytes.starts_with(kUtf8Bom);
        const std::string_view body =
            hasBom ? std::string_view(bytes).substr(3) : std::string_view(bytes);
        return assembleLoaded(sanitizeUtf8(body), TextEncoding::Utf8, hasBom);
    }

    // GBK（自动识别回退或强制）：无法解码字节以 U+FFFD 呈现，保证文件可打开
    auto decoded = decodeGbk(bytes);
    if (!decoded)
        return std::unexpected(
            makeError(StorageErrorKind::DecodeFailed,
                      decoded.error().empty() ? L"无法以 GBK 解码文件：" + path.wstring()
                                              : decoded.error()));
    return assembleLoaded(std::move(*decoded), TextEncoding::Gbk, false);
}

static std::expected<LoadedData, StorageError> decodeOwnedFile(
    const std::filesystem::path& path, std::string bytes, std::optional<TextEncoding> forced) {
    // 常见 UTF-8 日志无需把原始缓冲再复制一份。GBK 或非法 UTF-8 仍沿用既有转换。
    if ((!forced || *forced == TextEncoding::Utf8) && isValidUtf8(stripUtf8Bom(bytes))) {
        const bool bom = bytes.starts_with(kUtf8Bom);
        if (bom) bytes.erase(0, kUtf8Bom.size());
        return assembleLoaded(std::move(bytes), TextEncoding::Utf8, bom);
    }
    return decodeFile(path, bytes, forced);
}

std::expected<LoadedData, StorageError>
LocalStorage::read(const std::filesystem::path& path, std::optional<TextEncoding> forced) const {
    auto raw = readRawBytes(path);
    if (!raw)
        return std::unexpected(std::move(raw.error()));
    return decodeOwnedFile(path, std::move(*raw), forced);
}

std::expected<LocalObservedRead, StorageError> LocalStorage::readObserved(
    const std::filesystem::path& path, std::optional<TextEncoding> forced,
    const std::function<bool(const LocalFileObservation&)>& needsBody, std::stop_token stop,
    bool includeIdentity, std::optional<TextEncoding> baselineEncoding) {
    if (path.empty() || stop.stop_requested())
        return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"已取消读取或路径为空。"));
    // BACKUP_SEMANTICS 让目录也能取得属性并明确区分，不误把目录当作暂时权限失败。
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, kReadSharing,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    LocalObservedRead result;
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD readError = GetLastError();
        // 元数据可能仍可访问（ACL/独占读共享冲突），不要与正文权限绑在一起。
        if (readError != ERROR_FILE_NOT_FOUND && readError != ERROR_PATH_NOT_FOUND
            && !stop.stop_requested()) {
            file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kReadSharing,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        }
        if (file == INVALID_HANDLE_VALUE)
            return std::unexpected(fileReadError(path, readError));
        const std::unique_ptr<void, CloseFile> owned(file);
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(file) != FILE_TYPE_DISK || !GetFileInformationByHandle(file, &info))
            return std::unexpected(fileReadError(path, readError));
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            return std::unexpected(makeError(StorageErrorKind::IsDirectory, L"目标是目录而不是文件。"));
        result.observation.stat = sampleOf(info);
        result.bodyError = fileReadError(path, readError);
        return result;
    }
    const std::unique_ptr<void, CloseFile> owned(file);
    if (GetFileType(file) != FILE_TYPE_DISK)
        return std::unexpected(makeError(StorageErrorKind::OpenFailed, L"不是普通磁盘文件。"));
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(file, &info)) {
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            return std::unexpected(makeError(StorageErrorKind::IsDirectory, L"目标是目录而不是文件。"));
        result.observation.stat = sampleOf(info);
    }
    if (includeIdentity && !stop.stop_requested())
        result.observation.identity = identityOf(file);
    if (stop.stop_requested() || (needsBody && !needsBody(result.observation)))
        return result;
    try {
        auto raw = readHandleBytes(file, path, result.observation.stat, stop);
        if (!raw) {
            result.bodyError = std::move(raw.error());
            return result;
        }
        if (stop.stop_requested())
            return result;
        if (baselineEncoding) {
            const auto automatic = forced ? *forced : detectEncoding(*raw).encoding;
            if (automatic != *baselineEncoding) {
                if (auto alternate = decodeFile(path, *raw, baselineEncoding))
                    result.alternateHash = sha256Hex(alternate->content);
            }
        }
        auto loaded = decodeOwnedFile(path, std::move(*raw), forced);
        if (loaded)
            result.data.emplace(std::move(*loaded));
        else
            result.bodyError = std::move(loaded.error());
    } catch (const std::bad_alloc&) {
        result.bodyError.emplace(StorageError{StorageErrorKind::OpenFailed, {}});
    }
    return result;
}

std::optional<LocalFileId> LocalStorage::observeIdentity(const std::filesystem::path& path) {
    const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kReadSharing,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::nullopt;
    const std::unique_ptr<void, CloseFile> owned(file);
    return GetFileType(file) == FILE_TYPE_DISK ? identityOf(file) : std::nullopt;
}
namespace {

constexpr auto kLegacyTempDirectoryLimit = MAX_PATH - 14; // GetTempFileNameW 的接口限制

// 列表导入保存普通显示路径。只对可无损加前缀的盘符/UNC 绝对路径启用
// 扩展 I/O；不要借列表的语法校验改写一般路径中的相对分量、设备名等。
std::optional<std::filesystem::path> extendedOrdinaryStoragePath(const std::filesystem::path& path) {
    const auto preferred = std::filesystem::path(path).make_preferred();
    auto normalized = normalizeDocumentListPath(preferred);
    if (!normalized || normalized->native() != preferred.native())
        return std::nullopt;
    return documentListIoPath(*normalized);
}

std::expected<void, DWORD> writeAndFlush(HANDLE file, const std::string& bytes) {
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const DWORD chunk = static_cast<DWORD>(
            (std::min)(static_cast<std::size_t>(1) << 30, bytes.size() - offset));
        DWORD written = 0;
        if (!WriteFile(file, bytes.data() + offset, chunk, &written, nullptr))
            return std::unexpected(GetLastError());
        if (written != chunk)
            return std::unexpected(ERROR_WRITE_FAULT);
        offset += written;
    }
    if (!FlushFileBuffers(file))
        return std::unexpected(GetLastError());
    return {};
}

// 句柄独占拥有 CREATE_NEW 的文件。失败时按句柄删除，不关闭重开，
// 也不按名字删除并发创建的同名文件。
class PendingLongWrite {
public:
    explicit PendingLongWrite(HANDLE handle) : m_file(handle) {}
    ~PendingLongWrite() { discard(); }
    bool discard() noexcept {
        if (m_finished)
            return true;
        FILE_DISPOSITION_INFO disposition{TRUE};
        m_finished = SetFileInformationByHandle(m_file.get(), FileDispositionInfo,
                                               &disposition, sizeof(disposition)) != FALSE;
        return m_finished;
    }
    void committed() noexcept { m_finished = true; }
    HANDLE get() const noexcept { return m_file.get(); }

private:
    std::unique_ptr<void, CloseFile> m_file;
    bool m_finished = false;
};

std::expected<void, StorageError> writeExtendedPath(const std::filesystem::path& destination,
                                                    const std::filesystem::path& displayPath,
                                                    const std::string& bytes) {
    const auto failure = [&](const std::wstring& detail) {
        return makeError(StorageErrorKind::WriteFailed,
                         L"写入文件失败 " + displayPath.wstring() + L"：" + detail);
    };
    const auto& name = destination.native();
    const auto nameBytes = name.size() * sizeof(wchar_t);
    const auto infoBytes = sizeof(FILE_RENAME_INFO) + nameBytes; // 包含 C 字符串末尾 NUL 的空间
    auto buffer = std::make_unique<std::byte[]>(infoBytes);
    auto* rename = new (buffer.get()) FILE_RENAME_INFO{};
    rename->ReplaceIfExists = TRUE;
    rename->FileNameLength = static_cast<DWORD>(nameBytes);
    std::memcpy(buffer.get() + offsetof(FILE_RENAME_INFO, FileName), name.data(), nameBytes);

    const auto directory = destination.parent_path();
    const auto targetName = destination.filename().native();
    DWORD createError = ERROR_FILE_EXISTS;
    bool compactName = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        GUID guid{};
        wchar_t id[40]{};
        if (FAILED(CoCreateGuid(&guid)) || StringFromGUID2(guid, id, 40) == 0)
            return std::unexpected(failure(L"无法生成临时文件名。"));
        const auto tempName = compactName
            ? std::wstring(id + 1, (std::min)(targetName.size(), std::size_t{8}))
            : std::wstring(L".qcn-write-") + id + L".tmp";
        // 目标即使暂时不存在，也不能在提交前被当作临时文件创建。
        if (CompareStringOrdinal(tempName.data(), static_cast<int>(tempName.size()),
                                 targetName.data(), static_cast<int>(targetName.size()), TRUE)
            == CSTR_EQUAL)
            continue;
        const auto temporary = directory / tempName;
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, 0, nullptr,
                                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            createError = GetLastError();
            if (createError == ERROR_FILE_EXISTS || createError == ERROR_ALREADY_EXISTS)
                continue;
            if (createError == ERROR_FILENAME_EXCED_RANGE && !compactName
                && targetName.size() < tempName.size()) {
                compactName = true; // 接近 NT 路径上限时，临时路径不长于原文件
                continue;
            }
            break;
        }

        PendingLongWrite owned(file);
        const auto failOwned = [&](const std::wstring& detail) -> std::expected<void, StorageError> {
            auto error = failure(detail);
            if (!owned.discard())
                error.message += L"\n无法清理本次临时文件：" + temporary.native();
            return std::unexpected(std::move(error));
        };
        if (const auto result = writeAndFlush(owned.get(), bytes); !result)
            return failOwned(lastWin32ErrorMessage(result.error()));

        // 同目录同卷；按实际写入的句柄提交，允许替换，不允许复制回退。
        if (!SetFileInformationByHandle(owned.get(), FileRenameInfo, rename,
                                        static_cast<DWORD>(infoBytes))) {
            const DWORD error = GetLastError();
            return failOwned(L"无法替换原文件（" + lastWin32ErrorMessage(error) + L"）");
        }
        owned.committed();
        return {};
    }
    return std::unexpected(failure(L"无法创建临时文件（"
                                   + lastWin32ErrorMessage(createError) + L"）"));
}

} // namespace

std::expected<void, StorageError>
LocalStorage::write(const std::filesystem::path& path, const std::string& content,
                    TextEncoding encoding, bool hasBom, LineEnding lineEnding) const {
    if (path.empty())
        return std::unexpected(makeError(StorageErrorKind::InvalidUrl, L"不是有效的本地文件地址"));

    // —— 字节准备（GBK 不可编码校验先于任何磁盘操作，磁盘不被触碰）——
    std::string bytes;
    if (lineEnding == LineEnding::Crlf) {
        const std::string converted = lfToCrlf(content);
        if (encoding == TextEncoding::Utf8) {
            bytes = converted;
            if (hasBom)
                bytes.insert(bytes.begin(), {'\xEF', '\xBB', '\xBF'}); // BOM 仅元数据
        } else {
            auto encoded = encodeGbk(converted);
            if (!encoded)
                return std::unexpected(makeError(StorageErrorKind::EncodingFailed,
                                                 gbkEncodeFailureMessage(encoded.error())));
            bytes = std::move(*encoded);
        }
    } else if (encoding == TextEncoding::Utf8) {
        bytes = content; // LF 原样（内容契约：内存一律 LF）
        if (hasBom)
            bytes.insert(bytes.begin(), {'\xEF', '\xBB', '\xBF'});
    } else {
        auto encoded = encodeGbk(content);
        if (!encoded)
            return std::unexpected(makeError(StorageErrorKind::EncodingFailed,
                                             gbkEncodeFailureMessage(encoded.error())));
        bytes = std::move(*encoded);
    }

    // —— 原子写：同目录临时文件 → FlushFileBuffers → MoveFileEx 替换 ——
    // 同目录保证与目标同卷（rename 原子性）；任一步失败即删除临时文件，
    // 原文件不被破坏（对齐 QSaveFile 语义）
    std::filesystem::path dir = path.parent_path();
    if (dir.empty())
        dir = L".";
    const std::wstring dirStr = dir.wstring();
    if (path.native().size() >= MAX_PATH || dirStr.size() > kLegacyTempDirectoryLimit) {
        if (const auto extended = extendedOrdinaryStoragePath(path))
            return writeExtendedPath(*extended, path, bytes);
    }
    // 普通短路径及不适合加前缀的特殊路径维持原有 Win32 解析和替换方式。
    if (dirStr.size() > kLegacyTempDirectoryLimit)
        return std::unexpected(
            makeError(StorageErrorKind::WriteFailed, L"写入文件失败 " + path.wstring() + L"：路径过长"));

    wchar_t tempPath[MAX_PATH] = {};
    // GetTempFileNameW 原子创建唯一 0 字节临时文件（qcn 前缀 ≤3 字符）
    if (GetTempFileNameW(dirStr.c_str(), L"qcn", 0, tempPath) == 0) {
        const DWORD err = GetLastError();
        return std::unexpected(makeError(StorageErrorKind::WriteFailed,
                                         L"写入文件失败 " + path.wstring() + L"：无法创建临时文件（"
                                             + lastWin32ErrorMessage(err) + L"）"));
    }

    auto failWrite = [&](const std::wstring& detail) -> std::expected<void, StorageError> {
        DeleteFileW(tempPath); // 清理临时文件，不留垃圾
        return std::unexpected(
            makeError(StorageErrorKind::WriteFailed, L"写入文件失败 " + path.wstring() + L"：" + detail));
    };

    HANDLE file = CreateFileW(tempPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        return failWrite(L"无法打开临时文件（" + lastWin32ErrorMessage(err) + L"）");
    }

    const auto written = writeAndFlush(file, bytes);
    CloseHandle(file);
    if (!written)
        return failWrite(lastWin32ErrorMessage(written.error()));

    if (!MoveFileExW(tempPath, path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        const DWORD err = GetLastError();
        return failWrite(L"无法替换原文件（" + lastWin32ErrorMessage(err) + L"）");
    }
    return {};
}

std::expected<void, StorageError>
LocalStorage::move(const std::filesystem::path& from, const std::filesystem::path& to) const {
    if (from.empty() || to.empty())
        return std::unexpected(makeError(StorageErrorKind::InvalidUrl, L"不是有效的本地文件地址"));

    const auto movePath = [](const std::filesystem::path& path) {
        if (path.native().size() >= MAX_PATH) {
            if (auto extended = extendedOrdinaryStoragePath(path))
                return std::move(*extended);
        }
        return path;
    };
    const auto fromIo = movePath(from);
    const auto toIo = movePath(to);

    // 源须存在且是文件（目录不适合作为重命名源：本存储只管文件，归入
    // NotFound——调用方关心的是「源文件不在」，与读取的预检口径区分）
    const DWORD fromAttrs = GetFileAttributesW(fromIo.c_str());
    if (fromAttrs == INVALID_FILE_ATTRIBUTES
        || (fromAttrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return std::unexpected(
            makeError(StorageErrorKind::NotFound, L"文件不存在：" + from.wstring()));

    // 不覆盖已存在目标：预检后竞争窗口内被第三方创建的情形由不带
    // MOVEFILE_REPLACE_EXISTING 的 MoveFileExW 兜底拒绝（双保险）
    if (GetFileAttributesW(toIo.c_str()) != INVALID_FILE_ATTRIBUTES)
        return std::unexpected(
            makeError(StorageErrorKind::AlreadyExists, L"目标文件已存在：" + to.wstring()));

    // COPY_ALLOWED：跨卷自动复制+删除；不带 REPLACE_EXISTING：目标存在必失败
    if (!MoveFileExW(fromIo.c_str(), toIo.c_str(), MOVEFILE_COPY_ALLOWED)) {
        const DWORD err = GetLastError();
        return std::unexpected(makeError(StorageErrorKind::WriteFailed,
                                         L"重命名文件失败 " + from.wstring() + L" → "
                                             + to.wstring() + L"："
                                             + lastWin32ErrorMessage(err)));
    }
    return {};
}

} // namespace core
