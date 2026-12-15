#include "dupli/perceptual_hash.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iostream>

using namespace dupli;

namespace {

GrayscaleImage make_pattern(int width, int height, int seed) {
    GrayscaleImage image;
    image.width = width;
    image.height = height;
    image.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            int value = 0;
            if (seed == 0) {
                value = (x < width / 2) ? 40 : 220; // left dark, right light
            } else if (seed == 1) {
                value = (y < height / 2) ? 40 : 220; // top dark, bottom light
            } else if (seed == 2) {
                value = ((x / 4 + y / 4) % 2 == 0) ? 30 : 220; // checkerboard
            } else {
                value = (x * 255) / (width > 1 ? width - 1 : 1);
            }
            image.pixels[static_cast<size_t>(y) * static_cast<size_t>(width) +
                         static_cast<size_t>(x)] = static_cast<uint8_t>(value);
        }
    }
    return image;
}

} // namespace

int main() {
    const int sizes[] = {8, 16, 24, 32};
    for (int size : sizes) {
        assert(PerceptualHasher::valid_size(size));
        const GrayscaleImage image = make_pattern(64, 64, 0);
        const PerceptualHash hash = PerceptualHasher::compute(image, size);
        assert(hash.valid());
        assert(hash.size == size);
        assert(hash.bit_count() == static_cast<size_t>(size * size));
        assert(hash.hamming_distance(hash) == 0);
        assert(PerceptualHasher::is_match(hash, hash));
        assert(PerceptualHasher::match_percent(hash, hash) > 99.9);

        // The same picture at a different resolution still matches itself.
        const GrayscaleImage scaled = make_pattern(123, 91, 0);
        const PerceptualHash scaled_hash = PerceptualHasher::compute(scaled, size);
        assert(scaled_hash.valid());
        assert(PerceptualHasher::is_match(hash, scaled_hash));
    }

    // Patterns that differ clearly must not be called matches at any size.
    const GrayscaleImage left_right = make_pattern(64, 64, 0);
    const GrayscaleImage top_bottom = make_pattern(64, 64, 1);
    for (int size : sizes) {
        const auto first = PerceptualHasher::compute(left_right, size);
        const auto second = PerceptualHasher::compute(top_bottom, size);
        assert(!PerceptualHasher::is_match(first, second));
        assert(first.hamming_distance(second) > 0);
    }

    // A uniform brightness change must not change the hash.
    GrayscaleImage brighter = make_pattern(64, 64, 3);
    for (uint8_t& pixel : brighter.pixels) {
        pixel = static_cast<uint8_t>(std::min(255, static_cast<int>(pixel) + 30));
    }
    const auto base = PerceptualHasher::compute(make_pattern(64, 64, 3), 16);
    const auto shifted = PerceptualHasher::compute(brighter, 16);
    assert(PerceptualHasher::is_match(base, shifted));

    // Sizes larger than 32 are accepted up to the documented bound.
    assert(PerceptualHasher::valid_size(48));
    const auto large = PerceptualHasher::compute(left_right, 48);
    assert(large.valid() && large.bit_count() == 48u * 48u);
    assert(!PerceptualHasher::valid_size(2));
    assert(!PerceptualHasher::valid_size(1024));
    assert(!PerceptualHasher::compute(left_right, 1).valid());

    // Invalid images produce an invalid hash instead of a false match.
    GrayscaleImage broken;
    broken.width = 10;
    broken.height = 10;
    assert(!broken.valid());
    assert(!PerceptualHasher::compute(broken, 8).valid());

    // RGB conversion uses luminance and rejects short strides.
    const uint8_t rgb[] = {255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255};
    const auto gray = PerceptualHasher::from_rgb(rgb, 2, 2, 2 * 3);
    assert(gray.valid());
    assert(gray.pixels[0] > gray.pixels[2]); // red is brighter than blue
    const auto bad = PerceptualHasher::from_rgb(rgb, 2, 2, 3);
    assert(!bad.valid());

    std::cout << "perceptual_hash_test passed\n";
    return 0;
}
