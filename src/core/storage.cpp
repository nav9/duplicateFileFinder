#include "dupli/storage.hpp"

#include "dupli/filesystem.hpp"
#include "dupli/worker_pool.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#if defined(__linux__)
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#elif defined(__APPLE__)
#include <sys/mount.h>
#include <sys/types.h>
#endif
#endif

namespace dupli {

namespace {

#if defined(__linux__)

// Filesystem magic values from the Linux kernel. They are written out here so
// detection also builds with older kernel headers that lack some definitions.
constexpr uint64_t kMagicNfs = 0x6969;       // NFS_SUPER_MAGIC
constexpr uint64_t kMagicSmb = 0x517B;       // SMB_SUPER_MAGIC
constexpr uint64_t kMagicCifs = 0xFF534D42;  // CIFS_MAGIC_NUMBER
constexpr uint64_t kMagicSmb2 = 0xFE534D42;  // SMB2_MAGIC_NUMBER
constexpr uint64_t kMagicAfs = 0x5346414F;   // AFS_SUPER_MAGIC
constexpr uint64_t kMagicCoda = 0x73757245;  // CODA_SUPER_MAGIC
constexpr uint64_t kMagicCeph = 0x00C36400;  // CEPH_SUPER_MAGIC
constexpr uint64_t kMagicNcp = 0x564C;       // NCP_SUPER_MAGIC
constexpr uint64_t kMagic9p = 0x01021997;    // 9P filesystem (virtio/network)
constexpr uint64_t kMagicTmpfs = 0x01021994; // TMPFS_MAGIC
constexpr uint64_t kMagicRamfs = 0x858458F6; // RAMFS_MAGIC

bool is_network_magic(uint64_t magic) {
    return magic == kMagicNfs || magic == kMagicSmb || magic == kMagicCifs ||
           magic == kMagicSmb2 || magic == kMagicAfs || magic == kMagicCoda ||
           magic == kMagicCeph || magic == kMagicNcp || magic == kMagic9p;
}

bool is_memory_magic(uint64_t magic) {
    return magic == kMagicTmpfs || magic == kMagicRamfs;
}

enum class RotationalState { Unknown, Rotational, NonRotational };

RotationalState read_rotational_file(const std::filesystem::path& path) {
    std::ifstream file(path);
    if (!file) return RotationalState::Unknown;
    int value = -1;
    if (!(file >> value)) return RotationalState::Unknown;
    if (value == 0) return RotationalState::NonRotational;
    if (value == 1) return RotationalState::Rotational;
    return RotationalState::Unknown;
}

/// Read the rotational state for a sysfs block-device directory.
///
/// LVM/MD/RAID virtual devices expose `slaves/`, so they must be resolved to
/// their backing devices first (the virtual device's own queue value is not
/// reliable). Partitions such as sda3 have no queue directory of their own, so
/// we walk up to the parent block device (sda).
RotationalState inspect_block_dir(const std::filesystem::path& block_dir,
                                  std::unordered_set<std::string>& visited, int depth) {
    if (depth > 8) return RotationalState::Unknown;
    std::error_code error;
    auto canonical = std::filesystem::canonical(block_dir, error);
    if (error) {
        error.clear();
        canonical = std::filesystem::weakly_canonical(block_dir, error);
        if (error) canonical = block_dir.lexically_normal();
    }
    const std::string key = canonical.string();
    if (!visited.insert(key).second) return RotationalState::Unknown;

    // Prefer backing devices for LVM/RAID (dm-*, md*, ...). If any backing
    // device is rotational, I/O can thrash a spinning disk; only report a
    // non-rotational medium when every backing device is non-rotational.
    const auto slaves_dir = canonical / "slaves";
    if (std::filesystem::is_directory(slaves_dir, error) && !error) {
        std::vector<std::filesystem::path> slaves;
        std::filesystem::directory_iterator it(slaves_dir, error);
        const std::filesystem::directory_iterator end;
        while (!error && it != end) {
            slaves.push_back(it->path());
            it.increment(error);
        }
        if (!slaves.empty()) {
            bool saw_unknown = false;
            bool saw_non_rotational = false;
            for (const auto& slave : slaves) {
                const RotationalState state = inspect_block_dir(slave, visited, depth + 1);
                if (state == RotationalState::Rotational) return RotationalState::Rotational;
                if (state == RotationalState::NonRotational) {
                    saw_non_rotational = true;
                } else {
                    saw_unknown = true;
                }
            }
            if (saw_non_rotational && !saw_unknown) return RotationalState::NonRotational;
            return RotationalState::Unknown;
        }
    }

    const RotationalState own = read_rotational_file(canonical / "queue" / "rotational");
    if (own != RotationalState::Unknown) return own;

    // A partition directory has no queue directory; walk up to the enclosing
    // block device (for example .../block/sda/sda3 -> .../block/sda).
    std::filesystem::path current = canonical;
    for (int level = 0; level < 5; ++level) {
        const std::filesystem::path parent = current.parent_path();
        if (parent.empty() || parent == current) break;
        const RotationalState parent_state =
            read_rotational_file(parent / "queue" / "rotational");
        if (parent_state != RotationalState::Unknown) return parent_state;
        const auto parent_slaves = parent / "slaves";
        if (std::filesystem::is_directory(parent_slaves, error) && !error) {
            std::filesystem::directory_iterator it(parent_slaves, error);
            if (!error && it != std::filesystem::directory_iterator()) {
                return inspect_block_dir(parent, visited, depth + 1);
            }
        }
        if (current.filename() == "block") break;
        current = parent;
    }
    return RotationalState::Unknown;
}

#endif // __linux__

} // namespace

const char* to_string(StorageMedium medium) {
    switch (medium) {
    case StorageMedium::RotationalDisk: return "rotational disk (HDD)";
    case StorageMedium::NonRotationalDisk: return "non-rotational disk (SSD/NVMe)";
    case StorageMedium::Network: return "network filesystem";
    case StorageMedium::Memory: return "in-memory filesystem";
    case StorageMedium::Unknown: break;
    }
    return "unknown storage medium";
}

StorageInfo inspect_storage(const std::filesystem::path& path) {
    StorageInfo info;

#if defined(_WIN32)
    std::wstring text = path.wstring();
    if (text.empty()) return info;
    std::wstring root;
    if (text.size() >= 2 && text[1] == L':') {
        root = text.substr(0, 2) + L"\\";
    } else if (text.rfind(L"\\\\", 0) == 0) {
        // UNC path: \\server\share\... -> \\server\share
        const size_t server_end = text.find(L'\\', 2);
        if (server_end != std::wstring::npos) {
            const size_t share_end = text.find(L'\\', server_end + 1);
            root = share_end == std::wstring::npos ? text : text.substr(0, share_end);
        }
    }
    if (root.empty()) {
        std::error_code error;
        const auto absolute = std::filesystem::absolute(path, error);
        if (!error) return inspect_storage(absolute);
        return info;
    }
    info.filesystem = "windows";
    info.device = path_to_utf8(std::filesystem::path(root));
    const UINT type = GetDriveTypeW(root.c_str());
    if (type == DRIVE_REMOTE) {
        info.medium = StorageMedium::Network;
    } else if (type == DRIVE_RAMDISK) {
        info.medium = StorageMedium::Memory;
    }
    // Fixed drives need a device-specific seek-penalty query to distinguish
    // SSD/NVMe from HDD; an unknown result safely uses sequential traversal.
    return info;

#elif defined(__APPLE__)
    struct statfs fs_info {};
    if (::statfs(path.c_str(), &fs_info) != 0) return info;
    const std::string type(fs_info.f_fstypename);
    info.filesystem = type;
    if (type == "nfs" || type == "smbfs" || type == "cifs" || type == "afpfs" ||
        type == "webdav" || type == "9p") {
        info.medium = StorageMedium::Network;
    } else if (type == "tmpfs" || type == "ramfs") {
        info.medium = StorageMedium::Memory;
    }
    // macOS does not expose rotational state through statfs; fixed APFS/HFS+
    // volumes stay Unknown and therefore use sequential I/O.
    return info;

#elif defined(__linux__)
    struct statfs fs_info {};
    if (::statfs(path.c_str(), &fs_info) != 0) return info;
    const uint64_t magic = static_cast<uint64_t>(fs_info.f_type);
    if (is_network_magic(magic)) {
        info.medium = StorageMedium::Network;
        info.filesystem = "network";
        return info;
    }
    if (is_memory_magic(magic)) {
        info.medium = StorageMedium::Memory;
        info.filesystem = magic == kMagicTmpfs ? "tmpfs" : "ramfs";
        return info;
    }

    // POSIX stat() gives the device number for this path; the matching sysfs
    // block entry then exposes queue/rotational (or slaves/ for LVM/RAID).
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return info;
    const unsigned int major_number = ::major(st.st_dev);
    const unsigned int minor_number = ::minor(st.st_dev);
    info.device = std::to_string(major_number) + ":" + std::to_string(minor_number);
    if (major_number == 0 && minor_number == 0) return info;

    const std::filesystem::path block_entry =
        std::filesystem::path("/sys/dev/block") / info.device;
    std::error_code error;
    if (!std::filesystem::exists(block_entry, error) || error) return info;
    std::unordered_set<std::string> visited;
    const RotationalState state = inspect_block_dir(block_entry, visited, 0);
    info.filesystem = "block";
    if (state == RotationalState::Rotational) {
        info.medium = StorageMedium::RotationalDisk;
        info.rotational = true;
    } else if (state == RotationalState::NonRotational) {
        info.medium = StorageMedium::NonRotationalDisk;
    }
    return info;

#else
    // Other POSIX platforms: no portable rotational query is available, so the
    // safe fallback is sequential I/O.
    (void)path;
    return info;
#endif
}

size_t storage_worker_count(const std::vector<std::filesystem::path>& roots,
                            bool multithreading_enabled, size_t requested_workers) {
    if (!multithreading_enabled || roots.empty()) return 1;
    for (const auto& root : roots) {
        if (!inspect_storage(root).supports_parallel_io()) return 1;
    }
    if (requested_workers > 1) return requested_workers;
    return default_worker_count();
}

} // namespace dupli
