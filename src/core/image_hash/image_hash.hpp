#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/crypto/blake3_hash.hpp"
#include "core/scan/duplicate_scanner.hpp"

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

// Default square size in pixels that images are resized to before hashing.
inline constexpr int kDefaultImageHashSize = 24;

// Result of hashing one image with one algorithm and one square size.
struct ImageHashResult final {
    bool ok{false};
    ImageHashAlgorithm algorithm{ImageHashAlgorithm::PHash};
    int hashSize{kDefaultImageHashSize};
    int imageWidth{0};
    int imageHeight{0};
    int hashRows{0};
    int hashCols{0};
    int hashType{0};
    std::vector<std::uint8_t> hash;
    std::string error;
};

// Loads an image, resizes it in memory to hashSize x hashSize pixels and
// computes its perceptual hash. Images are loaded in colour.
[[nodiscard]] ImageHashResult computeImageHash(const std::filesystem::path& file,
                                               ImageHashAlgorithm algorithm,
                                               int hashSize = kDefaultImageHashSize);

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

// One pair of images tested with one algorithm and one square size.
struct ImagePairComparison final {
    std::size_t first{0U};
    std::size_t second{0U};
    ImageHashAlgorithm algorithm{ImageHashAlgorithm::PHash};
    int hashSize{kDefaultImageHashSize};
    double similarity{0.0};
    bool match{false};
};

struct ImageComparisonReport final {
    std::vector<ImagePairComparison> pairs;
    std::vector<std::string> errors;
    std::size_t imageCount{0U};
};

// Hashes every image with every algorithm and size, and compares every pair.
// Indices in pairs refer to the files vector.
[[nodiscard]] ImageComparisonReport compareImageFiles(
    const std::vector<std::filesystem::path>& files,
    const std::vector<ImageHashAlgorithm>& algorithms, const std::vector<int>& sizes);

// Returns true when the file name has an image extension, including .webp.
[[nodiscard]] bool isImageFile(const std::filesystem::path& file);

// Result of the OpenCV EAST/DB text detector and text extraction.
struct ImageTextResult final {
    bool ok{false};
    bool hasText{false};
    std::string text;
    std::vector<std::string> regions;
    std::string error;
};

// Finds the EAST/DB text detector model. The path can be set with the
// DUPLI_TEXT_MODEL environment variable, otherwise the app data folder is used.
[[nodiscard]] std::filesystem::path textDetectorModelPath();

// Detects text in an image with OpenCV EAST or DB (cv::dnn) and reads the text.
[[nodiscard]] ImageTextResult detectImageText(const std::filesystem::path& file);

// One image file found during an image folder scan.
struct ImageRecord final {
    std::filesystem::path path;
    HashBytes blake3{};
    std::uint64_t size{0U};
    bool hasPerceptualMatch{false};
    // True when the image has a perceptual match with another image that has a
    // different BLAKE3 hash (so the files are not byte-identical).
    bool perceptualMatchOnly{false};
    // Text found in the image by the text detector (empty when not checked).
    bool hasText{false};
    std::string extractedText;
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
    bool textChecked{false};
    // Atomic folders found in the searched folders (Git, HTML with assets,
    // projects, bundles, build and package trees).
    std::vector<AtomicFolderUnit> atomicFolders;
};

// Searches the folders recursively for image files only, hashes each image
// with BLAKE3 and with the chosen perceptual hash, and records every pair of
// images whose perceptual hashes match. Non-image files are ignored. When
// checkText is true, the text detector also looks for text in each image.
[[nodiscard]] ImageScanResult scanImageFolders(
    const std::vector<std::filesystem::path>& folders, ImageHashAlgorithm algorithm,
    int hashSize = kDefaultImageHashSize, bool checkText = false);

} // namespace dupli
