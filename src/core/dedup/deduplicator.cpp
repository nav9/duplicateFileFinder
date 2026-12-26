#include "core/dedup/deduplicator.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <array>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "core/crypto/blake3_hash.hpp"

namespace dupli {
namespace {

std::filesystem::path normalized(const std::filesystem::path& path) {
    return path.lexically_normal();
}

bool isSameOrUnder(const std::filesystem::path& item, const std::filesystem::path& root) {
    const std::filesystem::path normalizedItem = normalized(item);
    const std::filesystem::path normalizedRoot = normalized(root);
    auto itemIt = normalizedItem.begin();
    const auto itemEnd = normalizedItem.end();
    for (auto rootIt = normalizedRoot.begin(); rootIt != normalizedRoot.end();
         ++rootIt, ++itemIt) {
        if (itemIt == itemEnd || *itemIt != *rootIt) {
            return false;
        }
    }
    return true;
}

bool isStrictlyUnder(const std::filesystem::path& item, const std::filesystem::path& root) {
    return normalized(item) != normalized(root) && isSameOrUnder(item, root);
}

std::string recordKey(const ScanRecord& record) {
    return std::string(record.isDirectory ? "D:" : "F:") + Blake3Hasher::toHex(record.hash);
}

bool pathIsShallower(const std::filesystem::path& left, const std::filesystem::path& right) {
    const std::filesystem::path normalizedLeft = normalized(left);
    const std::filesystem::path normalizedRight = normalized(right);
    const auto leftDepth =
        std::distance(normalizedLeft.begin(), normalizedLeft.end());
    const auto rightDepth =
        std::distance(normalizedRight.begin(), normalizedRight.end());
    if (leftDepth != rightDepth) {
        return leftDepth < rightDepth;
    }
    return normalizedLeft.string() < normalizedRight.string();
}

std::int64_t epochSeconds() {
    const auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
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

bool hashFileContentsForCopy(const std::filesystem::path& file, HashBytes& out,
                             std::string& error) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "cannot read file " + file.string();
        return false;
    }
    Blake3Hasher hasher;
    std::array<char, 64U * 1024U> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hasher.update(buffer.data(), static_cast<std::size_t>(count));
        }
    }
    if (input.bad()) {
        error = "read error in file " + file.string();
        return false;
    }
    out = hasher.finalize();
    return true;
}

// Copies one file and verifies the copy with BLAKE3. The source is hashed
// first, then the copy is hashed again. The copy counts only when both values
// are equal.
bool copyFileVerified(const std::filesystem::path& source, const std::filesystem::path& target,
                      std::string& error) {
    HashBytes sourceHash{};
    if (!hashFileContentsForCopy(source, sourceHash, error)) {
        return false;
    }
    std::error_code copyError;
    std::filesystem::copy_file(source, target, copyError);
    if (copyError) {
        error = "copy failed: " + copyError.message();
        return false;
    }
    HashBytes targetHash{};
    std::string hashError;
    if (!hashFileContentsForCopy(target, targetHash, hashError)) {
        error = "hash check failed after copy: " + hashError;
        return false;
    }
    if (targetHash != sourceHash) {
        error = "hash check failed after copy: the copied file does not match the source";
        return false;
    }
    return true;
}

bool copyTreeVerified(const std::filesystem::path& source, const std::filesystem::path& target,
                      std::string& error) {
    std::error_code errorCode;
    std::filesystem::create_directories(target, errorCode);
    if (errorCode) {
        error = "cannot create folder " + target.string() + ": " + errorCode.message();
        return false;
    }
    std::filesystem::directory_iterator iterator(source, errorCode);
    if (errorCode) {
        error = "cannot read folder " + source.string() + ": " + errorCode.message();
        return false;
    }
    for (const auto& entry : iterator) {
        const std::filesystem::path childSource = entry.path();
        const std::filesystem::path childTarget = target / childSource.filename();
        std::error_code statusError;
        const std::filesystem::file_status status =
            std::filesystem::symlink_status(childSource, statusError);
        if (statusError) {
            error = "cannot read " + childSource.string() + ": " + statusError.message();
            return false;
        }
        if (std::filesystem::is_symlink(status)) {
            std::error_code linkError;
            const std::filesystem::path linkTarget =
                std::filesystem::read_symlink(childSource, linkError);
            if (linkError) {
                error = "cannot read link " + childSource.string() + ": " + linkError.message();
                return false;
            }
            std::filesystem::create_symlink(linkTarget, childTarget, linkError);
            if (linkError) {
                error = "cannot create link " + childTarget.string() + ": " +
                        linkError.message();
                return false;
            }
        } else if (std::filesystem::is_directory(status)) {
            if (!copyTreeVerified(childSource, childTarget, error)) {
                return false;
            }
        } else {
            if (!copyFileVerified(childSource, childTarget, error)) {
                return false;
            }
        }
    }
    return true;
}

// Moves one file or folder to an exact path. Parent folders of the target are
// created. A rename is used when the item stays on the same file system. When
// the rename crosses file systems, the item is copied with BLAKE3 verification
// and the source is removed only after the hash values match.
bool movePath(const std::filesystem::path& source, const std::filesystem::path& target,
              std::string& error) {
    std::error_code statusError;
    const std::filesystem::file_status status =
        std::filesystem::symlink_status(source, statusError);
    if (statusError || !std::filesystem::exists(status)) {
        error = "the source item is missing";
        return false;
    }
    if (!target.parent_path().empty()) {
        std::error_code folderError;
        std::filesystem::create_directories(target.parent_path(), folderError);
        if (folderError) {
            error = "cannot create folder " + target.parent_path().string() + ": " +
                    folderError.message();
            return false;
        }
    }
    {
        std::error_code existsError;
        if (std::filesystem::exists(target, existsError) && !existsError) {
            error = "the destination already has an item with that name";
            return false;
        }
    }
    std::error_code renameError;
    std::filesystem::rename(source, target, renameError);
    if (!renameError) {
        return true;
    }
    if (std::filesystem::is_directory(status)) {
        if (!copyTreeVerified(source, target, error)) {
            return false;
        }
    } else if (std::filesystem::is_regular_file(status)) {
        if (!copyFileVerified(source, target, error)) {
            return false;
        }
    } else {
        error = "unsupported item type: " + source.string();
        return false;
    }
    std::error_code removeError;
    std::filesystem::remove_all(source, removeError);
    if (removeError) {
        error = "the copy was verified, but the source could not be removed: " +
                removeError.message();
        return false;
    }
    return true;
}

struct PlannedMove final {
    std::filesystem::path original;
    std::filesystem::path destination;
    bool isDirectory{false};
};

} // namespace

std::string_view dedupModeId(DedupMode mode) {
    switch (mode) {
    case DedupMode::MoveDuplicates:
        return "move-duplicates";
    case DedupMode::MoveUniqueToPrimary:
        return "unique-to-primary";
    case DedupMode::MoveUniqueToSegregation:
        return "unique-to-segregation";
    }
    return "move-duplicates";
}

std::optional<DedupMode> parseDedupMode(std::string_view id) {
    for (const DedupMode mode : {DedupMode::MoveDuplicates, DedupMode::MoveUniqueToPrimary,
                                 DedupMode::MoveUniqueToSegregation}) {
        if (dedupModeId(mode) == id) {
            return mode;
        }
    }
    return std::nullopt;
}

const char* dedupModeName(DedupMode mode) {
    switch (mode) {
    case DedupMode::MoveDuplicates:
        return "Move duplicate files and folders to the segregation folder";
    case DedupMode::MoveUniqueToPrimary:
        return "Move unique files to a folder in the primary folder";
    case DedupMode::MoveUniqueToSegregation:
        return "Move all unique files to the segregation folder and keep the structure";
    }
    return "Move duplicate files and folders to the segregation folder";
}

DedupResult applyDeduplication(const DedupRequest& request,
                               const std::vector<ScanRecord>& records, DedupState& state) {
    DedupResult result;
    const std::filesystem::path source = normalized(request.sourceFolder);
    const std::filesystem::path primary = normalized(request.primaryFolder);
    const std::filesystem::path segregation = normalized(request.segregationFolder);
    const std::filesystem::path primaryDestination = normalized(request.primaryDestination);
    const bool legacySourceMode = !source.empty();
    const bool within = request.withinEachSelectedFolder;

    result.operation.mode = request.mode;
    result.operation.primaryFolder = primary;
    result.operation.segregationFolder = segregation;
    result.operation.sourceFolder = source;
    result.operation.destinationFolder = primaryDestination;
    result.operation.withinEachSelectedFolder = within;
    result.operation.timestamp = epochSeconds();

    const bool usesPrimary =
        request.mode == DedupMode::MoveDuplicates || request.mode == DedupMode::MoveUniqueToPrimary;
    const bool usesSegregation =
        request.mode == DedupMode::MoveDuplicates || request.mode == DedupMode::MoveUniqueToSegregation;

    if (legacySourceMode) {
        std::error_code error;
        if (!std::filesystem::is_directory(request.sourceFolder, error) || error) {
            result.error = "The folder to de-duplicate does not exist.";
            return result;
        }
    }
    if (usesPrimary || request.mode == DedupMode::MoveUniqueToPrimary) {
        std::error_code error;
        if (request.primaryFolder.empty() ||
            !std::filesystem::is_directory(request.primaryFolder, error) || error) {
            result.error = "Choose an existing primary folder.";
            return result;
        }
        if (legacySourceMode && (request.mode == DedupMode::MoveDuplicates ||
                                 request.mode == DedupMode::MoveUniqueToSegregation) &&
            isSameOrUnder(source, primary)) {
            result.error = "The folder to de-duplicate must be outside the primary folder.";
            return result;
        }
    }
    const bool needsSegregationOption =
        usesSegregation ||
        (!legacySourceMode && request.mode == DedupMode::MoveUniqueToPrimary && within);
    if (needsSegregationOption || !segregation.empty()) {
        if (needsSegregationOption && request.segregationFolder.empty()) {
            result.error = "Choose a segregation folder.";
            return result;
        }
        if (!segregation.empty()) {
            std::error_code error;
            if (std::filesystem::exists(request.segregationFolder, error) && !error &&
                !std::filesystem::is_directory(request.segregationFolder, error)) {
                result.error = "The segregation path is not a folder.";
                return result;
            }
            if (legacySourceMode && usesSegregation &&
                (isSameOrUnder(segregation, source) || isSameOrUnder(source, segregation))) {
                result.error = "The segregation folder must be outside the folder to de-duplicate.";
                return result;
            }
            std::error_code createError;
            std::filesystem::create_directories(request.segregationFolder, createError);
            if (createError) {
                result.error = "Cannot create the segregation folder: " + createError.message();
                return result;
            }
        }
    }
    if (legacySourceMode && request.mode == DedupMode::MoveUniqueToPrimary) {
        if (!isSameOrUnder(primaryDestination, primary)) {
            result.error = "The destination folder must be in the primary folder.";
            return result;
        }
        std::error_code error;
        if (std::filesystem::exists(request.primaryDestination, error) && !error &&
            !std::filesystem::is_directory(request.primaryDestination, error)) {
            result.error = "The destination path is not a folder.";
            return result;
        }
        std::error_code createError;
        std::filesystem::create_directories(request.primaryDestination, createError);
        if (createError) {
            result.error = "Cannot create the destination folder: " + createError.message();
            return result;
        }
    }

    std::unordered_map<std::string, std::size_t> counts;
    std::unordered_map<std::string, std::vector<const ScanRecord*>> groups;
    for (const ScanRecord& record : records) {
        const std::string key = recordKey(record);
        ++counts[key];
        groups[key].push_back(&record);
    }

    const std::vector<AtomicFolderUnit> atomicUnits = collectAtomicFolderUnits(records);
    const auto insideAtomicFolder = [&atomicUnits](const std::filesystem::path& path) {
        for (const AtomicFolderUnit& unit : atomicUnits) {
            if (isSameOrUnder(path, unit.path)) {
                return true;
            }
        }
        return false;
    };
    const auto folderIsDuplicate = [&](const std::filesystem::path& folder,
                                       const std::string& key) {
        const auto found = counts.find(key);
        if (found == counts.end() || found->second <= 1U) {
            return false;
        }
        for (const ScanRecord& record : records) {
            if (!record.isDirectory || normalized(record.path) == normalized(folder)) {
                continue;
            }
            if (recordKey(record) == key) {
                return true;
            }
        }
        return false;
    };

    const auto fileDestination = [&](const std::filesystem::path& original,
                                     const std::filesystem::path& destinationRoot) {
        return availablePath(destinationRoot / original.filename());
    };

    std::vector<PlannedMove> planned;

    if (legacySourceMode) {
        const std::string sourceName =
            source.filename().string().empty() ? std::string("root") : source.filename().string();
        auto destinationFor = [&](const std::filesystem::path& original) {
            const std::filesystem::path relative = normalized(original).lexically_relative(source);
            std::filesystem::path base;
            if (request.mode == DedupMode::MoveUniqueToPrimary) {
                base = primaryDestination / relative;
            } else {
                base = segregation / sourceName / relative;
            }
            return availablePath(base);
        };

        if (request.mode == DedupMode::MoveDuplicates) {
            std::vector<const ScanRecord*> candidates;
            for (const ScanRecord& record : records) {
                if (isStrictlyUnder(record.path, source)) {
                    candidates.push_back(&record);
                }
            }
            std::sort(candidates.begin(), candidates.end(),
                      [](const ScanRecord* left, const ScanRecord* right) {
                          return pathIsShallower(left->path, right->path);
                      });

            for (const ScanRecord* record : candidates) {
                bool covered = false;
                for (const PlannedMove& move : planned) {
                    if (isSameOrUnder(record->path, move.original)) {
                        covered = true;
                        break;
                    }
                }
                if (covered) {
                    continue;
                }
                if (insideAtomicFolder(record->path)) {
                    if (!record->isDirectory) {
                        ++result.protectedAtomicFiles;
                    }
                    continue;
                }
                const std::string key = recordKey(*record);
                const auto foundCount = counts.find(key);
                if (foundCount == counts.end() || foundCount->second <= 1U) {
                    continue;
                }
                bool copyOutsideSource = false;
                for (const ScanRecord* member : groups[key]) {
                    if (!isSameOrUnder(member->path, source)) {
                        copyOutsideSource = true;
                        break;
                    }
                }
                if (!copyOutsideSource) {
                    std::vector<const ScanRecord*> members = groups[key];
                    std::sort(members.begin(), members.end(),
                              [](const ScanRecord* left, const ScanRecord* right) {
                                  return pathIsShallower(left->path, right->path);
                              });
                    const ScanRecord* keeper = members.front();
                    if (normalized(record->path) == normalized(keeper->path)) {
                        continue;
                    }
                    if (record->isDirectory && isSameOrUnder(keeper->path, record->path)) {
                        continue;
                    }
                }
                PlannedMove move;
                move.original = normalized(record->path);
                move.destination = destinationFor(record->path);
                move.isDirectory = record->isDirectory;
                planned.push_back(move);
            }
        } else {
            for (const ScanRecord& record : records) {
                if (record.isDirectory || !isStrictlyUnder(record.path, source)) {
                    continue;
                }
                if (insideAtomicFolder(record.path)) {
                    continue;
                }
                const std::string key = recordKey(record);
                const auto foundCount = counts.find(key);
                if (foundCount == counts.end() || foundCount->second != 1U) {
                    continue;
                }
                PlannedMove move;
                move.original = normalized(record.path);
                move.destination = destinationFor(record.path);
                move.isDirectory = false;
                planned.push_back(move);
            }
            std::sort(planned.begin(), planned.end(),
                      [](const PlannedMove& left, const PlannedMove& right) {
                          return left.original.string() < right.original.string();
                      });
        }
        if (request.mode == DedupMode::MoveDuplicates) {
            for (const std::filesystem::path& requested : request.atomicFolderMoves) {
                const std::filesystem::path clean = normalized(requested);
                if (clean == source || !isStrictlyUnder(clean, source)) {
                    continue;
                }
                const ScanRecord* folderRecord = nullptr;
                for (const ScanRecord& record : records) {
                    if (record.isDirectory && normalized(record.path) == clean) {
                        folderRecord = &record;
                        break;
                    }
                }
                if (folderRecord == nullptr || !folderRecord->properties.atomic) {
                    continue;
                }
                const std::string key = recordKey(*folderRecord);
                if (!folderIsDuplicate(clean, key)) {
                    continue;
                }
                bool alreadyPlanned = false;
                for (const PlannedMove& move : planned) {
                    if (isSameOrUnder(clean, move.original) ||
                        isSameOrUnder(move.original, clean)) {
                        alreadyPlanned = true;
                        break;
                    }
                }
                if (alreadyPlanned) {
                    continue;
                }
                PlannedMove move;
                move.original = clean;
                move.destination = destinationFor(clean);
                move.isDirectory = true;
                planned.push_back(move);
            }
        }
    } else {
        // All selected folders: derive the roots from the scan records. A root
        // is the primary folder or a top-level folder record.
        std::vector<std::filesystem::path> roots;
        if (!primary.empty()) {
            roots.push_back(primary);
        }
        std::vector<const ScanRecord*> directoryRecords;
        for (const ScanRecord& record : records) {
            if (record.isDirectory) {
                directoryRecords.push_back(&record);
            }
        }
        for (const ScanRecord* candidate : directoryRecords) {
            bool hasAncestor = false;
            for (const ScanRecord* other : directoryRecords) {
                if (other != candidate && isStrictlyUnder(candidate->path, other->path)) {
                    hasAncestor = true;
                    break;
                }
            }
            if (!hasAncestor) {
                const std::filesystem::path clean = normalized(candidate->path);
                if (std::find(roots.begin(), roots.end(), clean) == roots.end()) {
                    roots.push_back(clean);
                }
            }
        }
        if (roots.empty()) {
            result.error = "No search folders were found in the scan results.";
            return result;
        }
        const auto rootOf = [&roots](const std::filesystem::path& path) {
            const std::filesystem::path clean = normalized(path);
            const std::filesystem::path* best = nullptr;
            for (const std::filesystem::path& root : roots) {
                if (isSameOrUnder(clean, root) &&
                    (best == nullptr || root.string().size() > best->string().size())) {
                    best = &root;
                }
            }
            return best != nullptr ? *best : roots.front();
        };
        const auto rootName = [](const std::filesystem::path& root) {
            return root.filename().string().empty() ? std::string("root")
                                                    : root.filename().string();
        };
        const auto segregationDestination = [&](const std::filesystem::path& original) {
            const std::filesystem::path root = rootOf(original);
            const std::filesystem::path relative =
                normalized(original).lexically_relative(root);
            return availablePath(segregation / rootName(root) / relative);
        };

        std::unordered_map<std::string, std::vector<const ScanRecord*>> fileGroups;
        for (const ScanRecord& record : records) {
            if (!record.isDirectory) {
                fileGroups[recordKey(record)].push_back(&record);
            }
        }
        const auto isUniqueForMode = [&](const ScanRecord& record,
                                         const std::vector<const ScanRecord*>& members) {
            if (within) {
                return members.size() == 1U;
            }
            const std::filesystem::path root = rootOf(record.path);
            for (const ScanRecord* member : members) {
                if (member != &record && rootOf(member->path) != root) {
                    return false;
                }
            }
            return true;
        };
        std::vector<std::string> groupKeys;
        groupKeys.reserve(fileGroups.size());
        for (const auto& entry : fileGroups) {
            groupKeys.push_back(entry.first);
        }
        std::sort(groupKeys.begin(), groupKeys.end());

        if (request.mode == DedupMode::MoveDuplicates) {
            for (const std::string& key : groupKeys) {
                const std::vector<const ScanRecord*>& members = fileGroups[key];
                if (members.size() <= 1U) {
                    continue;
                }
                std::vector<const ScanRecord*> ordered = members;
                std::sort(ordered.begin(), ordered.end(),
                          [&](const ScanRecord* left, const ScanRecord* right) {
                              const bool leftAtomic = insideAtomicFolder(left->path);
                              const bool rightAtomic = insideAtomicFolder(right->path);
                              if (leftAtomic != rightAtomic) {
                                  // An atomic folder copy always stays whole.
                                  return leftAtomic;
                              }
                              const bool leftPrimary = isSameOrUnder(left->path, primary);
                              const bool rightPrimary = isSameOrUnder(right->path, primary);
                              if (leftPrimary != rightPrimary) {
                                  return leftPrimary;
                              }
                              return pathIsShallower(left->path, right->path);
                          });
                const ScanRecord* keeper = ordered.front();
                const std::filesystem::path keeperRoot = rootOf(keeper->path);
                bool sameRoot = true;
                for (const ScanRecord* member : ordered) {
                    if (rootOf(member->path) != keeperRoot) {
                        sameRoot = false;
                        break;
                    }
                }
                if (!within && sameRoot) {
                    continue;
                }
                for (const ScanRecord* member : ordered) {
                    if (member == keeper) {
                        continue;
                    }
                    if (!within && rootOf(member->path) == keeperRoot) {
                        continue;
                    }
                    if (insideAtomicFolder(member->path)) {
                        ++result.protectedAtomicFiles;
                        continue;
                    }
                    PlannedMove move;
                    move.original = normalized(member->path);
                    move.destination = segregationDestination(member->path);
                    move.isDirectory = false;
                    planned.push_back(move);
                }
            }
        } else if (request.mode == DedupMode::MoveUniqueToSegregation) {
            for (const std::string& key : groupKeys) {
                const std::vector<const ScanRecord*>& members = fileGroups[key];
                for (const ScanRecord* member : members) {
                    if (!isUniqueForMode(*member, members)) {
                        continue;
                    }
                    if (insideAtomicFolder(member->path)) {
                        continue;
                    }
                    PlannedMove move;
                    move.original = normalized(member->path);
                    move.destination = segregationDestination(member->path);
                    move.isDirectory = false;
                    planned.push_back(move);
                }
            }
        } else {
            // Move unique files from the other selected folders into the primary
            // folder, following the existing subfolder hierarchy when possible.
            for (const std::string& key : groupKeys) {
                const std::vector<const ScanRecord*>& members = fileGroups[key];
                for (const ScanRecord* member : members) {
                    if (isSameOrUnder(member->path, primary)) {
                        continue;
                    }
                    if (!isUniqueForMode(*member, members)) {
                        continue;
                    }
                    if (insideAtomicFolder(member->path)) {
                        continue;
                    }
                    const std::filesystem::path root = rootOf(member->path);
                    const std::filesystem::path relative =
                        normalized(member->path).lexically_relative(root);
                    const std::filesystem::path relativeParent = relative.parent_path();
                    std::filesystem::path base = primary;
                    if (!relativeParent.empty()) {
                        std::error_code existsError;
                        const std::filesystem::path matchingFolder = primary / relativeParent;
                        if (std::filesystem::is_directory(matchingFolder, existsError) &&
                            !existsError) {
                            base = matchingFolder;
                        } else {
                            base = primary / relativeParent;
                        }
                    }
                    PlannedMove move;
                    move.original = normalized(member->path);
                    move.destination = fileDestination(member->path, base);
                    move.isDirectory = false;
                    planned.push_back(move);
                }
            }
            if (within) {
                for (const std::string& key : groupKeys) {
                    const std::vector<const ScanRecord*>& members = fileGroups[key];
                    std::vector<const ScanRecord*> insidePrimary;
                    for (const ScanRecord* member : members) {
                        if (isSameOrUnder(member->path, primary)) {
                            insidePrimary.push_back(member);
                        }
                    }
                    if (insidePrimary.size() <= 1U) {
                        continue;
                    }
                    std::sort(insidePrimary.begin(), insidePrimary.end(),
                              [](const ScanRecord* left, const ScanRecord* right) {
                                  return pathIsShallower(left->path, right->path);
                              });
                    for (std::size_t index = 1U; index < insidePrimary.size(); ++index) {
                        if (insideAtomicFolder(insidePrimary[index]->path)) {
                            ++result.protectedAtomicFiles;
                            continue;
                        }
                        PlannedMove move;
                        move.original = normalized(insidePrimary[index]->path);
                        move.destination = segregationDestination(insidePrimary[index]->path);
                        move.isDirectory = false;
                        planned.push_back(move);
                    }
                }
            }
        }
        if (request.mode == DedupMode::MoveDuplicates) {
            for (const std::filesystem::path& requested : request.atomicFolderMoves) {
                const std::filesystem::path clean = normalized(requested);
                if (clean == primary) {
                    continue;
                }
                const ScanRecord* folderRecord = nullptr;
                for (const ScanRecord& record : records) {
                    if (record.isDirectory && normalized(record.path) == clean) {
                        folderRecord = &record;
                        break;
                    }
                }
                if (folderRecord == nullptr || !folderRecord->properties.atomic) {
                    continue;
                }
                const std::string key = recordKey(*folderRecord);
                if (!folderIsDuplicate(clean, key)) {
                    continue;
                }
                bool alreadyPlanned = false;
                for (const PlannedMove& move : planned) {
                    if (isSameOrUnder(clean, move.original) ||
                        isSameOrUnder(move.original, clean)) {
                        alreadyPlanned = true;
                        break;
                    }
                }
                if (alreadyPlanned) {
                    continue;
                }
                PlannedMove move;
                move.original = clean;
                move.destination = segregationDestination(clean);
                move.isDirectory = true;
                planned.push_back(move);
            }
        }
    }

    state.primaryFolder = primary;
    state.segregationFolder = segregation;
    state.mode = request.mode;
    state.withinEachSelectedFolder = within;

    if (planned.empty()) {
        result.ok = true;
        return result;
    }

    const bool needsSegregation = std::any_of(
        planned.begin(), planned.end(), [&](const PlannedMove& move) {
            return !segregation.empty() && isSameOrUnder(move.destination, segregation);
        });
    if (needsSegregation && segregation.empty()) {
        result.error = "Choose a segregation folder.";
        return result;
    }

    // Check write access to the destination folder and the free space. Extra
    // folder entries need a small amount of space even for moves inside the
    // same partition.
    std::vector<std::filesystem::path> destinationRoots;
    if (needsSegregation) {
        destinationRoots.push_back(segregation);
    }
    if (request.mode == DedupMode::MoveUniqueToPrimary ||
        request.mode == DedupMode::MoveDuplicates) {
        destinationRoots.push_back(primary);
    }
    const auto canWriteFolder = [](const std::filesystem::path& folder, std::string& error) {
        std::error_code probeError;
        const std::filesystem::path probe = folder / ".dupli-write-check";
        std::ofstream output(probe, std::ios::app | std::ios::binary);
        if (!output) {
            error = "no write access to " + folder.string();
            return false;
        }
        output.close();
        std::filesystem::remove(probe, probeError);
        return true;
    };
    for (const std::filesystem::path& root : destinationRoots) {
        std::string writeError;
        if (!canWriteFolder(root, writeError)) {
            result.error = "Cannot de-duplicate: " + writeError +
                           ". Choose a folder with write access.";
            return result;
        }
    }
    std::uint64_t requiredBytes = 4096U * static_cast<std::uint64_t>(planned.size());
    for (const PlannedMove& move : planned) {
        std::error_code sizeError;
        if (!move.isDirectory) {
            const std::uint64_t size = std::filesystem::file_size(move.original, sizeError);
            if (!sizeError) {
                requiredBytes += size;
            }
        }
    }
    for (const std::filesystem::path& root : destinationRoots) {
        std::error_code spaceError;
        const std::filesystem::space_info space = std::filesystem::space(root, spaceError);
        if (!spaceError && requiredBytes > space.available) {
            result.error = "Not enough free space in " + root.string() + " for " +
                           std::to_string(planned.size()) +
                           " item(s). Choose a storage with enough free space.";
            return result;
        }
    }

    // Check that every item to move can be renamed or removed.
    std::vector<std::filesystem::path> blocked;
    for (const PlannedMove& move : planned) {
        const std::filesystem::path parent = move.original.parent_path();
#if !defined(_WIN32)
        if (!parent.empty() && access(parent.c_str(), W_OK) != 0) {
            blocked.push_back(parent);
        }
#else
        static_cast<void>(parent);
#endif
    }
    if (!blocked.empty()) {
        std::sort(blocked.begin(), blocked.end());
        blocked.erase(std::unique(blocked.begin(), blocked.end()), blocked.end());
        std::string message = "Cannot move all items: no permission to change " +
                              std::to_string(blocked.size()) + " folder(s), for example " +
                              blocked.front().string() + ".";
        result.error = message;
        return result;
    }

    result.ok = true;

    for (const PlannedMove& move : planned) {
        std::string moveError;
        if (!movePath(move.original, move.destination, moveError)) {
            result.failures.push_back(move.original.string() + ": " + moveError);
            continue;
        }
        DedupMove moved;
        moved.original = move.original;
        moved.destination = move.destination;
        moved.isDirectory = move.isDirectory;
        result.operation.moved.push_back(moved);
        if (move.isDirectory) {
            ++result.movedFolders;
        } else {
            ++result.movedFiles;
        }
    }
    if (!result.operation.moved.empty()) {
        state.history.push_back(result.operation);
    }
    return result;
}

DedupResult undoLastDeduplication(DedupState& state) {
    DedupResult result;
    if (state.history.empty()) {
        result.error = "There is no de-duplication to undo.";
        return result;
    }
    DedupOperation operation = state.history.back();
    state.history.pop_back();

    std::vector<DedupMove> undone;
    std::vector<DedupMove> failed;
    for (auto it = operation.moved.rbegin(); it != operation.moved.rend(); ++it) {
        std::error_code error;
        if (!std::filesystem::exists(it->destination, error) || error) {
            result.failures.push_back("Cannot undo the move of " + it->original.string() +
                                      ": the moved item is missing from " +
                                      it->destination.string());
            failed.push_back(*it);
            continue;
        }
        error.clear();
        if (std::filesystem::exists(it->original, error) && !error) {
            result.failures.push_back("Cannot move back to " + it->original.string() +
                                      ": the path is occupied");
            failed.push_back(*it);
            continue;
        }
        std::string moveError;
        if (!movePath(it->destination, it->original, moveError)) {
            result.failures.push_back("Cannot move back to " + it->original.string() + ": " +
                                      moveError);
            failed.push_back(*it);
            continue;
        }
        undone.push_back(*it);
        if (it->isDirectory) {
            ++result.movedFolders;
        } else {
            ++result.movedFiles;
        }
    }
    std::reverse(undone.begin(), undone.end());
    std::reverse(failed.begin(), failed.end());
    result.operation = operation;
    result.operation.moved = undone;
    if (!failed.empty()) {
        DedupOperation remaining = operation;
        remaining.moved = failed;
        state.history.push_back(remaining);
    }
    result.ok = true;
    return result;
}

std::vector<ScanRecord> filterMovedRecords(const std::vector<ScanRecord>& records,
                                           const DedupState& state) {
    std::vector<std::filesystem::path> movedAway;
    for (const DedupOperation& operation : state.history) {
        for (const DedupMove& move : operation.moved) {
            movedAway.push_back(move.original);
        }
    }
    if (movedAway.empty()) {
        return records;
    }
    std::vector<ScanRecord> kept;
    kept.reserve(records.size());
    for (const ScanRecord& record : records) {
        bool moved = false;
        for (const std::filesystem::path& original : movedAway) {
            if (isSameOrUnder(record.path, original)) {
                moved = true;
                break;
            }
        }
        if (!moved) {
            kept.push_back(record);
        }
    }
    return kept;
}

std::vector<std::filesystem::path> collectFolderCandidates(
    const std::vector<std::filesystem::path>& roots, const std::vector<ScanRecord>& records,
    const std::filesystem::path& excludedRoot) {
    std::vector<std::filesystem::path> candidates;
    std::set<std::string> seen;
    const auto add = [&](const std::filesystem::path& folder) {
        if (!excludedRoot.empty() && isSameOrUnder(folder, excludedRoot)) {
            return;
        }
        const std::filesystem::path clean = normalized(folder);
        if (seen.insert(clean.string()).second) {
            candidates.push_back(clean);
        }
    };
    for (const std::filesystem::path& root : roots) {
        add(root);
    }
    for (const ScanRecord& record : records) {
        if (record.isDirectory) {
            add(record.path);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const std::filesystem::path& left, const std::filesystem::path& right) {
                  return left.string() < right.string();
              });
    return candidates;
}

void saveDedupState(const std::filesystem::path& file, const DedupState& state) {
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
            throw std::runtime_error("Cannot write de-duplication state '" + file.string() + "'");
        }
        output << "primary " << std::quoted(state.primaryFolder.string()) << '\n'
               << "segregation " << std::quoted(state.segregationFolder.string()) << '\n'
               << "mode " << std::quoted(std::string(dedupModeId(state.mode))) << '\n'
               << "within " << (state.withinEachSelectedFolder ? 1 : 0) << '\n';
        for (const DedupOperation& operation : state.history) {
            output << "operation " << operation.timestamp << ' '
                   << std::quoted(std::string(dedupModeId(operation.mode))) << ' '
                   << std::quoted(operation.primaryFolder.string()) << ' '
                   << std::quoted(operation.segregationFolder.string()) << ' '
                   << std::quoted(operation.sourceFolder.string()) << ' '
                   << std::quoted(operation.destinationFolder.string()) << ' '
                   << (operation.withinEachSelectedFolder ? 1 : 0) << '\n';
            for (const DedupMove& move : operation.moved) {
                output << "move " << std::quoted(move.original.string()) << ' '
                       << std::quoted(move.destination.string()) << ' '
                       << (move.isDirectory ? 1 : 0) << '\n';
            }
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write de-duplication state '" + file.string() + "'");
        }
    }
    std::error_code renameError;
    std::filesystem::rename(temporary, file, renameError);
    if (renameError) {
        std::filesystem::remove(temporary, renameError);
        throw std::runtime_error("Cannot save de-duplication state '" + file.string() + "': " +
                                 renameError.message());
    }
}

DedupState loadDedupState(const std::filesystem::path& file) {
    DedupState state;
    std::ifstream input(file);
    if (!input) {
        return state;
    }
    bool hasOperation = false;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream stream(line);
        std::string key;
        if (!(stream >> key)) {
            continue;
        }
        if (key == "primary") {
            std::string value;
            stream >> std::quoted(value);
            state.primaryFolder = value;
        } else if (key == "segregation") {
            std::string value;
            stream >> std::quoted(value);
            state.segregationFolder = value;
        } else if (key == "mode") {
            std::string value;
            stream >> std::quoted(value);
            state.mode = parseDedupMode(value).value_or(DedupMode::MoveDuplicates);
        } else if (key == "within") {
            int within = 1;
            if (stream >> within) {
                state.withinEachSelectedFolder = within != 0;
            }
        } else if (key == "operation") {
            DedupOperation operation;
            std::string modeId;
            std::string primary;
            std::string segregation;
            std::string source;
            std::string destination;
            int within = 1;
            stream >> operation.timestamp >> std::quoted(modeId) >> std::quoted(primary) >>
                std::quoted(segregation) >> std::quoted(source) >>
                std::quoted(destination) >> within;
            operation.withinEachSelectedFolder = within != 0;
            operation.mode = parseDedupMode(modeId).value_or(DedupMode::MoveDuplicates);
            operation.primaryFolder = primary;
            operation.segregationFolder = segregation;
            operation.sourceFolder = source;
            operation.destinationFolder = destination;
            state.history.push_back(operation);
            hasOperation = true;
        } else if (key == "move") {
            if (!hasOperation || state.history.empty()) {
                continue;
            }
            DedupMove move;
            std::string original;
            std::string destination;
            int directory = 0;
            stream >> std::quoted(original) >> std::quoted(destination) >> directory;
            if (original.empty() || destination.empty()) {
                continue;
            }
            move.original = original;
            move.destination = destination;
            move.isDirectory = directory != 0;
            state.history.back().moved.push_back(move);
        }
    }
    return state;
}

} // namespace dupli
