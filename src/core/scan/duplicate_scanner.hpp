#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/crypto/blake3_hash.hpp"

namespace dupli {

enum class ScanPhase {
    Idle,
    Discovering,
    Hashing,
    Completed,
    Stopped,
};

struct FolderProperties final {
    bool atomic{false};
    std::vector<std::string> tags;
};

// A folder that must stay together as one unit (a Git folder, a web site with
// its assets, an application bundle, a project, a build tree, a package tree
// and so on). The path is the top-most atomic folder; nested atomic folders
// are part of this unit.
struct AtomicFolderUnit final {
    std::filesystem::path path;
    FolderProperties properties;
};

struct ScanRecord final {
    std::filesystem::path path;
    bool isDirectory{false};
    HashBytes hash{};
    std::uint64_t size{0};
    bool duplicate{false};
    FolderProperties properties;
};

struct RootCount final {
    std::filesystem::path root;
    std::uint64_t files{0};
    std::uint64_t folders{0};
};

// Progress of one worker thread in the parallel hashing phase.
struct ThreadProgress final {
    unsigned int index{0};
    std::uint64_t itemsDone{0};
    std::filesystem::path currentPath;
};

// Usable hardware found before a scan starts.
struct HardwareResources final {
    unsigned int cpuCount{1};
    unsigned int gpuCount{0};
    unsigned int workerCount{1};
};

// Reads the usable CPU count and the GPU devices known to OpenCV. When
// maxWorkers is not zero it limits the worker thread count.
[[nodiscard]] HardwareResources detectHardwareResources(unsigned int maxWorkers = 0U);

struct ScanProgress final {
    ScanPhase phase{ScanPhase::Idle};
    bool paused{false};
    std::size_t rootIndex{0};
    std::size_t rootCount{0};
    std::filesystem::path currentRoot;
    std::filesystem::path currentPath;
    std::vector<RootCount> rootCounts;
    std::uint64_t totalFilesFound{0};
    std::uint64_t totalFoldersFound{0};
    std::uint64_t itemsDone{0};
    std::uint64_t itemsTotal{0};
    std::uint64_t duplicateFiles{0};
    std::uint64_t duplicateFolders{0};
    double elapsedSeconds{0.0};
    double estimatedSecondsRemaining{-1.0};
    unsigned int cpuCount{0};
    unsigned int gpuCount{0};
    unsigned int workerCount{0};
    std::vector<ThreadProgress> threads;

    [[nodiscard]] double fractionDone() const noexcept {
        if (phase == ScanPhase::Completed) {
            return 1.0;
        }
        if (itemsTotal == 0U) {
            return 0.0;
        }
        return static_cast<double>(itemsDone) / static_cast<double>(itemsTotal);
    }
};

enum class ScanIssueKind {
    ReadOnly,
    Unreadable,
    Corrupt,
};

[[nodiscard]] const char* scanIssueKindName(ScanIssueKind kind);

// A file or folder that the scan could not use normally: it is read-only,
// could not be read, or its content looks corrupt.
struct ScanIssue final {
    std::filesystem::path path;
    bool isDirectory{false};
    ScanIssueKind kind{ScanIssueKind::Unreadable};
    std::string detail;
};

// Options that control which items a duplicate scan visits.
struct ScanOptions final {
    bool includeHiddenFiles{true};
    bool skipSymlinksAndNetworkPaths{true};
};

// Returns true when the path is on a network file system (for example NFS,
// SMB or SSHFS). On systems without /proc/mounts it returns false.
[[nodiscard]] bool isNetworkPath(const std::filesystem::path& path);

struct ScanResult final {
    std::vector<ScanRecord> records;
    std::uint64_t fileCount{0};
    std::uint64_t folderCount{0};
    std::uint64_t duplicateFiles{0};
    std::uint64_t duplicateFolders{0};
    bool stopped{false};
    double elapsedSeconds{0.0};
    // Read-only, unreadable and possibly corrupt items found during the scan.
    std::vector<ScanIssue> issues;
};

// Snapshot of the folder list that a scan must use right now.
struct RootSnapshot final {
    std::vector<std::filesystem::path> roots;
    std::uint64_t generation{0};
};

// Thread-safe pause, stop and folder-list control for a running scan.
// The folder list can change while a scan runs or is paused. Each change
// increases the generation so workers can stop work on removed folders.
class ScanControl final {
public:
    void requestPause();
    void requestResume();
    void requestStop();

    [[nodiscard]] bool paused() const;
    [[nodiscard]] bool stopRequested() const;

    // Sets the folder list only when no list was set before the scan started.
    // Lets the scanner start from its folders argument unless the caller
    // already configured the control.
    void initializeRoots(const std::vector<std::filesystem::path>& roots);
    // Replaces the folder list of a running or paused scan. Duplicates are
    // removed and the order is kept.
    void updateRoots(const std::vector<std::filesystem::path>& roots);
    [[nodiscard]] RootSnapshot rootSnapshot() const;
    [[nodiscard]] std::uint64_t rootGeneration() const;

    // Blocks while paused. Returns true when the scan must stop.
    [[nodiscard]] bool waitWhilePaused();

    // Returns true when the scan must stop. Blocks while paused.
    [[nodiscard]] bool checkpoint();

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_condition;
    bool m_paused{false};
    bool m_stop{false};
    std::vector<std::filesystem::path> m_roots;
    bool m_rootsInitialized{false};
    std::atomic<std::uint64_t> m_rootGeneration{0};
};

// Saves and loads scan records in a tab-separated text file.
void saveScanRecords(const std::filesystem::path& file, const std::vector<ScanRecord>& records);
[[nodiscard]] std::vector<ScanRecord> loadScanRecords(const std::filesystem::path& file);

// Detects folder properties that make a folder unsafe to split or move.
[[nodiscard]] FolderProperties detectFolderProperties(
    const std::filesystem::path& folder,
    const std::vector<std::string>& childNames);

// Returns the top-most atomic folder units found in scan records. Nested
// atomic folders are merged into their atomic parent.
[[nodiscard]] std::vector<AtomicFolderUnit> collectAtomicFolderUnits(
    const std::vector<ScanRecord>& records);

// Walks the folders on disk and returns the top-most atomic folder units.
[[nodiscard]] std::vector<AtomicFolderUnit> detectAtomicFolderUnits(
    const std::vector<std::filesystem::path>& roots);

// Recursively hashes files and folders with BLAKE3 and counts duplicates.
// The hashing phase uses a pool of worker threads sized from the detected
// hardware. Each worker reports its own progress, and Pause/Resume/Stop work
// safely on all worker threads.
class DuplicateScanner final {
public:
    using ProgressCallback = std::function<void(const ScanProgress&)>;

    // maxWorkers == 0 selects the worker count from the detected CPU count.
    explicit DuplicateScanner(unsigned int maxWorkers = 0U);

    [[nodiscard]] ScanResult scan(const std::vector<std::filesystem::path>& folders,
                                  ScanControl& control,
                                  const ProgressCallback& onProgress,
                                  const ScanOptions& options = ScanOptions{}) const;

private:
    unsigned int m_maxWorkers{0};
};

} // namespace dupli
