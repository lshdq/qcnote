#include "core/documentmanager.h"

#include <algorithm>
#include <string_view>
#include <system_error>

#include "core/localstorage.h"

namespace core {

namespace {
// 入口路径归一（openPath/saveAs/rename 共用）：make_preferred 把正斜杠转为
// Windows 反斜杠（已是反斜杠无变化；不做 lexically_normal 的多余圆整）。
// 会话恢复等来源可能携带正斜杠（ini 存储用 generic_wstring，path 构造不转换
// 分隔符），Win32 公共对话框/explorer 不接受正斜杠路径——归一后内存态文档
// url 恒为反斜杠。
std::filesystem::path preferredPath(const std::filesystem::path& path) {
    std::filesystem::path normalized = path;
    return normalized.make_preferred();
}

bool hasExactListPath(const std::vector<std::filesystem::path>& paths,
                      const std::filesystem::path& candidate) {
    return std::any_of(paths.cbegin(), paths.cend(), [&candidate](const auto& path) {
        return path.native() == candidate.native();
    });
}
} // namespace

DocumentManager::DocumentManager(bool registerDefaults) {
    if (!registerDefaults)
        return;
    // 注册默认扩展点：纯文本兜底格式 + 本地文件存储（兜底格式最后生效）
    m_ownedPlainText = std::make_unique<PlainTextFormat>();
    m_plainTextFormat = m_ownedPlainText.get();
    m_formats.push_back(m_plainTextFormat);
    m_ownedLocalStorage = std::make_unique<LocalStorage>();
    m_storages.push_back(m_ownedLocalStorage.get());
}

DocumentManager::~DocumentManager() = default;

std::size_t DocumentManager::documentCount() const {
    return m_documents.size();
}

Document* DocumentManager::documentAt(std::size_t index) const {
    return index < m_documents.size() ? m_documents[index].get() : nullptr;
}

std::vector<Document*> DocumentManager::documents() const {
    std::vector<Document*> docs;
    docs.reserve(m_documents.size());
    for (const auto& doc : m_documents)
        docs.push_back(doc.get());
    return docs;
}

Document* DocumentManager::activeDocument() const {
    return m_activeDocument;
}

void DocumentManager::setActiveDocument(Document* document) {
    if (m_activeDocument == document)
        return;
    m_activeDocument = document;
    activeDocumentChanged.emit();
}

void DocumentManager::activate(std::size_t index) {
    if (index < m_documents.size())
        setActiveDocument(m_documents[index].get());
}

void DocumentManager::moveDocument(std::size_t from, std::size_t to) {
    // 越界与 from==to 均 no-op（不 emit）；语义见头文件注释（DEC-001：拖拽
    // 松手时一次提交，活动文档指针不随顺序变化）
    if (from >= m_documents.size() || to >= m_documents.size() || from == to)
        return;
    auto doc = std::move(m_documents[from]);
    m_documents.erase(m_documents.begin() + static_cast<std::ptrdiff_t>(from));
    m_documents.insert(m_documents.begin() + static_cast<std::ptrdiff_t>(to), std::move(doc));
    // 只改顺序：m_activeDocument 为非拥有指针，erase/insert 不析构所指对象，
    // 保持不变；不发 activeDocumentChanged
    documentsChanged.emit();
}

bool DocumentManager::displayNameInUse(const std::wstring& name) const {
    return std::any_of(m_documents.cbegin(), m_documents.cend(),
                       [&name](const std::unique_ptr<Document>& doc) {
                           return doc->displayName() == name;
                       });
}

namespace {
constexpr std::wstring_view kNewDocumentPrefix = L"new-";
// 草稿记录不是编号器状态。仅允许常规范围的编号推进，超出时仍保留显示名。
constexpr std::size_t kMaxRestoredNumberDigits = 6;

std::optional<std::uint64_t> restoredNewDocumentNumber(std::wstring_view name) {
    if (!name.starts_with(kNewDocumentPrefix))
        return std::nullopt;
    name.remove_prefix(kNewDocumentPrefix.size());
    // 只识别生成器形式的正整数（无前导零），位数上限也保证累乘不会溢出。
    if (name.empty() || name.size() > kMaxRestoredNumberDigits || name.front() == L'0')
        return std::nullopt;

    std::uint64_t number = 0;
    for (const wchar_t digit : name) {
        if (digit < L'0' || digit > L'9')
            return std::nullopt;
        number = number * 10 + static_cast<std::uint64_t>(digit - L'0');
    }
    return number;
}
} // namespace

std::wstring DocumentManager::nextNewDocumentName() {
    std::wstring name;
    do {
        if (++m_newDocumentCounter == 0)
            ++m_newDocumentCounter; // 无符号编号回绕时从 1 继续，仍逐个检查占用
        name = std::wstring{kNewDocumentPrefix} + std::to_wstring(m_newDocumentCounter);
    } while (displayNameInUse(name));
    return name;
}

Document* DocumentManager::newDocument() {
    return appendDocument(std::make_unique<Document>(nextNewDocumentName()));
}

Document* DocumentManager::restoreUntitledDraft(const std::wstring& untitledName,
                                                int insertIndex) {
    if (const auto number = restoredNewDocumentNumber(untitledName))
        m_newDocumentCounter = (std::max)(m_newDocumentCounter, *number);

    // 旧「未命名-N」不参与新编号；只有空名或实际冲突才生成新名。
    std::wstring name = untitledName.empty() || displayNameInUse(untitledName)
                            ? nextNewDocumentName()
                            : untitledName;

    auto doc = std::make_unique<Document>(std::move(name));
    Document* raw = doc.get();
    wireDocumentCallbacks(raw);
    // 插入位置：-1（默认哨兵）追加（既有调用方行为）；其余值（含越界正数与
    // 负数）钳制到 [0, size]（越界/草稿多于会话记录的场景按钳制处理，
    // 旧 Qt 版 qBound 同语义）
    const int count = static_cast<int>(m_documents.size());
    const int index =
        insertIndex == -1 ? count : (std::max)(0, (std::min)(insertIndex, count));
    m_documents.insert(m_documents.begin() + index, std::move(doc));
    // 先入列再发 documentsChanged（编辑器实例/事件订阅就位）；不激活——
    // 草稿恢复不抢占活动标签（TC-015），激活由 M4-B 按恢复计划统一执行
    documentsChanged.emit();
    return raw;
}

std::vector<OpenError> DocumentManager::openPaths(const std::vector<std::filesystem::path>& paths) {
    std::vector<OpenError> failures;
    for (const auto& path : paths) {
        auto result = openPath(path);
        if (!result)
            failures.push_back(std::move(result.error()));
    }
    return failures;
}

DocumentListSnapshot DocumentManager::snapshotDocumentList() const {
    DocumentListSnapshot snapshot;
    snapshot.paths.reserve(m_documents.size());
    for (const auto& doc : m_documents) {
        if (doc->url().empty())
            ++snapshot.skippedNoPath;
        else
            snapshot.paths.push_back(doc->url());
    }
    return snapshot;
}

std::optional<DocumentListMerge> DocumentManager::prepareDocumentListMerge(
    const DocumentList& list, bool confirmed, bool detachable) const {
    if (!confirmed && !list.paths().empty())
        return std::nullopt;
    DocumentListMerge batch;
    batch.m_detachable = detachable;
    batch.m_identityRevision = m_listIdentityRevision;
    if (list.paths().empty())
        return batch;
    batch.m_known = documentListKnownPaths();
    auto seen = batch.m_known;
    for (const auto& path : list.paths()) {
        if (hasExactListPath(seen, path))
            continue;
        seen.push_back(path);
        batch.m_entries.push_back({path, detachable ? nullptr : storageForUrl(path)});
    }
    return batch;
}

std::vector<std::filesystem::path> DocumentManager::documentListKnownPaths() const {
    std::vector<std::filesystem::path> known;
    known.reserve(m_documents.size());
    for (const auto& doc : m_documents) {
        if (auto path = normalizeDocumentListPath(doc->url(), true))
            known.push_back(std::move(*path));
    }
    return known;
}

std::uint64_t DocumentListMerge::currentIdentityRevision() const {
    return m_identityRevision->load(std::memory_order_acquire);
}

const std::filesystem::path* DocumentListMerge::matchKnown(
    const LocalFileId& identity, std::stop_token stop) {
    // 缓存只筛可能匹配项；应用写入/改名/普通打开后重新索引，已匹配者
    // 必须用当前属性句柄证实。外部把旧不匹配项换成同一文件时宁可保留。
    if (m_pending->identityRevision != m_hintRevision) {
        m_identityHints.clear();
        m_hintRevision = m_pending->identityRevision;
    }
    for (const auto& path : m_known) {
        if (stop.stop_requested()) break;
        auto [hint, newlySeen] = m_identityHints.try_emplace(path);
        if (newlySeen || hint->second == identity) {
            ++m_identityProbes;
            hint->second = LocalStorage::observeIdentity(documentListIoPath(path));
            if (!stop.stop_requested() && hint->second == identity)
                return &path;
        }
    }
    return nullptr;
}

void DocumentListMerge::readLocalCandidate(std::stop_token stop, bool deduplicate) {
    // 候选身份与正文取自同一句柄。再次核验先释放旧正文，避免驻留两份结果。
    m_pending->loaded = std::optional<LoadedData>{};
    m_pending->observation = {};
    m_pending->duplicateOf.reset();
    m_pending->identityRevision = currentIdentityRevision();
    auto loaded = LocalStorage::readObserved(
        documentListIoPath(m_entries[m_next].path), std::nullopt,
        [&](const LocalFileObservation& observed) {
            if (deduplicate && observed.identity) {
                if (const auto* matching = matchKnown(*observed.identity, stop)) {
                    m_pending->duplicateOf = *matching;
                    return false;
                }
            }
            return true;
        }, stop);
    if (loaded) {
        m_pending->observation = std::move(loaded->observation);
        if (loaded->bodyError)
            m_pending->loaded = std::unexpected(std::move(*loaded->bodyError));
        else
            m_pending->loaded = std::move(loaded->data);
    } else {
        m_pending->loaded = std::unexpected(std::move(loaded.error()));
    }
}

void DocumentListMerge::read(std::stop_token stop) {
    readNext(m_known, stop);
}

void DocumentListMerge::readNext(std::vector<std::filesystem::path> known, std::stop_token stop) {
    if (empty() || ready() || stop.stop_requested())
        return;
    m_known = std::move(known);
    const auto& entry = m_entries[m_next];
    m_pending.emplace();
    if (hasExactListPath(m_known, entry.path))
        return;
    if (m_detachable || dynamic_cast<const LocalStorage*>(entry.storage)) {
        readLocalCandidate(stop);
    } else if (entry.storage) {
        auto loaded = entry.storage->read(entry.path, std::nullopt);
        if (loaded)
            m_pending->loaded = std::optional<LoadedData>{std::move(*loaded)};
        else
            m_pending->loaded = std::unexpected(std::move(loaded.error()));
    } else {
        m_pending->loaded = std::unexpected(
            StorageError{StorageErrorKind::UnsupportedScheme, L"不支持的存储类型。"});
    }
}

bool DocumentListMerge::needsIdentityRecheck(const std::vector<std::filesystem::path>& known) const {
    if (empty() || !m_pending || !m_pending->observation.identity
        || !m_pending->loaded || hasExactListPath(known, m_entries[m_next].path))
        return false;
    const bool mutated = m_pending->identityRevision != currentIdentityRevision();
    if (m_pending->duplicateOf)
        return !m_pending->identityRechecked || mutated
            || !hasExactListPath(known, *m_pending->duplicateOf);
    if (m_pending->identityRechecked) return false;
    if (mutated) return true;
    if (std::equal(known.begin(), known.end(), m_known.begin(), m_known.end(),
                  [](const auto& a, const auto& b) { return a.native() == b.native(); }))
        return false;
    return std::any_of(known.begin(), known.end(),
                       [&](const auto& path) { return !hasExactListPath(m_known, path); });
}

void DocumentListMerge::recheckIdentities(std::vector<std::filesystem::path> known,
                                          std::stop_token stop) {
    if (stop.stop_requested() || !needsIdentityRecheck(known))
        return;
    m_known = std::move(known);
    const bool deduplicate = !m_pending->identityRechecked;
    m_pending->identityRechecked = true;
    // 若核验后又有应用内改名/保存或见证标签消失，直接读正文保留，
    // 不再尝试依据别名丢弃，因此最多一次核验 + 一次保守读取。
    readLocalCandidate(stop, deduplicate);
}

std::vector<OpenError> DocumentManager::appendDocumentList(DocumentListMerge batch) {
    std::vector<OpenError> failures;
    const auto before = m_documents.size();
    const auto publish = [&] {
        if (m_documents.size() == before) return;
        documentsChanged.emit();
        if (!m_activeDocument) setActiveDocument(m_documents[before].get());
    };
    try {
        while (!batch.empty()) {
            const auto known = documentListKnownPaths();
            if (!batch.ready()) batch.readNext(known);
            if (batch.needsIdentityRecheck(known))
                batch.recheckIdentities(known); // 同步入口，仅供非 UI 调用
            for (auto& error : appendDocumentListStep(batch, known, {}, false))
                failures.push_back(std::move(error));
        }
    } catch (...) { publish(); throw; }
    publish();
    return failures;
}

std::vector<OpenError> DocumentManager::appendDocumentListStep(
    DocumentListMerge& batch, const std::vector<std::filesystem::path>& known,
    const std::function<void(Document&, const std::optional<FileStatSample>&)>& beforeAdded,
    bool publish) {
    if (!batch.ready() || batch.empty() || batch.needsIdentityRecheck(known))
        return {};
    auto pending = std::move(*batch.m_pending);
    batch.m_pending.reset();
    const auto& path = batch.m_entries[batch.m_next++].path;
    if (hasExactListPath(known, path))
        return {};
    if (!pending.loaded) {
        auto message = std::move(pending.loaded.error().message);
        if (message.empty()) message = L"无法读取文件内容。";
        return {{path, std::move(message)}};
    }
    if (*pending.loaded) {
        if (pending.identityRevision == batch.currentIdentityRevision()
            && pending.identityRevision == batch.m_hintRevision)
            batch.m_identityHints.insert_or_assign(path, pending.observation.identity);
        insertListDocument(path, std::move(**pending.loaded), m_documents.size(), true,
                           [&](Document& doc) { if (beforeAdded) beforeAdded(doc, pending.observation.stat); },
                           publish);
    }
    return {};
}

Document* DocumentManager::insertListDocument(const std::filesystem::path& url, LoadedData data,
                                               std::size_t index, bool activateIfNone,
                                               const std::function<void(Document&)>& configure, bool publish) {
    auto doc = std::make_unique<Document>(L"");
    doc->applyLoadedState(preferredPath(url), std::move(data.content),
                          data.lineEnding, data.encoding, data.hasBom);
    doc->markFromDocumentList();
    Document* const raw = doc.get();
    m_documents.reserve(m_documents.size() + 1);
    if (configure)
        configure(*raw);
    wireDocumentCallbacks(raw);
    index = (std::min)(index, m_documents.size());
    m_documents.insert(m_documents.begin() + static_cast<std::ptrdiff_t>(index), std::move(doc));
    if (publish) {
        documentsChanged.emit();
        if (activateIfNone && !m_activeDocument)
            setActiveDocument(raw);
    }
    return raw;
}

std::expected<Document*, OpenError>
DocumentManager::openPath(const std::filesystem::path& rawPath, std::optional<TextEncoding> forced) {
    // 入口归一须在查重/存储分发之前：正斜杠形态的已打开文件能正确激活已有文档，
    // 且新建文档的 url 直接以反斜杠形态落内存
    const std::filesystem::path path = preferredPath(rawPath);
    if (path.empty())
        return nullptr; // 空路径（非法输入）：跳过，不误激活未命名文档、不报错中断

    if (Document* existing = documentForPath(path)) {
        // 重复打开同一路径：激活已有文档，不新建（编码不变更——已在打开的文档以现状为准）
        setActiveDocument(existing);
        return existing;
    }

    DocumentStorage* storage = storageForUrl(path);
    if (!storage)
        return std::unexpected(OpenError{path, L"不支持的存储类型：" + path.wstring()});

    auto loaded = storage->read(path, forced);
    if (!loaded)
        return std::unexpected(OpenError{path, loaded.error().message});

    auto doc = std::make_unique<Document>(L"");
    doc->applyLoadedState(path, std::move(loaded->content), loaded->lineEnding, loaded->encoding,
                          loaded->hasBom);
    m_listIdentityRevision->fetch_add(1, std::memory_order_release);
    return appendDocument(std::move(doc));
}

Document* DocumentManager::appendDocument(std::unique_ptr<Document> doc) {
    Document* raw = doc.get();
    wireDocumentCallbacks(raw);
    m_documents.push_back(std::move(doc));
    documentsChanged.emit();
    setActiveDocument(raw); // 新建/打开即激活
    return raw;
}

void DocumentManager::wireDocumentCallbacks(Document* doc) {
    // Document 单订阅回调 → 管理器多播事件按文档转发（M2-B UI / M4 草稿订阅）
    doc->onContentChanged = [this, doc] { documentContentChanged.emit(doc); };
    doc->onModifiedChanged = [this, doc] { documentModifiedChanged.emit(doc); };
    doc->onMetadataChanged = [this, doc] { documentMetadataChanged.emit(doc); };
}

void DocumentManager::finishInPlaceSave(Document* doc) {
    m_listIdentityRevision->fetch_add(1, std::memory_order_release);
    // 写盘已完成；交接通知失败也不能改变正文保存的结果。
    try {
        documentSavedInPlace.emit(*doc);
    } catch (...) {
        // 清脏时仍按正常流程处理本标签缓存，未交接的旧版本保留。
    }
    doc->markSaved();
}

std::expected<void, StorageError> DocumentManager::save(Document* doc) {
    if (!doc)
        return std::unexpected(StorageError{StorageErrorKind::InvalidUrl, L"文档对象无效"});
    const std::filesystem::path& url = doc->url();
    if (url.empty())
        return std::unexpected(
            StorageError{StorageErrorKind::InvalidUrl, L"文档尚未保存到磁盘，请先另存为"});

    DocumentStorage* storage = storageForUrl(url);
    if (!storage)
        return std::unexpected(
            StorageError{StorageErrorKind::UnsupportedScheme,
                         L"不支持的存储类型：" + url.wstring()});

    auto written =
        storage->write(url, doc->content(), doc->encoding(), doc->hasBom(), doc->lineEnding());
    if (!written)
        return std::unexpected(written.error());
    finishInPlaceSave(doc);
    return {};
}

SaveAsResult DocumentManager::saveAs(Document* doc, const std::filesystem::path& rawPath) {
    // 入口归一：后续 shadowed 查重与 applyLoadedState/setUrl 自然使用归一值
    const std::filesystem::path path = preferredPath(rawPath);
    if (!doc || path.empty())
        return SaveAsResult{false, StorageError{StorageErrorKind::InvalidUrl, L"另存路径无效"}};

    DocumentStorage* storage = storageForUrl(path);
    if (!storage) {
        return SaveAsResult{false, StorageError{StorageErrorKind::UnsupportedScheme,
                                                L"不支持的存储类型：" + path.wstring()}};
    }

    // 另存按 doc 当前编码与 BOM 状态写出（未命名文档经 saveWithEncoding 设过编码后
    // 走此路径，BOM 取历史值）；遮蔽目标须在 setUrl 前定位（此后 doc 自身 url 即目标）
    const TextEncoding encoding = doc->encoding();
    Document* shadowed = documentForPath(path);

    auto written =
        storage->write(path, doc->content(), encoding, doc->hasBom(), doc->lineEnding());
    if (!written)
        return SaveAsResult{false, written.error()};

    m_listIdentityRevision->fetch_add(1, std::memory_order_release);
    doc->setUrl(path); // displayName 随 url 更新
    doc->markSaved();  // 写盘成功：基线重置（清脏）

    if (shadowed && shadowed != doc) {
        // 遮蔽重载（DEC-008）：磁盘刚被本内容覆盖，按刚写出的编码强制重读
        //（不自动识别：刚写盘字节编码已知，重识别存在 GBK 误判 UTF-8 风险），
        // 只同步内容与元数据（不动光标），被遮蔽文档随后恢复干净态
        auto reloaded = storage->read(path, encoding);
        if (!reloaded)
            return SaveAsResult{true, reloaded.error()};
        shadowed->applyLoadedState(path, std::move(reloaded->content), reloaded->lineEnding,
                                   reloaded->encoding, reloaded->hasBom);
    }
    return SaveAsResult{true, std::nullopt};
}

std::expected<void, StorageError> DocumentManager::rename(Document* doc,
                                                          const std::filesystem::path& rawNewPath) {
    // 入口归一：同路径 no-op 判断（lexically_normal/equivalent）不受影响——
    // lexically_normal 本身归一分隔符；归一后 setUrl 落反斜杠形态
    const std::filesystem::path newPath = preferredPath(rawNewPath);
    if (!doc || doc->url().empty() || newPath.empty())
        return std::unexpected(
            StorageError{StorageErrorKind::InvalidUrl, L"重命名路径无效"});

    const std::filesystem::path& url = doc->url();

    // 同路径（词法等价，或指向同一文件——如大小写/相对写法差异）→ no-op 成功；
    // equivalent 对不存在的路径报错（error_code 不抛），此时交由后续 move 判定
    if (newPath.lexically_normal() == url.lexically_normal())
        return {};
    std::error_code ec;
    if (std::filesystem::equivalent(url, newPath, ec))
        return {};

    // 目标是其他已打开文档的 url：直接拒绝（避免同路径双开歧义；不同于另存为
    // 的遮蔽重载——重命名无内容写盘，拒绝更安全直观）
    if (Document* occupied = documentForPath(newPath); occupied && occupied != doc)
        return std::unexpected(
            StorageError{StorageErrorKind::AlreadyExists,
                         L"该文件已在其他标签页打开：" + newPath.wstring()});

    DocumentStorage* storage = storageForUrl(newPath);
    if (!storage) {
        return std::unexpected(StorageError{StorageErrorKind::UnsupportedScheme,
                                            L"不支持的存储类型：" + newPath.wstring()});
    }

    auto moved = storage->move(url, newPath);
    if (!moved)
        return std::unexpected(moved.error()); // 失败透传（目标占用/源缺失/权限等）

    m_listIdentityRevision->fetch_add(1, std::memory_order_release);
    /// 仅更新 url：displayName 随之，setUrl 触发 onMetadataChanged → 上层自动
    /// 刷新 Tab/标题/状态栏/会话记忆（代码着色：生效语言按 url 计算属性，
    /// 换扩展名时调用方经同一通知链自动重识别——与 saveAs 同语义）。不动
    /// 内容/编码/换行/BOM/光标/手动语言，不
    /// markSaved——磁盘旧内容随文件改名，内存修改仍脏，随后 save 写入新路径
    doc->setUrl(newPath);
    return {};
}

void DocumentManager::close(std::size_t index) {
    if (index >= m_documents.size())
        return;
    Document* doc = m_documents[index].get();
    Document* prev = index > 0 ? m_documents[index - 1].get() : nullptr;
    Document* next =
        index + 1 < m_documents.size() ? m_documents[index + 1].get() : nullptr;

    // 先移出列表（集合变更），再发 documentClosed（订阅者仍可安全访问 doc——
    // 草稿清理需读 uid），unique_ptr 持有至函数返回才析构
    std::unique_ptr<Document> held = std::move(m_documents[index]);
    m_documents.erase(m_documents.begin() + static_cast<std::ptrdiff_t>(index));
    documentClosed.emit(doc);
    documentsChanged.emit();
    if (m_activeDocument == doc)
        setActiveDocument(prev ? prev : next); // 优先前一个，其次后一个，无则置空
}

void DocumentManager::closeDocument(Document* doc) {
    const auto it = std::find_if(m_documents.cbegin(), m_documents.cend(),
                                 [doc](const std::unique_ptr<Document>& d) { return d.get() == doc; });
    if (it != m_documents.cend())
        close(static_cast<std::size_t>(it - m_documents.cbegin()));
}

std::expected<void, StorageError> DocumentManager::reloadWithEncoding(Document* doc,
                                                                      TextEncoding encoding) {
    // 委托 reloadInternal（语义与既有实现完全一致：换行重探测/不置脏/光标钳制）
    return reloadInternal(doc, encoding, L"文档尚未保存到磁盘，无法按编码重新加载");
}

std::expected<void, StorageError> DocumentManager::reloadFromDisk(Document* doc) {
    // 外部改动自动重载（DEC-003）：编码自动识别（forced = nullopt——存储层
    // BOM → 严格 UTF-8 校验 → GBK 识别链，与 openPath 默认语义一致）
    return reloadInternal(doc, std::nullopt, L"文档尚未保存到磁盘，无法重新加载");
}

// reloadWithEncoding / reloadFromDisk 共用实现（forced = nullopt 即自动识别）：
// 语义见头文件两者注释（换行重探测/不置脏/光标钳制/事件传播——applyLoadedState 链）
std::expected<void, StorageError> DocumentManager::reloadInternal(
    Document* doc, std::optional<TextEncoding> forced, const wchar_t* invalidUrlMessage) {
    if (!doc)
        return std::unexpected(StorageError{StorageErrorKind::InvalidUrl, L"文档对象无效"});
    const std::filesystem::path& url = doc->url();
    if (url.empty()) {
        return std::unexpected(StorageError{
            StorageErrorKind::InvalidUrl, invalidUrlMessage});
    }

    DocumentStorage* storage = storageForUrl(url);
    if (!storage) {
        return std::unexpected(StorageError{StorageErrorKind::UnsupportedScheme,
                                            L"不支持的存储类型：" + url.wstring()});
    }

    auto loaded = storage->read(url, forced);
    if (!loaded) {
        // 读取失败：保留原文档内容（不产生半更新状态）
        return std::unexpected(loaded.error());
    }

    // 刷新内容/换行/编码/BOM（不置脏、不动光标），随后把光标钳制到新内容长度内
    //（光标为字节偏移，见 Document::cursorPosition）
    const std::size_t newLength = loaded->content.size();
    doc->applyLoadedState(url, std::move(loaded->content), loaded->lineEnding, loaded->encoding,
                          loaded->hasBom);
    if (doc->cursorPosition() > static_cast<int>(newLength))
        doc->setCursorPosition(static_cast<int>(newLength));
    return {};
}

std::expected<void, StorageError> DocumentManager::saveWithEncoding(Document* doc,
                                                                    TextEncoding encoding) {
    if (!doc)
        return std::unexpected(StorageError{StorageErrorKind::InvalidUrl, L"文档对象无效"});

    const TextEncoding previous = doc->encoding();
    doc->setEncoding(encoding); // 先设编码：未命名文档也要携带（后续另存为按此编码写出）

    const std::filesystem::path& url = doc->url();
    if (url.empty())
        return std::unexpected(StorageError{
            StorageErrorKind::InvalidUrl,
            L"文档尚未保存到磁盘，请先另存为"}); // 编码已设置并保留（旧语义），UI 转另存为

    DocumentStorage* storage = storageForUrl(url);
    if (!storage) {
        doc->setEncoding(previous); // 回滚：保存未发生，编码标记不得误导状态栏
        return std::unexpected(StorageError{StorageErrorKind::UnsupportedScheme,
                                            L"不支持的存储类型：" + url.wstring()});
    }

    // UTF-8 目标按 BOM 历史写回；GBK 目标 hasBom 由 LocalStorage 忽略
    auto written =
        storage->write(url, doc->content(), encoding, doc->hasBom(), doc->lineEnding());
    if (!written) {
        doc->setEncoding(previous); // 回滚（GBK 不可编码等失败时编码标记不产生误导）
        return std::unexpected(written.error()); // 磁盘未被触碰，基线不更新、脏标记保留
    }
    finishInPlaceSave(doc);
    return {};
}

Document* DocumentManager::documentForPath(const std::filesystem::path& path) const {
    if (path.empty())
        return nullptr; // 空 path 不对应任何文档（未命名文档不可按空 path 检索）
    const std::filesystem::path normalized = path.lexically_normal();
    for (const auto& doc : m_documents) {
        if (doc->url().lexically_normal() == normalized)
            return doc.get();
    }
    return nullptr;
}

bool DocumentManager::hasUnsavedChanges() const {
    return std::any_of(m_documents.cbegin(), m_documents.cend(),
                       [](const std::unique_ptr<Document>& doc) { return doc->modified(); });
}

void DocumentManager::registerFormat(DocumentFormat& format) {
    // 警告：注册恒匹配格式会遮蔽其后注册的具体格式（formatForUrl 仅跳过内置兜底）
    if (std::find(m_formats.begin(), m_formats.end(), &format) != m_formats.end())
        return; // 重复注册忽略
    m_formats.push_back(&format);
}

DocumentFormat* DocumentManager::formatForPath(const std::filesystem::path& path) const {
    const std::wstring fileName = path.filename().wstring();
    // 兜底格式最后生效：必须先让具体格式参与匹配，否则后注册的扩展格式永远不可达
    for (const DocumentFormat* format : m_formats) {
        if (format == m_plainTextFormat)
            continue; // 跳过兜底格式
        if (format->matchesFileName(fileName))
            return const_cast<DocumentFormat*>(format);
    }
    return m_plainTextFormat; // 无具体格式命中：兜底为纯文本（可能为 nullptr，未注册时）
}

std::vector<std::wstring> DocumentManager::nameFilters() const {
    std::vector<std::wstring> filters;
    for (const DocumentFormat* format : m_formats) {
        for (const std::wstring& filter : format->nameFilters()) {
            if (std::find(filters.begin(), filters.end(), filter) == filters.end())
                filters.push_back(filter); // 保序去重
        }
    }
    return filters;
}

void DocumentManager::registerStorage(DocumentStorage& storage) {
    if (std::find(m_storages.begin(), m_storages.end(), &storage) != m_storages.end())
        return;
    m_storages.push_back(&storage);
}

DocumentStorage* DocumentManager::storageForUrl(const std::filesystem::path& path) const {
    for (DocumentStorage* storage : m_storages) {
        if (storage->supports(path))
            return storage;
    }
    return nullptr; // 未注册 scheme：调用方报「不支持的存储类型」
}

} // namespace core
