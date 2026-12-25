#include "core/media/media_preview.hpp"

#include <algorithm>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

namespace dupli {

MediaPreview loadMediaPreview(const std::filesystem::path& file, int maxDimension) {
    MediaPreview preview;
    if (file.empty()) {
        preview.error = "No file was given.";
        return preview;
    }

    cv::Mat frame;
    bool isVideo = false;

    try {
        frame = cv::imread(file.string(), cv::IMREAD_COLOR);
        if (frame.empty()) {
            cv::VideoCapture capture(file.string());
            if (capture.isOpened()) {
                capture >> frame;
                isVideo = !frame.empty();
            }
        }
    } catch (const cv::Exception& exception) {
        preview.error = std::string("OpenCV error: ") + exception.what();
        return preview;
    }

    if (frame.empty()) {
        preview.error = "OpenCV cannot read this image or video file.";
        return preview;
    }

    preview.sourceWidth = frame.cols;
    preview.sourceHeight = frame.rows;
    preview.isVideo = isVideo;

    if (maxDimension > 0) {
        const int largest = std::max(frame.cols, frame.rows);
        if (largest > maxDimension) {
            const double scale = static_cast<double>(maxDimension) / static_cast<double>(largest);
            cv::Mat resized;
            cv::resize(frame, resized, cv::Size(), scale, scale, cv::INTER_AREA);
            frame = resized;
        }
    }

    cv::Mat rgb;
    cv::cvtColor(frame, rgb, cv::COLOR_BGR2RGB);
    if (!rgb.isContinuous()) {
        rgb = rgb.clone();
    }

    preview.width = rgb.cols;
    preview.height = rgb.rows;
    const std::size_t byteCount =
        static_cast<std::size_t>(rgb.rows) * static_cast<std::size_t>(rgb.cols) * 3U;
    preview.rgb.assign(rgb.data, rgb.data + byteCount);
    preview.ok = true;
    return preview;
}

std::string opencvVersion() {
    return CV_VERSION;
}

} // namespace dupli
