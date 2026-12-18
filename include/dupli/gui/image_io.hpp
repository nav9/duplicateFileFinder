#pragma once

#include <wx/image.h>

#include <filesystem>
#include <string>

namespace dupli {
namespace gui {

/// Decode any image OpenCV understands (PNG, JPEG, BMP, TIFF, WebP, ...) into
/// a wxImage. The file is read into memory first so Unicode paths work on every
/// platform and WebP never depends on wxWidgets' optional image handlers.
bool decode_image(const std::filesystem::path& path, wxImage& out);

/// Resize an image with OpenCV (high quality area/linear interpolation).
wxImage scale_image(const wxImage& source, int width, int height);

/// Scale down an image to fit inside maxWidth x maxHeight, preserving ratio.
wxImage scale_image_to_fit(const wxImage& source, int maxWidth, int maxHeight);

/// Reduce an image to grid x grid cells with OpenCV, then enlarge it with
/// nearest-neighbour scaling so each hash cell stays visible as a block.
wxImage pixelate_image(const wxImage& source, int grid, int displaySize);

/// Decode a WebP file in memory, encode PNG in memory and write the PNG to
/// pngPath. Returns false and fills error when decoding or writing fails.
bool convert_webp_to_png_in_memory(const std::filesystem::path& webpPath,
                                   const std::filesystem::path& pngPath, std::string* error);

} // namespace gui
} // namespace dupli
