#include "core/workspace/workspace.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <map>
#include <sstream>
#include <utility>
#include <vector>
#include <stdexcept>
#include <system_error>

namespace dupli {
namespace {

constexpr char kMetaMagic[8] = {'D', 'F', 'F', 'W', 'S', '2', '\0', '\0'};
constexpr char kArchiveMagic[8] = {'D', 'F', 'F', 'E', 'X', 'P', '1', '\0'};

template <typename T>
void writePod(std::ostream& output, T value) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
bool readPod(std::istream& input, T& value) {
    input.read(reinterpret_cast<char*>(&value), sizeof(T));
    return static_cast<bool>(input);
}

void writeString(std::ostream& output, const std::string& text) {
    const std::uint64_t size = static_cast<std::uint64_t>(text.size());
    writePod(output, size);
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
}

bool readString(std::istream& input, std::string& text) {
    std::uint64_t size = 0U;
    if (!readPod(input, size) || size > (1ULL << 30U)) {
        return false;
    }
    text.resize(static_cast<std::size_t>(size));
    if (size > 0U) {
        input.read(text.data(), static_cast<std::streamsize>(size));
    }
    return static_cast<bool>(input);
}

std::string_view environmentValue(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? std::string_view(value) : std::string_view{};
}

std::string trim(std::string_view text) {
    const auto isSpace = [](char character) {
        return character == ' ' || character == '\t' || character == '\r' ||
               character == '\n';
    };
    while (!text.empty() && isSpace(text.front())) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && isSpace(text.back())) {
        text.remove_suffix(1U);
    }
    return std::string(text);
}

std::string defaultNameFor(WorkspaceType type, std::int64_t now) {
    std::string prefix;
    switch (type) {
    case WorkspaceType::DuplicateFiles:
        prefix = "Duplicate file scan";
        break;
    case WorkspaceType::UniqueSentences:
        prefix = "Unique sentence scan";
        break;
    case WorkspaceType::ImageDuplicates:
        prefix = "Image duplicate scan";
        break;
    }
    return prefix + " " + formatTimestamp(now);
}

} // namespace

std::string_view workspaceTypeId(WorkspaceType type) {
    switch (type) {
    case WorkspaceType::DuplicateFiles:
        return "duplicate-files";
    case WorkspaceType::UniqueSentences:
        return "unique-sentences";
    case WorkspaceType::ImageDuplicates:
        return "image-duplicates";
    }
    return "duplicate-files";
}

std::string_view workspaceTypeName(WorkspaceType type) {
    switch (type) {
    case WorkspaceType::DuplicateFiles:
        return "Duplicate finding workspace";
    case WorkspaceType::UniqueSentences:
        return "Unique sentence finding workspace";
    case WorkspaceType::ImageDuplicates:
        return "Image perceptual duplicate finding workspace";
    }
    return "Duplicate finding workspace";
}

std::optional<WorkspaceType> parseWorkspaceType(std::string_view id) {
    for (const WorkspaceType type : {WorkspaceType::DuplicateFiles, WorkspaceType::UniqueSentences,
                                     WorkspaceType::ImageDuplicates}) {
        if (workspaceTypeId(type) == id) {
            return type;
        }
    }
    return std::nullopt;
}

std::string_view workspaceStatusId(WorkspaceStatus status) {
    switch (status) {
    case WorkspaceStatus::New:
        return "new";
    case WorkspaceStatus::Running:
        return "running";
    case WorkspaceStatus::Paused:
        return "paused";
    case WorkspaceStatus::Stopped:
        return "stopped";
    case WorkspaceStatus::Completed:
        return "completed";
    }
    return "new";
}

std::optional<WorkspaceStatus> parseWorkspaceStatus(std::string_view id) {
    for (const WorkspaceStatus status : {WorkspaceStatus::New, WorkspaceStatus::Running,
                                         WorkspaceStatus::Paused, WorkspaceStatus::Stopped,
                                         WorkspaceStatus::Completed}) {
        if (workspaceStatusId(status) == id) {
            return status;
        }
    }
    return std::nullopt;
}

std::int64_t currentEpochSeconds() {
    const auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
}

std::string formatTimestamp(std::int64_t epochSeconds) {
    const std::time_t timeValue = static_cast<std::time_t>(epochSeconds);
    std::tm local{};
#if defined(_WIN32)
    if (localtime_s(&local, &timeValue) != 0) {
        return "Unknown";
    }
#else
    if (localtime_r(&timeValue, &local) == nullptr) {
        return "Unknown";
    }
#endif
    std::ostringstream stream;
    stream << std::put_time(&local, "%Y-%m-%d %H:%M");
    return stream.str();
}

WorkspaceStore::WorkspaceStore(std::filesystem::path root) : m_root(std::move(root)) {}

std::filesystem::path WorkspaceStore::defaultRoot() {
    const std::filesystem::path fallback =
        std::filesystem::temp_directory_path() / "dupli-finder" / "workspaces";
#if defined(_WIN32)
    const std::string_view localAppData = environmentValue("LOCALAPPDATA");
    if (!localAppData.empty()) {
        return std::filesystem::path(std::string(localAppData)) / "DupliFinder" / "workspaces";
    }
    return fallback;
#elif defined(__APPLE__)
    const std::string_view home = environmentValue("HOME");
    if (!home.empty()) {
        return std::filesystem::path(std::string(home)) / "Library" /
               "Application Support" / "DupliFinder" / "workspaces";
    }
    return fallback;
#else
    const std::string_view dataHome = environmentValue("XDG_DATA_HOME");
    if (!dataHome.empty() && std::filesystem::path(std::string(dataHome)).is_absolute()) {
        return std::filesystem::path(std::string(dataHome)) / "dupli-finder" / "workspaces";
    }
    const std::string_view home = environmentValue("HOME");
    if (!home.empty()) {
        return std::filesystem::path(std::string(home)) / ".local" / "share" /
               "dupli-finder" / "workspaces";
    }
    return fallback;
#endif
}

const std::filesystem::path& WorkspaceStore::root() const noexcept {
    return m_root;
}

bool WorkspaceStore::isValidId(const std::string& id) {
    if (id.empty() || id == "." || id == "..") {
        return false;
    }
    return id.find('/') == std::string::npos && id.find('\\') == std::string::npos;
}

Workspace WorkspaceStore::create(WorkspaceType type) {
    static std::atomic<unsigned long> counter{0};
    const std::int64_t now = currentEpochSeconds();

    std::error_code error;
    std::filesystem::create_directories(m_root, error);
    if (error) {
        throw std::runtime_error("Cannot create workspace folder '" + m_root.string() +
                                 "': " + error.message());
    }

    std::filesystem::path directory;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const unsigned long sequence = counter.fetch_add(1U);
        const std::string id = "ws-" + std::to_string(now) + "-" +
                               std::to_string(sequence);
        directory = m_root / id;
        if (std::filesystem::create_directory(directory, error)) {
            Workspace workspace;
            workspace.id = id;
            workspace.name = defaultNameFor(type, now);
            workspace.type = type;
            workspace.createdAt = now;
            workspace.lastUsedAt = now;
            workspace.status = WorkspaceStatus::New;
            writeMeta(workspace);
            return workspace;
        }
        if (error) {
            throw std::runtime_error("Cannot create workspace folder '" + directory.string() +
                                     "': " + error.message());
        }
    }
    throw std::runtime_error("Cannot create a unique workspace id");
}

std::optional<Workspace> WorkspaceStore::readMeta(const std::filesystem::path& file) const {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    char magic[8]{};
    input.read(magic, sizeof(magic));
    if (!input || std::string(magic, sizeof(magic)) != std::string(kMetaMagic, sizeof(kMetaMagic))) {
        return std::nullopt;
    }

    Workspace workspace;
    std::uint8_t type = 0U;
    std::uint8_t status = 0U;
    std::uint64_t folderCount = 0U;
    if (!readString(input, workspace.id) || !readString(input, workspace.name) ||
        !readPod(input, type) || !readPod(input, workspace.createdAt) ||
        !readPod(input, workspace.lastUsedAt) || !readPod(input, status) ||
        !readPod(input, workspace.scannedFiles) || !readPod(input, workspace.scannedFolders) ||
        !readPod(input, workspace.duplicateFiles) || !readPod(input, workspace.duplicateFolders) ||
        !readPod(input, folderCount)) {
        return std::nullopt;
    }
    if (type > static_cast<std::uint8_t>(WorkspaceType::ImageDuplicates) ||
        status > static_cast<std::uint8_t>(WorkspaceStatus::Completed) || folderCount > 100000U) {
        return std::nullopt;
    }
    workspace.type = static_cast<WorkspaceType>(type);
    workspace.status = static_cast<WorkspaceStatus>(status);
    for (std::uint64_t index = 0U; index < folderCount; ++index) {
        std::string folder;
        if (!readString(input, folder)) {
            return std::nullopt;
        }
        if (!folder.empty()) {
            workspace.folders.emplace_back(folder);
        }
    }
    if (workspace.id.empty() || workspace.name.empty()) {
        return std::nullopt;
    }
    return workspace;
}

void WorkspaceStore::writeMeta(const Workspace& workspace) const {
    if (!isValidId(workspace.id)) {
        throw std::invalid_argument("Invalid workspace id");
    }
    const std::filesystem::path directory = workspaceDirectory(workspace.id);
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        throw std::runtime_error("Cannot create workspace folder '" + directory.string() +
                                 "': " + error.message());
    }

    const std::filesystem::path target = metaFile(workspace.id);
    const std::filesystem::path temporary = target.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error("Cannot write workspace metadata '" + target.string() + "'");
        }
        output.write(kMetaMagic, sizeof(kMetaMagic));
        writeString(output, workspace.id);
        writeString(output, workspace.name);
        writePod(output, static_cast<std::uint8_t>(workspace.type));
        writePod(output, workspace.createdAt);
        writePod(output, workspace.lastUsedAt);
        writePod(output, static_cast<std::uint8_t>(workspace.status));
        writePod(output, workspace.scannedFiles);
        writePod(output, workspace.scannedFolders);
        writePod(output, workspace.duplicateFiles);
        writePod(output, workspace.duplicateFolders);
        writePod(output, static_cast<std::uint64_t>(workspace.folders.size()));
        for (const std::filesystem::path& folder : workspace.folders) {
            writeString(output, folder.string());
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write workspace metadata '" + target.string() + "'");
        }
    }
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("Cannot save workspace metadata '" + target.string() + "': " +
                                 error.message());
    }
}

Workspace WorkspaceStore::makeUnsaved(WorkspaceType type) const {
    const std::int64_t now = currentEpochSeconds();
    Workspace workspace;
    workspace.name = defaultNameFor(type, now);
    workspace.type = type;
    workspace.createdAt = now;
    workspace.lastUsedAt = now;
    workspace.status = WorkspaceStatus::New;
    return workspace;
}

void WorkspaceStore::save(const Workspace& workspace) const {
    if (!std::filesystem::is_directory(workspaceDirectory(workspace.id))) {
        throw std::runtime_error("Workspace does not exist: " + workspace.id);
    }
    writeMeta(workspace);
}

std::vector<Workspace> WorkspaceStore::list() const {
    std::vector<Workspace> workspaces;
    std::error_code error;
    if (!std::filesystem::is_directory(m_root, error)) {
        return workspaces;
    }

    for (const auto& entry : std::filesystem::directory_iterator(m_root, error)) {
        if (error) {
            break;
        }
        if (!entry.is_directory(error)) {
            continue;
        }
        auto workspace = readMeta(entry.path() / "workspace.meta");
        if (workspace && workspace->id == entry.path().filename().string()) {
            workspaces.push_back(std::move(*workspace));
        }
    }

    std::sort(workspaces.begin(), workspaces.end(),
              [](const Workspace& left, const Workspace& right) {
                  if (left.lastUsedAt != right.lastUsedAt) {
                      return left.lastUsedAt > right.lastUsedAt;
                  }
                  if (left.createdAt != right.createdAt) {
                      return left.createdAt > right.createdAt;
                  }
                  return left.id > right.id;
              });
    return workspaces;
}

std::optional<Workspace> WorkspaceStore::load(const std::string& id) const {
    if (!isValidId(id)) {
        return std::nullopt;
    }
    return readMeta(metaFile(id));
}

Workspace WorkspaceStore::rename(const std::string& id, std::string_view newName) const {
    auto workspace = load(id);
    if (!workspace) {
        throw std::runtime_error("Workspace does not exist: " + id);
    }
    const std::string cleanName = trim(newName);
    if (cleanName.empty()) {
        throw std::invalid_argument("Workspace name must not be empty");
    }
    workspace->name = cleanName;
    workspace->lastUsedAt = currentEpochSeconds();
    writeMeta(*workspace);
    return *workspace;
}

bool WorkspaceStore::remove(const std::string& id) const {
    if (!isValidId(id)) {
        return false;
    }
    const std::filesystem::path directory = workspaceDirectory(id);
    std::error_code error;
    if (!std::filesystem::exists(directory, error)) {
        return false;
    }
    std::filesystem::remove_all(directory, error);
    if (error) {
        throw std::runtime_error("Cannot delete workspace '" + directory.string() + "': " +
                                 error.message());
    }
    return true;
}

std::optional<Workspace> WorkspaceStore::touch(const std::string& id) const {
    auto workspace = load(id);
    if (!workspace) {
        return std::nullopt;
    }
    workspace->lastUsedAt = currentEpochSeconds();
    writeMeta(*workspace);
    return workspace;
}

std::filesystem::path WorkspaceStore::workspaceDirectory(const std::string& id) const {
    if (!isValidId(id)) {
        throw std::invalid_argument("Invalid workspace id");
    }
    return m_root / id;
}

std::filesystem::path WorkspaceStore::metaFile(const std::string& id) const {
    return workspaceDirectory(id) / "workspace.meta";
}

std::filesystem::path WorkspaceStore::scanFile(const std::string& id) const {
    return workspaceDirectory(id) / "scan.dat";
}

void WorkspaceStore::exportWorkspace(const std::string& id,
                                     const std::filesystem::path& archive) const {
    if (!load(id)) {
        throw std::runtime_error("Workspace does not exist: " + id);
    }
    const std::filesystem::path directory = workspaceDirectory(id);
    std::map<std::string, std::filesystem::path> files;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        if (error) {
            break;
        }
        if (entry.is_regular_file(error) && !error) {
            files[entry.path().filename().string()] = entry.path();
        }
    }
    if (!files.count("workspace.meta")) {
        throw std::runtime_error("Workspace metadata is missing: " + id);
    }

    const std::filesystem::path temporary = archive.string() + ".tmp";
    if (archive.has_parent_path()) {
        std::filesystem::create_directories(archive.parent_path(), error);
    }
    {
        std::ofstream output(temporary, std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error("Cannot write workspace archive '" + archive.string() + "'");
        }
        output.write(kArchiveMagic, sizeof(kArchiveMagic));
        writePod(output, static_cast<std::uint64_t>(files.size()));
        for (const auto& item : files) {
            std::ifstream input(item.second, std::ios::binary);
            if (!input) {
                throw std::runtime_error("Cannot read workspace file '" + item.second.string() + "'");
            }
            const std::vector<char> bytes((std::istreambuf_iterator<char>(input)),
                                          std::istreambuf_iterator<char>());
            writeString(output, item.first);
            writePod(output, static_cast<std::uint64_t>(bytes.size()));
            output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write workspace archive '" + archive.string() + "'");
        }
    }
    std::filesystem::rename(temporary, archive, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("Cannot write workspace archive '" + archive.string() + "': " +
                                 error.message());
    }
}

Workspace WorkspaceStore::importWorkspace(const std::filesystem::path& archive) const {
    std::ifstream input(archive, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot read workspace archive '" + archive.string() + "'");
    }
    char magic[8]{};
    input.read(magic, sizeof(magic));
    if (!input || std::string(magic, sizeof(magic)) != std::string(kArchiveMagic, sizeof(kArchiveMagic))) {
        throw std::runtime_error("Not a Duplicate File Finder workspace archive: " + archive.string());
    }
    std::uint64_t count = 0U;
    if (!readPod(input, count) || count == 0U || count > 64U) {
        throw std::runtime_error("Damaged workspace archive: " + archive.string());
    }
    std::vector<std::pair<std::string, std::vector<char>>> files;
    for (std::uint64_t index = 0U; index < count; ++index) {
        std::string name;
        std::uint64_t size = 0U;
        if (!readString(input, name) || !readPod(input, size) || size > (1ULL << 32U) ||
            name.empty() || name.find('/') != std::string::npos ||
            name.find('\\') != std::string::npos || name == "." || name == "..") {
            throw std::runtime_error("Damaged workspace archive: " + archive.string());
        }
        std::vector<char> bytes(static_cast<std::size_t>(size));
        if (size > 0U) {
            input.read(bytes.data(), static_cast<std::streamsize>(size));
        }
        if (!input) {
            throw std::runtime_error("Damaged workspace archive: " + archive.string());
        }
        files.emplace_back(name, std::move(bytes));
    }

    Workspace workspace;
    bool hasMeta = false;
    for (const auto& item : files) {
        if (item.first == "workspace.meta") {
            hasMeta = true;
        }
    }
    if (!hasMeta) {
        throw std::runtime_error("Workspace archive has no metadata: " + archive.string());
    }

    static std::atomic<unsigned long> counter{0};
    const std::int64_t now = currentEpochSeconds();
    std::error_code error;
    std::filesystem::create_directories(m_root, error);
    if (error) {
        throw std::runtime_error("Cannot create workspace folder '" + m_root.string() +
                                 "': " + error.message());
    }
    std::string newId;
    bool created = false;
    for (int attempt = 0; attempt < 1000 && !created; ++attempt) {
        const unsigned long sequence = counter.fetch_add(1U);
        newId = "ws-" + std::to_string(now) + "-import-" + std::to_string(sequence);
        created = std::filesystem::create_directory(m_root / newId, error);
        if (error) {
            throw std::runtime_error("Cannot create workspace folder '" + (m_root / newId).string() +
                                     "': " + error.message());
        }
    }
    if (!created) {
        throw std::runtime_error("Cannot create a unique workspace id");
    }

    for (const auto& item : files) {
        const std::filesystem::path target = m_root / newId / item.first;
        std::ofstream output(target, std::ios::trunc | std::ios::binary);
        if (!output) {
            std::filesystem::remove_all(m_root / newId, error);
            throw std::runtime_error("Cannot write imported workspace file '" + target.string() + "'");
        }
        output.write(item.second.data(), static_cast<std::streamsize>(item.second.size()));
        if (!output) {
            std::filesystem::remove_all(m_root / newId, error);
            throw std::runtime_error("Cannot write imported workspace file '" + target.string() + "'");
        }
    }

    auto loaded = readMeta(m_root / newId / "workspace.meta");
    if (!loaded) {
        std::filesystem::remove_all(m_root / newId, error);
        throw std::runtime_error("Workspace archive metadata is damaged: " + archive.string());
    }
    workspace = *loaded;
    workspace.id = newId;
    workspace.createdAt = now;
    workspace.lastUsedAt = now;
    writeMeta(workspace);
    return workspace;
}

std::filesystem::path WorkspaceStore::dedupFile(const std::string& id) const {
    return workspaceDirectory(id) / "dedup.tsv";
}

std::filesystem::path WorkspaceStore::webpFile(const std::string& id) const {
    return workspaceDirectory(id) / "webp.tsv";
}

} // namespace dupli
