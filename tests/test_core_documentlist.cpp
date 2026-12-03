#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <latch>
#include <memory>
#include <semaphore>
#include <set>
#include <sstream>
#include <thread>

#include "core/documentlist.h"
#include "core/documentmanager.h"
#include "core/localstorage.h"
#include "test_core_common.h"

namespace {
namespace fs = std::filesystem;
using namespace core;

std::string listJson(const std::vector<fs::path>& paths, int version = 1) {
    std::ostringstream json;
    json << R"({"format":"qcnote-document-list","version":)" << version << R"(,"paths":[)";
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i != 0) json << ',';
        json << std::quoted(wideToUtf8(paths[i].native()));
    }
    return json.str() + "]}";
}

class CountingStorage : public DocumentStorage {
public:
    mutable std::vector<fs::path> reads;
    mutable int selections = 0;
    std::wstring scheme() const override { return L"file"; }
    bool supports(const fs::path&) const override { ++selections; return true; }
    std::expected<LoadedData, StorageError> read(const fs::path& path,
                                                std::optional<TextEncoding>) const override {
        reads.push_back(path);
        return LoadedData{"injected"};
    }
    std::expected<void, StorageError> write(const fs::path&, const std::string&, TextEncoding,
                                            bool, LineEnding) const override {
        return std::unexpected(StorageError{StorageErrorKind::WriteFailed, L"读测试"});
    }
};

class GatedStorage final : public CountingStorage {
public:
    mutable std::binary_semaphore entered{0};
    mutable std::latch release{1};
    std::expected<LoadedData, StorageError> read(const fs::path& path,
                                                std::optional<TextEncoding> forced) const override {
        if (reads.empty()) {
            entered.release();
            release.wait();
        }
        return CountingStorage::read(path, forced);
    }
};
} // namespace

TEST_CASE("文档列表保存：标签顺序、UTF-8 路径、仅快照且跳过无路径", "[core][documentlist]") {
    testutil::TempDir dir(L"list-save");
    const auto a = dir.file(L"中文 文档🌱.md");
    const auto b = dir.file(L"next.json");
    const auto destination = dir.file(L"工作 清单.qcnote-list");
    testutil::writeBytes(a, "disk-content-marker");
    testutil::writeBytes(b, "second-disk-content");
    DocumentManager manager;
    REQUIRE(manager.openPath(a).has_value());
    Document* const dirty = manager.activeDocument();
    dirty->setContent("dirty-content-marker");
    const auto untitled = manager.newDocument();
    untitled->setContent("unsaved-content-marker");
    REQUIRE(manager.openPath(b).has_value());
    manager.moveDocument(2, 0);
    manager.setActiveDocument(dirty);

    const auto snapshot = manager.snapshotDocumentList();
    REQUIRE((snapshot.paths == std::vector<fs::path>{b, a})); // Catch2 不把含补充字符的路径转为 ACP。
    CHECK(snapshot.skippedNoPath == 1);
    REQUIRE(writeDocumentList(destination, snapshot.paths).has_value());
    const auto bytes = testutil::readBytes(destination);
    CHECK(isValidUtf8(bytes));
    CHECK(bytes.find("qcnote-document-list") != std::string::npos);
    CHECK(bytes.find("中文 文档🌱.md") != std::string::npos);
    CHECK(bytes.find("new-") == std::string::npos);
    CHECK(bytes.find("content-marker") == std::string::npos);
    CHECK(bytes.find("second-disk-content") == std::string::npos);
    const auto decoded = DocumentList::read(destination);
    REQUIRE(decoded.has_value());
    CHECK((decoded->paths() == snapshot.paths));
    CHECK_FALSE(decoded->hasUncPaths());
    CHECK(testutil::readBytes(a) == "disk-content-marker");
    CHECK(testutil::readBytes(b) == "second-disk-content");
    CHECK(manager.documentCount() == 3);
    CHECK(manager.activeDocument() == dirty);
    CHECK(dirty->content() == "dirty-content-marker");
    CHECK(dirty->modified());
    CHECK(untitled->modified());

    DocumentManager noPaths;
    noPaths.newDocument();
    const auto empty = noPaths.snapshotDocumentList();
    CHECK(empty.skippedNoPath == 1);
    const auto rejected = dir.file(L"empty.qcnote-list");
    CHECK_FALSE(writeDocumentList(rejected, empty.paths).has_value());
    CHECK_FALSE(fs::exists(rejected));
}

TEST_CASE("文档列表合并：去重、失败汇总、只按序追加、活动项和脏文档原样", "[core][documentlist]") {
    testutil::TempDir dir(L"list-merge");
    const auto existing = dir.file(L"exist.txt");
    const auto a = dir.file(L"新 项.json");
    const auto b = dir.file(L"after.md");
    const auto missing1 = dir.file(L"missing one.txt");
    const auto missing2 = dir.file(L"不存在.log");
    testutil::writeBytes(existing, "disk");
    testutil::writeBytes(a, "alpha");
    testutil::writeBytes(b, "beta");
    const auto source = dir.file(L"merge.qcnote-list");
    testutil::writeBytes(source, listJson({missing1, existing, dir.path / L".\\EXIST.TXT",
        a, dir.path / L"fake\\..\\新 项.JSON", missing2, b}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());

    DocumentManager manager;
    Document* dirty = nullptr;
    Document* draft = nullptr;
    SECTION("已有活动项不变") {
        REQUIRE(manager.openPath(existing).has_value());
        dirty = manager.activeDocument();
        dirty->setContent("unwritten");
        dirty->setCursorPosition(3);
        draft = manager.newDocument();
        draft->setContent("draft");
        manager.setActiveDocument(dirty);
    }
    SECTION("没有活动项时跳过失败并激活首个成功项") {
    }
    const auto before = manager.documents();
    int activationEvents = 0;
    manager.activeDocumentChanged.subscribe([&] { ++activationEvents; });
    auto batch = manager.prepareDocumentListMerge(*list, true);
    REQUIRE(batch.has_value());
    REQUIRE_FALSE(batch->empty());
    std::jthread worker([&] { batch->read(); });
    worker.join();
    CHECK(manager.documents() == before);
    CHECK(manager.activeDocument() == dirty);
    const auto failures = manager.appendDocumentList(std::move(*batch));
    REQUIRE(failures.size() == 2);
    CHECK(failures[0].path == missing1);
    CHECK(failures[1].path == missing2);
    CHECK_FALSE(failures[0].message.empty());
    CHECK_FALSE(failures[1].message.empty());

    const auto after = manager.documents();
    const auto first = before.size();
    // 无既有页时从清单读取原路径，不依赖底层目录对大小写别名的行为。
    REQUIRE(after.size() == first + (dirty ? 2 : 3));
    CHECK(std::equal(before.begin(), before.end(), after.begin()));
    CHECK(after[after.size() - 2]->url() == a);
    CHECK(after.back()->url() == b);
    CHECK(after[after.size() - 2]->content() == "alpha");
    CHECK(after.back()->content() == "beta");
    if (dirty) {
        CHECK(manager.activeDocument() == dirty);
        CHECK(activationEvents == 0);
        CHECK(dirty->content() == "unwritten");
        CHECK(dirty->cursorPosition() == 3);
        CHECK(dirty->modified());
        REQUIRE(draft != nullptr);
        CHECK(draft->content() == "draft");
        CHECK(draft->modified());
    } else {
        CHECK(manager.activeDocument() == after.front());
        CHECK(activationEvents == 1);
        CHECK(manager.activeDocument()->content() == "disk");
    }
}

TEST_CASE("文档列表导入：整个清单检验、边界及坏末项无部分读取", "[core][documentlist]") {
    testutil::TempDir dir(L"list-validate");
    const auto source = dir.file(L"invalid.qcnote-list");
    const fs::path first(L"C:\\list-test\\ok.txt");
    CountingStorage storage;
    DocumentManager manager(false);
    manager.registerStorage(storage);
    const auto active = manager.newDocument();
    active->setContent("keep");

    const auto assertRejected = [&](const std::string& json) {
        testutil::writeBytes(source, json);
        const auto list = DocumentList::read(source);
        CHECK_FALSE(list.has_value());
        if (list) {
            auto batch = manager.prepareDocumentListMerge(*list, true);
            if (batch) {
                batch->read();
                (void)manager.appendDocumentList(std::move(*batch));
            }
        }
        CHECK(storage.reads.empty());
        CHECK(manager.documentCount() == 1);
        CHECK(manager.activeDocument() == active);
        CHECK(active->content() == "keep");
        CHECK(active->modified());
    };
    SECTION("非法路径、非字符串、未支持版本、额外键、重复键、损坏 JSON/UTF-8") {
        for (const auto* invalid : {L"relative.txt", L"X:relative.txt", L"\\relative.txt",
             L"\\\\?\\C:\\device.txt", L"\\\\.\\C:\\device.txt", L"C:\\a.txt:stream",
             L"C:\\..\\escape.txt", L"C:\\NUL.txt", L"C:\\bad. ", L"\\\\host\\pipe\\named"}) {
            CAPTURE(invalid);
            assertRejected(listJson({first, invalid}));
        }
        const auto base = listJson({first});
        assertRejected(base.substr(0, base.size() - 2) + R"(,42]})");
        assertRejected(base.substr(0, base.size() - 2) + R"(,"C:\\bad\u0000name"]})");
        assertRejected(base + std::string("\0trailing", 9));
        assertRejected(base + "\xFF");
        assertRejected(base.substr(0, base.size() - 1));
        assertRejected(base.substr(0, base.size() - 1) + R"(,"paths":[]})");
        assertRejected(base.substr(0, base.size() - 1) + R"(,"body":"text"})");
        assertRejected(listJson({first}, 2));
    }
    SECTION("512 项/1 MiB 恰好接受，超一拒绝") {
        std::vector<fs::path> paths(512, first);
        auto boundary = listJson(paths);
        boundary.resize(1024 * 1024, ' ');
        testutil::writeBytes(source, boundary);
        const auto exact = DocumentList::read(source);
        REQUIRE(exact.has_value());
        CHECK(exact->paths().size() == 512);
        assertRejected(boundary + ' ');
        paths.push_back(first);
        assertRejected(listJson(paths));
        const auto writer = dir.file(L"no-overflow.qcnote-list");
        CHECK_FALSE(writeDocumentList(writer, paths).has_value());
        fs::path longLexicalPath = LR"(C:\)";
        for (int i = 0; i < 16; ++i) longLexicalPath /= std::wstring(240, L'a');
        paths.assign(512, longLexicalPath);
        CHECK_FALSE(writeDocumentList(writer, paths).has_value());
        CHECK_FALSE(fs::exists(writer));
    }
}

TEST_CASE("文档列表导入：本地与混合清单均须许可，拒绝不选存储也不读", "[core][documentlist]") {
    testutil::TempDir dir(L"list-confirm");
    const auto local = dir.file(L"local.txt");
    const fs::path unc = LR"(\\never-resolve.invalid\share\path.txt)";
    const auto source = dir.file(L"unc.qcnote-list");
    std::vector<fs::path> paths{local};
    SECTION("纯本地") {}
    SECTION("带 UNC，许可分支也只使用注入存储") { paths.push_back(unc); }
    testutil::writeBytes(source, listJson(paths));
    CountingStorage storage;
    DocumentManager manager(false);
    manager.registerStorage(storage);
    const auto active = manager.newDocument();
    active->setContent("keep");
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    CHECK(list->hasUncPaths() == (paths.size() == 2));
    CHECK(storage.selections == 0);
    CHECK_FALSE(manager.prepareDocumentListMerge(*list, false).has_value());
    CHECK(storage.selections == 0);
    CHECK(storage.reads.empty());
    CHECK(manager.documentCount() == 1);
    CHECK(manager.activeDocument() == active);
    CHECK(active->modified());
    // 允许分支仍只使用注入存储，不会解析或访问真实 UNC。
    auto batch = manager.prepareDocumentListMerge(*list, true);
    REQUIRE(batch.has_value());
    CHECK(storage.reads.empty());
    batch->read();
    CHECK(storage.reads == std::vector<fs::path>{local});
    CHECK(manager.appendDocumentList(std::move(*batch)).empty());
    CHECK(storage.reads == paths);
    CHECK(manager.activeDocument() == active);
}

TEST_CASE("文档列表导入：超过旧 2 MiB/16 MiB 限额仍逐项读并按序提交", "[core][documentlist]") {
    testutil::TempDir dir(L"list-large-stream");
    constexpr std::size_t MiB = 1024 * 1024;
    std::string content(MiB * 2 + 1, 'x');
    std::vector<fs::path> paths;
    for (int i = 0; i < 9; ++i) {
        paths.push_back(dir.path / (L"item-" + std::to_wstring(i) + L".txt"));
        content.back() = static_cast<char>('0' + i);
        testutil::writeBytes(paths.back(), content);
    }
    const auto source = dir.file(L"large.qcnote-list");
    testutil::writeBytes(source, listJson(paths));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        REQUIRE_FALSE(batch->ready());
        const auto known = manager.documentListKnownPaths();
        std::jthread reader([&] { batch->readNext(known); });
        reader.join();
        REQUIRE(batch->ready());
        CHECK(manager.documentCount() == i);
        CHECK(manager.appendDocumentListStep(*batch, known, {}).empty());
        REQUIRE(manager.documentCount() == i + 1);
        const auto doc = manager.documentAt(i);
        CHECK(doc->url() == paths[i]);
        CHECK(doc->content().size() == content.size());
        CHECK(doc->content().back() == static_cast<char>('0' + i));
        CHECK(doc->fromDocumentList());
        CHECK(manager.activeDocument() == manager.documentAt(0));
    }
    CHECK(batch->empty());
    CHECK(manager.documentCount() * content.size() > 16 * MiB);
}

TEST_CASE("文档列表导入：读取已经进入存储，取消后晚返回结果不提交", "[core][documentlist]") {
    testutil::TempDir dir(L"list-cancel-read");
    const auto first = dir.file(L"first.txt");
    const auto second = dir.file(L"second.txt");
    const auto source = dir.file(L"cancel.qcnote-list");
    testutil::writeBytes(source, listJson({first, second}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    GatedStorage storage;
    DocumentManager manager(false);
    manager.registerStorage(storage);
    const auto active = manager.newDocument();
    active->setContent("keep");
    auto batch = manager.prepareDocumentListMerge(*list, true);
    REQUIRE(batch.has_value());
    std::jthread worker([&](std::stop_token stop) { batch->read(stop); });
    const bool reached = storage.entered.try_acquire_for(std::chrono::seconds(2));
    worker.request_stop();
    storage.release.count_down();
    worker.join();
    REQUIRE(reached);
    CHECK(storage.reads == std::vector<fs::path>{first});
    // 生产取消丢弃后台返回的批次，不调用同步便利入口（该入口会继续读完）。
    batch.reset();
    CHECK(manager.documentCount() == 1);
    CHECK(manager.activeDocument() == active);
    CHECK(active->modified());
    CHECK(active->content() == "keep");
}

TEST_CASE("文档列表导入：真实文件身份区分大小写敏感目录，晚开别名不重复",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-case");
    auto upper = dir.file(L"Case.txt").make_preferred();
    auto lower = dir.file(L"case.txt").make_preferred();
    testutil::writeBytes(upper, "upper");
    SECTION("普通目录，后台读完后普通打开另一大小写，再次确认身份") {
        const auto upperId = LocalStorage::observeIdentity(documentListIoPath(upper));
        REQUIRE(upperId.has_value());
        CHECK(LocalStorage::observeIdentity(documentListIoPath(lower)) == upperId);
        const auto source = dir.file(L"case.qcnote-list");
        testutil::writeBytes(source, listJson({lower}));
        const auto list = DocumentList::read(source);
        REQUIRE(list.has_value());
        DocumentManager manager;
        auto batch = manager.prepareDocumentListMerge(*list, true, true);
        REQUIRE(batch.has_value());
        batch->read();
        const auto opened = manager.openPath(upper);
        REQUIRE(opened.has_value());
        CHECK(batch->needsIdentityRecheck(manager.documentListKnownPaths()));
        CHECK(manager.appendDocumentList(std::move(*batch)).empty());
        REQUIRE(manager.documentCount() == 1);
        CHECK(manager.activeDocument() == *opened);
    }
    SECTION("NTFS 逐目录大小写敏感，不把两个合法文件误删为重复") {
        const auto caseDir = dir.file(L"sensitive");
        REQUIRE(fs::create_directory(caseDir));
        const HANDLE handle = CreateFileW(caseDir.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                          nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        REQUIRE(handle != INVALID_HANDLE_VALUE);
        FILE_CASE_SENSITIVE_INFO info{FILE_CS_FLAG_CASE_SENSITIVE_DIR};
        const bool enabled = SetFileInformationByHandle(handle, FileCaseSensitiveInfo, &info, sizeof(info));
        const DWORD code = enabled ? ERROR_SUCCESS : GetLastError();
        CloseHandle(handle);
        CAPTURE(code);
        if (code == ERROR_ACCESS_DENIED || code == ERROR_NOT_SUPPORTED
            || code == ERROR_INVALID_PARAMETER)
            SKIP("当前 Win32/NTFS 环境不允许设置独立测试目录大小写敏感");
        REQUIRE(enabled);
        upper = (caseDir / L"Case.txt").make_preferred();
        lower = (caseDir / L"case.txt").make_preferred();
        testutil::writeBytes(upper, "upper");
        testutil::writeBytes(lower, "lower");
        REQUIRE(testutil::readBytes(upper) == "upper");
        REQUIRE(testutil::readBytes(lower) == "lower");
        const auto upperId = LocalStorage::observeIdentity(documentListIoPath(upper));
        const auto lowerId = LocalStorage::observeIdentity(documentListIoPath(lower));
        REQUIRE(upperId.has_value());
        REQUIRE(lowerId.has_value());
        CHECK(upperId != lowerId);
        const auto source = dir.file(L"case.qcnote-list");
        testutil::writeBytes(source, listJson({upper, lower}));
        const auto list = DocumentList::read(source);
        REQUIRE(list.has_value());
        DocumentManager manager;
        auto batch = manager.prepareDocumentListMerge(*list, true, true);
        REQUIRE(batch.has_value());
        batch->read();
        CHECK(manager.appendDocumentList(std::move(*batch)).empty());
        REQUIRE(manager.documentCount() == 2);
        CHECK(manager.documentAt(0)->content() == "upper");
        CHECK(manager.documentAt(1)->content() == "lower");
    }
}

TEST_CASE("文档列表：预取消拒绝采用结果，接近 MAX_PATH 的新清单可反读",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-near-limit");
    const auto local = dir.file(L"local.txt");
    constexpr std::wstring_view name = L"a.qcnote-list";
    constexpr std::size_t targetLength = MAX_PATH - 2;
    const auto length = dir.path.native().size();
    REQUIRE(length + name.size() + 2 < targetLength);
    const auto nested = dir.path / std::wstring(targetLength - length - name.size() - 2, L'x');
    REQUIRE(fs::create_directory(nested));
    const auto target = nested / name;
    REQUIRE(target.native().size() == targetLength);
    std::stop_source stop;
    REQUIRE(stop.request_stop());
    CHECK_FALSE(writeDocumentList(target, {local}, stop.get_token()).has_value());
    CHECK(testutil::entryCount(nested) == 0);
    REQUIRE(writeDocumentList(target, {local}).has_value());
    CHECK(testutil::entryCount(nested) == 1);
    const auto list = DocumentList::read(target);
    REQUIRE(list.has_value());
    CHECK(list->paths() == std::vector<fs::path>{local});
    CountingStorage storage;
    DocumentManager manager(false);
    manager.registerStorage(storage);
    auto batch = manager.prepareDocumentListMerge(*list, true);
    REQUIRE(batch.has_value());
    batch->read(stop.get_token());
    CHECK(storage.reads.empty());
    CHECK_FALSE(batch->ready());
    CHECK(manager.appendDocumentListStep(*batch, {}, {}).empty());
    CHECK(manager.documentCount() == 0);
}

TEST_CASE("文档列表合并：同卷硬链接对已有标签和同批标签均按身份去重",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-hardlink");
    const auto original = dir.file(L"original.txt").make_preferred();
    const auto alias = dir.file(L"other-name.txt").make_preferred();
    const auto distinct = dir.file(L"equal-bytes-distinct.txt").make_preferred();
    testutil::writeBytes(original, "body");
    testutil::writeBytes(distinct, "body");
    REQUIRE(CreateHardLinkW(alias.c_str(), original.c_str(), nullptr));
    const auto originalId = LocalStorage::observeIdentity(documentListIoPath(original));
    REQUIRE(originalId.has_value());
    CHECK(LocalStorage::observeIdentity(documentListIoPath(alias)) == originalId);
    const auto distinctId = LocalStorage::observeIdentity(documentListIoPath(distinct));
    REQUIRE(distinctId.has_value());
    CHECK(distinctId != originalId);

    const auto source = dir.file(L"identity.qcnote-list");
    testutil::writeBytes(source, listJson({alias, distinct, original}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    Document* ordinary = nullptr;
    SECTION("已有原始标签，其硬链接不再打开") {
        auto existing = manager.openPath(original);
        REQUIRE(existing.has_value());
        ordinary = *existing;
        ordinary->setContent("dirty");
    }
    SECTION("同批先打开别名，之后遇原始路径去重") {}
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    CHECK(manager.appendDocumentList(std::move(*batch)).empty());
    REQUIRE(manager.documentCount() == 2);
    CHECK(manager.documentAt(1)->url() == distinct);
    CHECK(manager.documentAt(0)->url() == (ordinary ? original : alias));
    CHECK(manager.activeDocument()->content() == (ordinary ? "dirty" : "body"));
    CHECK(manager.activeDocument()->modified() == (ordinary != nullptr));
}

TEST_CASE("逐项清单中已提交页原位保存换文件身份，尚未打开的旧硬链接应保留",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-replaced-id");
    const auto primary = dir.file(L"primary.txt").make_preferred();
    const auto alias = dir.file(L"alias.txt").make_preferred();
    testutil::writeBytes(primary, "original inode body");
    REQUIRE(CreateHardLinkW(alias.c_str(), primary.c_str(), nullptr));
    const auto before = LocalStorage::observeIdentity(documentListIoPath(primary));
    REQUIRE(before.has_value());
    REQUIRE(LocalStorage::observeIdentity(documentListIoPath(alias)) == before);
    const auto source = dir.file(L"replacement.qcnote-list");
    testutil::writeBytes(source, listJson({primary, alias}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    batch->read();
    REQUIRE(manager.appendDocumentListStep(*batch, {}, {}).empty());
    REQUIRE(manager.documentCount() == 1);
    auto* original = manager.activeDocument();
    REQUIRE(original != nullptr);
    original->setContent("new inode body");
    REQUIRE(manager.save(original).has_value());
    const auto after = LocalStorage::observeIdentity(documentListIoPath(primary));
    REQUIRE(after.has_value());
    REQUIRE(after != before);
    REQUIRE(LocalStorage::observeIdentity(documentListIoPath(alias)) == before);
    CHECK(testutil::readBytes(primary) == "new inode body");
    CHECK(testutil::readBytes(alias) == "original inode body");

    const auto known = manager.documentListKnownPaths();
    batch->readNext(known);
    REQUIRE(manager.appendDocumentListStep(*batch, known, {}).empty());
    CHECK(batch->empty());
    REQUIRE(manager.documentCount() == 2);
    CHECK(manager.documentAt(1)->url() == alias);
    CHECK(manager.documentAt(1)->content() == "original inode body");
    CHECK(manager.activeDocument() == original);
}

TEST_CASE("候选拟作别名后外部换掉已开路径，提交前重新探测并读回候选",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-reprobe-id");
    const auto current = dir.file(L"opened.txt").make_preferred();
    const auto candidate = dir.file(L"alias.txt").make_preferred();
    const auto replacement = dir.file(L"external.txt").make_preferred();
    testutil::writeBytes(current, "original linked content");
    testutil::writeBytes(replacement, "replacement from outside manager");
    REQUIRE(CreateHardLinkW(candidate.c_str(), current.c_str(), nullptr));
    const auto oldId = LocalStorage::observeIdentity(documentListIoPath(candidate));
    REQUIRE(oldId.has_value());
    REQUIRE(LocalStorage::observeIdentity(documentListIoPath(current)) == oldId);

    const auto source = dir.file(L"reprobe.qcnote-list");
    testutil::writeBytes(source, listJson({candidate}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    const auto opened = manager.openPath(current);
    REQUIRE(opened.has_value());
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    const auto known = manager.documentListKnownPaths();
    std::jthread firstRead([&] { batch->readNext(known); });
    firstRead.join();
    REQUIRE(batch->ready());
    // 首轮探测确认为同一真实文件，只有候选 ID，没有正文；不能直接提交去重。
    REQUIRE(batch->needsIdentityRecheck(known));
    REQUIRE(manager.appendDocumentListStep(*batch, known, {}).empty());
    CHECK_FALSE(batch->empty());
    REQUIRE(MoveFileExW(replacement.c_str(), current.c_str(), MOVEFILE_REPLACE_EXISTING));
    const auto newId = LocalStorage::observeIdentity(documentListIoPath(current));
    REQUIRE(newId.has_value());
    REQUIRE(newId != oldId);
    REQUIRE(LocalStorage::observeIdentity(documentListIoPath(candidate)) == oldId);
    CHECK(manager.documentListKnownPaths() == known);

    std::jthread verifyAgain([&] { batch->recheckIdentities(known); });
    verifyAgain.join();
    CHECK_FALSE(batch->needsIdentityRecheck(known));
    REQUIRE(manager.appendDocumentListStep(*batch, known, {}).empty());
    CHECK(batch->empty());
    REQUIRE(manager.documentCount() == 2);
    CHECK(manager.documentAt(1)->url() == candidate);
    CHECK(manager.documentAt(1)->content() == "original linked content");
    CHECK(testutil::readBytes(current) == "replacement from outside manager");
    CHECK(manager.activeDocument() == *opened);
}

TEST_CASE("UNC 句柄名纯解析：文件标识还必须匹配共享边界及卷序列号",
          "[core][documentlist]") {
    // 仅合成字符串和 File ID，绝不把下面的路径交给文件系统。
    const auto scope = uncShareScopeFromHandlePath(LR"(\\?\UNC\TestHost\WorkShare\sub\a.txt)");
    const auto alias = uncShareScopeFromHandlePath(LR"(\\testhost\workSHARE\b.txt)");
    const auto otherShare = uncShareScopeFromHandlePath(LR"(\\testhost\another\b.txt)");
    const auto otherHost = uncShareScopeFromHandlePath(LR"(\\otherhost\workshare\b.txt)");
    REQUIRE(scope.has_value());
    CHECK(*scope == LR"(\\?\unc\testhost\workshare)");
    REQUIRE(alias == scope);
    REQUIRE(otherShare.has_value());
    REQUIRE(otherHost.has_value());
    for (const auto* unsupported : {LR"(C:\a.txt)", LR"(\\?\C:\a.txt)",
             LR"(\\.\pipe\name)", LR"(\\testhost\IPC$\a)", LR"(\\testhost\mailslot\a)",
             LR"(\\testhost\share\)", LR"(\\testhost\\a.txt)"}) {
        CHECK_FALSE(uncShareScopeFromHandlePath(unsupported).has_value());
    }
    const auto synthetic = [](const std::wstring& shared, std::uint64_t volume, unsigned char file) {
        LocalFileId id{volume, {}, shared};
        id.bytes[0] = file;
        id.bytes[15] = 17;
        return id;
    };
    const auto known = synthetic(*scope, 23, 6);
    CHECK(known == synthetic(*alias, 23, 6));
    CHECK(known != synthetic(*otherShare, 23, 6));
    CHECK(known != synthetic(*otherHost, 23, 6));
    CHECK(known != synthetic(*scope, 24, 6));
    CHECK(known != synthetic(*scope, 23, 7));
}

TEST_CASE("共享冲突阻止读取正文时，保留已取到的真实属性样本",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-observation-share");
    const auto file = dir.file(L"locked.txt").make_preferred();
    constexpr std::string_view original = "a changed file";
    testutil::writeBytes(file, original);
    const HANDLE raw = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(raw != INVALID_HANDLE_VALUE);
    std::unique_ptr<void, decltype(&CloseHandle)> locked(raw, &CloseHandle);
    const auto blocked = LocalStorage::readObserved(file, std::nullopt);
    REQUIRE(blocked.has_value());
    REQUIRE(blocked->observation.stat.has_value());
    CHECK(blocked->observation.stat->exists);
    CHECK(blocked->observation.stat->size == static_cast<long long>(original.size()));
    CHECK_FALSE(blocked->data.has_value());
    REQUIRE(blocked->bodyError.has_value());
    CHECK(blocked->bodyError->kind == StorageErrorKind::OpenFailed);
    locked.reset();
    const auto recovered = LocalStorage::readObserved(file, std::nullopt);
    REQUIRE(recovered.has_value());
    CHECK_FALSE(recovered->bodyError.has_value());
    REQUIRE(recovered->data.has_value());
    CHECK(recovered->data->content == original);
}

TEST_CASE("512 个不同 File ID 的清单保持顺序和近线性的已开路径探测",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-probe-scale");
    constexpr std::size_t existing = 12;
    constexpr std::size_t entries = 512;
    std::set<std::array<unsigned char, 16>> distinct;
    const auto fixtureFile = [&](std::wstring name) {
        auto path = (dir.path / name).make_preferred();
        testutil::writeBytes(path, "same contents, different files");
        const auto id = LocalStorage::observeIdentity(documentListIoPath(path));
        REQUIRE(id.has_value());
        REQUIRE(distinct.insert(id->bytes).second);
        return path;
    };
    DocumentManager manager;
    for (std::size_t i = 0; i < existing; ++i)
        REQUIRE(manager.openPath(fixtureFile(L"opened-" + std::to_wstring(i) + L".txt")).has_value());
    const auto active = manager.activeDocument();
    std::vector<fs::path> paths;
    for (std::size_t i = 0; i < entries; ++i)
        paths.push_back(fixtureFile(L"candidate-" + std::to_wstring(i) + L".txt"));
    REQUIRE(distinct.size() == existing + entries);
    const auto source = dir.file(L"full.qcnote-list");
    REQUIRE(writeDocumentList(source, paths).has_value());
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    for (std::size_t i = 0; i < entries; ++i) {
        const auto known = manager.documentListKnownPaths();
        batch->readNext(known);
        REQUIRE(batch->ready());
        REQUIRE_FALSE(batch->needsIdentityRecheck(known));
        REQUIRE(manager.appendDocumentListStep(*batch, known, {}).empty());
        REQUIRE(manager.documentCount() == existing + i + 1);
        CHECK(manager.documentAt(existing + i)->url() == paths[i]);
    }
    CHECK(batch->empty());
    CHECK(manager.activeDocument() == active);
    const auto probes = batch->identityProbeCount();
    CHECK(probes >= existing); // 真实的既有页已作为匹配见证候选探测。
    CHECK(probes <= 2 * (existing + entries)); // 不能退化为每条遍历打开所有已开路径。
}

TEST_CASE("别名提交前已复核又改名保存换身份，保守读取不丢旧硬链接",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-rename-id");
    const auto primary = dir.file(L"seen.txt").make_preferred();
    const auto renamed = dir.file(L"moved.txt").make_preferred();
    const auto candidate = dir.file(L"link.txt").make_preferred();
    testutil::writeBytes(primary, "old independent body");
    REQUIRE(CreateHardLinkW(candidate.c_str(), primary.c_str(), nullptr));
    const auto oldId = LocalStorage::observeIdentity(documentListIoPath(primary));
    REQUIRE(oldId.has_value());
    const auto source = dir.file(L"renamed.qcnote-list");
    REQUIRE(writeDocumentList(source, {candidate}).has_value());
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    const auto opened = manager.openPath(primary);
    REQUIRE(opened.has_value());
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    const auto known = manager.documentListKnownPaths();
    batch->readNext(known);
    REQUIRE(batch->needsIdentityRecheck(known));
    batch->recheckIdentities(known);
    REQUIRE_FALSE(batch->needsIdentityRecheck(known));
    const auto checked = batch->identityProbeCount();

    REQUIRE(manager.rename(*opened, renamed).has_value());
    (*opened)->setContent("new body at renamed path");
    REQUIRE(manager.save(*opened).has_value());
    const auto newId = LocalStorage::observeIdentity(documentListIoPath(renamed));
    REQUIRE(newId.has_value());
    REQUIRE(newId != oldId);
    REQUIRE(LocalStorage::observeIdentity(documentListIoPath(candidate)) == oldId);
    const auto nowKnown = manager.documentListKnownPaths();
    REQUIRE(batch->needsIdentityRecheck(nowKnown));
    REQUIRE(manager.appendDocumentListStep(*batch, nowKnown, {}).empty());
    CHECK_FALSE(batch->empty());
    batch->recheckIdentities(nowKnown);
    CHECK(batch->identityProbeCount() == checked); // 二次变化直接读正文，不再尝试判重。
    REQUIRE(manager.appendDocumentListStep(*batch, nowKnown, {}).empty());
    REQUIRE(batch->empty());
    REQUIRE(manager.documentCount() == 2);
    CHECK(manager.activeDocument() == *opened);
    CHECK(manager.documentAt(1)->url() == candidate);
    CHECK(manager.documentAt(1)->content() == "old independent body");
}

TEST_CASE("清单导入长正文可原位保存；共享冲突保留原字节并清理临时文件",
          "[core][documentlist]") {
    testutil::TempDir dir(L"list-long-body");
    const auto root = dir.path.make_preferred();
    REQUIRE(root.native().size() + 1 < 250);
    const auto parent = root / std::wstring(249 - root.native().size(), L'l');
    REQUIRE(parent.native().size() == 250);
    const auto parentIo = documentListIoPath(parent);
    REQUIRE(CreateDirectoryW(parentIo.c_str(), nullptr));
    const auto target = parent / L"长正文-long-original-file.txt";
    REQUIRE(target.native().size() > MAX_PATH - 1);
    const auto extended = documentListIoPath(target);
    testutil::writeBytes(extended, "old\r\n");
    REQUIRE(testutil::readBytes(extended) == "old\r\n");
    const auto source = root / L"long-body.qcnote-list";
    testutil::writeBytes(source, listJson({target}));
    const auto list = DocumentList::read(source);
    REQUIRE(list.has_value());
    DocumentManager manager;
    auto batch = manager.prepareDocumentListMerge(*list, true, true);
    REQUIRE(batch.has_value());
    CHECK(manager.appendDocumentList(std::move(*batch)).empty());
    auto doc = manager.activeDocument();
    REQUIRE(doc != nullptr);
    CHECK(doc->url().native() == target.native());
    CHECK_FALSE(doc->url().native().starts_with(L"\\\\?\\"));
    CHECK(doc->content() == "old\n");
    doc->setContent("edit\n");
    REQUIRE(manager.save(doc).has_value());
    CHECK(testutil::readBytes(extended) == "edit\r\n");
    CHECK_FALSE(doc->modified());
    CHECK(testutil::entryCount(parentIo) == 1);

    doc->setContent("must stay dirty\n");
    const HANDLE locked = CreateFileW(extended.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(locked != INVALID_HANDLE_VALUE);
    const auto denied = manager.save(doc);
    CloseHandle(locked);
    CHECK_FALSE(denied.has_value());
    CHECK(doc->modified());
    CHECK(testutil::readBytes(extended) == "edit\r\n");
    CHECK(testutil::entryCount(parentIo) == 1);
    CHECK(DeleteFileW(extended.c_str()));
    CHECK(RemoveDirectoryW(parentIo.c_str()));
}

TEST_CASE("文档列表原子发布：不覆盖、并发仅一方成功、无临时残留", "[core][documentlist]") {
    testutil::TempDir dir(L"list-publish");
    const auto destination = dir.file(L"target.qcnote-list");
    const auto a = dir.file(L"a.txt");
    const auto b = dir.file(L"b.md");
    SECTION("已有普通文件或已有清单保持字节不变") {
        testutil::writeBytes(destination, "existing non-JSON bytes");
        auto result = writeDocumentList(destination, {a});
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().kind == StorageErrorKind::AlreadyExists);
        CHECK(testutil::readBytes(destination) == "existing non-JSON bytes");
        const auto old = listJson({a});
        testutil::writeBytes(destination, old);
        result = writeDocumentList(destination, {b});
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().kind == StorageErrorKind::AlreadyExists);
        CHECK(testutil::readBytes(destination) == old);
        CHECK(testutil::entryCount(dir.path) == 1);
    }
    SECTION("无父目录时失败不留下制品") {
        const auto result = writeDocumentList(dir.path / L"missing" / destination.filename(), {a});
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().kind == StorageErrorKind::WriteFailed);
        CHECK(testutil::entryCount(dir.path) == 0);
    }
    SECTION("独立竞争方同刻开始，成功结果无半写/覆盖，目录无残留") {
        constexpr int writers = 8;
        std::latch ready(writers);
        std::latch go(1);
        std::array<std::expected<void, StorageError>, writers> results;
        std::vector<std::jthread> jobs;
        jobs.reserve(writers);
        try {
            for (int i = 0; i < writers; ++i) {
                jobs.emplace_back([&, i] {
                    ready.count_down();
                    go.wait();
                    results[i] = writeDocumentList(destination, {i % 2 == 0 ? a : b});
                });
            }
        } catch (...) {
            go.count_down(); // 创建线程中途失败也要让已启动线程退出。
            throw;
        }
        ready.wait();
        go.count_down();
        for (auto& job : jobs) job.join();
        int winners = 0;
        fs::path winningPath;
        for (int i = 0; i < writers; ++i) {
            if (results[i]) {
                ++winners;
                winningPath = i % 2 == 0 ? a : b;
            } else {
                CHECK(results[i].error().kind == StorageErrorKind::AlreadyExists);
            }
        }
        REQUIRE(winners == 1);
        const auto persisted = DocumentList::read(destination);
        REQUIRE(persisted.has_value());
        CHECK(persisted->paths() == std::vector<fs::path>{winningPath});
        CHECK(testutil::entryCount(dir.path) == 1);
    }
}
