#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

namespace dupli {

// Reusable model for "one or more folders chosen by the user".
//
// The model validates that each entry is an existing directory and stores
// absolute, normalised paths. The same normalisation is used for browser
// selections, drag-and-drop and removal, so different spellings of the same
// folder ('.', '..', trailing slash, symlink) count as one selection.
//
// This class has no GUI dependency and is safe to reuse by other features
// that need a list of input folders.
class FolderSelection final {
public:
    enum class AddResult {
        Added,
        AlreadySelected,
        NotADirectory,
    };

    struct AddSummary final {
        std::size_t added{0};
        std::size_t alreadySelected{0};
        std::size_t rejected{0};

        [[nodiscard]] std::size_t total() const noexcept {
            return added + alreadySelected + rejected;
        }
    };

    FolderSelection() = default;
    ~FolderSelection() = default;

    FolderSelection(const FolderSelection&) = delete;
    FolderSelection& operator=(const FolderSelection&) = delete;
    FolderSelection(FolderSelection&&) = delete;
    FolderSelection& operator=(FolderSelection&&) = delete;

    // Adds one folder. Returns:
    //   Added          - an existing directory that was not in the list before
    //   AlreadySelected - a directory already in the list (after normalisation)
    //   NotADirectory  - empty path, missing path, file, or unreadable path
    [[nodiscard]] AddResult add(const std::filesystem::path& folder);

    // Adds every folder in input order and counts the results.
    [[nodiscard]] AddSummary addMany(const std::vector<std::filesystem::path>& folders);

    // Removes a folder. Returns true when the folder was in the list.
    [[nodiscard]] bool remove(const std::filesystem::path& folder);

    void clear() noexcept;

    [[nodiscard]] bool contains(const std::filesystem::path& folder) const;
    [[nodiscard]] const std::vector<std::filesystem::path>& folders() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept;

private:
    [[nodiscard]] static std::filesystem::path normalize(const std::filesystem::path& folder);

    std::vector<std::filesystem::path> m_folders;
};

} // namespace dupli
