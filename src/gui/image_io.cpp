#include "dupli/gui/image_io.hpp"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <vector>

namespace dupli {
namespace gui {

namespace {

bool read_file_bytes(const std::filesystem::path& path, std::vector<uchar>& bytes) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size <= 0) return false;
    file.seekg(0, std::ios::beg);
    bytes.resize(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return static_cast<std::streamoff>(file.gcount()) == size;
}

bool mat_to_wx_image(const cv::Mat& bgr, wxImage& out) {
    if (bgr.empty()) return false;
    cv::Mat rgb;
    if (bgr.channels() == 1) {
        cv::cvtColor(bgr, rgb, cv::COLOR_GRAY2RGB);
    } else if (bgr.channels() == 4) {
        cv::cvtColor(bgr, rgb, cv::COLOR_BGRA2RGB);
    } else {
        cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    }
    if (rgb.empty() || rgb.cols <= 0 || rgb.rows <= 0) return false;
    if (!rgb.isContinuous()) rgb = rgb.clone();
    out.Create(rgb.cols, rgb.rows, false);
    if (!out.IsOk()) return false;
    std::memcpy(out.GetData(), rgb.data,
                static_cast<size_t>(rgb.cols) * static_cast<size_t>(rgb.rows) * 3u);
    return true;
}

wxImage mat_to_wx_image(const cv::Mat& bgr) {
    wxImage image;
    mat_to_wx_image(bgr, image);
    return image;
}

} // namespace

bool decode_image(const std::filesystem::path& path, wxImage& out) {
    out = wxImage();
    std::vector<uchar> bytes;
    if (!read_file_bytes(path, bytes)) return false;
    // Decode from memory so WebP and Unicode paths follow one code path.
    const cv::Mat bgr = cv::imdecode(bytes, cv::IMREAD_COLOR);
    return !bgr.empty() && mat_to_wx_image(bgr, out);
}

wxImage scale_image(const wxImage& source, int width, int height) {
    if (!source.IsOk() || width <= 0 || height <= 0) return wxImage();
    if (source.GetWidth() == width && source.GetHeight() == height) return source;
    cv::Mat rgb(source.GetHeight(), source.GetWidth(), CV_8UC3,
                const_cast<unsigned char*>(source.GetData()));
    cv::Mat bgr;
    cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    cv::Mat resized;
    const int interpolation =
        width < source.GetWidth() || height < source.GetHeight() ? cv::INTER_AREA : cv::INTER_LINEAR;
    cv::resize(bgr, resized, cv::Size(width, height), 0, 0, interpolation);
    return mat_to_wx_image(resized);
}

wxImage scale_image_to_fit(const wxImage& source, int maxWidth, int maxHeight) {
    if (!source.IsOk()) return wxImage();
    const int width = source.GetWidth();
    const int height = source.GetHeight();
    if (width <= 0 || height <= 0 || maxWidth <= 0 || maxHeight <= 0) return wxImage();
    const double scale = std::min({1.0, static_cast<double>(maxWidth) / width,
                                   static_cast<double>(maxHeight) / height});
    return scale_image(source, std::max(1, static_cast<int>(width * scale + 0.5)),
                       std::max(1, static_cast<int>(height * scale + 0.5)));
}

wxImage pixelate_image(const wxImage& source, int grid, int displaySize) {
    if (!source.IsOk() || grid <= 0 || displaySize <= 0) return wxImage();
    cv::Mat rgb(source.GetHeight(), source.GetWidth(), CV_8UC3,
                const_cast<unsigned char*>(source.GetData()));
    cv::Mat bgr;
    cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    cv::Mat small;
    cv::resize(bgr, small, cv::Size(grid, grid), 0, 0, cv::INTER_AREA);
    cv::Mat enlarged;
    cv::resize(small, enlarged, cv::Size(displaySize, displaySize), 0, 0, cv::INTER_NEAREST);
    return mat_to_wx_image(enlarged);
}

bool convert_webp_to_png_in_memory(const std::filesystem::path& webpPath,
                                   const std::filesystem::path& pngPath, std::string* error) {
    std::vector<uchar> bytes;
    if (!read_file_bytes(webpPath, bytes)) {
        if (error) *error = "Could not read " + webpPath.string();
        return false;
    }
    const cv::Mat image = cv::imdecode(bytes, cv::IMREAD_UNCHANGED);
    if (image.empty()) {
        if (error) *error = "OpenCV could not decode " + webpPath.string();
        return false;
    }
    std::vector<uchar> encoded;
    if (!cv::imencode(".png", image, encoded) || encoded.empty()) {
        if (error) *error = "OpenCV could not encode PNG for " + webpPath.string();
        return false;
    }
    std::ofstream output(pngPath, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error) *error = "Could not create " + pngPath.string();
        return false;
    }
    output.write(reinterpret_cast<const char*>(encoded.data()),
                 static_cast<std::streamsize>(encoded.size()));
    output.flush();
    if (!output) {
        if (error) *error = "Could not write " + pngPath.string();
        return false;
    }
    return true;
}

} // namespace gui
} // namespace dupli
