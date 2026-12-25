#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dupli {

enum class WorkspaceType {
    DuplicateFiles,
    UniqueSentences,
    ImageDuplicates,
};

enum class WorkspaceStatus {
    New,
    Running,
    Paused,
    Stopped,
    Completed,
};

[[nodiscard]] std::string_view workspaceTypeId(WorkspaceType type);
[[nodiscard]] std::string_view workspaceTypeName(WorkspaceType type);
[[nodiscard]] std::optional<WorkspaceType> parseWorkspaceType(std::string_view id);
[[nodiscard]] std::string_view workspaceStatusId(WorkspaceStatus status);
[[nodiscard]] std::optional<WorkspaceStatus> parseWorkspaceStatus(std::string_view id);

struct Workspace final {
    std::string id;
    std::string name;
    WorkspaceType type{WorkspaceType::DuplicateFiles};
    std::int64_t createdAt{0};
    std::int64_t lastUsedAt{0};
    WorkspaceStatus status{WorkspaceStatus::New};
    std::vector<std::filesystem::path> folders;
    std::uint64_t scannedFiles{0};
    std::uint64_t scannedFolders{0};
    std::uint64_t duplicateFiles{0};
    std::uint64_t duplicateFolders{0};
};

// Current time as Unix epoch seconds.
[[nodiscard]] std::int64_t currentEpochSeconds();
// Formats epoch seconds as local "YYYY-MM-DD HH:MM".
[[nodiscard]] std::string formatTimestamp(std::int64_t epochSeconds);

// Stores workspaces in one folder. Each workspace has its own folder with a
// "workspace.meta" file. The default folder is in the user data folder of the
// operating system. The root folder can be injected for tests.
class WorkspaceStore final {
public:
    explicit WorkspaceStore(std::filesystem::path root);

    [[nodiscard]] static std::filesystem::path defaultRoot();

    [[nodiscard]] const std::filesystem::path& root() const noexcept;

    // Creates a new workspace folder with a default name and saves its metadata.
    [[nodiscard]] Workspace create(WorkspaceType type);

    // Creates workspace metadata in memory without writing it to disk. The
    // workspace is saved only when the user adds data to it.
    [[nodiscard]] Workspace makeUnsaved(WorkspaceType type) const;

    // Loads all valid workspaces, newest "last used" first.
    [[nodiscard]] std::vector<Workspace> list() const;

    [[nodiscard]] std::optional<Workspace> load(const std::string& id) const;

    // Saves metadata. Throws when the workspace folder does not exist.
    void save(const Workspace& workspace) const;

    // Renames a workspace. Empty names are rejected with std::invalid_argument.
    [[nodiscard]] Workspace rename(const std::string& id, std::string_view newName) const;

    // Deletes the workspace folder. Returns false when it did not exist.
    [[nodiscard]] bool remove(const std::string& id) const;

    // Sets "last used" to now and saves the metadata.
    [[nodiscard]] std::optional<Workspace> touch(const std::string& id) const;

    // Exports the workspace to one archive file and imports a workspace from
    // such an archive as a new workspace.
    void exportWorkspace(const std::string& id, const std::filesystem::path& archive) const;
    [[nodiscard]] Workspace importWorkspace(const std::filesystem::path& archive) const;

    [[nodiscard]] std::filesystem::path workspaceDirectory(const std::string& id) const;
    [[nodiscard]] std::filesystem::path metaFile(const std::string& id) const;
    [[nodiscard]] std::filesystem::path scanFile(const std::string& id) const;
    // Stores the de-duplication choices, history and undo data of the workspace.
    [[nodiscard]] std::filesystem::path dedupFile(const std::string& id) const;
    // Stores the WebP to PNG conversion history and undo data of the workspace.
    [[nodiscard]] std::filesystem::path webpFile(const std::string& id) const;

private:
    void writeMeta(const Workspace& workspace) const;
    [[nodiscard]] std::optional<Workspace> readMeta(const std::filesystem::path& file) const;
    [[nodiscard]] static bool isValidId(const std::string& id);

    std::filesystem::path m_root;
};

} // namespace dupli
