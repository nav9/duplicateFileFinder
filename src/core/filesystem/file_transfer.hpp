#pragma once

#include <filesystem>
#include <string>

namespace dupli {

struct TransferResult final {
    bool ok{false};
    bool moved{false};
    bool hashVerified{false};
    std::filesystem::path destination;
    std::string error;
};

// Copies or moves one file or folder into destinationFolder. The item keeps
// its file name. Copying a folder copies all files and subfolders.
// The source is hashed before the transfer and the destination is hashed
// afterwards. A copy or move is only successful when both hashes match.
// Errors are returned in TransferResult instead of being thrown.
[[nodiscard]] TransferResult transferItem(const std::filesystem::path& source,
                                          const std::filesystem::path& destinationFolder,
                                          bool moveItem);

} // namespace dupli
