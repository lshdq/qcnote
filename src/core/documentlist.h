#pragma once

#include <cstddef>
#include <filesystem>
#include <stop_token>
#include <vector>

#include "core/storage.h"

namespace core {

inline constexpr wchar_t kDocumentListExtension[] = L".qcnote-list";
inline constexpr std::size_t kDocumentListMaxBytes = 1024 * 1024;
inline constexpr std::size_t kDocumentListMaxEntries = 512;

/// 已完整验证的清单；加载清单只接触清单文件本身，不访问清单条目。
class DocumentList {
public:
    static std::expected<DocumentList, StorageError> read(const std::filesystem::path& source);
    const std::vector<std::filesystem::path>& paths() const { return m_paths; }
    bool hasUncPaths() const;

private:
    std::vector<std::filesystem::path> m_paths;
};

/// 只写新文件（目标已存在返回 AlreadyExists）；空列表拒绝写入。
/// paths 顺序不变；相对磁盘路径按当前进程目录解析，整个清单通过校验才开始写入。
std::expected<void, StorageError> writeDocumentList(
    const std::filesystem::path& destination, const std::vector<std::filesystem::path>& paths,
    std::stop_token stop = {});

/// 清单合并身份比较前的纯词法归一；allowRelative 只用于应用现有路径/导出。
/// 无文件访问，不解析链接，也不接受设备名、流、跨根点段或相对清单条目。
std::optional<std::filesystem::path> normalizeDocumentListPath(
    const std::filesystem::path& path, bool allowRelative = false);

/// 将已校验的绝对路径转换为内部 Win32 扩展路径；不允许从清单直接输入前缀。
std::filesystem::path documentListIoPath(const std::filesystem::path& normalized);

} // namespace core
