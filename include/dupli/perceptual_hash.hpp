#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace dupli {

// A decoded image reduced to 8-bit luminance. Keeping the decoder outside the
// core lets the GUI use wxImage/OpenCV while tests use deterministic pixel
// buffers.
struct GrayscaleImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // row-major, one byte per pixel

    bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * static_cast<size_t>(height);
    }
};

// Average-hash of an image grid. A square hash has size x size cells; an
// "actual image size" hash has width x height cells (one per source pixel)
// after the larger image has been resized to the smaller image's dimensions.
// Each cell becomes one bit: 1 when its mean luminance is at or above the grid
// mean, otherwise 0. This stays deterministic and cheap for every size.
struct PerceptualHash {
    int size = 0;   // square grid dimension (0 for a non-square actual-size hash)
    int width = 0;  // grid width; falls back to size when 0
    int height = 0; // grid height; falls back to size when 0
    std::vector<uint8_t> bits; // packed most-significant bit first

    int grid_width() const { return width > 0 ? width : size; }
    int grid_height() const { return height > 0 ? height : size; }

    bool valid() const {
        const int gridWidth = grid_width();
        const int gridHeight = grid_height();
        if (gridWidth <= 0 || gridHeight <= 0) return false;
        const size_t count = static_cast<size_t>(gridWidth) * static_cast<size_t>(gridHeight);
        return bits.size() == (count + 7) / 8;
    }
    size_t bit_count() const {
        return static_cast<size_t>(grid_width()) * static_cast<size_t>(grid_height());
    }
    uint32_t hamming_distance(const PerceptualHash& other) const;
    double similarity(const PerceptualHash& other) const;
    std::string to_hex() const;
};

class PerceptualHasher {
public:
    static constexpr int kMinSize = 4;
    static constexpr int kMaxSize = 128;
    // A pair counts as a perceptual match when at most 10% of the bits differ.
    // This is deliberately a similarity hint, never proof of identical content.
    static constexpr double kDefaultMatchThreshold = 0.10;

    static bool valid_size(int size) { return size >= kMinSize && size <= kMaxSize; }

    /// Returns an invalid hash when the image is invalid or the size is out of
    /// range; callers must treat that as "could not compare", not as a match.
    /// Grid sizes larger than the image are also valid: cells sample the nearest
    /// source pixel instead of failing.
    static PerceptualHash compute(const GrayscaleImage& image, int size);

    /// Compute a hash at an arbitrary grid (used by "Actual image size").
    static PerceptualHash compute_grid(const GrayscaleImage& image, int width, int height);

    /// Resize grayscale pixels in memory (bilinear). Used to resize the larger
    /// image to the smaller image's dimensions for actual-size comparison.
    static GrayscaleImage resize(const GrayscaleImage& image, int width, int height);

    /// Build both actual-size hashes for a pair. The larger image is resized to
    /// the smaller image's dimensions first; both hashes then use that size.
    static std::pair<PerceptualHash, PerceptualHash> compute_actual_pair(
        const GrayscaleImage& left, const GrayscaleImage& right);

    static bool is_match(const PerceptualHash& left, const PerceptualHash& right,
                         double threshold = kDefaultMatchThreshold);
    static double match_percent(const PerceptualHash& left, const PerceptualHash& right);

    /// Build luminance data from tightly packed RGB bytes (wxImage RGB layout).
    static GrayscaleImage from_rgb(const uint8_t* rgb, int width, int height,
                                   size_t row_stride_bytes);
};

} // namespace dupli
