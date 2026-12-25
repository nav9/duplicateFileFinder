#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli {

// One RGB frame decoded with OpenCV. Used for image and video previews.
struct MediaPreview final {
    bool ok{false};
    bool isVideo{false};
    int width{0};
    int height{0};
    int sourceWidth{0};
    int sourceHeight{0};
    std::vector<std::uint8_t> rgb;
    std::string error;
};

// Loads a still image, or the first frame of a video, and scales it down to
// maxDimension when it is larger. Returns ok=false with an error message when
// OpenCV cannot decode the file.
[[nodiscard]] MediaPreview loadMediaPreview(const std::filesystem::path& file,
                                            int maxDimension = 640);

[[nodiscard]] std::string opencvVersion();

} // namespace dupli
