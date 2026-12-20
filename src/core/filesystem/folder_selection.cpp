#include "core/filesystem/folder_selection.hpp"

#include <algorithm>
#include <system_error>

namespace dupli {

FolderSelection::AddResult FolderSelection::add(const std::filesystem::path& folder) {
    if (folder.empty()) {
        return AddResult::NotADirectory;
    }

    std::error_code error;
    if (!std::filesystem::is_directory(folder, error) || error) {
        return AddResult::NotADirectory;
    }

    const std::filesystem::path normalized = normalize(folder);
    if (normalized.empty()) {
        return AddResult::NotADirectory;
    }

    if (std::find(m_folders.begin(), m_folders.end(), normalized) != m_folders.end()) {
        return AddResult::AlreadySelected;
    }

    m_folders.push_back(normalized);
    return AddResult::Added;
}

FolderSelection::AddSummary FolderSelection::addMany(
    const std::vector<std::filesystem::path>& folders) {
    AddSummary summary;
    for (const std::filesystem::path& folder : folders) {
        switch (add(folder)) {
        case AddResult::Added:
            ++summary.added;
            break;
        case AddResult::AlreadySelected:
            ++summary.alreadySelected;
            break;
        case AddResult::NotADirectory:
            ++summary.rejected;
            break;
        }
    }
    return summary;
}

bool FolderSelection::remove(const std::filesystem::path& folder) {
    if (folder.empty()) {
        return false;
    }

    const std::filesystem::path normalized = normalize(folder);
    const auto it = std::find(m_folders.begin(), m_folders.end(), normalized);
    if (it == m_folders.end()) {
        return false;
    }

    m_folders.erase(it);
    return true;
}

void FolderSelection::clear() noexcept {
    m_folders.clear();
}

bool FolderSelection::contains(const std::filesystem::path& folder) const {
    if (folder.empty()) {
        return false;
    }
    const std::filesystem::path normalized = normalize(folder);
    return std::find(m_folders.begin(), m_folders.end(), normalized) != m_folders.end();
}

const std::vector<std::filesystem::path>& FolderSelection::folders() const noexcept {
    return m_folders;
}

std::size_t FolderSelection::size() const noexcept {
    return m_folders.size();
}

bool FolderSelection::empty() const noexcept {
    return m_folders.empty();
}

std::filesystem::path FolderSelection::normalize(const std::filesystem::path& folder) {
    if (folder.empty()) {
        return {};
    }

    std::error_code error;
    std::filesystem::path normalized = std::filesystem::weakly_canonical(folder, error);
    if (!error) {
        return normalized;
    }

    error.clear();
    normalized = std::filesystem::absolute(folder, error);
    if (!error) {
        return normalized.lexically_normal();
    }

    return folder.lexically_normal();
}

} // namespace dupli
