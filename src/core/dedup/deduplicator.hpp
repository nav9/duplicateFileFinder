#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/scan/duplicate_scanner.hpp"

namespace dupli {

// How a de-duplication action moves items between the searched folders.
enum class DedupMode {
    // Move duplicate copies from a chosen folder to the segregation folder.
    MoveDuplicates,
    // Move unique files from a chosen folder to a folder in the primary folder.
    MoveUniqueToPrimary,
    // Move all unique files from a chosen folder to the segregation folder and
    // keep as much of the folder structure as possible.
    MoveUniqueToSegregation,
};

[[nodiscard]] std::string_view dedupModeId(DedupMode mode);
[[nodiscard]] std::optional<DedupMode> parseDedupMode(std::string_view id);
[[nodiscard]] const char* dedupModeName(DedupMode mode);

// One item that was moved by a de-duplication action.
struct DedupMove final {
    std::filesystem::path original;
    std::filesystem::path destination;
    bool isDirectory{false};
};

// One de-duplication action. The history keeps every action so the user can
// undo them step by step, also after the workspace is opened again.
struct DedupOperation final {
    DedupMode mode{DedupMode::MoveDuplicates};
    std::filesystem::path primaryFolder;
    std::filesystem::path segregationFolder;
    std::filesystem::path sourceFolder;
    std::filesystem::path destinationFolder;
    bool withinEachSelectedFolder{true};
    std::int64_t timestamp{0};
    std::vector<DedupMove> moved;
};

// De-duplication state of one workspace: the folders the user chose and the
// list of actions that moved items away from the searched folders.
struct DedupState final {
    std::filesystem::path primaryFolder;
    std::filesystem::path segregationFolder;
    DedupMode mode{DedupMode::MoveDuplicates};
    bool withinEachSelectedFolder{true};
    std::vector<DedupOperation> history;

    [[nodiscard]] bool hasHistory() const noexcept { return !history.empty(); }
};

// What the user chose in the de-duplication dialog for one action.
struct DedupRequest final {
    DedupMode mode{DedupMode::MoveDuplicates};
    std::filesystem::path primaryFolder;
    std::filesystem::path segregationFolder;
    std::filesystem::path sourceFolder;
    std::filesystem::path primaryDestination;
    // When true, duplicate files inside the same selected folder are treated
    // as duplicates too. When false, only copies in other selected folders
    // count as duplicates.
    bool withinEachSelectedFolder{true};
    // Complete atomic folders (Git folders, web sites with assets, application
    // bundles, projects, build or package trees) that the user chose to move to
    // the segregation folder as one unit. These folders must be exact duplicate
    // folders. When this list is empty no atomic folder is moved.
    std::vector<std::filesystem::path> atomicFolderMoves;
};

struct DedupResult final {
    bool ok{false};
    std::string error;
    DedupOperation operation;
    std::size_t movedFiles{0};
    std::size_t movedFolders{0};
    // Duplicate files inside atomic folders that were kept in place because a
    // single file must not move out of such a folder.
    std::size_t protectedAtomicFiles{0};
    std::vector<std::string> failures;

    [[nodiscard]] std::size_t movedItems() const noexcept { return movedFiles + movedFolders; }
};

// Applies one de-duplication action to the items on disk. records must be the
// scan records that are still in the searched folders, for example the result
// of filterMovedRecords(). On success the action is added to state.history.
[[nodiscard]] DedupResult applyDeduplication(const DedupRequest& request,
                                             const std::vector<ScanRecord>& records,
                                             DedupState& state);

// Moves the items of the last action back to their original paths and removes
// the action from the history. Items that cannot move back stay in the history.
[[nodiscard]] DedupResult undoLastDeduplication(DedupState& state);

// Removes the scan records of items that the current history moved away.
[[nodiscard]] std::vector<ScanRecord> filterMovedRecords(
    const std::vector<ScanRecord>& records, const DedupState& state);

// Returns the primary folder roots followed by every folder and subfolder in
// the scan records. Folders at or below excludedRoot are left out.
[[nodiscard]] std::vector<std::filesystem::path> collectFolderCandidates(
    const std::vector<std::filesystem::path>& roots, const std::vector<ScanRecord>& records,
    const std::filesystem::path& excludedRoot);

// Saves and loads the de-duplication state of a workspace as a text file.
void saveDedupState(const std::filesystem::path& file, const DedupState& state);
[[nodiscard]] DedupState loadDedupState(const std::filesystem::path& file);

} // namespace dupli
