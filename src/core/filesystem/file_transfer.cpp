#include "core/filesystem/file_transfer.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "core/crypto/blake3_hash.hpp"

namespace dupli {
namespace {

constexpr std::size_t kHashChunkSize = 64U * 1024U;

std::string cleanPath(const std::filesystem::path& path) {
    return path.lexically_normal().string();
}

bool hashFileContents(const std::filesystem::path& file, HashBytes& out, std::string& error) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "cannot read file " + cleanPath(file);
        return false;
    }
    Blake3Hasher hasher;
    std::array<char, kHashChunkSize> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hasher.update(buffer.data(), static_cast<std::size_t>(count));
        }
    }
    if (input.bad()) {
        error = "read error in file " + cleanPath(file);
        return false;
    }
    out = hasher.finalize();
    return true;
}

// Hashes a file, a symlink or a whole folder tree. Folder entries are sorted
// by name so the hash does not depend on the file system order.
bool hashPath(const std::filesystem::path& item, HashBytes& out, std::string& error) {
    std::error_code statusError;
    const std::filesystem::file_status status = std::filesystem::symlink_status(item, statusError);
    if (statusError || !std::filesystem::exists(status)) {
        error = "cannot read " + cleanPath(item) +
                (statusError ? ": " + statusError.message() : std::string{});
        return false;
    }

    if (std::filesystem::is_symlink(status)) {
        std::error_code linkError;
        const std::filesystem::path target = std::filesystem::read_symlink(item, linkError);
        if (linkError) {
            error = "cannot read link " + cleanPath(item) + ": " + linkError.message();
            return false;
        }
        Blake3Hasher hasher;
        hasher.update("L");
        hasher.update(target.string());
        out = hasher.finalize();
        return true;
    }

    if (std::filesystem::is_directory(status)) {
        std::error_code iteratorError;
        std::filesystem::directory_iterator iterator(item, iteratorError);
        if (iteratorError) {
            error = "cannot read folder " + cleanPath(item) + ": " + iteratorError.message();
            return false;
        }
        std::vector<std::string> names;
        const std::filesystem::directory_iterator end;
        while (iterator != end) {
            names.push_back(iterator->path().filename().string());
            iterator.increment(iteratorError);
            if (iteratorError) {
                error = "cannot read folder " + cleanPath(item) + ": " + iteratorError.message();
                return false;
            }
        }
        std::sort(names.begin(), names.end());

        Blake3Hasher hasher;
        hasher.update("D");
        for (const std::string& name : names) {
            HashBytes childHash{};
            if (!hashPath(item / name, childHash, error)) {
                return false;
            }
            const std::uint64_t nameSize = static_cast<std::uint64_t>(name.size());
            std::array<std::uint8_t, 8> sizeBytes{};
            for (std::size_t index = 0U; index < sizeBytes.size(); ++index) {
                sizeBytes[index] = static_cast<std::uint8_t>((nameSize >> (index * 8U)) & 0xFFU);
            }
            hasher.update(sizeBytes.data(), sizeBytes.size());
            hasher.update(name);
            hasher.update(childHash.data(), childHash.size());
        }
        out = hasher.finalize();
        return true;
    }

    if (!std::filesystem::is_regular_file(status)) {
        error = "unsupported item type: " + cleanPath(item);
        return false;
    }

    Blake3Hasher hasher;
    hasher.update("F");
    HashBytes contents{};
    if (!hashFileContents(item, contents, error)) {
        return false;
    }
    hasher.update(contents.data(), contents.size());
    out = hasher.finalize();
    return true;
}

bool verifyDestination(const std::filesystem::path& destination, const HashBytes& sourceHash,
                       std::string& error) {
    HashBytes destinationHash{};
    std::string hashError;
    if (!hashPath(destination, destinationHash, hashError)) {
        error = "hash check failed after transfer: " + hashError;
        return false;
    }
    if (destinationHash != sourceHash) {
        error = "hash check failed after transfer: destination content does not match source";
        return false;
    }
    return true;
}

} // namespace

TransferResult transferItem(const std::filesystem::path& source,
                            const std::filesystem::path& destinationFolder, bool moveItem) {
    TransferResult result;
    result.moved = moveItem;
    try {
        std::error_code error;
        const std::filesystem::file_status sourceStatus = std::filesystem::symlink_status(source, error);
        if (error || !std::filesystem::exists(sourceStatus)) {
            result.error = "the item does not exist";
            return result;
        }
        if (source.filename().empty()) {
            result.error = "the item has no file name";
            return result;
        }
        if (!std::filesystem::is_directory(destinationFolder, error) || error) {
            result.error = "the destination folder does not exist";
            return result;
        }

        const std::filesystem::path destination = destinationFolder / source.filename();
        result.destination = destination;
        if (std::filesystem::exists(destination, error)) {
            result.error = "the destination already has an item with that name";
            return result;
        }
        const std::filesystem::path normalizedSource = std::filesystem::weakly_canonical(source, error);
        const std::filesystem::path normalizedDestination =
            std::filesystem::weakly_canonical(destination, error);
        if (!error && normalizedDestination.string().compare(
                          0U, normalizedSource.string().size(), normalizedSource.string()) == 0) {
            result.error = "the destination is inside the source folder";
            return result;
        }

        HashBytes sourceHash{};
        std::string sourceHashError;
        if (!hashPath(source, sourceHash, sourceHashError)) {
            result.error = "could not hash source for verification: " + sourceHashError;
            return result;
        }

        const bool isDirectory = std::filesystem::is_directory(sourceStatus);
        if (moveItem) {
            std::filesystem::rename(source, destination, error);
            if (!error) {
                if (!verifyDestination(destination, sourceHash, result.error)) {
                    return result;
                }
                result.ok = true;
                result.hashVerified = true;
                return result;
            }
            // Different file systems: copy, verify the copy, then remove the source.
            error.clear();
            if (isDirectory) {
                std::filesystem::copy(source, destination,
                                      std::filesystem::copy_options::recursive |
                                          std::filesystem::copy_options::copy_symlinks,
                                      error);
            } else {
                std::filesystem::copy_file(source, destination, error);
            }
            if (error) {
                result.error = "copy failed: " + error.message();
                return result;
            }
            if (!verifyDestination(destination, sourceHash, result.error)) {
                return result;
            }
            std::filesystem::remove_all(source, error);
            if (error) {
                result.error = "the copy was verified, but the source could not be removed: " +
                               error.message();
                return result;
            }
            result.ok = true;
            result.hashVerified = true;
            return result;
        }

        if (isDirectory) {
            std::filesystem::copy(source, destination,
                                  std::filesystem::copy_options::recursive |
                                      std::filesystem::copy_options::copy_symlinks,
                                  error);
        } else {
            std::filesystem::copy_file(source, destination, error);
        }
        if (error) {
            result.error = "copy failed: " + error.message();
            return result;
        }
        if (!verifyDestination(destination, sourceHash, result.error)) {
            return result;
        }
        result.ok = true;
        result.hashVerified = true;
        return result;
    } catch (const std::exception& exception) {
        result.error = std::string(cleanPath(source)) + ": " + exception.what();
        return result;
    } catch (...) {
        result.error = "unknown transfer error";
        return result;
    }
}

} // namespace dupli
