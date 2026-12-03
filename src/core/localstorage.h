// qcnote 纯逻辑核心层：本地文件存储（M2-A，旧 LocalStorage 语义移植）。
//
// 读：自动识别（BOM → 严格 UTF-8 校验 → GBK）或强制编码；UTF-8 剥离 BOM
//     （不进内容）；GBK 经 CP936 解码，非法序列以 U+FFFD 呈现；
//     CRLF/CR 归一 LF 并记录原换行风格。
// 写：原子写（同目录临时文件 + MoveFileEx REPLACE_EXISTING，对齐 QSaveFile
//     语义）；GBK 不可编码校验在写盘前（磁盘不被触碰）。
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <stop_token>
#include <string_view>

#include "core/externalchangemonitor.h"
#include "core/storage.h"

namespace core {

struct LocalFileId {
    std::uint64_t volume = 0;
    std::array<unsigned char, 16> bytes{};
    std::wstring volumeScope; // 本地卷 GUID 或句柄返回的 UNC server/share
    bool operator==(const LocalFileId&) const = default;
};

/// 纯解析接缝：只接受 Win32 从句柄返回的普通 UNC 文件名，提取共享作用域。
std::optional<std::wstring> uncShareScopeFromHandlePath(std::wstring_view name);

struct LocalFileObservation {
    std::optional<FileStatSample> stat;
    std::optional<LocalFileId> identity;
};

struct LocalObservedRead {
    LocalFileObservation observation;
    std::optional<LoadedData> data; // 调用方判断不需正文时为空
    std::optional<StorageError> bodyError; // 正文错误不丢已取得的 stat
    std::string alternateHash;      // 同一原始缓冲用指定基线编码解码时的哈希（编码相异才算）
};

class LocalStorage : public DocumentStorage {
public:
    std::wstring scheme() const override; // L"file"

    /// 仅认本地 path 形态：携带其他 scheme（http:// 等）或 file://host 网络
    /// 主机形态的 URL 不由本存储处理——后注册的对应 scheme 存储可达，
    /// 不被先注册的本实现吞掉（storageForUrl 分发语义）
    bool supports(const std::filesystem::path& path) const override;

    std::expected<LoadedData, StorageError>
    read(const std::filesystem::path& path, std::optional<TextEncoding> forced) const override;

    /// 清单/恢复/后台监测：使用读句柄的样本与文件标识决定是否需要正文。
    /// 打不开/无法观察文件为 unexpected；已能观察时，正文错误走 bodyError。
    /// 正文容量口径与 read() 一致；调用方自己确保仅在获准后于后台调用。
    static std::expected<LocalObservedRead, StorageError> readObserved(
        const std::filesystem::path& path, std::optional<TextEncoding> forced,
        const std::function<bool(const LocalFileObservation&)>& needsBody = {},
        std::stop_token stop = {}, bool includeIdentity = true,
        std::optional<TextEncoding> baselineEncoding = {});
    static std::optional<LocalFileId> observeIdentity(const std::filesystem::path& path);

    std::expected<void, StorageError>
    write(const std::filesystem::path& path, const std::string& content, TextEncoding encoding,
          bool hasBom, LineEnding lineEnding) const override;

    /// 重命名/移动（不覆盖已存在目标；跨卷由 MOVEFILE_COPY_ALLOWED 自动
    /// 复制+删除，绝不带 REPLACE_EXISTING）
    std::expected<void, StorageError>
    move(const std::filesystem::path& from, const std::filesystem::path& to) const override;

private:
    /// 校验路径（存在且是常规文件，目录不算）并读取全部原始字节
    std::expected<std::string, StorageError> readRawBytes(const std::filesystem::path& path) const;
};

} // namespace core
