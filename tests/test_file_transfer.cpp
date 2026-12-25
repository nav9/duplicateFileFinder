#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include "core/filesystem/file_transfer.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

void writeTextFile(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary);
    output << text;
}

std::string readTextFile(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

} // namespace

BOOST_AUTO_TEST_SUITE(FileTransferTests)

BOOST_AUTO_TEST_CASE(copy_a_file_keeps_the_source_and_creates_a_copy) {
    test::TempDirectory temp;
    const auto source = temp.path() / "left" / "a.txt";
    const auto destinationFolder = temp.path() / "right";
    writeTextFile(source, "content");
    std::filesystem::create_directories(destinationFolder);

    const TransferResult result = transferItem(source, destinationFolder, false);
    BOOST_CHECK(result.ok);
    BOOST_CHECK(result.hashVerified);
    BOOST_CHECK(!result.moved);
    BOOST_CHECK(result.destination == destinationFolder / "a.txt");
    BOOST_CHECK(std::filesystem::exists(source));
    BOOST_CHECK(std::filesystem::exists(destinationFolder / "a.txt"));
    BOOST_CHECK_EQUAL(readTextFile(destinationFolder / "a.txt"), "content");
}

BOOST_AUTO_TEST_CASE(move_a_file_removes_the_source) {
    test::TempDirectory temp;
    const auto source = temp.path() / "left" / "b.txt";
    const auto destinationFolder = temp.path() / "right";
    writeTextFile(source, "moved");
    std::filesystem::create_directories(destinationFolder);

    const TransferResult result = transferItem(source, destinationFolder, true);
    BOOST_CHECK(result.ok);
    BOOST_CHECK(result.hashVerified);
    BOOST_CHECK(result.moved);
    BOOST_CHECK(!std::filesystem::exists(source));
    BOOST_CHECK_EQUAL(readTextFile(destinationFolder / "b.txt"), "moved");
}

BOOST_AUTO_TEST_CASE(copy_and_move_work_for_folders) {
    test::TempDirectory temp;
    const auto sourceFolder = temp.path() / "left" / "project";
    const auto destinationFolder = temp.path() / "right";
    writeTextFile(sourceFolder / "one.txt", "one");
    writeTextFile(sourceFolder / "sub" / "two.txt", "two");
    std::filesystem::create_directories(destinationFolder);

    const TransferResult copied = transferItem(sourceFolder, destinationFolder, false);
    BOOST_CHECK(copied.ok);
    BOOST_CHECK(copied.hashVerified);
    BOOST_CHECK(std::filesystem::exists(destinationFolder / "project" / "sub" / "two.txt"));
    BOOST_CHECK(std::filesystem::exists(sourceFolder / "sub" / "two.txt"));

    const TransferResult moved = transferItem(sourceFolder, destinationFolder, true);
    BOOST_CHECK(!moved.ok); // The destination already has "project".
    BOOST_CHECK(!moved.hashVerified);
    BOOST_CHECK(!moved.error.empty());
}

BOOST_AUTO_TEST_CASE(move_a_folder_moves_all_content) {
    test::TempDirectory temp;
    const auto sourceFolder = temp.path() / "left" / "tree";
    const auto destinationFolder = temp.path() / "right";
    writeTextFile(sourceFolder / "a" / "b.txt", "nested");
    std::filesystem::create_directories(destinationFolder);

    const TransferResult result = transferItem(sourceFolder, destinationFolder, true);
    BOOST_CHECK(result.ok);
    BOOST_CHECK(result.hashVerified);
    BOOST_CHECK(!std::filesystem::exists(sourceFolder));
    BOOST_CHECK_EQUAL(readTextFile(destinationFolder / "tree" / "a" / "b.txt"), "nested");
}

BOOST_AUTO_TEST_CASE(missing_source_and_bad_destination_return_an_error) {
    test::TempDirectory temp;
    const auto destinationFolder = temp.path() / "right";
    std::filesystem::create_directories(destinationFolder);

    const TransferResult missing = transferItem(temp.path() / "missing.txt", destinationFolder, false);
    BOOST_CHECK(!missing.ok);
    BOOST_CHECK(!missing.hashVerified);
    BOOST_CHECK(!missing.error.empty());

    const auto source = temp.path() / "a.txt";
    writeTextFile(source, "text");
    const TransferResult noDestination =
        transferItem(source, temp.path() / "no-such-folder", false);
    BOOST_CHECK(!noDestination.ok);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
