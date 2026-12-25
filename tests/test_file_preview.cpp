#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include "core/filesystem/file_preview.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

void writeBytes(const std::filesystem::path& file, const std::string& content) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream output(file, std::ios::binary);
    output << content;
}

} // namespace

BOOST_AUTO_TEST_SUITE(FilePreviewTests)

BOOST_AUTO_TEST_CASE(text_files_show_text_and_limit_the_preview_length) {
    test::TempDirectory temp;
    const auto file = temp.path() / "notes.txt";
    writeBytes(file, "first line\nsecond line\n");

    const FilePreview preview = loadFilePreview(file, 240, 2048U);
    BOOST_REQUIRE(preview.ok);
    BOOST_CHECK(preview.kind == FilePreviewKind::Text);
    BOOST_CHECK_EQUAL(preview.text, "first line\nsecond line\n");
    BOOST_CHECK(!preview.truncated);

    const FilePreview shortPreview = loadFilePreview(file, 240, 5U);
    BOOST_REQUIRE(shortPreview.ok);
    BOOST_CHECK(shortPreview.kind == FilePreviewKind::Text);
    BOOST_CHECK_EQUAL(shortPreview.text, "first");
    BOOST_CHECK(shortPreview.truncated);
}

BOOST_AUTO_TEST_CASE(image_files_show_pixels_and_video_is_not_needed) {
    test::TempDirectory temp;
    const auto file = temp.path() / "image.png";
    cv::Mat image(30, 40, CV_8UC3, cv::Scalar(255, 0, 0)); // blue in BGR
    BOOST_REQUIRE(cv::imwrite(file.string(), image));

    const FilePreview preview = loadFilePreview(file, 100);
    BOOST_REQUIRE(preview.ok);
    BOOST_CHECK(preview.kind == FilePreviewKind::Image);
    BOOST_CHECK_EQUAL(preview.width, 40);
    BOOST_CHECK_EQUAL(preview.height, 30);
    BOOST_REQUIRE_EQUAL(preview.rgb.size(), static_cast<std::size_t>(40 * 30 * 3));
    BOOST_CHECK_LT(preview.rgb[0], 50);
    BOOST_CHECK_GT(preview.rgb[2], 200);
}

BOOST_AUTO_TEST_CASE(binary_files_and_missing_files_report_no_preview) {
    test::TempDirectory temp;
    const auto binary = temp.path() / "data.bin";
    writeBytes(binary, std::string("\x00\x01\x02\x03not media", 14));
    const FilePreview binaryPreview = loadFilePreview(binary);
    BOOST_CHECK(!binaryPreview.ok);
    BOOST_CHECK(binaryPreview.kind == FilePreviewKind::Unsupported);
    BOOST_CHECK(!binaryPreview.error.empty());

    const FilePreview missing = loadFilePreview(temp.path() / "missing.txt");
    BOOST_CHECK(!missing.ok);
    BOOST_CHECK(!missing.error.empty());

    const FilePreview folder = loadFilePreview(temp.path());
    BOOST_CHECK(!folder.ok);
}

BOOST_AUTO_TEST_CASE(file_details_report_path_size_dates_and_permissions) {
    test::TempDirectory temp;
    const auto file = temp.path() / "details.txt";
    writeBytes(file, "twelve bytes");

    const FileDetails details = readFileDetails(file);
    BOOST_CHECK_EQUAL(details.path, file);
    BOOST_CHECK(!details.isDirectory);
    BOOST_CHECK_EQUAL(details.size, 12U);
    BOOST_CHECK(!details.created.empty());
    BOOST_CHECK(details.created != "Unknown");
    BOOST_CHECK(details.created.size() == 19U);
    BOOST_CHECK(!details.modified.empty());
    BOOST_CHECK(details.modified != "Unknown");
    BOOST_CHECK(details.modified.size() == 19U);
#if defined(__unix__) || defined(__APPLE__)
    BOOST_CHECK_EQUAL(details.permissions.size(), 9U);
#else
    BOOST_CHECK(!details.permissions.empty());
#endif

    const FileDetails folderDetails = readFileDetails(temp.path());
    BOOST_CHECK(folderDetails.isDirectory);

    const FileDetails missing = readFileDetails(temp.path() / "missing.txt");
    BOOST_CHECK_EQUAL(missing.created, "Unknown");
    BOOST_CHECK_EQUAL(missing.modified, "Unknown");
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
