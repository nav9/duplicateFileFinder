#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli {

// One converted WebP file. The backup copy stays in the backup folder until
// the user undoes the conversion.
struct WebpConversion final {
    std::filesystem::path webpPath;
    std::filesystem::path pngPath;
    std::filesystem::path backupPath;
};

struct WebpConversionState final {
    std::filesystem::path backupFolder;
    std::vector<WebpConversion> entries;

    [[nodiscard]] bool hasEntries() const noexcept { return !entries.empty(); }
};

struct WebpConversionResult final {
    bool ok{true};
    std::string error;
    std::size_t converted{0U};
    std::size_t failed{0U};
    std::vector<std::string> errors;
    std::vector<std::filesystem::path> convertedPngs;
};

// Finds every .webp file in the folders. For each file it copies the WebP
// file to the backup folder first, converts the file to PNG at the same place
// with a .png extension, and deletes the original WebP file only when the
// conversion is successful. Successful conversions are added to state.entries.
[[nodiscard]] WebpConversionResult convertWebpFiles(
    const std::vector<std::filesystem::path>& folders,
    const std::filesystem::path& backupFolder, WebpConversionState& state);

// Undoes the conversions in state.entries: deletes each converted PNG file and
// copies the WebP file from the backup folder back to its original path.
// Entries that cannot be undone stay in the state.
[[nodiscard]] WebpConversionResult undoWebpConversions(WebpConversionState& state);

// Saves and loads the WebP conversion state of a workspace as a text file.
void saveWebpConversionState(const std::filesystem::path& file,
                             const WebpConversionState& state);
[[nodiscard]] WebpConversionState loadWebpConversionState(
    const std::filesystem::path& file);

} // namespace dupli
