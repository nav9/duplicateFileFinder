#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace dupli {

// A decoded image reduced to 8-bit luminance. Keeping the decoder outside the
// core lets the GUI use wxImage while tests use deterministic pixel buffers.
struct GrayscaleImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // row-major, one byte per pixel

    bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * static_cast<size_t>(height);
    }
};

// Average-hash of a square grid. The image is box-resampled to size x size,
// then each cell becomes one bit: 1 when its mean luminance is at or above the
// grid mean, otherwise 0. This is robust to uniform brightness changes and to
// ordinary resampling, while staying deterministic and cheap for every size.
struct PerceptualHash {
    int size = 0;
    std::vector<uint8_t> bits; // packed most-significant bit first

    bool valid() const {
        return size > 0 && bits.size() == (static_cast<size_t>(size) * size + 7) / 8;
    }
    size_t bit_count() const { return static_cast<size_t>(size) * static_cast<size_t>(size); }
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
    static PerceptualHash compute(const GrayscaleImage& image, int size);
    static bool is_match(const PerceptualHash& left, const PerceptualHash& right,
                         double threshold = kDefaultMatchThreshold);
    static double match_percent(const PerceptualHash& left, const PerceptualHash& right);

    /// Build luminance data from tightly packed RGB bytes (wxImage RGB layout).
    static GrayscaleImage from_rgb(const uint8_t* rgb, int width, int height,
                                   size_t row_stride_bytes);
};

} // namespace dupli
