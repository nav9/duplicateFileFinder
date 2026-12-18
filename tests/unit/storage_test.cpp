#include "dupli/journal.hpp"
#include "dupli/real_filesystem.hpp"
#include "dupli/service.hpp"
#include "dupli/storage.hpp"
#include "dupli/worker_pool.hpp"
#include "test_utils.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#if defined(__linux__)
#include <unistd.h>
#endif

using namespace dupli;

namespace {

void test_unknown_path() {
    const auto info = inspect_storage("/definitely/not/a/real/dupli/path");
    CHECK(info.medium == StorageMedium::Unknown);
    CHECK(!info.supports_parallel_io());
    CHECK(std::string(to_string(StorageMedium::Unknown)).find("unknown") != std::string::npos);
    CHECK(storage_worker_count({"/definitely/not/a/real/dupli/path"}, true, 4) == 1);
    CHECK(storage_worker_count({}, true, 4) == 1);
    std::cout << "storage: unknown path falls back to sequential\n";
}

void test_worker_pool() {
    const size_t default_count = default_worker_count();
    CHECK(default_count >= 1);
    CHECK(default_count <= 16);

    std::atomic<size_t> sum{0};
    parallel_for(1000, 4, [&](size_t index) {
        sum.fetch_add(index, std::memory_order_relaxed);
    });
    CHECK_EQ(sum.load(), size_t(1000 * 999 / 2));

    bool caught = false;
    try {
        parallel_for(64, 4, [](size_t index) {
            if (index == 17) throw std::runtime_error("worker boom");
        });
    } catch (const std::runtime_error& error) {
        caught = std::string(error.what()) == "worker boom";
    }
    CHECK(caught);
    std::cout << "storage: worker pool runs parallel work and propagates errors\n";
}

#if defined(__linux__)

struct CleanupDir {
    std::filesystem::path path;
    ~CleanupDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

void write_file(const std::filesystem::path& path, const std::string& content) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << content;
}

void test_memory_filesystem_detection() {
    const std::filesystem::path shm = "/dev/shm";
    std::error_code error;
    if (!std::filesystem::is_directory(shm, error)) {
        std::cout << "storage: /dev/shm not available; memory-filesystem checks skipped\n";
        return;
    }
    const StorageInfo info = inspect_storage(shm);
    if (info.medium != StorageMedium::Memory) {
        std::cout << "storage: /dev/shm is not tmpfs here; memory-filesystem checks skipped\n";
        return;
    }
    CHECK(info.supports_parallel_io());
    CHECK_EQ(storage_worker_count({shm}, false, 4), size_t(1));
    CHECK_EQ(storage_worker_count({shm}, true, 4), size_t(4));

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path base =
        shm / ("dupli_storage_test_" + std::to_string(::getpid()) + "_" +
               std::to_string(stamp));
    CleanupDir cleanup{base};

    const std::filesystem::path tree_a = base / "tree_a";
    const std::filesystem::path tree_b = base / "tree_b";
    for (const auto& root : {tree_a, tree_b}) {
        write_file(root / "a.txt", "same-content");
        write_file(root / "sub" / "b.txt", "same-content");
        write_file(root / "c.txt", "unique-content");
    }

    RealFileSystem fs;
    Blake3Hasher hasher;
    SystemClock clock;
    FileJournal journal(base / "journal.jsonl", clock);
    DuplicateManagerService service(fs, hasher, journal, clock);

    std::atomic<size_t> scan_progress{0};
    ScanOptions options;
    options.roots = {tree_a, tree_b};
    options.progress = [&](const std::filesystem::path&) {
        scan_progress.fetch_add(1, std::memory_order_relaxed);
    };
    auto parallel_scan = service.scan(options);
    CHECK(parallel_scan.ok());
    CHECK(parallel_scan.value().complete);
    CHECK_EQ(parallel_scan.value().file_count(), size_t(6));
    CHECK(scan_progress.load() > 0);
    if (storage_worker_count(options.roots, true) > 1) {
        CHECK(parallel_scan.value().multithreaded);
    }

    std::atomic<size_t> hash_progress{0};
    auto parallel_classification = service.classify(parallel_scan.value(), [&](const std::filesystem::path&) {
        hash_progress.fetch_add(1, std::memory_order_relaxed);
    });
    CHECK(parallel_classification.has_error() == false);
    CHECK(hash_progress.load() > 0);
    CHECK_EQ(parallel_classification.value().grouping.groups.size(), size_t(2));
    size_t parallel_group_files = 0;
    for (const auto& group : parallel_classification.value().grouping.groups) {
        parallel_group_files += group.files.size();
    }
    CHECK_EQ(parallel_group_files, size_t(6));
    CHECK_EQ(parallel_classification.value().grouping.unique_files.size(), size_t(0));
    CHECK_EQ(parallel_classification.value().grouping.unreadable_files.size(), size_t(0));
    bool exact_tree_duplicate = false;
    for (const auto& relationship : parallel_classification.value().relationships) {
        if (relationship.kind == RelationshipKind::ExactTreeDuplicate) {
            exact_tree_duplicate = true;
        }
    }
    CHECK(exact_tree_duplicate);

    options.multithreading_enabled = false;
    options.progress = {};
    auto sequential_scan = service.scan(options);
    CHECK(sequential_scan.ok());
    CHECK(sequential_scan.value().complete);
    CHECK(!sequential_scan.value().multithreaded);
    CHECK_EQ(sequential_scan.value().file_count(), size_t(6));

    auto sequential_classification = service.classify(sequential_scan.value(), {}, false);
    CHECK(sequential_classification.has_error() == false);
    CHECK_EQ(sequential_classification.value().grouping.groups.size(), size_t(2));
    size_t sequential_group_files = 0;
    for (const auto& group : sequential_classification.value().grouping.groups) {
        sequential_group_files += group.files.size();
    }
    CHECK_EQ(sequential_group_files, size_t(6));
    CHECK_EQ(sequential_classification.value().grouping.unique_files.size(), size_t(0));
    CHECK_EQ(sequential_classification.value().grouping.unreadable_files.size(), size_t(0));

    // The same logical scan must produce the same digest for every entry.
    CHECK(parallel_classification.value().grouping.digest_by_id ==
          sequential_classification.value().grouping.digest_by_id);
    std::cout << "storage: parallel and sequential scans agree on tmpfs\n";
}

#endif

} // namespace

int main() {
    test_unknown_path();
    test_worker_pool();
#if defined(__linux__)
    test_memory_filesystem_detection();
#endif
    std::cout << "All storage tests passed\n";
    return 0;
}
