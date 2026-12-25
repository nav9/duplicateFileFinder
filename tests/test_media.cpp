#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include "core/media/media_preview.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {

BOOST_AUTO_TEST_SUITE(MediaPreviewTests)

BOOST_AUTO_TEST_CASE(opencv_version_is_available) {
    const std::string version = opencvVersion();
    BOOST_CHECK(!version.empty());
    BOOST_CHECK(version.find('.') != std::string::npos);
}

BOOST_AUTO_TEST_CASE(image_preview_decodes_scales_and_converts_to_rgb) {
    test::TempDirectory temp;
    const auto file = temp.path() / "image.png";
    cv::Mat image(50, 100, CV_8UC3, cv::Scalar(0, 0, 255)); // red in BGR
    BOOST_REQUIRE(cv::imwrite(file.string(), image));

    const MediaPreview preview = loadMediaPreview(file, 60);
    BOOST_REQUIRE(preview.ok);
    BOOST_CHECK(!preview.isVideo);
    BOOST_CHECK_EQUAL(preview.sourceWidth, 100);
    BOOST_CHECK_EQUAL(preview.sourceHeight, 50);
    BOOST_CHECK_EQUAL(preview.width, 60);
    BOOST_CHECK_EQUAL(preview.height, 30);
    BOOST_REQUIRE_EQUAL(preview.rgb.size(),
                        static_cast<std::size_t>(preview.width * preview.height * 3));
    // Colour conversion puts red first in the RGB buffer.
    BOOST_CHECK_GT(preview.rgb[0], 200);
    BOOST_CHECK_LT(preview.rgb[2], 50);
}

BOOST_AUTO_TEST_CASE(small_image_is_not_scaled_up) {
    test::TempDirectory temp;
    const auto file = temp.path() / "small.png";
    cv::Mat image(20, 30, CV_8UC3, cv::Scalar(255, 0, 0));
    BOOST_REQUIRE(cv::imwrite(file.string(), image));

    const MediaPreview preview = loadMediaPreview(file, 640);
    BOOST_REQUIRE(preview.ok);
    BOOST_CHECK_EQUAL(preview.width, 30);
    BOOST_CHECK_EQUAL(preview.height, 20);
}

BOOST_AUTO_TEST_CASE(missing_or_invalid_file_reports_an_error) {
    test::TempDirectory temp;
    const MediaPreview missing = loadMediaPreview(temp.path() / "missing.png");
    BOOST_CHECK(!missing.ok);
    BOOST_CHECK(!missing.error.empty());

    const auto garbage = temp.path() / "garbage.bin";
    std::ofstream(garbage) << "not an image";
    const MediaPreview invalid = loadMediaPreview(garbage);
    BOOST_CHECK(!invalid.ok);
    BOOST_CHECK(!invalid.error.empty());

    BOOST_CHECK(!loadMediaPreview({}).ok);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
