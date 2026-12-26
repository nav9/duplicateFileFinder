#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/image_hash/image_hash.hpp"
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

BOOST_AUTO_TEST_SUITE(ImageScanTests)

BOOST_AUTO_TEST_CASE(image_file_check_includes_webp_and_excludes_text) {
    BOOST_CHECK(isImageFile("photo.png"));
    BOOST_CHECK(isImageFile("photo.WEBP"));
    BOOST_CHECK(isImageFile("photo.jpeg"));
    BOOST_CHECK(isImageFile("photo.tiff"));
    BOOST_CHECK(!isImageFile("notes.txt"));
    BOOST_CHECK(!isImageFile("archive.zip"));
    BOOST_CHECK(!isImageFile("image"));
}

BOOST_AUTO_TEST_CASE(scan_finds_only_images_and_flags_different_blake3_matches) {
    test::TempDirectory temp;
    const auto rootA = temp.path() / "rootA";
    const auto rootB = temp.path() / "rootB";
    const auto rootC = temp.path() / "rootC";
    std::filesystem::create_directories(rootA / "nested");
    std::filesystem::create_directories(rootB);
    std::filesystem::create_directories(rootC);

    const cv::Mat base = makePattern(120, 160);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    const auto baseFile = rootA / "base.png";
    const auto smallFile = rootB / "small.png";
    const auto copyFile = rootB / "copy.png";
    const auto otherFile = rootC / "other.png";
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), base));
    BOOST_REQUIRE(cv::imwrite(smallFile.string(), small));
    BOOST_REQUIRE(cv::imwrite(otherFile.string(), makeOther(120, 160)));
    std::filesystem::copy_file(baseFile, copyFile);

    // Non-image files must be ignored.
    {
        std::ofstream notes(rootA / "notes.txt");
        notes << "not an image";
    }
    {
        std::ofstream nested(rootA / "nested" / "data.json");
        nested << "{}";
    }

    const ImageScanResult result =
        scanImageFolders({rootA, rootB, rootC}, ImageHashAlgorithm::PHash, 24);
    BOOST_CHECK_EQUAL(result.imageCount, 4U);
    BOOST_CHECK_EQUAL(result.records.size(), 4U);
    BOOST_CHECK(result.errors.empty());

    bool sawDifferentBlake3Pair = false;
    bool sawSameBlake3Pair = false;
    for (const ImageMatchPair& pair : result.pairs) {
        if (pair.first >= result.records.size() || pair.second >= result.records.size()) {
            BOOST_FAIL("pair index is out of range");
            continue;
        }
        const auto& first = result.records[pair.first];
        const auto& second = result.records[pair.second];
        const bool same = first.blake3 == second.blake3;
        BOOST_CHECK_EQUAL(pair.sameBlake3, same);
        if (same) {
            sawSameBlake3Pair = true;
        } else {
            sawDifferentBlake3Pair = true;
        }
    }
    BOOST_CHECK(sawDifferentBlake3Pair);
    BOOST_CHECK(sawSameBlake3Pair);

    BOOST_CHECK_EQUAL(result.perceptualOnlyImages, 3U);
    for (const ImageRecord& record : result.records) {
        const bool isOther = record.path == otherFile.lexically_normal();
        const bool isNote = record.path.extension() == ".txt" ||
                            record.path.extension() == ".json";
        BOOST_CHECK(!isNote);
        if (isOther) {
            BOOST_CHECK(!record.hasPerceptualMatch);
            BOOST_CHECK(!record.perceptualMatchOnly);
        } else {
            BOOST_CHECK(record.perceptualMatchOnly);
        }
    }
    const bool sawBase = std::any_of(result.records.begin(), result.records.end(),
                                     [&](const ImageRecord& record) {
                                         return record.path == baseFile.lexically_normal();
                                     });
    BOOST_CHECK(sawBase);
}

BOOST_AUTO_TEST_CASE(same_blake3_only_matches_are_not_perceptual_only_and_webp_is_scanned) {
    test::TempDirectory temp;
    const auto root = temp.path() / "same";
    std::filesystem::create_directories(root);
    const auto original = root / "a.png";
    const auto copy = root / "copy.png";
    const auto webp = root / "photo.webp";
    BOOST_REQUIRE(cv::imwrite(original.string(), makePattern(120, 160)));
    std::filesystem::copy_file(original, copy);
    BOOST_REQUIRE(cv::imwrite(webp.string(), makeOther(120, 160)));

    const ImageScanResult result =
        scanImageFolders({root}, ImageHashAlgorithm::PHash, 24);
    BOOST_CHECK_EQUAL(result.imageCount, 3U);
    BOOST_REQUIRE_EQUAL(result.pairs.size(), 1U);
    BOOST_CHECK(result.pairs.front().sameBlake3);
    BOOST_CHECK_EQUAL(result.perceptualOnlyImages, 0U);
    bool sawWebp = false;
    for (const ImageRecord& record : result.records) {
        BOOST_CHECK(!record.perceptualMatchOnly);
        if (record.path.extension() == ".webp") {
            sawWebp = true;
        }
    }
    BOOST_CHECK(sawWebp);

    const ImageScanResult missing =
        scanImageFolders({temp.path() / "missing"}, ImageHashAlgorithm::PHash, 24);
    BOOST_CHECK_EQUAL(missing.imageCount, 0U);
    BOOST_CHECK(!missing.errors.empty());
}

BOOST_AUTO_TEST_CASE(image_scan_notes_atomic_folders) {
    test::TempDirectory temp;
    const auto root = temp.path() / "root";
    const auto repo = root / "repo";
    std::filesystem::create_directories(repo / ".git");
    {
        std::ofstream head(repo / ".git" / "HEAD");
        head << "ref: refs/heads/main";
    }
    BOOST_REQUIRE(cv::imwrite((repo / "photo.png").string(), makePattern(60, 80)));
    const ImageScanResult result = scanImageFolders({root}, ImageHashAlgorithm::PHash, 24);
    BOOST_REQUIRE_EQUAL(result.atomicFolders.size(), 1U);
    BOOST_CHECK_EQUAL(result.atomicFolders.front().path, repo.lexically_normal());
    BOOST_CHECK(result.atomicFolders.front().properties.atomic);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
