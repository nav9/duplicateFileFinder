#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli {

// What kind of content a preview shows.
enum class FilePreviewKind {
    Image,
    Video,
    Text,
    Unsupported,
};

// Preview content of one file. Images and videos carry RGB pixels. Text files
// carry the first part of the text. Other files are Unsupported.
struct FilePreview final {
    FilePreviewKind kind{FilePreviewKind::Unsupported};
    bool ok{false};
    int width{0};
    int height{0};
    int sourceWidth{0};
    int sourceHeight{0};
    std::vector<std::uint8_t> rgb;
    std::string text;
    bool truncated{false};
    std::string error;
};

// Facts about one file that the details view shows.
struct FileDetails final {
    std::filesystem::path path;
    std::uint64_t size{0};
    bool isDirectory{false};
    std::string created;
    std::string modified;
    std::string permissions;
};

// Loads a preview for an image, a video, or a text file. maxDimension limits
// the image size and maxTextBytes limits the shown text.
[[nodiscard]] FilePreview loadFilePreview(const std::filesystem::path& file,
                                          int maxDimension = 320,
                                          std::size_t maxTextBytes = 2048U);

// Reads size, dates and permissions of a file or folder. Missing values are
// returned as "Unknown".
[[nodiscard]] FileDetails readFileDetails(const std::filesystem::path& path);

} // namespace dupli
