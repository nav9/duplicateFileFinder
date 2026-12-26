#include "core/scan/duplicate_scanner.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <exception>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iomanip>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <opencv2/core.hpp>
#include <opencv2/core/cuda.hpp>
#include <opencv2/core/ocl.hpp>

#include "core/crypto/blake3_hash.hpp"

namespace dupli {
namespace {

constexpr std::size_t kHashChunkSize = 64U * 1024U;

struct MountEntry final {
    std::string path;
    std::string type;
};

bool isNetworkFileSystemType(std::string type) {
    std::transform(type.begin(), type.end(), type.begin(), [](unsigned char character) {
        if (character >= 'A' && character <= 'Z') {
            return static_cast<char>(character - 'A' + 'a');
        }
        return static_cast<char>(character);
    });
    static const char* const kNetworkTypes[] = {
        "nfs", "nfs4", "cifs", "smb3", "smbfs", "afs", "ceph", "glusterfs",
        "sshfs", "fuse.sshfs", "davfs", "davfs2", "9p", "ncpfs", "coda",
        "rclone", "fuse.rclone", "webdav", "curlftpfs", "fuse.curlftpfs",
        "lustre", "gpfs", "lizardfs", "moosefs", "mfs",
    };
    for (const char* networkType : kNetworkTypes) {
        if (type == networkType) {
            return true;
        }
    }
    return false;
}

std::string unescapeMountPath(const std::string& text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t index = 0U; index < text.size(); ++index) {
        if (text[index] == '\\' && index + 3U < text.size() && text[index + 1U] >= '0' &&
            text[index + 1U] <= '7' && text[index + 2U] >= '0' && text[index + 2U] <= '7' &&
            text[index + 3U] >= '0' && text[index + 3U] <= '7') {
            const int value = (text[index + 1U] - '0') * 64 + (text[index + 2U] - '0') * 8 +
                              (text[index + 3U] - '0');
            result.push_back(static_cast<char>(value));
            index += 3U;
        } else {
            result.push_back(text[index]);
        }
    }
    return result;
}

// Reads the network mount points once per process. The list is small and it
// rarely changes while the program runs.
const std::vector<MountEntry>& networkMounts() {
    static const std::vector<MountEntry> mounts = [] {
        std::vector<MountEntry> found;
        std::ifstream input("/proc/mounts");
        std::string line;
        while (std::getline(input, line)) {
            std::istringstream stream(line);
            std::string device;
            std::string mountPoint;
            std::string type;
            if (!(stream >> device >> mountPoint >> type)) {
                continue;
            }
            if (isNetworkFileSystemType(type)) {
                found.push_back(MountEntry{unescapeMountPath(mountPoint), type});
            }
        }
        return found;
    }();
    return mounts;
}

bool pathIsNetwork(const std::filesystem::path& path, const std::vector<MountEntry>& mounts) {
    if (mounts.empty()) {
        return false;
    }
    const std::string normalized = path.lexically_normal().string();
    for (const MountEntry& mount : mounts) {
        if (mount.path.empty()) {
            continue;
        }
        if (normalized == mount.path) {
            return true;
        }
        if (normalized.size() > mount.path.size() &&
            normalized.compare(0U, mount.path.size(), mount.path) == 0 &&
            (mount.path.back() == '/' || normalized[mount.path.size()] == '/')) {
            return true;
        }
    }
    return false;
}

bool isHiddenName(const std::string& name) {
    return !name.empty() && name.front() == '.';
}

bool isReadOnlyStatus(const std::filesystem::file_status& status) {
    const auto writeBits = std::filesystem::perms::owner_write |
                           std::filesystem::perms::group_write |
                           std::filesystem::perms::others_write;
    return (status.permissions() & writeBits) == std::filesystem::perms::none;
}

std::string lowerCopy(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char character) {
        if (character >= 'A' && character <= 'Z') {
            return static_cast<char>(character - 'A' + 'a');
        }
        return static_cast<char>(character);
    });
    return result;
}

bool endsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool containsName(const std::vector<std::string>& names, std::string_view wanted) {
    return std::find(names.begin(), names.end(), wanted) != names.end();
}

bool containsExtension(const std::vector<std::string>& names, std::string_view extension) {
    for (const std::string& name : names) {
        if (endsWith(lowerCopy(name), extension)) {
            return true;
        }
    }
    return false;
}

std::string hashKey(const HashBytes& hash) {
    return std::string(reinterpret_cast<const char*>(hash.data()), hash.size());
}

std::string normalizeRoot(const std::filesystem::path& path) {
    return path.lexically_normal().string();
}

std::vector<std::filesystem::path> normalizeRoots(
    const std::vector<std::filesystem::path>& roots) {
    std::vector<std::filesystem::path> result;
    std::vector<std::string> seen;
    result.reserve(roots.size());
    for (const std::filesystem::path& root : roots) {
        const std::string key = normalizeRoot(root);
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) {
            continue;
        }
        seen.push_back(key);
        result.push_back(root);
    }
    return result;
}

struct Node final {
    std::filesystem::path path;
    bool directory{false};
    HashBytes hash{};
    std::uint64_t size{0};
    bool duplicate{false};
    bool hashed{false};
    // completed is true after a file or folder task was handled. hashed is
    // true only when a valid BLAKE3 hash is stored.
    bool completed{false};
    std::size_t rootId{0};
    std::size_t parentIndex{0};
    bool hasParent{false};
    std::vector<std::size_t> children;
    FolderProperties properties;
};

enum class FileHashStatus {
    Ok,
    OpenFailed,
    ReadFailed,
    Stopped,
    Interrupted,
};

FileHashStatus hashFile(const std::filesystem::path& file, HashBytes& out, std::uint64_t& sizeOut,
                        ScanControl& control, std::uint64_t seenGeneration) {
    std::error_code sizeError;
    const std::uint64_t expectedSize = std::filesystem::file_size(file, sizeError);
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return FileHashStatus::OpenFailed;
    }
    Blake3Hasher hasher;
    std::array<char, kHashChunkSize> buffer{};
    std::uint64_t total = 0U;
    while (input) {
        if (control.checkpoint()) {
            return FileHashStatus::Stopped;
        }
        if (control.rootGeneration() != seenGeneration) {
            return FileHashStatus::Interrupted;
        }
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hasher.update(buffer.data(), static_cast<std::size_t>(count));
            total += static_cast<std::uint64_t>(count);
        }
    }
    if (input.bad()) {
        return FileHashStatus::ReadFailed;
    }
    if (!sizeError && total != expectedSize) {
        // The file changed size while it was read.
        return FileHashStatus::ReadFailed;
    }
    out = hasher.finalize();
    sizeOut = total;
    return FileHashStatus::Ok;
}

void updateHashWith(std::uint64_t value, std::array<std::uint8_t, 8>& bytes) {
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        bytes[index] = static_cast<std::uint8_t>((value >> (index * 8U)) & 0xFFU);
    }
}

// Shared state for the worker threads. Every field that a worker can change
// is protected by mutex.
struct ScanSharedState final {
    std::mutex mutex;
    std::mutex emitMutex;
    ScanProgress progress;
    std::unordered_map<std::string, std::size_t> fileHashes;
    std::unordered_map<std::string, std::size_t> folderHashes;
};

using Clock = std::chrono::steady_clock;

// Copies the shared progress, fills in time data, then sends it to the
// callback. The callback is never called while the state mutex is held.
void publish(ScanSharedState& state, ScanPhase phase, ScanControl& control,
             const DuplicateScanner::ProgressCallback& onProgress, Clock::time_point start) {
    ScanProgress snapshot;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.progress.phase = phase;
        snapshot = state.progress;
    }
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    snapshot.phase = phase;
    snapshot.elapsedSeconds = elapsed;
    snapshot.paused = control.paused();
    if (phase == ScanPhase::Hashing && snapshot.itemsDone > 0U &&
        snapshot.itemsDone < snapshot.itemsTotal) {
        const double perItem = elapsed / static_cast<double>(snapshot.itemsDone);
        snapshot.estimatedSecondsRemaining =
            perItem * static_cast<double>(snapshot.itemsTotal - snapshot.itemsDone);
    } else {
        snapshot.estimatedSecondsRemaining = -1.0;
    }
    if (onProgress) {
        std::lock_guard<std::mutex> lock(state.emitMutex);
        onProgress(snapshot);
    }
}

// Starts workerCount threads and always joins all of them, even when a worker
// throws. A worker failure stops the scan so paused workers wake up.
void runWorkers(unsigned int workerCount, const std::function<void(unsigned int)>& work,
                std::atomic<bool>& abort, ScanControl& control) {
    std::vector<std::thread> threads;
    threads.reserve(workerCount);
    std::mutex failureMutex;
    std::exception_ptr failure;

    const auto fail = [&]() {
        abort.store(true);
        control.requestStop();
        std::lock_guard<std::mutex> lock(failureMutex);
        if (!failure) {
            failure = std::current_exception();
        }
    };

    try {
        for (unsigned int index = 0; index < workerCount; ++index) {
            threads.emplace_back([&work, &abort, &fail, index]() {
                try {
                    work(index);
                } catch (...) {
                    fail();
                }
            });
        }
    } catch (...) {
        fail();
    }

    for (std::thread& thread : threads) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
}

} // namespace

HardwareResources detectHardwareResources(unsigned int maxWorkers) {
    HardwareResources resources;
    const unsigned int hardwareThreads = std::thread::hardware_concurrency();
    resources.cpuCount = hardwareThreads > 0U ? hardwareThreads : 1U;

    try {
        const int cudaDevices = cv::cuda::getCudaEnabledDeviceCount();
        if (cudaDevices > 0) {
            resources.gpuCount += static_cast<unsigned int>(cudaDevices);
        }
    } catch (...) {
        // OpenCV without CUDA or with no driver: no CUDA GPU is usable.
    }

    try {
        if (cv::ocl::haveOpenCL()) {
            auto& context = cv::ocl::Context::getDefault();
            unsigned int openClGpus = 0U;
            for (std::size_t index = 0; index < context.ndevices(); ++index) {
                auto& device = context.device(index);
                if ((device.type() & cv::ocl::Device::TYPE_GPU) != 0) {
                    ++openClGpus;
                }
            }
            if (openClGpus > resources.gpuCount) {
                resources.gpuCount = openClGpus;
            }
        }
    } catch (...) {
        // OpenCL is not usable. Continue with CPU workers only.
    }

    // BLAKE3 hashing runs on CPU worker threads. GPU devices are detected and
    // reported, but they do not run hash code in this build.
    unsigned int workers = resources.cpuCount;
    if (maxWorkers > 0U && maxWorkers < workers) {
        workers = maxWorkers;
    }
    resources.workerCount = workers > 0U ? workers : 1U;
    return resources;
}

void ScanControl::requestPause() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_paused = true;
}

void ScanControl::requestResume() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_paused = false;
    }
    m_condition.notify_all();
}

void ScanControl::requestStop() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_paused = false;
        m_stop = true;
    }
    m_condition.notify_all();
}

bool ScanControl::paused() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_paused;
}

bool ScanControl::stopRequested() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stop;
}

void ScanControl::initializeRoots(const std::vector<std::filesystem::path>& roots) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_rootsInitialized) {
        return;
    }
    m_roots = normalizeRoots(roots);
    m_rootsInitialized = true;
    m_rootGeneration.fetch_add(1U);
}

void ScanControl::updateRoots(const std::vector<std::filesystem::path>& roots) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::filesystem::path> normalized = normalizeRoots(roots);
    if (m_rootsInitialized && normalized == m_roots) {
        return;
    }
    m_roots = std::move(normalized);
    m_rootsInitialized = true;
    m_rootGeneration.fetch_add(1U);
}

RootSnapshot ScanControl::rootSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return RootSnapshot{m_roots, m_rootGeneration.load()};
}

std::uint64_t ScanControl::rootGeneration() const {
    return m_rootGeneration.load();
}

bool ScanControl::waitWhilePaused() {
    std::unique_lock<std::mutex> lock(m_mutex);
    m_condition.wait(lock, [this] { return !m_paused || m_stop; });
    return m_stop;
}

bool ScanControl::checkpoint() {
    std::unique_lock<std::mutex> lock(m_mutex);
    if (m_stop) {
        return true;
    }
    if (m_paused) {
        m_condition.wait(lock, [this] { return !m_paused || m_stop; });
    }
    return m_stop;
}

FolderProperties detectFolderProperties(const std::filesystem::path& folder,
                                        const std::vector<std::string>& childNames) {
    FolderProperties properties;
    const std::string folderName = lowerCopy(folder.filename().string());

    const auto add = [&properties](const char* tag, bool atomic) {
        if (std::find(properties.tags.begin(), properties.tags.end(), tag) !=
            properties.tags.end()) {
            return;
        }
        properties.tags.emplace_back(tag);
        if (atomic) {
            properties.atomic = true;
        }
    };

    const auto hasChildExtension = [&childNames](std::string_view extension) {
        return containsExtension(childNames, extension);
    };
    const auto isFolderNamed = [&folderName](std::string_view wanted) {
        return folderName == wanted;
    };
    const auto endsWithAny = [](const std::string& name,
                                std::initializer_list<std::string_view> suffixes) {
        for (const std::string_view suffix : suffixes) {
            if (endsWith(name, suffix)) {
                return true;
            }
        }
        return false;
    };

    // Version-control folders are always one unit. Never split them.
    if (containsName(childNames, ".git")) {
        add("git", true);
    }
    if (containsName(childNames, ".hg") || containsName(childNames, ".svn") ||
        containsName(childNames, ".bzr") || containsName(childNames, "_darcs")) {
        add("vcs", true);
    }

    // macOS application bundles and similar package folders.
    if (endsWithAny(folderName, {".app", ".bundle", ".framework", ".plugin", ".kext",
                                 ".xcarchive", ".component", ".prefpane", ".qlgenerator"}) ||
        (containsName(childNames, "Info.plist") && containsName(childNames, "Contents"))) {
        add("app-bundle", true);
    }

    // Software projects with a known build or package marker.
    const bool hasProjectMarker =
        containsName(childNames, "CMakeLists.txt") ||
        containsName(childNames, "package.json") ||
        containsName(childNames, "Cargo.toml") ||
        containsName(childNames, "pyproject.toml") ||
        containsName(childNames, "pom.xml") ||
        containsName(childNames, "build.gradle") ||
        containsName(childNames, "build.gradle.kts") ||
        containsName(childNames, "settings.gradle") ||
        containsName(childNames, "go.mod") ||
        containsName(childNames, "Makefile") ||
        containsName(childNames, "meson.build") ||
        containsName(childNames, "Package.swift") ||
        containsName(childNames, "Gemfile") ||
        containsName(childNames, "composer.json") ||
        containsName(childNames, "mix.exs") ||
        containsName(childNames, "pubspec.yaml") ||
        containsName(childNames, "build.sbt") ||
        containsName(childNames, "stack.yaml") ||
        containsName(childNames, "deno.json") ||
        containsName(childNames, "bun.lockb") ||
        containsName(childNames, "setup.py") ||
        containsName(childNames, "setup.cfg") ||
        containsExtension(childNames, ".sln") ||
        containsExtension(childNames, ".csproj") ||
        containsExtension(childNames, ".fsproj") ||
        containsExtension(childNames, ".vcxproj") ||
        endsWithAny(folderName, {".xcodeproj", ".xcworkspace", ".gemspec", ".cabal"});
    if (hasProjectMarker) {
        add("project", true);
    }

    // Game projects.
    const bool hasGameMarker =
        hasChildExtension(".uproject") || hasChildExtension(".uplugin") ||
        containsName(childNames, "project.godot") || hasChildExtension(".unity") ||
        containsName(childNames, "game.project") ||
        (containsName(childNames, "Assets") &&
         containsName(childNames, "ProjectSettings")) ||
        (containsName(childNames, "main.lua") && containsName(childNames, "conf.lua")) ||
        hasChildExtension(".yyp") || hasChildExtension(".gmx") ||
        endsWithAny(folderName, {".rpgproject"});
    if (hasGameMarker) {
        add("game-project", true);
    }

    // Creative projects with editable source files.
    const bool hasCreativeMarker =
        hasChildExtension(".blend") || hasChildExtension(".blend1") ||
        hasChildExtension(".aep") || hasChildExtension(".aet") ||
        hasChildExtension(".kra") || hasChildExtension(".psd") ||
        hasChildExtension(".psb") || hasChildExtension(".xcf") ||
        hasChildExtension(".aseprite") || hasChildExtension(".ase") ||
        hasChildExtension(".clip") || hasChildExtension(".sai") ||
        hasChildExtension(".sai2") || hasChildExtension(".afdesign") ||
        hasChildExtension(".afphoto") || hasChildExtension(".sketch") ||
        hasChildExtension(".fig") || hasChildExtension(".c4d") ||
        hasChildExtension(".indd") || hasChildExtension(".ai");
    if (hasCreativeMarker) {
        add("creative-project", true);
    }

    // Media projects with timeline or session metadata.
    const bool hasMediaMarker =
        hasChildExtension(".kdenlive") || hasChildExtension(".osp") ||
        hasChildExtension(".rpp") || hasChildExtension(".prproj") ||
        hasChildExtension(".veg") || hasChildExtension(".fcpxml") ||
        hasChildExtension(".drp") || hasChildExtension(".aup3") ||
        hasChildExtension(".als") || hasChildExtension(".flp") ||
        hasChildExtension(".ptx") || hasChildExtension(".sesx") ||
        hasChildExtension(".cpr") || hasChildExtension(".band") ||
        hasChildExtension(".omf") || hasChildExtension(".edl");
    if (hasMediaMarker) {
        add("media-project", true);
    }

    // Build trees: generated trees that must not be mixed with source files.
    const bool hasBuildMarker =
        containsName(childNames, "CMakeCache.txt") ||
        containsName(childNames, "build.ninja") ||
        containsName(childNames, "compile_commands.json") ||
        containsName(childNames, "CMakeFiles") ||
        hasChildExtension(".ninja") ||
        containsName(childNames, ".ninja_deps") ||
        containsName(childNames, ".ninja_log") ||
        containsName(childNames, ".gradle") ||
        containsName(childNames, "gradlew") ||
        isFolderNamed("cmakefiles") ||
        endsWithAny(folderName, {".egg-info"});
    if (hasBuildMarker) {
        add("build-tree", true);
    }

    // Installed package trees.
    const bool hasPackageMarker =
        containsName(childNames, "node_modules") ||
        containsName(childNames, "site-packages") ||
        containsName(childNames, "bower_components") ||
        containsName(childNames, "Pods") ||
        containsName(childNames, "Carthage") ||
        containsName(childNames, ".pnpm-store") ||
        isFolderNamed("node_modules") || isFolderNamed("site-packages") ||
        isFolderNamed(".venv") || isFolderNamed("venv") ||
        isFolderNamed("bower_components") || isFolderNamed("pods") ||
        isFolderNamed("carthage") ||
        (isFolderNamed("vendor") && containsName(childNames, "autoload.php"));
    if (hasPackageMarker) {
        add("package-tree", true);
    }

    // HTML files and their local resource files or asset folders. A folder
    // with HTML is noted; it is atomic when it has local resources because
    // moving one file away can break the page.
    const bool hasHtml = hasChildExtension(".html") || hasChildExtension(".htm");
    if (hasHtml) {
        add("html", false);
        bool hasResources = false;
        for (const std::string& name : childNames) {
            const std::string lower = lowerCopy(name);
            if (lower == "assets" || lower == "css" || lower == "js" ||
                lower == "images" || lower == "img" || lower == "scripts" ||
                lower == "styles" || lower == "static" || lower == "fonts" ||
                lower == "media" || lower == "public" || lower == "dist" ||
                endsWith(lower, "_files") || endsWith(lower, ".files") ||
                endsWith(lower, ".resources")) {
                hasResources = true;
                break;
            }
            if (endsWithAny(lower, {".css", ".js", ".mjs", ".png", ".jpg", ".jpeg",
                                    ".gif", ".svg", ".webp", ".bmp", ".ico", ".woff",
                                    ".woff2", ".ttf", ".otf", ".mp4", ".webm", ".ogg",
                                    ".mp3"})) {
                hasResources = true;
                break;
            }
        }
        if (!hasResources) {
            // Look into the HTML files for a local src, href or url reference
            // that exists next to the page or in a relative folder.
            for (const std::string& name : childNames) {
                const std::string lower = lowerCopy(name);
                if (!endsWith(lower, ".html") && !endsWith(lower, ".htm")) {
                    continue;
                }
                std::ifstream input(folder / name, std::ios::binary);
                if (!input) {
                    continue;
                }
                std::string content(256U * 1024U, '\0');
                input.read(content.data(), static_cast<std::streamsize>(content.size()));
                content.resize(static_cast<std::size_t>(input.gcount()));
                const auto isLocalReference = [&folder](std::string reference) {
                    while (!reference.empty() &&
                           (reference.back() == ')' || reference.back() == ',' ||
                            reference.back() == ';')) {
                        reference.pop_back();
                    }
                    const std::string lowerReference = lowerCopy(reference);
                    if (reference.empty() || reference.front() == '#' ||
                        reference.front() == '/' || reference.front() == '\\' ||
                        lowerReference.rfind("http:", 0U) == 0U ||
                        lowerReference.rfind("https:", 0U) == 0U ||
                        lowerReference.rfind("//", 0U) == 0U ||
                        lowerReference.rfind("data:", 0U) == 0U ||
                        lowerReference.rfind("mailto:", 0U) == 0U ||
                        lowerReference.rfind("tel:", 0U) == 0U ||
                        lowerReference.rfind("javascript:", 0U) == 0U) {
                        return false;
                    }
                    const std::size_t cut = reference.find_first_of("?#");
                    if (cut != std::string::npos) {
                        reference.resize(cut);
                    }
                    if (reference.empty()) {
                        return false;
                    }
                    std::error_code existsError;
                    return std::filesystem::exists(folder / reference, existsError) &&
                           !existsError;
                };
                for (const char* attribute : {"src=", "href="}) {
                    std::size_t position = 0U;
                    while ((position = content.find(attribute, position)) != std::string::npos) {
                        position += std::string_view(attribute).size();
                        while (position < content.size() &&
                               (content[position] == ' ' || content[position] == '\t')) {
                            ++position;
                        }
                        if (position >= content.size()) {
                            break;
                        }
                        char quote = '\0';
                        if (content[position] == '"' || content[position] == '\'') {
                            quote = content[position++];
                        }
                        const std::size_t start = position;
                        while (position < content.size()) {
                            const char character = content[position];
                            if (quote != '\0' ? character == quote
                                              : (character == '>' || character == ' ' ||
                                                 character == '\t' || character == '\r' ||
                                                 character == '\n')) {
                                break;
                            }
                            ++position;
                        }
                        if (isLocalReference(content.substr(start, position - start))) {
                            hasResources = true;
                            break;
                        }
                    }
                    if (hasResources) {
                        break;
                    }
                }
                if (hasResources) {
                    break;
                }
            }
        }
        if (hasResources) {
            add("html-resources", true);
        }
    }

    return properties;
}

std::vector<AtomicFolderUnit> collectAtomicFolderUnits(
    const std::vector<ScanRecord>& records) {
    const auto normalized = [](const std::filesystem::path& path) {
        return path.lexically_normal();
    };
    const auto isUnder = [&normalized](const std::filesystem::path& item,
                                       const std::filesystem::path& parent) {
        const std::filesystem::path cleanItem = normalized(item);
        const std::filesystem::path cleanParent = normalized(parent);
        auto itemIt = cleanItem.begin();
        const auto itemEnd = cleanItem.end();
        for (auto parentIt = cleanParent.begin(); parentIt != cleanParent.end();
             ++parentIt, ++itemIt) {
            if (itemIt == itemEnd || *itemIt != *parentIt) {
                return false;
            }
        }
        return true;
    };

    std::vector<const ScanRecord*> atomicRecords;
    for (const ScanRecord& record : records) {
        if (record.isDirectory && record.properties.atomic) {
            atomicRecords.push_back(&record);
        }
    }
    const auto pathDepth = [](const std::filesystem::path& path) {
        const std::filesystem::path clean = path.lexically_normal();
        return std::distance(clean.begin(), clean.end());
    };
    std::sort(atomicRecords.begin(), atomicRecords.end(),
              [&pathDepth](const ScanRecord* left, const ScanRecord* right) {
                  const auto leftDepth = pathDepth(left->path);
                  const auto rightDepth = pathDepth(right->path);
                  if (leftDepth != rightDepth) {
                      return leftDepth < rightDepth;
                  }
                  return left->path.string() < right->path.string();
              });

    std::vector<AtomicFolderUnit> units;
    for (const ScanRecord* record : atomicRecords) {
        bool covered = false;
        for (const AtomicFolderUnit& unit : units) {
            if (isUnder(record->path, unit.path)) {
                covered = true;
                break;
            }
        }
        if (covered) {
            continue;
        }
        AtomicFolderUnit unit;
        unit.path = normalized(record->path);
        unit.properties = record->properties;
        units.push_back(std::move(unit));
    }
    std::sort(units.begin(), units.end(),
              [](const AtomicFolderUnit& left, const AtomicFolderUnit& right) {
                  return left.path.string() < right.path.string();
              });
    return units;
}

std::vector<AtomicFolderUnit> detectAtomicFolderUnits(
    const std::vector<std::filesystem::path>& roots) {
    std::vector<AtomicFolderUnit> units;
    std::vector<std::string> seenFolders;
    std::vector<std::string> seenUnits;

    const std::function<void(const std::filesystem::path&)> visit =
        [&](const std::filesystem::path& folder) {
            const std::filesystem::path clean = folder.lexically_normal();
            const std::string key = clean.string();
            if (std::find(seenFolders.begin(), seenFolders.end(), key) != seenFolders.end()) {
                return;
            }
            seenFolders.push_back(key);
            std::error_code error;
            std::filesystem::directory_iterator iterator(clean, error);
            if (error) {
                return;
            }
            std::vector<std::string> childNames;
            std::vector<std::filesystem::path> childFolders;
            const std::filesystem::directory_iterator end;
            for (; iterator != end; iterator.increment(error)) {
                if (error) {
                    break;
                }
                const std::string name = iterator->path().filename().string();
                childNames.push_back(name);
                std::error_code statusError;
                const std::filesystem::file_status status =
                    iterator->symlink_status(statusError);
                if (!statusError && std::filesystem::is_directory(status) &&
                    !std::filesystem::is_symlink(status)) {
                    childFolders.push_back(iterator->path());
                }
            }
            FolderProperties properties = detectFolderProperties(clean, childNames);
            if (properties.atomic) {
                if (std::find(seenUnits.begin(), seenUnits.end(), key) == seenUnits.end()) {
                    seenUnits.push_back(key);
                    AtomicFolderUnit unit;
                    unit.path = clean;
                    unit.properties = std::move(properties);
                    units.push_back(std::move(unit));
                }
                return;
            }
            std::sort(childFolders.begin(), childFolders.end());
            for (const std::filesystem::path& child : childFolders) {
                visit(child);
            }
        };

    for (const std::filesystem::path& root : roots) {
        std::error_code error;
        if (std::filesystem::is_directory(root, error) && !error) {
            visit(root);
        }
    }
    std::sort(units.begin(), units.end(),
              [](const AtomicFolderUnit& left, const AtomicFolderUnit& right) {
                  return left.path.string() < right.path.string();
              });
    return units;
}

const char* scanIssueKindName(ScanIssueKind kind) {
    switch (kind) {
    case ScanIssueKind::ReadOnly:
        return "read-only";
    case ScanIssueKind::Unreadable:
        return "unreadable";
    case ScanIssueKind::Corrupt:
        return "corrupt";
    }
    return "issue";
}

bool isNetworkPath(const std::filesystem::path& path) {
    return pathIsNetwork(path, networkMounts());
}

DuplicateScanner::DuplicateScanner(unsigned int maxWorkers) : m_maxWorkers(maxWorkers) {}

ScanResult DuplicateScanner::scan(const std::vector<std::filesystem::path>& folders,
                                  ScanControl& control,
                                  const ProgressCallback& onProgress,
                                  const ScanOptions& options) const {
    const auto start = Clock::now();
    ScanSharedState state;
    control.initializeRoots(folders);

    // Issues from all threads are collected here in a stable order.
    std::mutex issueMutex;
    std::vector<ScanIssue> issues;
    const auto addIssue = [&](const std::filesystem::path& path, bool isDirectory,
                              ScanIssueKind kind, const std::string& detail) {
        std::lock_guard<std::mutex> lock(issueMutex);
        for (const ScanIssue& existing : issues) {
            if (existing.path == path && existing.kind == kind) {
                return;
            }
        }
        issues.push_back(ScanIssue{path, isDirectory, kind, detail});
    };
    const std::vector<MountEntry>& mounts = networkMounts();
    const auto shouldSkipNetwork = [&](const std::filesystem::path& path) {
        return options.skipSymlinksAndNetworkPaths && pathIsNetwork(path, mounts);
    };

    const auto emit = [&](ScanPhase phase) { publish(state, phase, control, onProgress, start); };

    std::vector<Node> nodes;

    struct RootState final {
        std::size_t id{0};
        std::string key;
        std::filesystem::path path;
        bool discovered{false};
    };
    std::vector<RootState> roots;
    std::size_t nextRootId = 0;
    std::unordered_set<std::string> visitedDirectories;
    HardwareResources hardware;
    bool hardwareKnown = false;
    bool stopped = false;

    const auto rebuildChildren = [&nodes]() {
        for (Node& node : nodes) {
            node.children.clear();
        }
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            Node& node = nodes[index];
            if (node.hasParent && node.parentIndex < nodes.size()) {
                nodes[node.parentIndex].children.push_back(index);
            }
        }
        for (Node& node : nodes) {
            if (!node.directory) {
                continue;
            }
            std::sort(node.children.begin(), node.children.end(),
                      [&nodes](std::size_t left, std::size_t right) {
                          return nodes[left].path.filename().string() <
                                 nodes[right].path.filename().string();
                      });
        }
    };

    const auto resizeRootCounts = [&]() {
        std::vector<RootCount> newCounts;
        newCounts.reserve(roots.size());
        for (const RootState& root : roots) {
            std::uint64_t filesFound = 0U;
            std::uint64_t foldersFound = 0U;
            for (const Node& node : nodes) {
                if (node.rootId != root.id) {
                    continue;
                }
                if (node.directory) {
                    ++foldersFound;
                } else {
                    ++filesFound;
                }
            }
            newCounts.push_back(RootCount{root.path, filesFound, foldersFound});
        }
        std::uint64_t totalFiles = 0U;
        std::uint64_t totalFolders = 0U;
        for (const RootCount& count : newCounts) {
            totalFiles += count.files;
            totalFolders += count.folders;
        }
        std::lock_guard<std::mutex> lock(state.mutex);
        state.progress.rootCounts = std::move(newCounts);
        state.progress.rootCount = state.progress.rootCounts.size();
        state.progress.totalFilesFound = totalFiles;
        state.progress.totalFoldersFound = totalFolders;
    };

    const auto addFound = [&](std::size_t rootId, bool isDirectory) {
        std::lock_guard<std::mutex> lock(state.mutex);
        for (std::size_t index = 0;
             index < roots.size() && index < state.progress.rootCounts.size(); ++index) {
            if (roots[index].id == rootId) {
                if (isDirectory) {
                    state.progress.rootCounts[index].folders += 1U;
                } else {
                    state.progress.rootCounts[index].files += 1U;
                }
                break;
            }
        }
        if (isDirectory) {
            state.progress.totalFoldersFound += 1U;
        } else {
            state.progress.totalFilesFound += 1U;
        }
    };

    // Rebuilds the duplicate maps and counts from the active nodes. Runs after
    // a folder-list change, so removed folders no longer affect the results.
    const auto recomputeStats = [&]() {
        std::unordered_map<std::string, std::size_t> fileHashes;
        std::unordered_map<std::string, std::size_t> folderHashes;
        std::uint64_t duplicateFiles = 0U;
        std::uint64_t duplicateFolders = 0U;
        std::uint64_t completedCount = 0U;
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            Node& node = nodes[index];
            if (node.completed) {
                ++completedCount;
            }
            if (!node.hashed) {
                node.duplicate = false;
                continue;
            }
            auto& seen = node.directory ? folderHashes : fileHashes;
            if (seen.emplace(hashKey(node.hash), index).second) {
                node.duplicate = false;
            } else {
                node.duplicate = true;
                if (node.directory) {
                    ++duplicateFolders;
                } else {
                    ++duplicateFiles;
                }
            }
        }
        std::lock_guard<std::mutex> lock(state.mutex);
        state.fileHashes = std::move(fileHashes);
        state.folderHashes = std::move(folderHashes);
        state.progress.duplicateFiles = duplicateFiles;
        state.progress.duplicateFolders = duplicateFolders;
        state.progress.itemsDone = completedCount;
        state.progress.itemsTotal = nodes.size();
    };

    // Applies the control folder list to the scan. Removed folders lose their
    // nodes immediately; new folders are discovered by the main loop.
    const auto syncRoots = [&](const RootSnapshot& snapshot) -> bool {
        std::vector<std::string> wantedKeys;
        wantedKeys.reserve(snapshot.roots.size());
        for (const std::filesystem::path& root : snapshot.roots) {
            wantedKeys.push_back(normalizeRoot(root));
        }

        std::vector<RootState> keptRoots;
        keptRoots.reserve(wantedKeys.size());
        for (std::size_t index = 0; index < wantedKeys.size(); ++index) {
            const std::string& key = wantedKeys[index];
            const RootState* existing = nullptr;
            for (const RootState& root : roots) {
                if (root.key == key) {
                    existing = &root;
                    break;
                }
            }
            if (existing != nullptr) {
                keptRoots.push_back(*existing);
            } else {
                keptRoots.push_back(RootState{nextRootId++, key, snapshot.roots[index], false});
            }
        }

        bool changed = keptRoots.size() != roots.size();
        if (!changed) {
            for (std::size_t index = 0; index < roots.size(); ++index) {
                if (roots[index].key != keptRoots[index].key ||
                    roots[index].id != keptRoots[index].id) {
                    changed = true;
                    break;
                }
            }
        }
        if (!changed) {
            return false;
        }

        roots = std::move(keptRoots);
        std::unordered_set<std::size_t> activeIds;
        for (const RootState& root : roots) {
            activeIds.insert(root.id);
        }
        std::vector<Node> keptNodes;
        keptNodes.reserve(nodes.size());
        std::vector<std::size_t> remap(nodes.size(), 0U);
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            if (activeIds.find(nodes[index].rootId) != activeIds.end()) {
                remap[index] = keptNodes.size();
                keptNodes.push_back(std::move(nodes[index]));
            }
        }
        nodes = std::move(keptNodes);
        for (Node& node : nodes) {
            if (node.hasParent) {
                node.parentIndex = remap[node.parentIndex];
            }
        }
        visitedDirectories.clear();
        std::error_code error;
        for (const Node& node : nodes) {
            if (node.directory) {
                const std::string key =
                    std::filesystem::weakly_canonical(node.path, error).string();
                if (!error) {
                    visitedDirectories.insert(key);
                }
            }
        }
        for (RootState& root : roots) {
            bool hasNode = false;
            for (const Node& node : nodes) {
                if (node.rootId == root.id) {
                    hasNode = true;
                    break;
                }
            }
            if (!hasNode) {
                // A root that was skipped as a nested duplicate has no nodes.
                // Discover it again now that the folder list changed.
                root.discovered = false;
            }
        }
        rebuildChildren();
        resizeRootCounts();
        recomputeStats();
        return true;
    };

    enum class DiscoverStatus {
        Done,
        Interrupted,
        Stopped,
    };

    const auto discoverRoot = [&](RootState& root, std::uint64_t generation) -> DiscoverStatus {
        std::error_code error;
        if (options.skipSymlinksAndNetworkPaths) {
            std::error_code linkError;
            const auto rootLinkStatus = std::filesystem::symlink_status(root.path, linkError);
            if (!linkError && std::filesystem::is_symlink(rootLinkStatus)) {
                addIssue(root.path, true, ScanIssueKind::Unreadable,
                         "Symbolic link was not followed because of the settings");
                root.discovered = true;
                return DiscoverStatus::Done;
            }
        }
        if (shouldSkipNetwork(root.path)) {
            root.discovered = true;
            return DiscoverStatus::Done;
        }
        if (!std::filesystem::is_directory(root.path, error)) {
            addIssue(root.path, true, ScanIssueKind::Unreadable,
                     "Folder could not be read: " +
                         (error ? error.message() : std::string("not found or not a folder")));
            root.discovered = true;
            return DiscoverStatus::Done;
        }
        {
            std::error_code statusError;
            const auto rootStatus = std::filesystem::status(root.path, statusError);
            if (!statusError && isReadOnlyStatus(rootStatus)) {
                addIssue(root.path, true, ScanIssueKind::ReadOnly, "Folder is read-only");
            }
        }
        const std::string rootKey = std::filesystem::weakly_canonical(root.path, error).string();
        if (error || !visitedDirectories.insert(rootKey).second) {
            if (error) {
                addIssue(root.path, true, ScanIssueKind::Unreadable,
                         "Folder path could not be resolved: " + error.message());
            }
            root.discovered = true;
            return DiscoverStatus::Done;
        }

        const std::size_t baseCount = nodes.size();
        const auto discardPartial = [&]() {
            nodes.resize(baseCount);
            visitedDirectories.clear();
            std::error_code cleanupError;
            for (const Node& node : nodes) {
                if (node.directory) {
                    const std::string key =
                        std::filesystem::weakly_canonical(node.path, cleanupError).string();
                    if (!cleanupError) {
                        visitedDirectories.insert(key);
                    }
                }
            }
            resizeRootCounts();
        };

        Node rootNode;
        rootNode.path = root.path;
        rootNode.directory = true;
        rootNode.rootId = root.id;
        nodes.push_back(std::move(rootNode));
        std::vector<std::size_t> pending{nodes.size() - 1U};
        addFound(root.id, true);

        while (!pending.empty()) {
            if (control.checkpoint()) {
                discardPartial();
                return DiscoverStatus::Stopped;
            }
            if (control.rootGeneration() != generation) {
                discardPartial();
                return DiscoverStatus::Interrupted;
            }
            const std::size_t nodeIndex = pending.back();
            pending.pop_back();
            const std::filesystem::path directory = nodes[nodeIndex].path;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.progress.currentRoot = root.path;
                state.progress.currentPath = directory;
            }

            std::vector<std::filesystem::directory_entry> entries;
            std::filesystem::directory_iterator iterator(directory, error);
            if (error) {
                addIssue(directory, true, ScanIssueKind::Unreadable,
                         "Folder could not be read: " + error.message());
            } else {
                const std::filesystem::directory_iterator end;
                while (iterator != end) {
                    entries.push_back(*iterator);
                    iterator.increment(error);
                    if (error) {
                        addIssue(directory, true, ScanIssueKind::Unreadable,
                                 "Could not read all items in folder: " + error.message());
                        break;
                    }
                }
            }
            std::sort(entries.begin(), entries.end(),
                      [](const std::filesystem::directory_entry& left,
                         const std::filesystem::directory_entry& right) {
                          return left.path().filename().string() <
                                 right.path().filename().string();
                      });

            std::vector<std::string> childNames;
            childNames.reserve(entries.size());
            for (const auto& entry : entries) {
                if (control.rootGeneration() != generation) {
                    discardPartial();
                    return DiscoverStatus::Interrupted;
                }
                const std::string name = entry.path().filename().string();
                if (!options.includeHiddenFiles && isHiddenName(name)) {
                    continue;
                }
                std::error_code entryError;
                auto status = entry.symlink_status(entryError);
                if (entryError) {
                    addIssue(entry.path(), false, ScanIssueKind::Unreadable,
                             "Item could not be read: " + entryError.message());
                    continue;
                }
                const bool isLink = std::filesystem::is_symlink(status);
                if (isLink) {
                    if (options.skipSymlinksAndNetworkPaths) {
                        continue;
                    }
                    // Follow the link only when the setting allows it.
                    status = entry.status(entryError);
                    if (entryError) {
                        addIssue(entry.path(), false, ScanIssueKind::Unreadable,
                                 "Symbolic link could not be followed: " + entryError.message());
                        continue;
                    }
                }
                if (shouldSkipNetwork(entry.path())) {
                    continue;
                }
                const bool isDirectory = std::filesystem::is_directory(status);
                if (isDirectory || std::filesystem::is_regular_file(status)) {
                    if (isReadOnlyStatus(status)) {
                        addIssue(entry.path(), isDirectory, ScanIssueKind::ReadOnly,
                                 isDirectory ? "Folder is read-only" : "File is read-only");
                    }
                }
                if (isDirectory) {
                    const std::string key =
                        std::filesystem::weakly_canonical(entry.path(), entryError).string();
                    if (entryError) {
                        addIssue(entry.path(), true, ScanIssueKind::Unreadable,
                                 "Folder path could not be resolved: " + entryError.message());
                        continue;
                    }
                    if (!visitedDirectories.insert(key).second) {
                        continue;
                    }
                    Node child;
                    child.path = entry.path();
                    child.directory = true;
                    child.rootId = root.id;
                    child.parentIndex = nodeIndex;
                    child.hasParent = true;
                    childNames.push_back(name);
                    const std::size_t childIndex = nodes.size();
                    nodes.push_back(std::move(child));
                    nodes[nodeIndex].children.push_back(childIndex);
                    pending.push_back(childIndex);
                    addFound(root.id, true);
                } else if (std::filesystem::is_regular_file(status)) {
                    Node child;
                    child.path = entry.path();
                    child.directory = false;
                    child.rootId = root.id;
                    child.parentIndex = nodeIndex;
                    child.hasParent = true;
                    childNames.push_back(name);
                    const std::size_t childIndex = nodes.size();
                    nodes.push_back(std::move(child));
                    nodes[nodeIndex].children.push_back(childIndex);
                    addFound(root.id, false);
                }
            }

            nodes[nodeIndex].properties = detectFolderProperties(directory, childNames);
            emit(ScanPhase::Discovering);
        }

        // Children were added in sorted entry order; sort once more so folder
        // hashes are deterministic even after later root changes.
        for (Node& node : nodes) {
            if (node.rootId != root.id || !node.directory) {
                continue;
            }
            std::sort(node.children.begin(), node.children.end(),
                      [&nodes](std::size_t left, std::size_t right) {
                          return nodes[left].path.filename().string() <
                                 nodes[right].path.filename().string();
                      });
        }
        root.discovered = true;
        return DiscoverStatus::Done;
    };

    const auto ensureHardware = [&]() {
        if (hardwareKnown) {
            return;
        }
        hardware = detectHardwareResources(m_maxWorkers);
        hardwareKnown = true;
        std::lock_guard<std::mutex> lock(state.mutex);
        state.progress.cpuCount = hardware.cpuCount;
        state.progress.gpuCount = hardware.gpuCount;
    };

    const auto prepareProgressForHashing = [&]() {
        ensureHardware();
        const unsigned int activeWorkers = nodes.empty() ? 0U : hardware.workerCount;
        std::lock_guard<std::mutex> lock(state.mutex);
        state.progress.workerCount = activeWorkers;
        if (state.progress.threads.size() != activeWorkers) {
            std::vector<ThreadProgress> resized(activeWorkers);
            for (unsigned int index = 0; index < activeWorkers; ++index) {
                if (index < state.progress.threads.size()) {
                    resized[index] = state.progress.threads[index];
                } else {
                    resized[index] = ThreadProgress{index, 0U, {}};
                }
                resized[index].index = index;
            }
            state.progress.threads = std::move(resized);
        }
        std::uint64_t completedCount = 0U;
        for (const Node& node : nodes) {
            if (node.completed) {
                ++completedCount;
            }
        }
        state.progress.itemsDone = completedCount;
        state.progress.itemsTotal = nodes.size();
    };

    emit(ScanPhase::Discovering);

    while (!stopped) {
        const RootSnapshot snapshot = control.rootSnapshot();
        static_cast<void>(syncRoots(snapshot));
        if (control.stopRequested()) {
            stopped = true;
            break;
        }

        // Discover new or unfinished roots. A folder-list change during
        // discovery interrupts the current root and restarts the loop.
        bool interrupted = false;
        for (RootState& root : roots) {
            if (root.discovered) {
                continue;
            }
            const DiscoverStatus status = discoverRoot(root, snapshot.generation);
            if (status == DiscoverStatus::Stopped) {
                stopped = true;
                break;
            }
            if (status == DiscoverStatus::Interrupted) {
                interrupted = true;
                break;
            }
            resizeRootCounts();
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                std::uint64_t completedCount = 0U;
                for (const Node& node : nodes) {
                    if (node.completed) {
                        ++completedCount;
                    }
                }
                state.progress.itemsDone = completedCount;
                state.progress.itemsTotal = nodes.size();
            }
            emit(ScanPhase::Discovering);
        }
        if (stopped) {
            break;
        }
        if (interrupted) {
            continue;
        }
        if (control.rootGeneration() != snapshot.generation) {
            continue;
        }
        if (control.stopRequested()) {
            stopped = true;
            break;
        }
        if (nodes.empty()) {
            break;
        }

        // Phase 1: files that are not handled yet.
        std::vector<std::size_t> fileTasks;
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            if (!nodes[index].directory && !nodes[index].completed) {
                fileTasks.push_back(index);
            }
        }
        if (!fileTasks.empty()) {
            prepareProgressForHashing();
            emit(ScanPhase::Hashing);
            const std::uint64_t generation = snapshot.generation;
            const unsigned int activeWorkers = hardware.workerCount;
            const unsigned int workers =
                std::min<unsigned int>(activeWorkers, static_cast<unsigned int>(fileTasks.size()));
            std::atomic<std::size_t> nextTask{0};
            std::atomic<bool> abort{false};
            std::atomic<bool> stopSeen{false};
            runWorkers(
                workers,
                [&](unsigned int threadIndex) {
                    for (;;) {
                        if (abort.load()) {
                            return;
                        }
                        if (control.checkpoint()) {
                            stopSeen.store(true);
                            return;
                        }
                        if (control.rootGeneration() != generation) {
                            return;
                        }
                        const std::size_t task = nextTask.fetch_add(1U);
                        if (task >= fileTasks.size()) {
                            return;
                        }
                        const std::size_t nodeIndex = fileTasks[task];
                        Node& node = nodes[nodeIndex];
                        {
                            std::lock_guard<std::mutex> lock(state.mutex);
                            state.progress.threads[threadIndex].currentPath = node.path;
                        }

                        HashBytes hash{};
                        std::uint64_t size = 0U;
                        const FileHashStatus status =
                            hashFile(node.path, hash, size, control, generation);
                        if (status == FileHashStatus::Stopped) {
                            stopSeen.store(true);
                            return;
                        }
                        if (status == FileHashStatus::Interrupted ||
                            control.rootGeneration() != generation) {
                            // The folder list changed. Drop this result; the
                            // main loop applies the new folder list first.
                            return;
                        }
                        if (status == FileHashStatus::OpenFailed) {
                            addIssue(node.path, false, ScanIssueKind::Unreadable,
                                     "File could not be opened for reading");
                        } else if (status == FileHashStatus::ReadFailed) {
                            addIssue(node.path, false, ScanIssueKind::Corrupt,
                                     "Read error or size change; the file may be corrupt");
                        }
                        {
                            std::lock_guard<std::mutex> lock(state.mutex);
                            if (status == FileHashStatus::Ok) {
                                node.hash = hash;
                                node.size = size;
                                node.hashed = true;
                                const std::string key = hashKey(node.hash);
                                if (state.fileHashes.find(key) != state.fileHashes.end()) {
                                    node.duplicate = true;
                                    state.progress.duplicateFiles += 1U;
                                } else {
                                    state.fileHashes.emplace(key, nodeIndex);
                                }
                            }
                            node.completed = true;
                            state.progress.itemsDone += 1U;
                            state.progress.threads[threadIndex].itemsDone += 1U;
                            state.progress.threads[threadIndex].currentPath.clear();
                        }
                        publish(state, ScanPhase::Hashing, control, onProgress, start);
                        if (stopSeen.load() || abort.load()) {
                            return;
                        }
                    }
                },
                abort, control);
            if (stopSeen.load() || control.stopRequested()) {
                stopped = true;
                break;
            }
            if (control.rootGeneration() != snapshot.generation) {
                continue;
            }
            continue;
        }

        // Phase 2: folders bottom-up. A folder task becomes ready when all of
        // its child folders are ready.
        std::vector<std::size_t> directoryTasks;
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            if (nodes[index].directory && !nodes[index].completed) {
                directoryTasks.push_back(index);
            }
        }
        if (!directoryTasks.empty()) {
            prepareProgressForHashing();
            emit(ScanPhase::Hashing);
            const std::uint64_t generation = snapshot.generation;
            const unsigned int activeWorkers = hardware.workerCount;
            const unsigned int workers = std::min<unsigned int>(
                activeWorkers, static_cast<unsigned int>(directoryTasks.size()));

            std::vector<std::size_t> remainingDirectoryChildren(nodes.size(), 0U);
            std::deque<std::size_t> ready;
            for (const std::size_t directoryIndex : directoryTasks) {
                std::size_t pendingChildren = 0U;
                for (const std::size_t childIndex : nodes[directoryIndex].children) {
                    if (nodes[childIndex].directory && !nodes[childIndex].completed) {
                        ++pendingChildren;
                    }
                }
                remainingDirectoryChildren[directoryIndex] = pendingChildren;
                if (pendingChildren == 0U) {
                    ready.push_back(directoryIndex);
                }
            }
            std::size_t processedDirectories = 0U;
            std::atomic<bool> abort{false};
            std::atomic<bool> stopSeen{false};

            runWorkers(
                workers,
                [&](unsigned int threadIndex) {
                    for (;;) {
                        if (abort.load()) {
                            return;
                        }
                        if (control.checkpoint()) {
                            stopSeen.store(true);
                            return;
                        }
                        if (control.rootGeneration() != generation) {
                            return;
                        }
                        std::size_t index = 0U;
                        bool haveTask = false;
                        bool allDone = false;
                        {
                            std::lock_guard<std::mutex> lock(state.mutex);
                            if (!ready.empty()) {
                                index = ready.front();
                                ready.pop_front();
                                haveTask = true;
                                state.progress.threads[threadIndex].currentPath =
                                    nodes[index].path;
                            } else if (processedDirectories >= directoryTasks.size()) {
                                allDone = true;
                            }
                        }
                        if (allDone) {
                            return;
                        }
                        if (!haveTask) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                            continue;
                        }

                        Node& node = nodes[index];
                        Blake3Hasher hasher;
                        std::uint64_t totalSize = 0U;
                        std::array<std::uint8_t, 8> lengthBytes{};
                        bool hasBadChild = false;
                        for (const std::size_t childIndex : node.children) {
                            const Node& child = nodes[childIndex];
                            if (!child.hashed) {
                                hasBadChild = true;
                            }
                            const char typeTag = child.directory ? 'D' : 'F';
                            hasher.update(&typeTag, 1U);
                            const std::string name = child.path.filename().string();
                            updateHashWith(name.size(), lengthBytes);
                            hasher.update(lengthBytes.data(), lengthBytes.size());
                            hasher.update(name.data(), name.size());
                            hasher.update(child.hash.data(), child.hash.size());
                            totalSize += child.size;
                        }
                        node.hash = hasher.finalize();
                        node.size = totalSize;
                        node.hashed = true;
                        node.completed = true;
                        if (hasBadChild) {
                            addIssue(node.path, true, ScanIssueKind::Corrupt,
                                     "Folder contains an item that could not be read or may be "
                                     "corrupt");
                        }

                        {
                            std::lock_guard<std::mutex> lock(state.mutex);
                            if (control.rootGeneration() != generation) {
                                // The main loop rebuilds the folder maps from
                                // the active nodes after the folder change.
                                return;
                            }
                            const std::string key = hashKey(node.hash);
                            if (state.folderHashes.find(key) != state.folderHashes.end()) {
                                node.duplicate = true;
                                state.progress.duplicateFolders += 1U;
                            } else {
                                state.folderHashes.emplace(key, index);
                            }
                            state.progress.itemsDone += 1U;
                            state.progress.threads[threadIndex].itemsDone += 1U;
                            state.progress.threads[threadIndex].currentPath.clear();
                            ++processedDirectories;
                            if (node.hasParent) {
                                const std::size_t parent = node.parentIndex;
                                if (remainingDirectoryChildren[parent] > 0U) {
                                    remainingDirectoryChildren[parent] -= 1U;
                                }
                                if (remainingDirectoryChildren[parent] == 0U &&
                                    !nodes[parent].completed) {
                                    ready.push_back(parent);
                                }
                            }
                        }
                        publish(state, ScanPhase::Hashing, control, onProgress, start);
                        if (stopSeen.load() || abort.load()) {
                            return;
                        }
                    }
                },
                abort, control);
            if (stopSeen.load() || control.stopRequested()) {
                stopped = true;
                break;
            }
            if (control.rootGeneration() != snapshot.generation) {
                continue;
            }
            continue;
        }

        // No discovery, file or folder work is left.
        if (control.rootGeneration() != snapshot.generation) {
            continue;
        }
        if (control.stopRequested()) {
            stopped = true;
            break;
        }
        break;
    }

    if (stopped) {
        static_cast<void>(syncRoots(control.rootSnapshot()));
    }

    ScanResult result;
    const auto collectRecords = [&nodes]() {
        std::vector<ScanRecord> records;
        records.reserve(nodes.size());
        for (const Node& node : nodes) {
            ScanRecord record;
            record.path = node.path;
            record.isDirectory = node.directory;
            record.hash = node.hash;
            record.size = node.size;
            record.duplicate = node.duplicate;
            record.properties = node.properties;
            records.push_back(std::move(record));
        }
        return records;
    };

    // Mark duplicate flags again in stable node order so the result is the
    // same for every worker count. The total counts do not change.
    std::uint64_t duplicateFiles = 0U;
    std::uint64_t duplicateFolders = 0U;
    {
        std::unordered_map<std::string, std::size_t> firstFileHash;
        std::unordered_map<std::string, std::size_t> firstFolderHash;
        for (Node& node : nodes) {
            node.duplicate = false;
        }
        for (std::size_t index = 0; index < nodes.size(); ++index) {
            Node& node = nodes[index];
            if (!node.hashed) {
                continue;
            }
            auto& seen = node.directory ? firstFolderHash : firstFileHash;
            const std::string key = hashKey(node.hash);
            if (seen.emplace(key, index).second) {
                continue;
            }
            node.duplicate = true;
            if (node.directory) {
                ++duplicateFolders;
            } else {
                ++duplicateFiles;
            }
        }
        std::lock_guard<std::mutex> lock(state.mutex);
        state.progress.duplicateFiles = duplicateFiles;
        state.progress.duplicateFolders = duplicateFolders;
        result.fileCount = state.progress.totalFilesFound;
        result.folderCount = state.progress.totalFoldersFound;
        result.duplicateFiles = duplicateFiles;
        result.duplicateFolders = duplicateFolders;
    }
    result.elapsedSeconds = std::chrono::duration<double>(Clock::now() - start).count();
    result.stopped = stopped;
    result.records = collectRecords();
    {
        std::lock_guard<std::mutex> lock(issueMutex);
        std::sort(issues.begin(), issues.end(), [](const ScanIssue& left, const ScanIssue& right) {
            if (left.path != right.path) {
                return left.path.string() < right.path.string();
            }
            if (left.kind != right.kind) {
                return static_cast<int>(left.kind) < static_cast<int>(right.kind);
            }
            return left.isDirectory < right.isDirectory;
        });
        result.issues = issues;
    }

    emit(stopped ? ScanPhase::Stopped : ScanPhase::Completed);
    return result;
}

void saveScanRecords(const std::filesystem::path& file, const std::vector<ScanRecord>& records) {
    static constexpr char kMagic[8] = {'D', 'F', 'F', 'S', 'C', 'N', '1', '\0'};
    std::error_code error;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), error);
        if (error) {
            throw std::runtime_error("Cannot create scan folder: " + error.message());
        }
    }
    const std::filesystem::path temporary = file.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error("Cannot write scan file '" + file.string() + "'");
        }
        const auto writePod = [&output](auto value) {
            output.write(reinterpret_cast<const char*>(&value), sizeof(value));
        };
        const auto writeString = [&output, &writePod](const std::string& text) {
            writePod(static_cast<std::uint64_t>(text.size()));
            output.write(text.data(), static_cast<std::streamsize>(text.size()));
        };
        output.write(kMagic, sizeof(kMagic));
        writePod(static_cast<std::uint64_t>(records.size()));
        for (const ScanRecord& record : records) {
            writePod(static_cast<std::uint8_t>(record.isDirectory ? 1U : 0U));
            writeString(record.path.string());
            output.write(reinterpret_cast<const char*>(record.hash.data()),
                         static_cast<std::streamsize>(record.hash.size()));
            writePod(record.size);
            writePod(static_cast<std::uint8_t>(record.duplicate ? 1U : 0U));
            writePod(static_cast<std::uint8_t>(record.properties.atomic ? 1U : 0U));
            writePod(static_cast<std::uint32_t>(record.properties.tags.size()));
            for (const std::string& tag : record.properties.tags) {
                writeString(tag);
            }
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write scan file '" + file.string() + "'");
        }
    }
    std::filesystem::rename(temporary, file, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("Cannot save scan file '" + file.string() + "': " +
                                 error.message());
    }
}

std::vector<ScanRecord> loadScanRecords(const std::filesystem::path& file) {
    static constexpr char kMagic[8] = {'D', 'F', 'F', 'S', 'C', 'N', '1', '\0'};
    std::vector<ScanRecord> records;
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        return records;
    }
    const auto readPod = [&input](auto& value) {
        input.read(reinterpret_cast<char*>(&value), sizeof(value));
        return static_cast<bool>(input);
    };
    const auto readString = [&input, &readPod](std::string& text) {
        std::uint64_t size = 0U;
        if (!readPod(size) || size > (1ULL << 30U)) {
            return false;
        }
        text.resize(static_cast<std::size_t>(size));
        if (size > 0U) {
            input.read(text.data(), static_cast<std::streamsize>(size));
        }
        return static_cast<bool>(input);
    };
    char magic[8]{};
    input.read(magic, sizeof(magic));
    if (!input || std::string(magic, sizeof(magic)) != std::string(kMagic, sizeof(kMagic))) {
        return records;
    }
    std::uint64_t count = 0U;
    if (!readPod(count) || count > (1ULL << 30U)) {
        return records;
    }
    records.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t index = 0U; index < count; ++index) {
        std::uint8_t kind = 0U;
        std::uint8_t duplicate = 0U;
        std::uint8_t atomic = 0U;
        std::uint32_t tagCount = 0U;
        ScanRecord record;
        std::string path;
        if (!readPod(kind) || !readString(path) ||
            !input.read(reinterpret_cast<char*>(record.hash.data()),
                        static_cast<std::streamsize>(record.hash.size())) ||
            !readPod(record.size) || !readPod(duplicate) || !readPod(atomic) ||
            !readPod(tagCount) || tagCount > 10000U) {
            return {};
        }
        record.path = path;
        record.isDirectory = kind != 0U;
        record.duplicate = duplicate != 0U;
        record.properties.atomic = atomic != 0U;
        for (std::uint32_t tagIndex = 0U; tagIndex < tagCount; ++tagIndex) {
            std::string tag;
            if (!readString(tag)) {
                return {};
            }
            if (!tag.empty()) {
                record.properties.tags.push_back(std::move(tag));
            }
        }
        records.push_back(std::move(record));
    }
    return records;
}

} // namespace dupli
