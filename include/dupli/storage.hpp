#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli {

/// Storage medium under a path, used to choose an execution strategy.
///
/// Sequential access (spinning HDD or an unidentifiable device) suffers badly
/// from parallel random I/O, so those media keep a single worker. SSDs, NVMe,
/// network shares and RAM disks benefit from a worker pool.
enum class StorageMedium {
    Unknown,
    RotationalDisk,
    NonRotationalDisk,
    Network,
    Memory,
};

struct StorageInfo {
    StorageMedium medium = StorageMedium::Unknown;
    std::string filesystem;
    std::string device;
    bool rotational = false;

    bool supports_parallel_io() const {
        return medium == StorageMedium::NonRotationalDisk || medium == StorageMedium::Network ||
               medium == StorageMedium::Memory;
    }
};

/// Inspect the storage medium for a path. Never throws: failures and unknown
/// devices are reported as StorageMedium::Unknown, which uses sequential I/O.
StorageInfo inspect_storage(const std::filesystem::path& path);

const char* to_string(StorageMedium medium);

/// Number of worker threads to use for the given roots. Returns 1 when
/// multithreading is disabled, when any root is on a rotational/unknown device,
/// or when no roots were supplied. Otherwise uses the hardware worker count (or
/// requested_workers when it is greater than 1).
size_t storage_worker_count(const std::vector<std::filesystem::path>& roots,
                            bool multithreading_enabled, size_t requested_workers = 0);

} // namespace dupli
