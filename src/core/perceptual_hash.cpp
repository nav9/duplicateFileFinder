#include "dupli/perceptual_hash.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dupli {

uint32_t PerceptualHash::hamming_distance(const PerceptualHash& other) const {
    if (!valid() || !other.valid()) return 0xFFFFFFFFu;
    if (grid_width() != other.grid_width() || grid_height() != other.grid_height() ||
        bits.size() != other.bits.size()) {
        return 0xFFFFFFFFu;
    }
    uint32_t distance = 0;
    for (size_t index = 0; index < bits.size(); ++index) {
        uint8_t value = static_cast<uint8_t>(bits[index] ^ other.bits[index]);
        while (value) {
            distance += value & 1u;
            value = static_cast<uint8_t>(value >> 1);
        }
    }
    return distance;
}

double PerceptualHash::similarity(const PerceptualHash& other) const {
    if (!valid() || !other.valid()) return 0.0;
    const size_t count = bit_count();
    if (count == 0) return 0.0;
    const uint32_t distance = hamming_distance(other);
    if (distance == 0xFFFFFFFFu) return 0.0;
    return 1.0 - static_cast<double>(distance) / static_cast<double>(count);
}

std::string PerceptualHash::to_hex() const {
    static const char* kDigits = "0123456789abcdef";
    std::string out;
    out.reserve(bits.size() * 2);
    for (uint8_t byte : bits) {
        out.push_back(kDigits[(byte >> 4) & 0x0F]);
        out.push_back(kDigits[byte & 0x0F]);
    }
    return out;
}

PerceptualHash PerceptualHasher::compute_grid(const GrayscaleImage& image, int width,
                                              int height) {
    PerceptualHash result;
    if (!image.valid() || width <= 0 || height <= 0) return result;
    result.size = width == height ? width : 0;
    result.width = width;
    result.height = height;

    const size_t grid = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> cells(grid, 0);
    const int source_width = image.width;
    const int source_height = image.height;

    // Box average each destination cell. When the requested grid is larger than
    // the source image, the cell still reads the nearest source pixel instead of
    // leaving gaps, so a 32x32 hash of a small image is still well defined.
    for (int y = 0; y < height; ++y) {
        int y0 = static_cast<int>(static_cast<int64_t>(y) * source_height / height);
        int y1 = static_cast<int>(static_cast<int64_t>(y + 1) * source_height / height);
        if (y1 <= y0) y1 = y0 + 1;
        y0 = std::clamp(y0, 0, source_height - 1);
        y1 = std::clamp(y1, y0 + 1, source_height);
        for (int x = 0; x < width; ++x) {
            int x0 = static_cast<int>(static_cast<int64_t>(x) * source_width / width);
            int x1 = static_cast<int>(static_cast<int64_t>(x + 1) * source_width / width);
            if (x1 <= x0) x1 = x0 + 1;
            x0 = std::clamp(x0, 0, source_width - 1);
            x1 = std::clamp(x1, x0 + 1, source_width);
            uint64_t sum = 0;
            uint64_t count = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const size_t row = static_cast<size_t>(sy) * static_cast<size_t>(source_width);
                for (int sx = x0; sx < x1; ++sx) {
                    sum += image.pixels[row + static_cast<size_t>(sx)];
                    ++count;
                }
            }
            cells[static_cast<size_t>(y) * static_cast<size_t>(width) +
                  static_cast<size_t>(x)] =
                static_cast<uint8_t>(count == 0 ? 0 : (sum + count / 2) / count);
        }
    }

    uint64_t total = 0;
    for (uint8_t cell : cells) total += cell;
    const double mean = static_cast<double>(total) / static_cast<double>(grid);

    result.bits.assign((grid + 7) / 8, 0);
    for (size_t index = 0; index < grid; ++index) {
        if (static_cast<double>(cells[index]) >= mean) {
            result.bits[index / 8] |= static_cast<uint8_t>(1u << (7 - (index % 8)));
        }
    }
    return result;
}

PerceptualHash PerceptualHasher::compute(const GrayscaleImage& image, int size) {
    PerceptualHash result;
    if (!image.valid() || !valid_size(size)) return result;
    return compute_grid(image, size, size);
}

GrayscaleImage PerceptualHasher::resize(const GrayscaleImage& image, int width, int height) {
    GrayscaleImage result;
    if (!image.valid() || width <= 0 || height <= 0) return result;
    result.width = width;
    result.height = height;
    result.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    if (width == image.width && height == image.height) {
        result.pixels = image.pixels;
        return result;
    }
    for (int y = 0; y < height; ++y) {
        const double sourceY =
            (static_cast<double>(y) + 0.5) * static_cast<double>(image.height) / height - 0.5;
        int y0 = static_cast<int>(std::floor(sourceY));
        const int y1 = std::min(image.height - 1, std::max(0, y0 + 1));
        y0 = std::clamp(y0, 0, image.height - 1);
        const double fy = std::clamp(sourceY - y0, 0.0, 1.0);
        for (int x = 0; x < width; ++x) {
            const double sourceX =
                (static_cast<double>(x) + 0.5) * static_cast<double>(image.width) / width - 0.5;
            int x0 = static_cast<int>(std::floor(sourceX));
            const int x1 = std::min(image.width - 1, std::max(0, x0 + 1));
            x0 = std::clamp(x0, 0, image.width - 1);
            const double fx = std::clamp(sourceX - x0, 0.0, 1.0);
            auto at = [&](int sx, int sy) {
                return static_cast<double>(
                    image.pixels[static_cast<size_t>(sy) * static_cast<size_t>(image.width) +
                                 static_cast<size_t>(sx)]);
            };
            const double top = at(x0, y0) * (1.0 - fx) + at(x1, y0) * fx;
            const double bottom = at(x0, y1) * (1.0 - fx) + at(x1, y1) * fx;
            const double value = top * (1.0 - fy) + bottom * fy;
            result.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) +
                          static_cast<size_t>(x)] =
                static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
        }
    }
    return result;
}

std::pair<PerceptualHash, PerceptualHash> PerceptualHasher::compute_actual_pair(
    const GrayscaleImage& left, const GrayscaleImage& right) {
    if (!left.valid() || !right.valid()) return {PerceptualHash(), PerceptualHash()};
    // The smaller image defines the comparison dimensions; the larger image is
    // resized in memory before both hashes are generated.
    const int64_t leftPixels = static_cast<int64_t>(left.width) * left.height;
    const int64_t rightPixels = static_cast<int64_t>(right.width) * right.height;
    const GrayscaleImage& smaller = leftPixels <= rightPixels ? left : right;
    const GrayscaleImage& larger = leftPixels <= rightPixels ? right : left;
    const GrayscaleImage resizedLarger = resize(larger, smaller.width, smaller.height);
    if (!resizedLarger.valid()) return {PerceptualHash(), PerceptualHash()};
    const PerceptualHash smallerHash = compute_grid(smaller, smaller.width, smaller.height);
    const PerceptualHash largerHash = compute_grid(resizedLarger, smaller.width, smaller.height);
    if (leftPixels <= rightPixels) return {smallerHash, largerHash};
    return {largerHash, smallerHash};
}

bool PerceptualHasher::is_match(const PerceptualHash& left, const PerceptualHash& right,
                                double threshold) {
    if (!left.valid() || !right.valid()) return false;
    if (left.grid_width() != right.grid_width() || left.grid_height() != right.grid_height())
        return false;
    if (threshold < 0.0) threshold = 0.0;
    if (threshold > 1.0) threshold = 1.0;
    const uint32_t distance = left.hamming_distance(right);
    if (distance == 0xFFFFFFFFu) return false;
    return static_cast<double>(distance) <= threshold * static_cast<double>(left.bit_count());
}

double PerceptualHasher::match_percent(const PerceptualHash& left, const PerceptualHash& right) {
    return left.similarity(right) * 100.0;
}

GrayscaleImage PerceptualHasher::from_rgb(const uint8_t* rgb, int width, int height,
                                          size_t row_stride_bytes) {
    GrayscaleImage image;
    if (!rgb || width <= 0 || height <= 0 || row_stride_bytes < static_cast<size_t>(width) * 3) {
        return image;
    }
    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = rgb + static_cast<size_t>(y) * row_stride_bytes;
        for (int x = 0; x < width; ++x) {
            const double red = row[x * 3];
            const double green = row[x * 3 + 1];
            const double blue = row[x * 3 + 2];
            const double luminance = 0.299 * red + 0.587 * green + 0.114 * blue;
            image.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) +
                         static_cast<size_t>(x)] =
                static_cast<uint8_t>(std::clamp(std::lround(luminance), 0L, 255L));
        }
    }
    return image;
}

} // namespace dupli
