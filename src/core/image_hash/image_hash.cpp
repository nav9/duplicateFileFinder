#include "core/image_hash/image_hash.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

#include <opencv2/core.hpp>
#include <opencv2/img_hash.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace dupli {
namespace {

cv::Ptr<cv::img_hash::ImgHashBase> makeHasher(ImageHashAlgorithm algorithm) {
    switch (algorithm) {
    case ImageHashAlgorithm::PHash:
        return cv::img_hash::PHash::create();
    case ImageHashAlgorithm::AverageHash:
        return cv::img_hash::AverageHash::create();
    case ImageHashAlgorithm::BlockMeanHash:
        return cv::img_hash::BlockMeanHash::create();
    case ImageHashAlgorithm::MarrHildrethHash:
        return cv::img_hash::MarrHildrethHash::create();
    case ImageHashAlgorithm::RadialVarianceHash:
        return cv::img_hash::RadialVarianceHash::create();
    case ImageHashAlgorithm::ColorMomentHash:
        return cv::img_hash::ColorMomentHash::create();
    }
    return cv::img_hash::PHash::create();
}

// Turns the raw compare() value of each algorithm into a similarity in
// [0, 1] and a match decision. OpenCV compare() returns a distance for most
// algorithms and a correlation value for RadialVarianceHash.
ImageHashScore scoreFromCompare(ImageHashAlgorithm algorithm, double compareValue) {
    ImageHashScore score;
    score.ok = true;
    score.compareValue = compareValue;
    const double clamped = std::max(0.0, compareValue);
    switch (algorithm) {
    case ImageHashAlgorithm::PHash: {
        score.similarity = std::clamp(1.0 - clamped / 64.0, 0.0, 1.0);
        score.match = compareValue <= 12.0;
        break;
    }
    case ImageHashAlgorithm::AverageHash: {
        score.similarity = std::clamp(1.0 - clamped / 64.0, 0.0, 1.0);
        score.match = compareValue <= 10.0;
        break;
    }
    case ImageHashAlgorithm::BlockMeanHash: {
        score.similarity = std::clamp(1.0 - clamped / 256.0, 0.0, 1.0);
        score.match = compareValue <= 60.0;
        break;
    }
    case ImageHashAlgorithm::MarrHildrethHash: {
        score.similarity = std::clamp(1.0 - clamped / 576.0, 0.0, 1.0);
        score.match = compareValue <= 100.0;
        break;
    }
    case ImageHashAlgorithm::RadialVarianceHash: {
        score.similarity = std::clamp(compareValue, 0.0, 1.0);
        score.match = compareValue >= 0.90;
        break;
    }
    case ImageHashAlgorithm::ColorMomentHash: {
        score.similarity = 1.0 / (1.0 + clamped);
        score.match = compareValue <= 1.0;
        break;
    }
    }
    return score;
}

bool validRatio(double ratio) {
    return std::isfinite(ratio) && ratio >= 0.01 && ratio <= 1.0;
}

} // namespace

std::string_view imageHashAlgorithmId(ImageHashAlgorithm algorithm) {
    switch (algorithm) {
    case ImageHashAlgorithm::PHash:
        return "phash";
    case ImageHashAlgorithm::AverageHash:
        return "average-hash";
    case ImageHashAlgorithm::BlockMeanHash:
        return "block-mean-hash";
    case ImageHashAlgorithm::MarrHildrethHash:
        return "marr-hildreth-hash";
    case ImageHashAlgorithm::RadialVarianceHash:
        return "radial-variance-hash";
    case ImageHashAlgorithm::ColorMomentHash:
        return "color-moment-hash";
    }
    return "phash";
}

std::string_view imageHashAlgorithmName(ImageHashAlgorithm algorithm) {
    switch (algorithm) {
    case ImageHashAlgorithm::PHash:
        return "PHash";
    case ImageHashAlgorithm::AverageHash:
        return "AverageHash";
    case ImageHashAlgorithm::BlockMeanHash:
        return "BlockMeanHash";
    case ImageHashAlgorithm::MarrHildrethHash:
        return "MarrHildrethHash";
    case ImageHashAlgorithm::RadialVarianceHash:
        return "RadialVarianceHash";
    case ImageHashAlgorithm::ColorMomentHash:
        return "ColorMomentHash";
    }
    return "PHash";
}

std::optional<ImageHashAlgorithm> parseImageHashAlgorithm(std::string_view id) {
    for (const ImageHashAlgorithm algorithm : allImageHashAlgorithms()) {
        if (imageHashAlgorithmId(algorithm) == id || imageHashAlgorithmName(algorithm) == id) {
            return algorithm;
        }
    }
    return std::nullopt;
}

const std::vector<ImageHashAlgorithm>& allImageHashAlgorithms() {
    static const std::vector<ImageHashAlgorithm> algorithms{
        ImageHashAlgorithm::PHash,
        ImageHashAlgorithm::AverageHash,
        ImageHashAlgorithm::BlockMeanHash,
        ImageHashAlgorithm::MarrHildrethHash,
        ImageHashAlgorithm::RadialVarianceHash,
        ImageHashAlgorithm::ColorMomentHash,
    };
    return algorithms;
}

ImageHashResult computeImageHash(const std::filesystem::path& file,
                                 ImageHashAlgorithm algorithm, double resizeRatio) {
    ImageHashResult result;
    result.algorithm = algorithm;
    result.resizeRatio = resizeRatio;
    if (file.empty()) {
        result.error = "No image file was given.";
        return result;
    }
    if (!validRatio(resizeRatio)) {
        result.error = "The resize ratio must be between 0.01 and 1.0.";
        return result;
    }

    try {
        cv::Mat image = cv::imread(file.string(), cv::IMREAD_COLOR);
        if (image.empty()) {
            result.error = "Cannot read image file: " + file.string();
            return result;
        }
        if (resizeRatio < 0.999999) {
            const int width =
                std::max(1, static_cast<int>(std::lround(image.cols * resizeRatio)));
            const int height =
                std::max(1, static_cast<int>(std::lround(image.rows * resizeRatio)));
            cv::Mat resized;
            cv::resize(image, resized, cv::Size(width, height), 0.0, 0.0, cv::INTER_AREA);
            image = resized;
        }
        result.imageWidth = image.cols;
        result.imageHeight = image.rows;

        cv::Mat hashMat;
        makeHasher(algorithm)->compute(image, hashMat);
        if (hashMat.empty()) {
            result.error = "The perceptual hash is empty.";
            return result;
        }
        const cv::Mat continuous = hashMat.isContinuous() ? hashMat : hashMat.clone();
        result.hashRows = continuous.rows;
        result.hashCols = continuous.cols;
        result.hashType = continuous.type();
        const std::size_t byteCount = continuous.total() * continuous.elemSize();
        result.hash.assign(continuous.data, continuous.data + byteCount);
        result.ok = true;
    } catch (const cv::Exception& exception) {
        result.error = std::string("OpenCV error: ") + exception.what();
    } catch (const std::exception& exception) {
        result.error = exception.what();
    }
    return result;
}

ImageHashScore compareImageHashes(const ImageHashResult& first, const ImageHashResult& second) {
    ImageHashScore score;
    if (!first.ok || !second.ok) {
        score.error = !first.ok ? first.error : second.error;
        return score;
    }
    if (first.algorithm != second.algorithm) {
        score.error = "The two hashes use different algorithms.";
        return score;
    }
    if (first.hashRows != second.hashRows || first.hashCols != second.hashCols ||
        first.hashType != second.hashType || first.hash.size() != second.hash.size()) {
        score.error = "The two hashes have different formats.";
        return score;
    }
    try {
        cv::Mat firstMat(first.hashRows, first.hashCols, first.hashType);
        cv::Mat secondMat(second.hashRows, second.hashCols, second.hashType);
        std::memcpy(firstMat.data, first.hash.data(), first.hash.size());
        std::memcpy(secondMat.data, second.hash.data(), second.hash.size());
        const double compareValue = makeHasher(first.algorithm)->compare(firstMat, secondMat);
        score = scoreFromCompare(first.algorithm, compareValue);
    } catch (const cv::Exception& exception) {
        score.ok = false;
        score.error = std::string("OpenCV error: ") + exception.what();
    }
    return score;
}

ImageComparisonReport compareImageFiles(const std::vector<std::filesystem::path>& files,
                                        const std::vector<ImageHashAlgorithm>& algorithms,
                                        const std::vector<double>& ratios) {
    ImageComparisonReport report;
    report.imageCount = files.size();

    struct ValidHash final {
        std::size_t index{0U};
        ImageHashResult result;
    };

    for (const ImageHashAlgorithm algorithm : algorithms) {
        for (const double ratio : ratios) {
            std::vector<ValidHash> hashes;
            for (std::size_t index = 0U; index < files.size(); ++index) {
                ImageHashResult hash = computeImageHash(files[index], algorithm, ratio);
                if (!hash.ok) {
                    std::ostringstream error;
                    error << "Cannot hash " << files[index].filename().string() << " with "
                          << imageHashAlgorithmName(algorithm) << " at size "
                          << std::fixed << ratio << ": " << hash.error;
                    report.errors.push_back(error.str());
                    continue;
                }
                hashes.push_back(ValidHash{index, std::move(hash)});
            }
            for (std::size_t first = 0U; first < hashes.size(); ++first) {
                for (std::size_t second = first + 1U; second < hashes.size(); ++second) {
                    const ImageHashScore score =
                        compareImageHashes(hashes[first].result, hashes[second].result);
                    if (!score.ok) {
                        report.errors.push_back(score.error);
                        continue;
                    }
                    ImagePairComparison pair;
                    pair.first = hashes[first].index;
                    pair.second = hashes[second].index;
                    pair.algorithm = algorithm;
                    pair.resizeRatio = ratio;
                    pair.similarity = score.similarity;
                    pair.match = score.match;
                    report.pairs.push_back(pair);
                }
            }
        }
    }
    return report;
}

bool isImageFile(const std::filesystem::path& file) {
    std::string extension = file.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    static const std::set<std::string> extensions{
        ".png", ".jpg", ".jpeg", ".jpe", ".bmp", ".gif", ".tif", ".tiff",
        ".webp", ".ppm", ".pgm", ".pbm", ".jp2",
    };
    return extensions.count(extension) > 0U;
}

namespace {

bool hashFileBlake3(const std::filesystem::path& file, HashBytes& out, std::uint64_t& size,
                    std::string& error) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "cannot read file";
        return false;
    }
    Blake3Hasher hasher;
    size = 0U;
    std::array<char, 64U * 1024U> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hasher.update(buffer.data(), static_cast<std::size_t>(count));
            size += static_cast<std::uint64_t>(count);
        }
    }
    if (input.bad()) {
        error = "read error";
        return false;
    }
    out = hasher.finalize();
    return true;
}

} // namespace

ImageScanResult scanImageFolders(const std::vector<std::filesystem::path>& folders,
                                 ImageHashAlgorithm algorithm, double resizeRatio) {
    ImageScanResult result;
    std::vector<std::filesystem::path> files;
    std::set<std::string> seen;

    for (const std::filesystem::path& folder : folders) {
        std::error_code error;
        if (!std::filesystem::is_directory(folder, error) || error) {
            result.errors.push_back("Cannot read folder " + folder.string() +
                                    (error ? ": " + error.message() : std::string()));
            continue;
        }
        std::filesystem::recursive_directory_iterator iterator(
            folder, std::filesystem::directory_options::skip_permission_denied, error);
        const std::filesystem::recursive_directory_iterator end;
        if (error) {
            result.errors.push_back("Cannot read folder " + folder.string() + ": " +
                                    error.message());
            continue;
        }
        while (iterator != end) {
            if (error) {
                result.errors.push_back("Cannot read folder " + folder.string() + ": " +
                                        error.message());
                error.clear();
            }
            std::error_code fileError;
            if (iterator->is_regular_file(fileError) && !fileError) {
                const std::filesystem::path file = iterator->path().lexically_normal();
                if (isImageFile(file)) {
                    const std::string clean = file.string();
                    if (seen.insert(clean).second) {
                        files.push_back(file);
                    }
                }
            }
            iterator.increment(error);
        }
    }
    std::sort(files.begin(), files.end(),
              [](const std::filesystem::path& left, const std::filesystem::path& right) {
                  return left.string() < right.string();
              });

    struct Entry final {
        ImageRecord record;
        ImageHashResult hash;
    };
    std::vector<Entry> entries;
    for (const std::filesystem::path& file : files) {
        Entry entry;
        entry.record.path = file;
        std::string hashError;
        if (!hashFileBlake3(file, entry.record.blake3, entry.record.size, hashError)) {
            result.errors.push_back("Cannot hash " + file.string() + ": " + hashError);
            continue;
        }
        entry.hash = computeImageHash(file, algorithm, resizeRatio);
        if (!entry.hash.ok) {
            result.errors.push_back("Cannot hash image " + file.string() + ": " +
                                    entry.hash.error);
            continue;
        }
        entries.push_back(std::move(entry));
    }

    result.records.reserve(entries.size());
    for (const Entry& entry : entries) {
        result.records.push_back(entry.record);
    }
    result.imageCount = result.records.size();

    for (std::size_t first = 0U; first < entries.size(); ++first) {
        for (std::size_t second = first + 1U; second < entries.size(); ++second) {
            const ImageHashScore score =
                compareImageHashes(entries[first].hash, entries[second].hash);
            if (!score.ok) {
                result.errors.push_back(score.error);
                continue;
            }
            if (!score.match) {
                continue;
            }
            ImageMatchPair pair;
            pair.first = first;
            pair.second = second;
            pair.similarity = score.similarity;
            pair.sameBlake3 = entries[first].record.blake3 == entries[second].record.blake3;
            result.pairs.push_back(pair);
            result.records[first].hasPerceptualMatch = true;
            result.records[second].hasPerceptualMatch = true;
            if (!pair.sameBlake3) {
                result.records[first].perceptualMatchOnly = true;
                result.records[second].perceptualMatchOnly = true;
            }
        }
    }
    for (const ImageRecord& record : result.records) {
        if (record.perceptualMatchOnly) {
            ++result.perceptualOnlyImages;
        }
    }
    return result;
}

} // namespace dupli
