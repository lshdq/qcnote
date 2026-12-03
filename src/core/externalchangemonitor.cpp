#include "core/externalchangemonitor.h"

#include <utility>

#include "core/document.h"

namespace core {

ExternalChangeMonitor::ExternalChangeMonitor(StatQuery statQuery, ContentQuery contentQuery)
    : m_statQuery(std::move(statQuery)), m_contentQuery(std::move(contentQuery)) {}

FileStatSample ExternalChangeMonitor::normalizeSample(FileStatSample sample) {
    if (!sample.exists) {
        // 缺失状态下 mtime/size 无意义：归一收敛为单值，防止查询方返回的
        // 垃圾值制造「不存在的两个版本」（DEC-006）
        sample.mtimeMs = 0;
        sample.size = 0;
    }
    return sample;
}

std::optional<FileStatSample>
ExternalChangeMonitor::sampleStat(const std::filesystem::path& url) const {
    if (!m_statQuery)
        return std::nullopt; // 未注入：等同查询失败（惰性无动作，见头注释）
    const std::optional<FileStatSample> sampled = m_statQuery(url);
    if (!sampled)
        return std::nullopt; // 查询失败（nullopt）：向调用方传播，本轮跳过
    return normalizeSample(*sampled);
}

bool ExternalChangeMonitor::contentMatchesBaseline(const std::filesystem::path& url,
                                                    const Document& doc) const {
    if (!m_contentQuery)
        return true; // 未注入：按内容一致处理（宁漏报不误报，见头注释）
    return m_contentQuery(url, doc);
}

void ExternalChangeMonitor::resetSnapshot(const Document& doc, FileStatSample stat) {
    Snapshot snapshot;
    snapshot.url = doc.url();
    snapshot.stat = stat; // 调用方保证已归一化
    m_snapshots[doc.uid()] = std::move(snapshot); // 覆盖或新建；判定状态全清
}

ExternalChangeMonitor::Snapshot*
ExternalChangeMonitor::snapshotFor(const std::string& uid) {
    const auto it = m_snapshots.find(uid);
    return it == m_snapshots.end() ? nullptr : &it->second;
}

void ExternalChangeMonitor::refreshBaseline(const Document& doc) {
    if (doc.url().empty()) {
        forget(doc.uid()); // 未命名：无可跟踪目标，清掉旧快照防遗留
        return;
    }
    const std::optional<FileStatSample> sample = sampleStat(doc.url());
    if (!sample)
        return; // 查询失败：保持原快照（下轮 poll 自愈，见头注释）
    resetSnapshot(doc, *sample);
}

void ExternalChangeMonitor::acknowledge(const Document& doc) {
    const auto it = m_snapshots.find(doc.uid());
    if (it == m_snapshots.end())
        return; // 无快照：尚无已观测版本，无决策可记录
    it->second.acknowledged = true;
    it->second.ackStat = it->second.stat; // 快照最近采样 = 用户刚决策的版本
}

void ExternalChangeMonitor::forget(const std::string& uid) {
    m_snapshots.erase(uid); // 不存在时幂等
}

std::vector<Finding> ExternalChangeMonitor::poll(const std::vector<Document*>& docs) {
    std::vector<Finding> findings;
    for (const Document* doc : docs) {
        if (doc == nullptr)
            continue;
        const std::filesystem::path& url = doc->url();
        if (url.empty())
            continue; // 未命名文档不检测（TC-012：stat 查询都不发起）

        const std::optional<FileStatSample> sampled = sampleStat(url);
        if (!sampled)
            continue; // 查询失败：本轮跳过，快照/状态不变（TC-005：不误报删除）

        if (const auto verdict = observe(*doc, *sampled,
                                        [&] { return contentMatchesBaseline(url, *doc); }))
            findings.push_back(Finding{doc, *verdict});
    }
    return findings;
}

std::optional<FileStatSample> ExternalChangeMonitor::currentSample(const Document& doc) const {
    const auto it = m_snapshots.find(doc.uid());
    if (it == m_snapshots.end() || it->second.url != doc.url())
        return std::nullopt;
    return it->second.stat;
}

std::optional<Verdict> ExternalChangeMonitor::observeSample(
    const Document& doc, FileStatSample sample, bool contentMatches, bool compareWithoutSnapshot) {
    sample = normalizeSample(sample);
    // 导入文档保存/重载清除的是 stat 记录，不是已知的文档磁盘内容。
    if (compareWithoutSnapshot && !currentSample(doc)) {
        if (sample.exists && !contentMatches) {
            resetSnapshot(doc, sample);
            return Verdict::Modified;
        }
        if (!sample.exists)
            resetSnapshot(doc, FileStatSample{true, 0, 0}); // 已打开的文件已知曾经存在
    }
    return observe(doc, sample, [contentMatches] { return contentMatches; });
}

std::optional<Verdict> ExternalChangeMonitor::observe(
    const Document& doc, FileStatSample sample, const std::function<bool()>& contentMatches) {
    Snapshot* snapshot = snapshotFor(doc.uid());
    if (!snapshot || snapshot->url != doc.url()) {
        resetSnapshot(doc, sample);
        return std::nullopt;
    }
    if (sample == snapshot->stat)
        return std::nullopt;
    if (!sample.exists) {
        snapshot->stat = sample;
        snapshot->acknowledged = false;
        snapshot->ackStat = {};
        if (!snapshot->deletedReported) {
            snapshot->deletedReported = true;
            return Verdict::Deleted;
        }
        return std::nullopt;
    }

    const bool restored = !snapshot->stat.exists && snapshot->deletedReported;
    const bool matches = contentMatches();
    snapshot->stat = sample;
    if (restored)
        snapshot->deletedReported = false;
    if (matches)
        return restored ? std::optional{Verdict::Restored} : std::nullopt;
    if (snapshot->acknowledged && sample == snapshot->ackStat)
        return std::nullopt;
    return Verdict::Modified;
}

} // namespace core
