#include <boost/test/unit_test.hpp>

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

BOOST_AUTO_TEST_SUITE(ImageHashTests)

BOOST_AUTO_TEST_CASE(algorithms_have_stable_names_ids_and_parsing) {
    const std::vector<ImageHashAlgorithm>& algorithms = allImageHashAlgorithms();
    BOOST_REQUIRE_EQUAL(algorithms.size(), 6U);
    const std::vector<std::string> names{"PHash",           "AverageHash",      "BlockMeanHash",
                                         "MarrHildrethHash", "RadialVarianceHash",
                                         "ColorMomentHash"};
    for (std::size_t index = 0U; index < algorithms.size(); ++index) {
        BOOST_CHECK_EQUAL(std::string(imageHashAlgorithmName(algorithms[index])), names[index]);
        const auto parsedId = parseImageHashAlgorithm(imageHashAlgorithmId(algorithms[index]));
        BOOST_REQUIRE(parsedId);
        BOOST_CHECK(*parsedId == algorithms[index]);
        const auto parsedName = parseImageHashAlgorithm(names[index]);
        BOOST_REQUIRE(parsedName);
        BOOST_CHECK(*parsedName == algorithms[index]);
    }
    BOOST_CHECK(!parseImageHashAlgorithm("unknown"));
}

BOOST_AUTO_TEST_CASE(hashing_resizes_and_hashes_with_every_algorithm) {
    test::TempDirectory temp;
    const auto baseFile = temp.path() / "base.png";
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), makePattern(120, 160)));

    for (const ImageHashAlgorithm algorithm : allImageHashAlgorithms()) {
        const ImageHashResult full = computeImageHash(baseFile, algorithm, 1.0);
        BOOST_REQUIRE(full.ok);
        BOOST_CHECK(full.algorithm == algorithm);
        BOOST_CHECK_EQUAL(full.imageWidth, 160);
        BOOST_CHECK_EQUAL(full.imageHeight, 120);
        BOOST_CHECK(!full.hash.empty());
        BOOST_CHECK(full.hashRows > 0);
        BOOST_CHECK(full.hashCols > 0);

        const ImageHashResult half = computeImageHash(baseFile, algorithm, 0.5);
        BOOST_REQUIRE(half.ok);
        BOOST_CHECK_EQUAL(half.imageWidth, 80);
        BOOST_CHECK_EQUAL(half.imageHeight, 60);
        BOOST_CHECK(!half.hash.empty());
    }

    const ImageHashResult badRatio =
        computeImageHash(baseFile, ImageHashAlgorithm::PHash, 0.0);
    BOOST_CHECK(!badRatio.ok);
    BOOST_CHECK(!badRatio.error.empty());
    const ImageHashResult tooLarge =
        computeImageHash(baseFile, ImageHashAlgorithm::PHash, 1.5);
    BOOST_CHECK(!tooLarge.ok);

    const ImageHashResult missing =
        computeImageHash(temp.path() / "missing.png", ImageHashAlgorithm::PHash, 1.0);
    BOOST_CHECK(!missing.ok);
    BOOST_CHECK(!missing.error.empty());

    const auto notImage = temp.path() / "notes.txt";
    {
        std::ofstream output(notImage);
        output << "this is not an image";
    }
    const ImageHashResult invalid = computeImageHash(notImage, ImageHashAlgorithm::PHash, 1.0);
    BOOST_CHECK(!invalid.ok);
    BOOST_CHECK(!invalid.error.empty());
}

BOOST_AUTO_TEST_CASE(resized_images_match_and_different_images_do_not_match) {
    test::TempDirectory temp;
    const auto baseFile = temp.path() / "base.png";
    const auto smallFile = temp.path() / "small.png";
    const auto otherFile = temp.path() / "other.png";
    const cv::Mat base = makePattern(120, 160);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), base));
    BOOST_REQUIRE(cv::imwrite(smallFile.string(), small));
    BOOST_REQUIRE(cv::imwrite(otherFile.string(), makeOther(120, 160)));

    for (const ImageHashAlgorithm algorithm : allImageHashAlgorithms()) {
        const ImageHashResult baseHash = computeImageHash(baseFile, algorithm, 1.0);
        const ImageHashResult smallHash = computeImageHash(smallFile, algorithm, 1.0);
        const ImageHashResult otherHash = computeImageHash(otherFile, algorithm, 1.0);
        BOOST_REQUIRE(baseHash.ok);
        BOOST_REQUIRE(smallHash.ok);
        BOOST_REQUIRE(otherHash.ok);

        const ImageHashScore match = compareImageHashes(baseHash, smallHash);
        BOOST_REQUIRE(match.ok);
        BOOST_CHECK(match.match);
        BOOST_CHECK_GT(match.similarity, 0.8);

        const ImageHashScore different = compareImageHashes(baseHash, otherHash);
        BOOST_REQUIRE(different.ok);
        BOOST_CHECK(!different.match);
        BOOST_CHECK_LT(different.similarity, 0.8);

        // The same resize ratio keeps the resized images a match.
        const ImageHashResult baseHalf = computeImageHash(baseFile, algorithm, 0.5);
        const ImageHashResult smallHalf = computeImageHash(smallFile, algorithm, 0.5);
        BOOST_REQUIRE(baseHalf.ok);
        BOOST_REQUIRE(smallHalf.ok);
        const ImageHashScore halfMatch = compareImageHashes(baseHalf, smallHalf);
        BOOST_REQUIRE(halfMatch.ok);
        BOOST_CHECK(halfMatch.match);
    }

    const ImageHashResult pHash = computeImageHash(baseFile, ImageHashAlgorithm::PHash, 1.0);
    const ImageHashResult averageHash =
        computeImageHash(baseFile, ImageHashAlgorithm::AverageHash, 1.0);
    const ImageHashScore mixed = compareImageHashes(pHash, averageHash);
    BOOST_CHECK(!mixed.ok);
    BOOST_CHECK(!mixed.error.empty());
}

BOOST_AUTO_TEST_CASE(compare_image_files_reports_every_pair_size_and_error) {
    test::TempDirectory temp;
    const auto baseFile = temp.path() / "base.png";
    const auto smallFile = temp.path() / "small.png";
    const auto otherFile = temp.path() / "other.png";
    const cv::Mat base = makePattern(120, 160);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), base));
    BOOST_REQUIRE(cv::imwrite(smallFile.string(), small));
    BOOST_REQUIRE(cv::imwrite(otherFile.string(), makeOther(120, 160)));

    const std::vector<ImageHashAlgorithm>& algorithms = allImageHashAlgorithms();
    const std::vector<double> ratios{1.0, 0.5};
    const ImageComparisonReport report =
        compareImageFiles({baseFile, smallFile, otherFile}, algorithms, ratios);
    BOOST_CHECK_EQUAL(report.imageCount, 3U);
    BOOST_CHECK(report.errors.empty());
    BOOST_CHECK_EQUAL(report.pairs.size(), 3U * 6U * 2U);

    bool foundMatch = false;
    bool foundDifferent = false;
    bool foundHalfSize = false;
    for (const ImagePairComparison& pair : report.pairs) {
        if (pair.algorithm == ImageHashAlgorithm::PHash && pair.resizeRatio == 1.0 &&
            pair.first == 0U && pair.second == 1U) {
            BOOST_CHECK(pair.match);
            foundMatch = true;
        }
        if (pair.algorithm == ImageHashAlgorithm::PHash && pair.resizeRatio == 1.0 &&
            pair.first == 0U && pair.second == 2U) {
            BOOST_CHECK(!pair.match);
            foundDifferent = true;
        }
        if (pair.algorithm == ImageHashAlgorithm::ColorMomentHash && pair.resizeRatio == 0.5 &&
            pair.first == 0U && pair.second == 1U) {
            BOOST_CHECK(pair.match);
            foundHalfSize = true;
        }
    }
    BOOST_CHECK(foundMatch);
    BOOST_CHECK(foundDifferent);
    BOOST_CHECK(foundHalfSize);

    const ImageComparisonReport withError =
        compareImageFiles({baseFile, temp.path() / "missing.png"},
                          {ImageHashAlgorithm::PHash}, {1.0});
    BOOST_CHECK(withError.pairs.empty());
    BOOST_REQUIRE_EQUAL(withError.errors.size(), 1U);
    BOOST_CHECK(withError.errors.front().find("missing.png") != std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
