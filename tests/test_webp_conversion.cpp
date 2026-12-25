#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/image_hash/webp_conversion.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

cv::Mat makePattern(int rows, int cols) {
    cv::Mat image(rows, cols, CV_8UC3);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            image.at<cv::Vec3b>(row, col) =
                cv::Vec3b(static_cast<uchar>((row * 255) / rows),
                          static_cast<uchar>((col * 255) / cols),
                          static_cast<uchar>(((row + col) * 255) / (rows + cols)));
        }
    }
    cv::rectangle(image, cv::Rect(cols / 8, rows / 8, cols / 3, rows / 3),
                  cv::Scalar(10, 240, 240), -1);
    cv::circle(image, cv::Point((cols * 3) / 4, (rows * 4) / 5), rows / 5,
               cv::Scalar(240, 40, 180), -1);
    return image;
}

cv::Mat makeOther(int rows, int cols) {
    cv::Mat image(rows, cols, CV_8UC3);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            image.at<cv::Vec3b>(row, col) =
                cv::Vec3b(static_cast<uchar>(255 - ((row * 3) % 255)),
                          static_cast<uchar>((col * 5) % 255),
                          static_cast<uchar>((row * col) % 255));
        }
    }
    return image;
}

} // namespace

BOOST_AUTO_TEST_SUITE(WebpConversionTests)

BOOST_AUTO_TEST_CASE(conversion_backs_up_then_deletes_webp_and_undo_restores_it) {
    test::TempDirectory temp;
    const auto root = temp.path() / "photos";
    const auto backup = temp.path() / "backup";
    std::filesystem::create_directories(root / "sub");
    const auto firstWebp = root / "a.webp";
    const auto secondWebp = root / "sub" / "b.webp";
    const auto keepPng = root / "keep.png";
    BOOST_REQUIRE(cv::imwrite(firstWebp.string(), makePattern(120, 160)));
    cv::Mat small;
    cv::resize(makePattern(120, 160), small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    BOOST_REQUIRE(cv::imwrite(secondWebp.string(), small));
    BOOST_REQUIRE(cv::imwrite(keepPng.string(), makeOther(120, 160)));

    WebpConversionState state;
    const WebpConversionResult result = convertWebpFiles({root}, backup, state);
    BOOST_CHECK(result.ok);
    BOOST_CHECK_EQUAL(result.converted, 2U);
    BOOST_CHECK_EQUAL(result.failed, 0U);
    BOOST_CHECK(result.errors.empty());
    BOOST_CHECK_EQUAL(result.convertedPngs.size(), 2U);
    BOOST_REQUIRE_EQUAL(state.entries.size(), 2U);

    // The original WebP files are deleted and PNG files exist at their places.
    BOOST_CHECK(!std::filesystem::exists(firstWebp));
    BOOST_CHECK(!std::filesystem::exists(secondWebp));
    BOOST_CHECK(std::filesystem::exists(root / "a.png"));
    BOOST_CHECK(std::filesystem::exists(root / "sub" / "b.png"));
    BOOST_CHECK(std::filesystem::exists(keepPng));
    BOOST_CHECK(!cv::imread((root / "a.png").string()).empty());
    BOOST_CHECK(!cv::imread((root / "sub" / "b.png").string()).empty());

    // Backup copies exist with the same folder structure as the originals.
    const auto firstBackup = backup / "photos" / "a.webp";
    const auto secondBackup = backup / "photos" / "sub" / "b.webp";
    BOOST_REQUIRE(std::filesystem::exists(firstBackup));
    BOOST_REQUIRE(std::filesystem::exists(secondBackup));
    bool sawFirst = false;
    bool sawSecond = false;
    for (const WebpConversion& entry : state.entries) {
        if (entry.webpPath == firstWebp.lexically_normal()) {
            BOOST_CHECK(entry.pngPath == (root / "a.png").lexically_normal());
            BOOST_CHECK(entry.backupPath == firstBackup.lexically_normal());
            sawFirst = true;
        }
        if (entry.webpPath == secondWebp.lexically_normal()) {
            BOOST_CHECK(entry.pngPath == (root / "sub" / "b.png").lexically_normal());
            BOOST_CHECK(entry.backupPath == secondBackup.lexically_normal());
            sawSecond = true;
        }
    }
    BOOST_CHECK(sawFirst);
    BOOST_CHECK(sawSecond);

    // The conversion state is saved and loaded from the workspace file.
    const auto stateFile = temp.path() / "workspace" / "webp.tsv";
    saveWebpConversionState(stateFile, state);
    WebpConversionState loaded = loadWebpConversionState(stateFile);
    BOOST_CHECK_EQUAL(loaded.entries.size(), 2U);
    BOOST_CHECK(loaded.backupFolder == backup.lexically_normal());
    BOOST_CHECK(loaded.entries.front().webpPath == state.entries.front().webpPath);
    BOOST_CHECK(loaded.entries.back().backupPath == state.entries.back().backupPath);

    // Undo deletes the PNG files and copies the WebP files back.
    const WebpConversionResult undo = undoWebpConversions(loaded);
    BOOST_CHECK(undo.ok);
    BOOST_CHECK_EQUAL(undo.converted, 2U);
    BOOST_CHECK_EQUAL(undo.failed, 0U);
    BOOST_CHECK(undo.errors.empty());
    BOOST_CHECK(!loaded.hasEntries());
    BOOST_CHECK(std::filesystem::exists(firstWebp));
    BOOST_CHECK(std::filesystem::exists(secondWebp));
    BOOST_CHECK(!std::filesystem::exists(root / "a.png"));
    BOOST_CHECK(!std::filesystem::exists(root / "sub" / "b.png"));
    BOOST_CHECK(std::filesystem::exists(keepPng));
    BOOST_CHECK(!cv::imread(firstWebp.string()).empty());
    BOOST_CHECK(!cv::imread(secondWebp.string()).empty());
    BOOST_CHECK(std::filesystem::exists(firstBackup));
    BOOST_CHECK(std::filesystem::exists(secondBackup));

    saveWebpConversionState(stateFile, loaded);
    const WebpConversionState afterUndo = loadWebpConversionState(stateFile);
    BOOST_CHECK(!afterUndo.hasEntries());
}

BOOST_AUTO_TEST_CASE(conversion_validates_backup_and_keeps_bad_or_conflicting_files) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    std::filesystem::create_directories(root);
    const auto goodWebp = root / "good.webp";
    const auto badWebp = root / "bad.webp";
    BOOST_REQUIRE(cv::imwrite(goodWebp.string(), makePattern(120, 160)));
    {
        std::ofstream bad(badWebp);
        bad << "this is not a WebP image";
    }

    WebpConversionState state;
    WebpConversionResult result = convertWebpFiles({root}, "", state);
    BOOST_CHECK(!result.ok);
    BOOST_CHECK(!result.error.empty());
    BOOST_CHECK(std::filesystem::exists(goodWebp));

    result = convertWebpFiles({root}, root / "backup", state);
    BOOST_CHECK(!result.ok);
    BOOST_CHECK(result.error.find("outside") != std::string::npos);
    BOOST_CHECK(std::filesystem::exists(goodWebp));
    BOOST_REQUIRE(state.entries.empty());

    const auto backup = temp.path() / "backup";
    result = convertWebpFiles({root}, backup, state);
    BOOST_CHECK(result.ok);
    BOOST_CHECK_EQUAL(result.converted, 1U);
    BOOST_CHECK_EQUAL(result.failed, 1U);
    BOOST_CHECK(!result.errors.empty());
    BOOST_REQUIRE_EQUAL(state.entries.size(), 1U);
    BOOST_CHECK(std::filesystem::exists(root / "good.png"));
    BOOST_CHECK(!std::filesystem::exists(goodWebp));
    BOOST_CHECK(std::filesystem::exists(badWebp));
    BOOST_CHECK(!std::filesystem::exists(root / "bad.png"));
    BOOST_CHECK(std::filesystem::exists(backup / "root" / "good.webp"));
    BOOST_CHECK(!std::filesystem::exists(backup / "root" / "bad.webp"));

    const WebpConversionResult undo = undoWebpConversions(state);
    BOOST_CHECK(undo.ok);
    BOOST_CHECK_EQUAL(undo.converted, 1U);
    BOOST_CHECK(std::filesystem::exists(goodWebp));
    BOOST_CHECK(!std::filesystem::exists(root / "good.png"));
    BOOST_CHECK(std::filesystem::exists(badWebp));

    // A WebP file is not converted when a PNG file with the same name exists.
    const auto conflictRoot = temp.path() / "conflict";
    std::filesystem::create_directories(conflictRoot);
    const auto conflictWebp = conflictRoot / "same.webp";
    const auto conflictPng = conflictRoot / "same.png";
    BOOST_REQUIRE(cv::imwrite(conflictWebp.string(), makePattern(120, 160)));
    BOOST_REQUIRE(cv::imwrite(conflictPng.string(), makeOther(120, 160)));
    WebpConversionState conflictState;
    const WebpConversionResult conflict =
        convertWebpFiles({conflictRoot}, temp.path() / "backup2", conflictState);
    BOOST_CHECK(conflict.ok);
    BOOST_CHECK_EQUAL(conflict.converted, 0U);
    BOOST_CHECK_EQUAL(conflict.failed, 1U);
    BOOST_CHECK(!conflict.errors.empty());
    BOOST_CHECK(conflictState.entries.empty());
    BOOST_CHECK(std::filesystem::exists(conflictWebp));
    BOOST_CHECK(!cv::imread(conflictPng.string()).empty());
    BOOST_CHECK(!std::filesystem::exists(temp.path() / "backup2" / "conflict" / "same.webp"));

    const WebpConversionResult noUndo = undoWebpConversions(conflictState);
    BOOST_CHECK(!noUndo.ok);
    BOOST_CHECK(!noUndo.error.empty());
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
