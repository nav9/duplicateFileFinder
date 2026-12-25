#include "core/image_hash/webp_conversion.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

namespace dupli {
namespace {

bool isWebpFile(const std::filesystem::path& file) {
    std::string extension = file.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char character) {
                       return static_cast<char>(std::tolower(character));
                   });
    return extension == ".webp";
}

// True when item is equal to or inside folder.
bool isSameOrUnder(const std::filesystem::path& item, const std::filesystem::path& folder) {
    const std::filesystem::path normalizedItem = item.lexically_normal();
    const std::filesystem::path normalizedFolder = folder.lexically_normal();
    auto itemIt = normalizedItem.begin();
    const auto itemEnd = normalizedItem.end();
    for (auto folderIt = normalizedFolder.begin(); folderIt != normalizedFolder.end();
         ++folderIt, ++itemIt) {
        if (itemIt == itemEnd || *itemIt != *folderIt) {
            return false;
        }
    }
    return true;
}

std::filesystem::path availablePath(const std::filesystem::path& desired) {
    std::error_code error;
    if (!std::filesystem::exists(desired, error) && !error) {
        return desired;
    }
    const std::filesystem::path parent = desired.parent_path();
    const std::string stem = desired.stem().string();
    const std::string extension = desired.extension().string();
    for (int attempt = 1; attempt < 100000; ++attempt) {
        const std::filesystem::path candidate =
            parent / (stem + " (" + std::to_string(attempt) + ")" + extension);
        std::error_code checkError;
        if (!std::filesystem::exists(candidate, checkError) && !checkError) {
            return candidate;
        }
    }
    return desired;
}

bool copyFileTo(const std::filesystem::path& source, const std::filesystem::path& target,
                std::string& error) {
    std::error_code folderError;
    if (!target.parent_path().empty()) {
        std::filesystem::create_directories(target.parent_path(), folderError);
        if (folderError) {
            error = "cannot create folder " + target.parent_path().string() + ": " +
                    folderError.message();
            return false;
        }
    }
    std::error_code copyError;
    std::filesystem::copy_file(source, target,
                               std::filesystem::copy_options::overwrite_existing, copyError);
    if (copyError) {
        error = "copy failed: " + copyError.message();
        return false;
    }
    return true;
}

} // namespace

WebpConversionResult convertWebpFiles(const std::vector<std::filesystem::path>& folders,
                                      const std::filesystem::path& backupFolder,
                                      WebpConversionState& state) {
    WebpConversionResult result;
    if (backupFolder.empty()) {
        result.ok = false;
        result.error = "Choose a backup folder for the WebP files.";
        return result;
    }
    {
        std::error_code error;
        if (std::filesystem::exists(backupFolder, error) && !error &&
            !std::filesystem::is_directory(backupFolder, error)) {
            result.ok = false;
            result.error = "The backup path is not a folder.";
            return result;
        }
        std::filesystem::create_directories(backupFolder, error);
        if (error) {
            result.ok = false;
            result.error = "Cannot create the backup folder: " + error.message();
            return result;
        }
    }
    const std::filesystem::path cleanBackup = backupFolder.lexically_normal();
    for (const std::filesystem::path& folder : folders) {
        if (isSameOrUnder(cleanBackup, folder)) {
            result.ok = false;
            result.error = "The backup folder must be outside the searched folders.";
            return result;
        }
    }

    struct RootFiles final {
        std::filesystem::path root;
        std::filesystem::path backupRootName;
        std::vector<std::filesystem::path> webpFiles;
    };
    std::vector<RootFiles> rootFiles;
    std::set<std::string> knownWebp;
    std::set<std::string> usedRootNames;

    for (const std::filesystem::path& folder : folders) {
        std::error_code error;
        if (!std::filesystem::is_directory(folder, error) || error) {
            result.errors.push_back("Cannot read folder " + folder.string() +
                                    (error ? ": " + error.message() : std::string()));
            continue;
        }
        RootFiles root;
        root.root = folder.lexically_normal();
        const std::string baseName =
            root.root.filename().string().empty() ? std::string("root")
                                                  : root.root.filename().string();
        std::string backupName = baseName;
        int suffix = 1;
        while (!usedRootNames.insert(backupName).second) {
            ++suffix;
            backupName = baseName + " (" + std::to_string(suffix) + ")";
        }
        root.backupRootName = backupName;

        std::filesystem::recursive_directory_iterator iterator(
            folder, std::filesystem::directory_options::skip_permission_denied, error);
        const std::filesystem::recursive_directory_iterator end;
        while (iterator != end) {
            if (error) {
                result.errors.push_back("Cannot read folder " + folder.string() + ": " +
                                        error.message());
                error.clear();
            }
            std::error_code fileError;
            if (iterator->is_regular_file(fileError) && !fileError) {
                const std::filesystem::path file = iterator->path().lexically_normal();
                if (isWebpFile(file) && knownWebp.insert(file.string()).second) {
                    root.webpFiles.push_back(file);
                }
            }
            iterator.increment(error);
        }
        rootFiles.push_back(std::move(root));
    }

    state.backupFolder = cleanBackup;
    for (const RootFiles& root : rootFiles) {
        for (const std::filesystem::path& webpFile : root.webpFiles) {
            ++result.failed;
            // Skip files that are already recorded as converted.
            bool alreadyConverted = false;
            for (const WebpConversion& existing : state.entries) {
                if (existing.webpPath.lexically_normal() == webpFile) {
                    alreadyConverted = true;
                    break;
                }
            }
            if (alreadyConverted) {
                --result.failed;
                continue;
            }

            const std::filesystem::path relative = webpFile.lexically_relative(root.root);
            const std::filesystem::path backupPath = availablePath(
                cleanBackup / root.backupRootName / relative);
            std::string copyError;
            if (!copyFileTo(webpFile, backupPath, copyError)) {
                result.errors.push_back("Cannot back up " + webpFile.string() + ": " +
                                        copyError);
                continue;
            }

            cv::Mat image;
            try {
                image = cv::imread(webpFile.string(), cv::IMREAD_COLOR);
            } catch (const cv::Exception& exception) {
                result.errors.push_back("Cannot decode " + webpFile.string() + ": " +
                                        exception.what());
                std::error_code cleanupError;
                std::filesystem::remove(backupPath, cleanupError);
                continue;
            }
            if (image.empty()) {
                result.errors.push_back("Cannot decode WebP file " + webpFile.string());
                std::error_code cleanupError;
                std::filesystem::remove(backupPath, cleanupError);
                continue;
            }

            std::filesystem::path pngPath = webpFile;
            pngPath.replace_extension(".png");
            std::error_code existsError;
            if (std::filesystem::exists(pngPath, existsError) && !existsError) {
                result.errors.push_back("Cannot convert " + webpFile.string() + ": the PNG " +
                                        "file already exists: " + pngPath.string());
                std::error_code cleanupError;
                std::filesystem::remove(backupPath, cleanupError);
                continue;
            }

            bool wrotePng = false;
            try {
                wrotePng = cv::imwrite(pngPath.string(), image);
            } catch (const cv::Exception& exception) {
                result.errors.push_back("Cannot convert " + webpFile.string() +
                                        ": OpenCV error: " + exception.what());
            }
            std::error_code checkError;
            if (!wrotePng || !std::filesystem::exists(pngPath, checkError) || checkError) {
                if (wrotePng) {
                    result.errors.push_back("Cannot convert " + webpFile.string() +
                                            ": the PNG file was not created");
                } else if (result.errors.empty() || result.errors.back().find(webpFile.string()) ==
                                                          std::string::npos) {
                    result.errors.push_back("Cannot convert " + webpFile.string() +
                                            ": PNG write failed");
                }
                std::error_code cleanupError;
                std::filesystem::remove(pngPath, cleanupError);
                std::filesystem::remove(backupPath, cleanupError);
                continue;
            }

            std::error_code removeError;
            std::filesystem::remove(webpFile, removeError);
            if (removeError) {
                result.errors.push_back("Cannot delete the WebP file " + webpFile.string() +
                                        ": " + removeError.message());
                std::error_code cleanupError;
                std::filesystem::remove(pngPath, cleanupError);
                std::filesystem::remove(backupPath, cleanupError);
                continue;
            }

            --result.failed;
            ++result.converted;
            WebpConversion entry;
            entry.webpPath = webpFile;
            entry.pngPath = pngPath.lexically_normal();
            entry.backupPath = backupPath.lexically_normal();
            state.entries.push_back(entry);
            result.convertedPngs.push_back(entry.pngPath);
        }
    }
    return result;
}

WebpConversionResult undoWebpConversions(WebpConversionState& state) {
    WebpConversionResult result;
    if (state.entries.empty()) {
        result.ok = false;
        result.error = "There is no WebP conversion to undo.";
        return result;
    }

    std::vector<WebpConversion> remaining;
    for (auto it = state.entries.rbegin(); it != state.entries.rend(); ++it) {
        std::error_code error;
        if (!std::filesystem::exists(it->backupPath, error) || error) {
            result.errors.push_back("Cannot restore " + it->webpPath.string() +
                                    ": the backup file is missing: " +
                                    it->backupPath.string());
            remaining.push_back(*it);
            continue;
        }
        if (std::filesystem::exists(it->pngPath, error) && !error) {
            std::error_code removeError;
            std::filesystem::remove(it->pngPath, removeError);
            if (removeError) {
                result.errors.push_back("Cannot delete PNG file " + it->pngPath.string() +
                                        ": " + removeError.message());
                remaining.push_back(*it);
                continue;
            }
        }
        std::error_code folderError;
        std::filesystem::create_directories(it->webpPath.parent_path(), folderError);
        if (folderError) {
            result.errors.push_back("Cannot create folder for " + it->webpPath.string() +
                                    ": " + folderError.message());
            remaining.push_back(*it);
            continue;
        }
        std::error_code copyError;
        std::filesystem::copy_file(it->backupPath, it->webpPath,
                                   std::filesystem::copy_options::overwrite_existing,
                                   copyError);
        if (copyError) {
            result.errors.push_back("Cannot restore " + it->webpPath.string() + ": " +
                                    copyError.message());
            remaining.push_back(*it);
            continue;
        }
        ++result.converted;
    }
    std::reverse(remaining.begin(), remaining.end());
    state.entries = remaining;
    result.failed = state.entries.size();
    result.ok = true;
    return result;
}

void saveWebpConversionState(const std::filesystem::path& file,
                             const WebpConversionState& state) {
    if (!file.parent_path().empty()) {
        std::error_code folderError;
        std::filesystem::create_directories(file.parent_path(), folderError);
        if (folderError) {
            throw std::runtime_error("Cannot create workspace folder '" +
                                     file.parent_path().string() + "': " +
                                     folderError.message());
        }
    }
    const std::filesystem::path temporary = file.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Cannot write WebP conversion state '" + file.string() +
                                     "'");
        }
        output << "backup " << std::quoted(state.backupFolder.string()) << '\n';
        for (const WebpConversion& entry : state.entries) {
            output << "entry " << std::quoted(entry.webpPath.string()) << ' '
                   << std::quoted(entry.pngPath.string()) << ' '
                   << std::quoted(entry.backupPath.string()) << '\n';
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write WebP conversion state '" + file.string() +
                                     "'");
        }
    }
    std::error_code renameError;
    std::filesystem::rename(temporary, file, renameError);
    if (renameError) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        throw std::runtime_error("Cannot save WebP conversion state '" + file.string() +
                                 "': " + renameError.message());
    }
}

WebpConversionState loadWebpConversionState(const std::filesystem::path& file) {
    WebpConversionState state;
    std::ifstream input(file);
    if (!input) {
        return state;
    }
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream stream(line);
        std::string key;
        if (!(stream >> key)) {
            continue;
        }
        if (key == "backup") {
            std::string value;
            stream >> std::quoted(value);
            state.backupFolder = value;
        } else if (key == "entry") {
            WebpConversion entry;
            std::string webp;
            std::string png;
            std::string backup;
            stream >> std::quoted(webp) >> std::quoted(png) >> std::quoted(backup);
            if (webp.empty() || png.empty() || backup.empty()) {
                continue;
            }
            entry.webpPath = webp;
            entry.pngPath = png;
            entry.backupPath = backup;
            state.entries.push_back(entry);
        }
    }
    return state;
}

} // namespace dupli
