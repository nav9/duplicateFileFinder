#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "core/filesystem/folder_selection.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

namespace fs = std::filesystem;

void writeFile(const fs::path& path) {
    std::ofstream output(path, std::ios::binary);
    output << "content";
}

struct SelectionFixture {
    test::TempDirectory temp;
    fs::path alpha{temp / "alpha"};
    fs::path beta{temp / "beta"};
    fs::path noteFile{temp / "note.txt"};

    SelectionFixture() {
        fs::create_directories(alpha);
        fs::create_directories(beta);
        writeFile(noteFile);
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(FolderSelectionTests)

BOOST_AUTO_TEST_CASE(adds_existing_directories_and_keeps_input_order) {
    SelectionFixture fixture;
    FolderSelection selection;

    BOOST_CHECK(selection.add(fixture.beta) == FolderSelection::AddResult::Added);
    BOOST_CHECK(selection.add(fixture.alpha) == FolderSelection::AddResult::Added);

    BOOST_CHECK_EQUAL(selection.size(), 2U);
    BOOST_CHECK(!selection.empty());
    BOOST_CHECK(selection.contains(fixture.alpha));
    BOOST_CHECK(selection.contains(fixture.beta));
    BOOST_CHECK(selection.folders()[0] == fs::weakly_canonical(fixture.beta));
    BOOST_CHECK(selection.folders()[1] == fs::weakly_canonical(fixture.alpha));
}

BOOST_AUTO_TEST_CASE(rejects_empty_missing_and_non_directory_paths) {
    SelectionFixture fixture;
    FolderSelection selection;

    BOOST_CHECK(selection.add(fs::path{}) == FolderSelection::AddResult::NotADirectory);
    BOOST_CHECK(selection.add(fixture.noteFile) == FolderSelection::AddResult::NotADirectory);
    BOOST_CHECK(selection.add(fixture.temp / "missing") ==
                FolderSelection::AddResult::NotADirectory);
    BOOST_CHECK(selection.empty());
}

BOOST_AUTO_TEST_CASE(deduplicates_different_spellings_of_the_same_directory) {
    SelectionFixture fixture;
    FolderSelection selection;

    const fs::path trailingSlash(fixture.alpha.string() + "/");
    const fs::path dotChild = fixture.alpha / ".";
    const std::vector<fs::path> input{fixture.alpha, trailingSlash, dotChild, fixture.beta,
                                      fixture.noteFile, fixture.temp / "missing"};

    const FolderSelection::AddSummary summary = selection.addMany(input);

    BOOST_CHECK_EQUAL(summary.added, 2U);
    BOOST_CHECK_EQUAL(summary.alreadySelected, 2U);
    BOOST_CHECK_EQUAL(summary.rejected, 2U);
    BOOST_CHECK_EQUAL(summary.total(), input.size());
    BOOST_CHECK_EQUAL(selection.size(), 2U);
}

BOOST_AUTO_TEST_CASE(deduplicates_a_symlink_to_a_selected_directory) {
    SelectionFixture fixture;
    FolderSelection selection;

    const fs::path link = fixture.temp / "alpha-link";
    std::error_code error;
    fs::create_directory_symlink(fixture.alpha, link, error);
    if (error) {
        // Some filesystems do not allow symlinks for normal users.
        BOOST_WARN_MESSAGE(false, "Skipping symlink check: " << error.message());
        return;
    }

    BOOST_REQUIRE(selection.add(fixture.alpha) == FolderSelection::AddResult::Added);
    BOOST_CHECK(selection.add(link) == FolderSelection::AddResult::AlreadySelected);
    BOOST_CHECK(selection.contains(link));
    BOOST_CHECK_EQUAL(selection.size(), 1U);
}

BOOST_AUTO_TEST_CASE(removes_and_clears_selected_folders) {
    SelectionFixture fixture;
    FolderSelection selection;

    static_cast<void>(selection.addMany({fixture.alpha, fixture.beta}));

    BOOST_CHECK(selection.remove(fixture.alpha / "."));
    BOOST_CHECK(!selection.contains(fixture.alpha));
    BOOST_CHECK_EQUAL(selection.size(), 1U);
    BOOST_CHECK(!selection.remove(fixture.alpha));
    BOOST_CHECK(!selection.remove(fs::path{}));

    selection.clear();
    BOOST_CHECK(selection.empty());
    BOOST_CHECK_EQUAL(selection.size(), 0U);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
