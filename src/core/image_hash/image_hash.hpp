#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/crypto/blake3_hash.hpp"

namespace dupli {

// The perceptual hash algorithms provided by OpenCV's cv::img_hash module.
enum class ImageHashAlgorithm {
    PHash,
    AverageHash,
    BlockMeanHash,
    MarrHildrethHash,
    RadialVarianceHash,
    ColorMomentHash,
};

[[nodiscard]] std::string_view imageHashAlgorithmId(ImageHashAlgorithm algorithm);
[[nodiscard]] std::string_view imageHashAlgorithmName(ImageHashAlgorithm algorithm);
[[nodiscard]] std::optional<ImageHashAlgorithm> parseImageHashAlgorithm(std::string_view id);
[[nodiscard]] const std::vector<ImageHashAlgorithm>& allImageHashAlgorithms();

// Result of hashing one image with one algorithm and resize ratio.
struct ImageHashResult final {
    bool ok{false};
    ImageHashAlgorithm algorithm{ImageHashAlgorithm::PHash};
    double resizeRatio{1.0};
    int imageWidth{0};
    int imageHeight{0};
    int hashRows{0};
    int hashCols{0};
    int hashType{0};
    std::vector<std::uint8_t> hash;
    std::string error;
};

// Loads an image, resizes it to resizeRatio (0.01 to 1.0) and computes its
// perceptual hash. Images are loaded in colour.
[[nodiscard]] ImageHashResult computeImageHash(const std::filesystem::path& file,
                                               ImageHashAlgorithm algorithm,
                                               double resizeRatio = 1.0);

// Comparison of two hashes made with the same algorithm.
struct ImageHashScore final {
    bool ok{false};
    double compareValue{0.0};
    double similarity{0.0};
    bool match{false};
    std::string error;
};

[[nodiscard]] ImageHashScore compareImageHashes(const ImageHashResult& first,
                                                const ImageHashResult& second);

// One pair of images tested with one algorithm and one resize ratio.
struct ImagePairComparison final {
    std::size_t first{0U};
    std::size_t second{0U};
    ImageHashAlgorithm algorithm{ImageHashAlgorithm::PHash};
    double resizeRatio{1.0};
    double similarity{0.0};
    bool match{false};
};

struct ImageComparisonReport final {
    std::vector<ImagePairComparison> pairs;
    std::vector<std::string> errors;
    std::size_t imageCount{0U};
};

// Hashes every image with every algorithm and ratio, and compares every pair.
// Indices in pairs refer to the files vector.
[[nodiscard]] ImageComparisonReport compareImageFiles(
    const std::vector<std::filesystem::path>& files,
    const std::vector<ImageHashAlgorithm>& algorithms, const std::vector<double>& ratios);

// Returns true when the file name has an image extension, including .webp.
[[nodiscard]] bool isImageFile(const std::filesystem::path& file);

// One image file found during an image folder scan.
struct ImageRecord final {
    std::filesystem::path path;
    HashBytes blake3{};
    std::uint64_t size{0U};
    bool hasPerceptualMatch{false};
    // True when the image has a perceptual match with another image that has a
    // different BLAKE3 hash (so the files are not byte-identical).
    bool perceptualMatchOnly{false};
};

// One pair of images whose perceptual hashes match.
struct ImageMatchPair final {
    std::size_t first{0U};
    std::size_t second{0U};
    double similarity{0.0};
    bool sameBlake3{false};
};

struct ImageScanResult final {
    std::vector<ImageRecord> records;
    std::vector<ImageMatchPair> pairs;
    std::size_t imageCount{0U};
    std::size_t perceptualOnlyImages{0U};
    std::vector<std::string> errors;
};

// Searches the folders recursively for image files only, hashes each image
// with BLAKE3 and with the chosen perceptual hash, and records every pair of
// images whose perceptual hashes match. Non-image files are ignored.
[[nodiscard]] ImageScanResult scanImageFolders(
    const std::vector<std::filesystem::path>& folders, ImageHashAlgorithm algorithm,
    double resizeRatio = 1.0);

} // namespace dupli
