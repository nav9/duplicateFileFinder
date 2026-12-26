#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/dedup/deduplicator.hpp"
#include "core/scan/duplicate_scanner.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

void writeText(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary);
    output << text;
}

std::vector<ScanRecord> scanRoots(const std::vector<std::filesystem::path>& roots) {
    ScanControl control;
    DuplicateScanner scanner;
    const ScanResult result = scanner.scan(roots, control, {});
    return result.records;
}

bool hasRecord(const std::vector<ScanRecord>& records, const std::filesystem::path& path) {
    for (const ScanRecord& record : records) {
        if (record.path.lexically_normal() == path.lexically_normal()) {
            return true;
        }
    }
    return false;
}

} // namespace

BOOST_AUTO_TEST_SUITE(DeduplicatorTests)

BOOST_AUTO_TEST_CASE(move_duplicates_moves_copies_to_segregation_and_updates_records) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto segregation = temp.path() / "segregation";
    writeText(rootA / "dup.txt", "same content");
    writeText(rootA / "unique.txt", "only in A");
    writeText(rootA / "sub" / "inner.txt", "nested same");
    writeText(rootB / "copy.txt", "same content");
    writeText(rootB / "uniqueB.txt", "only in B");
    writeText(rootB / "sub" / "inner.txt", "nested same");

    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveDuplicates;
    request.primaryFolder = rootA;
    request.segregationFolder = segregation;
    request.sourceFolder = rootB;

    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK_EQUAL(result.movedFiles, 1U);
    BOOST_CHECK_EQUAL(result.movedFolders, 1U);
    BOOST_CHECK_EQUAL(state.history.size(), 1U);

    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "sub" / "inner.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "sub"));
    BOOST_CHECK(std::filesystem::exists(rootB / "uniqueB.txt"));
    BOOST_CHECK(std::filesystem::exists(rootA / "dup.txt"));
    BOOST_CHECK(std::filesystem::exists(rootA / "sub" / "inner.txt"));

    const std::vector<ScanRecord> visible = filterMovedRecords(records, state);
    BOOST_CHECK(!hasRecord(visible, rootB / "copy.txt"));
    BOOST_CHECK(!hasRecord(visible, rootB / "sub"));
    BOOST_CHECK(!hasRecord(visible, rootB / "sub" / "inner.txt"));
    BOOST_CHECK(hasRecord(visible, rootB / "uniqueB.txt"));
    BOOST_CHECK(hasRecord(visible, rootA / "dup.txt"));
    BOOST_CHECK_EQUAL(visible.size() + 3U, records.size());

    // Undo moves every item back and returns the full record list.
    const DedupResult undone = undoLastDeduplication(state);
    BOOST_REQUIRE(undone.ok);
    BOOST_CHECK(undone.failures.empty());
    BOOST_CHECK_EQUAL(undone.movedFiles, 1U);
    BOOST_CHECK_EQUAL(undone.movedFolders, 1U);
    BOOST_CHECK(!state.hasHistory());
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "sub" / "inner.txt"));
    BOOST_CHECK(!std::filesystem::exists(segregation / "rootB" / "copy.txt"));
    BOOST_CHECK_EQUAL(filterMovedRecords(records, state).size(), records.size());
}

BOOST_AUTO_TEST_CASE(move_duplicates_rejects_source_inside_primary_and_segregation_in_source) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    writeText(rootA / "a.txt", "same");
    writeText(rootB / "a.txt", "same");
    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;

    DedupRequest insidePrimary;
    insidePrimary.primaryFolder = rootA;
    insidePrimary.segregationFolder = temp.path() / "seg";
    insidePrimary.sourceFolder = rootA / "sub";
    std::filesystem::create_directories(rootA / "sub");
    DedupResult result = applyDeduplication(insidePrimary, records, state);
    BOOST_CHECK(!result.ok);
    BOOST_CHECK(result.error.find("outside the primary folder") != std::string::npos);

    DedupRequest insideSource;
    insideSource.primaryFolder = rootA;
    insideSource.sourceFolder = rootB;
    insideSource.segregationFolder = rootB / "segregation";
    result = applyDeduplication(insideSource, records, state);
    BOOST_CHECK(!result.ok);
    BOOST_CHECK(result.error.find("outside the folder to de-duplicate") != std::string::npos);
    BOOST_CHECK(!state.hasHistory());
}

BOOST_AUTO_TEST_CASE(move_unique_files_keeps_folder_structure_in_segregation) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    const auto segregation = temp.path() / "segregation";
    writeText(root / "a.txt", "same");
    writeText(root / "b.txt", "same");
    writeText(root / "unique.txt", "unique content");
    writeText(root / "sub" / "nested" / "only.txt", "nested unique");

    const std::vector<ScanRecord> records = scanRoots({root});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveUniqueToSegregation;
    request.primaryFolder = root;
    request.segregationFolder = segregation;
    request.sourceFolder = root;

    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK_EQUAL(result.movedFiles, 2U);
    BOOST_CHECK_EQUAL(result.movedFolders, 0U);

    BOOST_CHECK(std::filesystem::exists(segregation / "root" / "unique.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "root" / "sub" / "nested" / "only.txt"));
    BOOST_CHECK(!std::filesystem::exists(root / "unique.txt"));
    BOOST_CHECK(!std::filesystem::exists(root / "sub" / "nested" / "only.txt"));
    BOOST_CHECK(std::filesystem::exists(root / "a.txt"));
    BOOST_CHECK(std::filesystem::exists(root / "b.txt"));

    const DedupResult undone = undoLastDeduplication(state);
    BOOST_REQUIRE(undone.ok);
    BOOST_CHECK(std::filesystem::exists(root / "unique.txt"));
    BOOST_CHECK(std::filesystem::exists(root / "sub" / "nested" / "only.txt"));
    BOOST_CHECK(!std::filesystem::exists(segregation / "root" / "unique.txt"));
}

BOOST_AUTO_TEST_CASE(move_unique_files_to_a_folder_in_the_primary_folder) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    writeText(rootA / "dup.txt", "same");
    writeText(rootB / "dup.txt", "same");
    writeText(rootB / "uniqueB.txt", "only in B");
    writeText(rootB / "sub" / "extra.txt", "extra in B");

    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveUniqueToPrimary;
    request.primaryFolder = rootA;
    request.sourceFolder = rootB;
    request.primaryDestination = rootA / "movedUnique";

    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK_EQUAL(result.movedFiles, 2U);
    BOOST_CHECK(std::filesystem::exists(rootA / "movedUnique" / "uniqueB.txt"));
    BOOST_CHECK(std::filesystem::exists(rootA / "movedUnique" / "sub" / "extra.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "uniqueB.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "dup.txt"));

    // A destination outside the primary folder is rejected.
    DedupRequest badDestination = request;
    badDestination.primaryDestination = rootB / "elsewhere";
    DedupState freshState;
    const DedupResult bad =
        applyDeduplication(badDestination, filterMovedRecords(records, state), freshState);
    BOOST_CHECK(!bad.ok);
    BOOST_CHECK(bad.error.find("inside the primary folder") !=
                std::string::npos || bad.error.find("in the primary folder") != std::string::npos);
    BOOST_CHECK(!freshState.hasHistory());
}

BOOST_AUTO_TEST_CASE(state_is_saved_and_loaded_with_history_and_folders_are_listed) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto segregation = temp.path() / "segregation";
    writeText(rootA / "dup.txt", "same content");
    writeText(rootA / "sub" / "other.txt", "other content");
    writeText(rootB / "copy.txt", "same content");
    writeText(rootB / "sub" / "unique.txt", "only once");

    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    const std::vector<std::filesystem::path> candidates =
        collectFolderCandidates({rootA, rootB}, records, rootA);
    BOOST_CHECK(!candidates.empty());
    for (const std::filesystem::path& candidate : candidates) {
        BOOST_CHECK(candidate.lexically_normal().string().find(rootA.string()) != 0U);
    }
    BOOST_CHECK(std::find(candidates.begin(), candidates.end(), rootB.lexically_normal()) !=
                candidates.end());
    BOOST_CHECK(std::find(candidates.begin(), candidates.end(),
                          (rootB / "sub").lexically_normal()) != candidates.end());

    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveDuplicates;
    request.primaryFolder = rootA;
    request.segregationFolder = segregation;
    request.sourceFolder = rootB;
    BOOST_REQUIRE(applyDeduplication(request, records, state).ok);
    BOOST_REQUIRE_EQUAL(state.history.size(), 1U);

    const auto file = temp.path() / "workspace" / "dedup.tsv";
    saveDedupState(file, state);
    const DedupState loaded = loadDedupState(file);
    BOOST_CHECK_EQUAL(loaded.primaryFolder, state.primaryFolder);
    BOOST_CHECK_EQUAL(loaded.segregationFolder, state.segregationFolder);
    BOOST_CHECK(loaded.mode == DedupMode::MoveDuplicates);
    BOOST_REQUIRE_EQUAL(loaded.history.size(), 1U);
    const DedupOperation& operation = loaded.history.front();
    BOOST_CHECK(operation.mode == DedupMode::MoveDuplicates);
    BOOST_CHECK_EQUAL(operation.sourceFolder, rootB);
    BOOST_CHECK_EQUAL(operation.segregationFolder, segregation);
    BOOST_CHECK_EQUAL(operation.moved.size(), 1U);
    BOOST_CHECK_EQUAL(operation.moved.front().original,
                      (rootB / "copy.txt").lexically_normal());
    BOOST_CHECK_EQUAL(operation.moved.front().destination,
                      (segregation / "rootB" / "copy.txt").lexically_normal());

    // The loaded state filters the same records and can be undone.
    BOOST_CHECK(!hasRecord(filterMovedRecords(records, loaded), rootB / "copy.txt"));
    DedupState undoState = loaded;
    const DedupResult undone = undoLastDeduplication(undoState);
    BOOST_REQUIRE(undone.ok);
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(!undoState.hasHistory());
}

BOOST_AUTO_TEST_CASE(duplicate_mode_keeps_one_copy_when_all_copies_are_in_the_source) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto segregation = temp.path() / "segregation";
    writeText(rootA / "onlyA.txt", "alpha");
    writeText(rootB / "first.txt", "same in B");
    writeText(rootB / "second.txt", "same in B");

    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveDuplicates;
    request.primaryFolder = rootA;
    request.segregationFolder = segregation;
    request.sourceFolder = rootB;
    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK_EQUAL(result.movedFiles, 1U);
    BOOST_CHECK(std::filesystem::exists(rootB / "first.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "second.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "second.txt"));
}

BOOST_AUTO_TEST_CASE(atomic_folders_are_kept_whole_by_default) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto segregation = temp.path() / "segregation";
    writeText(rootA / "project" / "CMakeLists.txt", "project(x)");
    writeText(rootA / "project" / "a.txt", "same content");
    writeText(rootA / "project" / "b.txt", "same content");
    writeText(rootB / "copy.txt", "same content");
    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveDuplicates;
    request.primaryFolder = rootA;
    request.segregationFolder = segregation;

    // Without an atomic folder selection, no file moves out of the project.
    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK(result.failures.empty());
    BOOST_CHECK(std::filesystem::exists(rootA / "project" / "a.txt"));
    BOOST_CHECK(std::filesystem::exists(rootA / "project" / "b.txt"));
    BOOST_CHECK(result.protectedAtomicFiles >= 1U);
    // The non-atomic copy outside the project can still move.
    BOOST_CHECK(std::filesystem::exists(rootA / "project" / "a.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "copy.txt"));
}

BOOST_AUTO_TEST_CASE(duplicate_atomic_folder_moves_only_when_selected) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto segregation = temp.path() / "segregation";
    writeText(rootA / "pkg" / "CMakeLists.txt", "project(pkg)");
    writeText(rootA / "pkg" / "sub" / "code.cpp", "int main() { return 0; }");
    writeText(rootB / "pkg" / "CMakeLists.txt", "project(pkg)");
    writeText(rootB / "pkg" / "sub" / "code.cpp", "int main() { return 0; }");
    const std::vector<ScanRecord> records = scanRoots({rootA, rootB});
    DedupState state;

    DedupRequest request;
    request.mode = DedupMode::MoveDuplicates;
    request.primaryFolder = rootA;
    request.segregationFolder = segregation;

    // Default: no selection and no folder moves.
    const DedupResult kept = applyDeduplication(request, records, state);
    BOOST_REQUIRE(kept.ok);
    BOOST_CHECK_EQUAL(kept.movedFolders, 0U);
    BOOST_CHECK_EQUAL(kept.movedFiles, 0U);
    BOOST_CHECK(std::filesystem::exists(rootB / "pkg" / "sub" / "code.cpp"));
    BOOST_CHECK(!state.hasHistory());

    // With selection, the complete duplicate folder moves as one unit.
    DedupRequest selected = request;
    selected.atomicFolderMoves.push_back(rootB / "pkg");
    const DedupResult moved = applyDeduplication(selected, records, state);
    BOOST_REQUIRE(moved.ok);
    BOOST_CHECK(moved.failures.empty());
    BOOST_CHECK_EQUAL(moved.movedFolders, 1U);
    BOOST_CHECK_EQUAL(moved.movedFiles, 0U);
    BOOST_CHECK(!std::filesystem::exists(rootB / "pkg"));
    BOOST_CHECK(std::filesystem::exists(rootA / "pkg" / "sub" / "code.cpp"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "pkg" / "sub" / "code.cpp"));
    BOOST_REQUIRE_EQUAL(state.history.size(), 1U);
    BOOST_CHECK(state.history.back().moved.front().isDirectory);

    const DedupResult undone = undoLastDeduplication(state);
    BOOST_REQUIRE(undone.ok);
    BOOST_CHECK(std::filesystem::exists(rootB / "pkg" / "sub" / "code.cpp"));
    BOOST_CHECK(!std::filesystem::exists(segregation / "rootB" / "pkg"));
}

BOOST_AUTO_TEST_CASE(unique_mode_does_not_move_files_out_of_atomic_folder) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    const auto segregation = temp.path() / "segregation";
    writeText(root / "repo" / ".git" / "HEAD", "ref: refs/heads/main");
    writeText(root / "repo" / "tracked.txt", "tracked");
    writeText(root / "plain.txt", "plain unique");
    const std::vector<ScanRecord> records = scanRoots({root});
    DedupState state;
    DedupRequest request;
    request.mode = DedupMode::MoveUniqueToSegregation;
    request.primaryFolder = root;
    request.segregationFolder = segregation;
    const DedupResult result = applyDeduplication(request, records, state);
    BOOST_REQUIRE(result.ok);
    BOOST_CHECK(std::filesystem::exists(root / "repo" / "tracked.txt"));
    BOOST_CHECK(!std::filesystem::exists(root / "plain.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "root" / "plain.txt"));
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
