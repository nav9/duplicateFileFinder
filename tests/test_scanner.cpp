#include <boost/test/unit_test.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

#include "core/crypto/blake3_hash.hpp"
#include "core/scan/duplicate_scanner.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {

std::ostream& operator<<(std::ostream& output, ScanPhase phase) {
    switch (phase) {
    case ScanPhase::Idle:
        return output << "Idle";
    case ScanPhase::Discovering:
        return output << "Discovering";
    case ScanPhase::Hashing:
        return output << "Hashing";
    case ScanPhase::Completed:
        return output << "Completed";
    case ScanPhase::Stopped:
        return output << "Stopped";
    }
    return output << "UnknownPhase";
}

namespace {

void writeText(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary);
    output << text;
}

const ScanRecord* findRecord(const std::vector<ScanRecord>& records,
                             const std::filesystem::path& path) {
    for (const ScanRecord& record : records) {
        if (record.path == path) {
            return &record;
        }
    }
    return nullptr;
}

bool hasTag(const std::vector<std::string>& tags, const std::string& wanted) {
    for (const std::string& tag : tags) {
        if (tag == wanted) {
            return true;
        }
    }
    return false;
}

const ScanIssue* findIssue(const std::vector<ScanIssue>& issues,
                           const std::filesystem::path& path, ScanIssueKind kind) {
    for (const ScanIssue& issue : issues) {
        if (issue.path == path && issue.kind == kind) {
            return &issue;
        }
    }
    return nullptr;
}

void replacePermissions(const std::filesystem::path& path, std::filesystem::perms permissions) {
    std::error_code error;
    std::filesystem::permissions(path, permissions, std::filesystem::perm_options::replace,
                                 error);
}

bool isRootUser() {
#if defined(__unix__) || defined(__APPLE__)
    return ::geteuid() == 0;
#else
    return false;
#endif
}

} // namespace

BOOST_AUTO_TEST_SUITE(DuplicateScannerTests)

BOOST_AUTO_TEST_CASE(scan_hashes_files_and_folders_and_counts_duplicates) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    writeText(root / "a.txt", "hello");
    writeText(root / "b.txt", "hello");
    writeText(root / "unique.txt", "other");
    writeText(root / "sub" / "c.txt", "world");
    writeText(root / "sub2" / "c.txt", "world");

    ScanControl control;
    DuplicateScanner scanner;
    std::vector<ScanPhase> phases;
    ScanProgress lastProgress;
    const ScanResult result = scanner.scan(
        {root}, control, [&](const ScanProgress& progress) {
            if (phases.empty() || phases.back() != progress.phase) {
                phases.push_back(progress.phase);
            }
            lastProgress = progress;
        });

    BOOST_CHECK(!result.stopped);
    BOOST_CHECK_EQUAL(result.fileCount, 5U);
    BOOST_CHECK_EQUAL(result.folderCount, 3U); // root, sub and sub2
    BOOST_CHECK_EQUAL(result.duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(result.duplicateFolders, 1U);
    BOOST_CHECK_EQUAL(result.records.size(), 8U);

    const ScanRecord* aRecord = findRecord(result.records, root / "a.txt");
    const ScanRecord* bRecord = findRecord(result.records, root / "b.txt");
    const ScanRecord* uniqueRecord = findRecord(result.records, root / "unique.txt");
    const ScanRecord* rootRecord = findRecord(result.records, root);
    const ScanRecord* subRecord = findRecord(result.records, root / "sub");
    const ScanRecord* sub2Record = findRecord(result.records, root / "sub2");
    BOOST_REQUIRE(aRecord != nullptr);
    BOOST_REQUIRE(bRecord != nullptr);
    BOOST_REQUIRE(uniqueRecord != nullptr);
    BOOST_REQUIRE(rootRecord != nullptr);
    BOOST_REQUIRE(subRecord != nullptr);
    BOOST_REQUIRE(sub2Record != nullptr);

    BOOST_CHECK(!aRecord->isDirectory);
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(aRecord->hash), Blake3Hasher::hashBytesHex("hello"));
    BOOST_CHECK_EQUAL(aRecord->size, 5U);
    BOOST_CHECK(!aRecord->duplicate);
    BOOST_CHECK(bRecord->duplicate);
    BOOST_CHECK(!uniqueRecord->duplicate);
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(rootRecord->hash).size(), 64U);
    BOOST_CHECK(rootRecord->isDirectory);
    BOOST_CHECK(rootRecord->hash != subRecord->hash);
    BOOST_CHECK(subRecord->hash == sub2Record->hash);

    BOOST_REQUIRE(!phases.empty());
    BOOST_CHECK(phases.front() == ScanPhase::Discovering);
    BOOST_CHECK_EQUAL(phases.back(), ScanPhase::Completed);
    BOOST_CHECK_EQUAL(lastProgress.totalFilesFound, 5U);
    BOOST_CHECK_EQUAL(lastProgress.itemsDone, lastProgress.itemsTotal);
    BOOST_CHECK_EQUAL(lastProgress.duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(lastProgress.duplicateFolders, 1U);
    BOOST_CHECK_CLOSE(lastProgress.fractionDone(), 1.0, 0.001);
    BOOST_REQUIRE_EQUAL(lastProgress.rootCounts.size(), 1U);
    BOOST_CHECK_EQUAL(lastProgress.rootCounts[0].files, 5U);
    BOOST_CHECK_EQUAL(lastProgress.rootCounts[0].folders, 3U);
}

BOOST_AUTO_TEST_CASE(folder_hash_depends_on_names_and_tree_structure) {
    test::TempDirectory temp;
    const auto left = temp.path() / "left";
    const auto right = temp.path() / "right";
    writeText(left / "file.txt", "same");
    writeText(right / "other.txt", "same");

    ScanControl control;
    DuplicateScanner scanner;
    const ScanResult result = scanner.scan({left, right}, control, {});
    const ScanRecord* leftFolder = findRecord(result.records, left);
    const ScanRecord* rightFolder = findRecord(result.records, right);
    BOOST_REQUIRE(leftFolder != nullptr);
    BOOST_REQUIRE(rightFolder != nullptr);
    BOOST_CHECK(leftFolder->hash != rightFolder->hash);
    BOOST_CHECK_EQUAL(result.duplicateFiles, 1U);
    BOOST_CHECK_EQUAL(result.duplicateFolders, 0U);
}

BOOST_AUTO_TEST_CASE(folder_properties_detect_atomic_and_html_folders) {
    test::TempDirectory temp;
    const auto gitFolder = temp.path() / "repo";
    writeText(gitFolder / ".git" / "HEAD", "ref: refs/heads/main");
    writeText(gitFolder / "code.cpp", "int main() {}");
    const auto htmlFolder = temp.path() / "site";
    writeText(htmlFolder / "index.html", "<html></html>");
    writeText(htmlFolder / "css" / "style.css", "body {}");

    ScanControl control;
    DuplicateScanner scanner;
    const ScanResult result = scanner.scan({gitFolder, htmlFolder}, control, {});

    const ScanRecord* gitRecord = findRecord(result.records, gitFolder);
    BOOST_REQUIRE(gitRecord != nullptr);
    BOOST_CHECK(gitRecord->properties.atomic);
    BOOST_CHECK(hasTag(gitRecord->properties.tags, "git"));

    const ScanRecord* htmlRecord = findRecord(result.records, htmlFolder);
    BOOST_REQUIRE(htmlRecord != nullptr);
    BOOST_CHECK(htmlRecord->properties.atomic);
    BOOST_CHECK(hasTag(htmlRecord->properties.tags, "html"));
    BOOST_CHECK(hasTag(htmlRecord->properties.tags, "html-resources"));

    FolderProperties app = detectFolderProperties("/tmp/My.app", {"Info.plist", "Contents"});
    BOOST_CHECK(app.atomic);
    BOOST_CHECK(hasTag(app.tags, "app-bundle"));

    FolderProperties project = detectFolderProperties("/tmp/proj", {"CMakeLists.txt", "src"});
    BOOST_CHECK(project.atomic);
    BOOST_CHECK(hasTag(project.tags, "project"));

    FolderProperties game = detectFolderProperties("/tmp/game", {"MyGame.uproject"});
    BOOST_CHECK(game.atomic);
    BOOST_CHECK(hasTag(game.tags, "game-project"));

    FolderProperties plain = detectFolderProperties("/tmp/plain", {"notes.txt"});
    BOOST_CHECK(!plain.atomic);
    BOOST_CHECK(plain.tags.empty());
}

BOOST_AUTO_TEST_CASE(scan_can_be_stopped_before_it_starts) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    writeText(root / "a.txt", "a");

    ScanControl control;
    control.requestStop();
    DuplicateScanner scanner;
    const ScanResult result = scanner.scan({root}, control, {});
    BOOST_CHECK(result.stopped);
    BOOST_CHECK(result.records.size() <= 1U);
}

BOOST_AUTO_TEST_CASE(scan_control_pauses_and_resumes) {
    ScanControl control;
    control.requestPause();
    BOOST_CHECK(control.paused());

    std::atomic<bool> released{false};
    std::thread worker([&] {
        const bool stop = control.checkpoint();
        released.store(!stop);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    BOOST_CHECK(!released.load());

    control.requestResume();
    worker.join();
    BOOST_CHECK(released.load());
    BOOST_CHECK(!control.paused());

    control.requestStop();
    BOOST_CHECK(control.checkpoint());
    BOOST_CHECK(control.stopRequested());
}

BOOST_AUTO_TEST_CASE(scan_records_round_trip_through_a_file) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    writeText(root / ".git" / "config", "[core]");
    writeText(root / "data.bin", "payload");

    DuplicateScanner scanner;
    ScanControl control;
    const ScanResult result = scanner.scan({root}, control, {});
    BOOST_REQUIRE(!result.records.empty());

    const auto file = temp.path() / "workspace" / "scan.tsv";
    saveScanRecords(file, result.records);
    const std::vector<ScanRecord> loaded = loadScanRecords(file);
    BOOST_REQUIRE_EQUAL(loaded.size(), result.records.size());

    const ScanRecord* gitRecord = findRecord(loaded, root);
    BOOST_REQUIRE(gitRecord != nullptr);
    BOOST_CHECK(gitRecord->isDirectory);
    BOOST_CHECK(gitRecord->properties.atomic);
    BOOST_CHECK(hasTag(gitRecord->properties.tags, "git"));
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(gitRecord->hash),
                      Blake3Hasher::toHex(findRecord(result.records, root)->hash));

    const ScanRecord* dataRecord = findRecord(loaded, root / "data.bin");
    BOOST_REQUIRE(dataRecord != nullptr);
    BOOST_CHECK(!dataRecord->isDirectory);
    BOOST_CHECK_EQUAL(dataRecord->size, 7U);
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(dataRecord->hash),
                      Blake3Hasher::hashBytesHex("payload"));
}

BOOST_AUTO_TEST_CASE(hardware_resources_are_detected) {
    const HardwareResources automatic = detectHardwareResources();
    BOOST_CHECK_GE(automatic.cpuCount, 1U);
    BOOST_CHECK_GE(automatic.workerCount, 1U);
    BOOST_CHECK_LE(automatic.workerCount, automatic.cpuCount);

    const HardwareResources limited = detectHardwareResources(1U);
    BOOST_CHECK_EQUAL(limited.cpuCount, automatic.cpuCount);
    BOOST_CHECK_EQUAL(limited.workerCount, 1U);
}

BOOST_AUTO_TEST_CASE(multithreaded_scan_matches_single_thread_scan) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    for (int folder = 0; folder < 8; ++folder) {
        const auto folderPath = root / ("dir" + std::to_string(folder));
        writeText(folderPath / "a.txt", "content " + std::to_string(folder % 4));
        writeText(folderPath / "b.txt", "content " + std::to_string(folder % 4));
        writeText(folderPath / "nested" / "c.txt", "same nested");
    }

    DuplicateScanner singleThread(1U);
    DuplicateScanner multiThread(4U);
    ScanControl singleControl;
    ScanControl multiControl;

    ScanProgress lastMulti;
    const ScanResult single =
        singleThread.scan({root}, singleControl, {});
    const ScanResult multi = multiThread.scan(
        {root}, multiControl, [&](const ScanProgress& progress) { lastMulti = progress; });

    BOOST_CHECK(!single.stopped);
    BOOST_CHECK(!multi.stopped);
    BOOST_CHECK_EQUAL(multi.fileCount, single.fileCount);
    BOOST_CHECK_EQUAL(multi.folderCount, single.folderCount);
    BOOST_CHECK_EQUAL(multi.duplicateFiles, single.duplicateFiles);
    BOOST_CHECK_EQUAL(multi.duplicateFolders, single.duplicateFolders);
    BOOST_REQUIRE_EQUAL(multi.records.size(), single.records.size());

    for (const ScanRecord& expected : single.records) {
        const ScanRecord* actual = findRecord(multi.records, expected.path);
        BOOST_REQUIRE(actual != nullptr);
        BOOST_CHECK_EQUAL(actual->isDirectory, expected.isDirectory);
        BOOST_CHECK_EQUAL(Blake3Hasher::toHex(actual->hash),
                          Blake3Hasher::toHex(expected.hash));
        BOOST_CHECK_EQUAL(actual->size, expected.size);
        BOOST_CHECK_EQUAL(actual->duplicate, expected.duplicate);
        BOOST_CHECK_EQUAL(actual->properties.atomic, expected.properties.atomic);
        BOOST_CHECK_EQUAL(actual->properties.tags.size(), expected.properties.tags.size());
    }

    // Every hashing item is counted once and belongs to one worker thread.
    BOOST_CHECK_EQUAL(lastMulti.phase, ScanPhase::Completed);
    BOOST_CHECK_GE(lastMulti.cpuCount, 1U);
    BOOST_CHECK_GE(lastMulti.workerCount, 1U);
    BOOST_CHECK_LE(lastMulti.workerCount, lastMulti.cpuCount);
    BOOST_REQUIRE_EQUAL(lastMulti.threads.size(), lastMulti.workerCount);
    std::uint64_t threadItems = 0U;
    for (std::size_t index = 0; index < lastMulti.threads.size(); ++index) {
        BOOST_CHECK_EQUAL(lastMulti.threads[index].index, index);
        threadItems += lastMulti.threads[index].itemsDone;
    }
    BOOST_CHECK_EQUAL(threadItems, lastMulti.itemsTotal);
    BOOST_CHECK_EQUAL(lastMulti.itemsDone, lastMulti.itemsTotal);
}

BOOST_AUTO_TEST_CASE(multithreaded_scan_pauses_and_resumes_all_workers) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    const std::string block(1024U * 1024U, 'x');
    for (int index = 0; index < 12; ++index) {
        writeText(root / ("file" + std::to_string(index) + ".bin"),
                  block + std::to_string(index % 6));
    }

    ScanControl control;
    DuplicateScanner scanner(3U);
    std::atomic<bool> pauseRequested{false};
    std::atomic<bool> finished{false};
    std::atomic<std::uint64_t> lastDone{0U};
    ScanResult result;

    std::thread scanThread([&] {
        result = scanner.scan({root}, control, [&](const ScanProgress& progress) {
            if (progress.phase == ScanPhase::Hashing) {
                lastDone.store(progress.itemsDone);
                if (progress.itemsDone >= 1U && !pauseRequested.exchange(true)) {
                    control.requestPause();
                }
            }
        });
        finished.store(true);
    });

    for (int iteration = 0; iteration < 5000 && !control.paused(); ++iteration) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    BOOST_REQUIRE(control.paused());

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::uint64_t whilePausedFirst = lastDone.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    const std::uint64_t whilePausedSecond = lastDone.load();
    BOOST_CHECK_EQUAL(whilePausedFirst, whilePausedSecond);
    BOOST_CHECK(!finished.load());

    control.requestResume();
    scanThread.join();

    BOOST_CHECK(finished.load());
    BOOST_CHECK(!result.stopped);
    BOOST_CHECK_EQUAL(result.fileCount, 12U);
    BOOST_CHECK_EQUAL(result.folderCount, 1U);
    BOOST_CHECK_EQUAL(result.duplicateFiles, 6U);
    BOOST_REQUIRE_EQUAL(result.records.size(), 13U);
}

BOOST_AUTO_TEST_CASE(multithreaded_scan_stops_while_paused) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    const std::string block(1024U * 1024U, 'y');
    for (int index = 0; index < 6; ++index) {
        writeText(root / ("file" + std::to_string(index) + ".bin"), block);
    }

    ScanControl control;
    DuplicateScanner scanner(2U);
    std::atomic<bool> pauseRequested{false};
    ScanResult result;

    std::thread scanThread([&] {
        result = scanner.scan({root}, control, [&](const ScanProgress& progress) {
            if (progress.phase == ScanPhase::Hashing && progress.itemsDone >= 1U &&
                !pauseRequested.exchange(true)) {
                control.requestPause();
            }
        });
    });

    for (int iteration = 0; iteration < 5000 && !control.paused(); ++iteration) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    BOOST_REQUIRE(control.paused());
    control.requestStop();
    scanThread.join();

    BOOST_CHECK(result.stopped);
    BOOST_CHECK(!result.records.empty());
}

BOOST_AUTO_TEST_CASE(scan_adjusts_when_removed_and_added_folders_change_while_paused) {
    test::TempDirectory temp;
    const auto removedRoot = temp.path() / "removed-root";
    const auto keptRoot = temp.path() / "kept-root";
    const auto addedRoot = temp.path() / "added-root";
    const std::string block(1024U * 1024U, 'q');
    for (int index = 0; index < 8; ++index) {
        writeText(removedRoot / ("big" + std::to_string(index) + ".bin"), block);
    }
    writeText(keptRoot / "kept.txt", "kept content");
    writeText(addedRoot / "one.txt", "same added");
    writeText(addedRoot / "two.txt", "same added");

    ScanControl control;
    DuplicateScanner scanner(2U);
    std::atomic<bool> pauseRequested{false};
    ScanResult result;

    std::thread scanThread([&] {
        result = scanner.scan({removedRoot, keptRoot}, control, [&](const ScanProgress& progress) {
            if (progress.phase == ScanPhase::Hashing && progress.itemsDone >= 1U &&
                !pauseRequested.exchange(true)) {
                control.requestPause();
            }
        });
    });

    for (int iteration = 0; iteration < 5000 && !control.paused(); ++iteration) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    BOOST_REQUIRE(control.paused());

    control.updateRoots({keptRoot, addedRoot});
    control.requestResume();
    scanThread.join();

    BOOST_CHECK(!result.stopped);
    BOOST_CHECK(findRecord(result.records, removedRoot / "big0.bin") == nullptr);
    BOOST_CHECK(findRecord(result.records, removedRoot) == nullptr);
    BOOST_CHECK(findRecord(result.records, keptRoot / "kept.txt") != nullptr);
    BOOST_CHECK(findRecord(result.records, addedRoot / "one.txt") != nullptr);
    BOOST_CHECK(findRecord(result.records, addedRoot / "two.txt") != nullptr);
    BOOST_CHECK_EQUAL(result.fileCount, 3U);
    BOOST_CHECK_EQUAL(result.folderCount, 2U);
    BOOST_CHECK_EQUAL(result.duplicateFiles, 1U);
    BOOST_CHECK_EQUAL(result.duplicateFolders, 0U);
}

BOOST_AUTO_TEST_CASE(scan_stops_removed_folder_while_running_and_searches_new_folder) {
    test::TempDirectory temp;
    const auto removedRoot = temp.path() / "running-removed";
    const auto addedRoot = temp.path() / "running-added";
    const std::string block(1024U * 1024U, 'z');
    for (int index = 0; index < 12; ++index) {
        writeText(removedRoot / ("file" + std::to_string(index) + ".bin"), block);
    }
    writeText(addedRoot / "a.txt", "new content");
    writeText(addedRoot / "b.txt", "new content");

    ScanControl control;
    DuplicateScanner scanner(2U);
    std::atomic<bool> rootChanged{false};
    ScanResult result;

    std::thread scanThread([&] {
        result = scanner.scan({removedRoot}, control, [&](const ScanProgress& progress) {
            if (progress.phase == ScanPhase::Hashing && progress.itemsDone >= 1U &&
                !rootChanged.exchange(true)) {
                control.updateRoots({addedRoot});
            }
        });
    });
    scanThread.join();

    BOOST_CHECK(!result.stopped);
    for (const ScanRecord& record : result.records) {
        BOOST_CHECK(record.path.string().find("running-removed") == std::string::npos);
    }
    BOOST_CHECK(findRecord(result.records, addedRoot / "a.txt") != nullptr);
    BOOST_CHECK(findRecord(result.records, addedRoot / "b.txt") != nullptr);
    BOOST_CHECK_EQUAL(result.fileCount, 2U);
    BOOST_CHECK_EQUAL(result.folderCount, 1U);
    BOOST_CHECK_EQUAL(result.duplicateFiles, 1U);
}

BOOST_AUTO_TEST_CASE(scan_respects_hidden_file_and_symlink_options) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    writeText(root / "visible.txt", "visible content");
    writeText(root / ".hidden.txt", "hidden content");
    std::error_code linkError;
    std::filesystem::create_symlink(root / "visible.txt", root / "link.txt", linkError);
    BOOST_REQUIRE(!linkError);

    DuplicateScanner scanner;
    {
        ScanControl control;
        const ScanResult result = scanner.scan({root}, control, {});
        BOOST_CHECK(!result.stopped);
        BOOST_CHECK_EQUAL(result.fileCount, 2U);
        BOOST_CHECK(findRecord(result.records, root / ".hidden.txt") != nullptr);
        BOOST_CHECK(findRecord(result.records, root / "visible.txt") != nullptr);
        BOOST_CHECK(findRecord(result.records, root / "link.txt") == nullptr);
    }
    {
        ScanControl control;
        ScanOptions options;
        options.includeHiddenFiles = false;
        const ScanResult result = scanner.scan({root}, control, {}, options);
        BOOST_CHECK_EQUAL(result.fileCount, 1U);
        BOOST_CHECK(findRecord(result.records, root / ".hidden.txt") == nullptr);
        BOOST_CHECK(findRecord(result.records, root / "visible.txt") != nullptr);
        BOOST_CHECK(findRecord(result.records, root / "link.txt") == nullptr);
    }
    {
        ScanControl control;
        ScanOptions options;
        options.skipSymlinksAndNetworkPaths = false;
        const ScanResult result = scanner.scan({root}, control, {}, options);
        BOOST_CHECK_EQUAL(result.fileCount, 3U);
        const ScanRecord* linkRecord = findRecord(result.records, root / "link.txt");
        BOOST_REQUIRE(linkRecord != nullptr);
        BOOST_CHECK(!linkRecord->isDirectory);
        BOOST_CHECK_EQUAL(Blake3Hasher::toHex(linkRecord->hash),
                          Blake3Hasher::hashBytesHex("visible content"));
    }
    BOOST_CHECK(!isNetworkPath(temp.path()));
}

BOOST_AUTO_TEST_CASE(scan_reports_read_only_and_unreadable_items) {
    test::TempDirectory temp;
    DuplicateScanner scanner;

    // A missing root folder is unreadable.
    {
        const auto missing = temp.path() / "missing-folder";
        ScanControl control;
        const ScanResult result = scanner.scan({missing}, control, {});
        const ScanIssue* issue = findIssue(result.issues, missing, ScanIssueKind::Unreadable);
        BOOST_REQUIRE(issue != nullptr);
        BOOST_CHECK(issue->isDirectory);
    }

    // A read-only file and a read-only folder are reported.
    const auto root = temp.path() / "root";
    const auto readOnlyFile = root / "read-only.txt";
    const auto readOnlyFolder = root / "read-only-folder";
    writeText(readOnlyFile, "cannot change me");
    writeText(readOnlyFolder / "inside.txt", "inside content");
    replacePermissions(readOnlyFile, std::filesystem::perms::owner_read |
                                          std::filesystem::perms::group_read |
                                          std::filesystem::perms::others_read);
    replacePermissions(readOnlyFolder, std::filesystem::perms::owner_read |
                                           std::filesystem::perms::owner_exec |
                                           std::filesystem::perms::group_read |
                                           std::filesystem::perms::group_exec |
                                           std::filesystem::perms::others_read |
                                           std::filesystem::perms::others_exec);
    {
        ScanControl control;
        const ScanResult result = scanner.scan({root}, control, {});
        BOOST_REQUIRE(findIssue(result.issues, readOnlyFile, ScanIssueKind::ReadOnly) != nullptr);
        BOOST_CHECK(!findIssue(result.issues, readOnlyFile, ScanIssueKind::ReadOnly)->isDirectory);
        BOOST_REQUIRE(findIssue(result.issues, readOnlyFolder, ScanIssueKind::ReadOnly) != nullptr);
        BOOST_CHECK(findIssue(result.issues, readOnlyFolder, ScanIssueKind::ReadOnly)->isDirectory);
    }
    replacePermissions(readOnlyFolder, std::filesystem::perms::owner_all |
                                           std::filesystem::perms::group_read |
                                           std::filesystem::perms::group_exec |
                                           std::filesystem::perms::others_read |
                                           std::filesystem::perms::others_exec);

    if (!isRootUser()) {
        // A folder without read permission is unreadable.
        const auto secretFolder = root / "secret-folder";
        writeText(secretFolder / "inside.txt", "secret content");
        replacePermissions(secretFolder, std::filesystem::perms::none);
        {
            ScanControl control;
            const ScanResult result = scanner.scan({root}, control, {});
            const ScanIssue* issue =
                findIssue(result.issues, secretFolder, ScanIssueKind::Unreadable);
            BOOST_REQUIRE(issue != nullptr);
            BOOST_CHECK(issue->isDirectory);
        }
        replacePermissions(secretFolder, std::filesystem::perms::owner_all);

        // A file without read permission is unreadable and its folder is corrupt.
        const auto badFolder = root / "damaged-folder";
        const auto badFile = badFolder / "broken.txt";
        writeText(badFile, "cannot read me");
        replacePermissions(badFile, std::filesystem::perms::none);
        {
            ScanControl control;
            const ScanResult result = scanner.scan({root}, control, {});
            const ScanIssue* fileIssue =
                findIssue(result.issues, badFile, ScanIssueKind::Unreadable);
            BOOST_REQUIRE(fileIssue != nullptr);
            BOOST_CHECK(!fileIssue->isDirectory);
            const ScanIssue* folderIssue =
                findIssue(result.issues, badFolder, ScanIssueKind::Corrupt);
            BOOST_REQUIRE(folderIssue != nullptr);
            BOOST_CHECK(folderIssue->isDirectory);
        }
        replacePermissions(badFile, std::filesystem::perms::owner_read |
                                       std::filesystem::perms::owner_write);
    }
}

BOOST_AUTO_TEST_CASE(empty_folder_hashes_without_children) {
    test::TempDirectory temp;
    const auto root = temp.path() / "empty";
    std::filesystem::create_directories(root);

    DuplicateScanner scanner;
    ScanControl control;
    const ScanResult result = scanner.scan({root}, control, {});
    BOOST_CHECK_EQUAL(result.fileCount, 0U);
    BOOST_CHECK_EQUAL(result.folderCount, 1U);
    BOOST_REQUIRE_EQUAL(result.records.size(), 1U);
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(result.records.front().hash),
                      Blake3Hasher::hashBytesHex(""));
}

BOOST_AUTO_TEST_CASE(folder_properties_detect_more_atomic_types_and_html_references) {
    test::TempDirectory temp;
    const auto site = temp.path() / "site";
    writeText(site / "index.html",
              "<html><body><img src=\"my_assets/logo.png\"><script src=\"./app.js\"></script>"
              "</body></html>");
    writeText(site / "my_assets" / "logo.png", "png");
    writeText(site / "app.js", "console.log('x');");
    const FolderProperties siteProps = detectFolderProperties(site, {"index.html", "my_assets", "app.js"});
    BOOST_CHECK(siteProps.atomic);
    BOOST_CHECK(hasTag(siteProps.tags, "html"));
    BOOST_CHECK(hasTag(siteProps.tags, "html-resources"));

    const FolderProperties htmlOnly = detectFolderProperties("/tmp/plainhtml", {"page.html"});
    BOOST_CHECK(!htmlOnly.atomic);
    BOOST_CHECK(hasTag(htmlOnly.tags, "html"));

    const FolderProperties build = detectFolderProperties("/tmp/out", {"CMakeCache.txt"});
    BOOST_CHECK(build.atomic);
    BOOST_CHECK(hasTag(build.tags, "build-tree"));

    const FolderProperties packages = detectFolderProperties("/tmp/node_modules", {"left-pad"});
    BOOST_CHECK(packages.atomic);
    BOOST_CHECK(hasTag(packages.tags, "package-tree"));

    const FolderProperties media = detectFolderProperties("/tmp/edit", {"cut.prproj"});
    BOOST_CHECK(media.atomic);
    BOOST_CHECK(hasTag(media.tags, "media-project"));

    const FolderProperties creative = detectFolderProperties("/tmp/art", {"scene.blend"});
    BOOST_CHECK(creative.atomic);
    BOOST_CHECK(hasTag(creative.tags, "creative-project"));
}

BOOST_AUTO_TEST_CASE(atomic_folder_units_keep_only_top_most_atomic_folder) {
    test::TempDirectory temp;
    const auto project = temp.path() / "project";
    writeText(project / "CMakeLists.txt", "project(x)");
    writeText(project / "nested" / ".git" / "HEAD", "ref: refs/heads/main");
    writeText(project / "src" / "main.cpp", "int main() { return 0; }");
    const auto repoOnly = temp.path() / "plain-parent" / "repo";
    writeText(repoOnly / ".git" / "HEAD", "ref: refs/heads/main");
    writeText(repoOnly / "readme.txt", "hello");

    ScanControl control;
    DuplicateScanner scanner;
    const ScanResult result = scanner.scan({project, temp.path() / "plain-parent"}, control, {});
    const std::vector<AtomicFolderUnit> units = collectAtomicFolderUnits(result.records);
    bool foundProject = false;
    bool foundRepo = false;
    for (const AtomicFolderUnit& unit : units) {
        if (unit.path == project.lexically_normal()) {
            foundProject = true;
        }
        if (unit.path == repoOnly.lexically_normal()) {
            foundRepo = true;
        }
        BOOST_CHECK(unit.path != (project / "nested").lexically_normal());
    }
    BOOST_CHECK(foundProject);
    BOOST_CHECK(foundRepo);

    const std::vector<AtomicFolderUnit> walked =
        detectAtomicFolderUnits({temp.path() / "plain-parent"});
    BOOST_REQUIRE_EQUAL(walked.size(), 1U);
    BOOST_CHECK_EQUAL(walked.front().path, repoOnly.lexically_normal());
    BOOST_CHECK(hasTag(walked.front().properties.tags, "git"));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
