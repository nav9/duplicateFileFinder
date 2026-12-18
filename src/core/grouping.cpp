#include "dupli/grouping.hpp"

#include "dupli/worker_pool.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <utility>

namespace dupli {

GroupingResult DuplicateGrouper::group(
    const std::vector<ScannedEntry>& files, size_t buffer_size,
    const std::function<void(const std::filesystem::path&)>& progress, size_t worker_threads) {
    GroupingResult result;
    std::map<std::string, std::vector<ScannedEntry>> by_digest;
    std::map<std::string, uintmax_t> size_by_digest;

    struct FileOutcome {
        ScannedEntry file;
        ScanIssue issue;
        bool has_issue = false;
        bool ok = false;
        std::string digest;
        uintmax_t bytes = 0;
    };
    std::vector<FileOutcome> outcomes(files.size());
    std::vector<size_t> targets;
    targets.reserve(files.size());
    for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].is_file && !files[i].excluded) targets.push_back(i);
    }

    std::mutex progress_mutex;
    auto process_file = [&](size_t index) {
        const ScannedEntry& file = files[index];
        if (progress) {
            std::lock_guard<std::mutex> lock(progress_mutex);
            progress(file.path);
        }
        FileOutcome& outcome = outcomes[index];
        outcome.file = file;
        if (!file.error.empty()) {
            // The scanner already knows this entry could not be inspected. It must
            // be reported as unreadable, never silently dropped (dropping it would
            // make it look unique or absent).
            outcome.issue = ScanIssue{file.path, ErrorCode::IoError, "scan", file.error};
            outcome.has_issue = true;
            return;
        }

        auto opened = m_fs.open_read(file.path);
        if (opened.has_error()) {
            outcome.file.error = opened.error().message;
            outcome.issue = ScanIssue{file.path, opened.error().code, "open_read",
                                      opened.error().message};
            outcome.has_issue = true;
            return;
        }

        auto digest = m_hasher.hash_file(*opened.value(), buffer_size);
        if (digest.has_error()) {
            outcome.file.error = digest.error().message;
            outcome.issue = ScanIssue{file.path, digest.error().code, "hash_file",
                                      digest.error().message};
            outcome.has_issue = true;
            return;
        }
        if (!digest.value().complete) {
            // A partial digest can never establish identity.
            outcome.file.error = "hashing did not complete";
            outcome.issue = ScanIssue{file.path, ErrorCode::IoError, "hash_file",
                                      "Hashing did not complete"};
            outcome.has_issue = true;
            return;
        }

        const auto& value = digest.value();
        outcome.ok = true;
        outcome.bytes = value.bytes_hashed;
        outcome.digest = value.hex;
    };

    const size_t workers = std::max<size_t>(1, worker_threads);
    if (workers > 1 && targets.size() > 1) {
        WorkerPool pool(workers);
        pool.run(targets.size(), [&](size_t i) { process_file(targets[i]); });
    } else {
        for (size_t target : targets) process_file(target);
    }

    for (size_t index : targets) {
        FileOutcome& outcome = outcomes[index];
        if (!outcome.ok) {
            result.unreadable_files.push_back(std::move(outcome.file));
            if (outcome.has_issue) result.issues.push_back(std::move(outcome.issue));
            continue;
        }
        const ScannedEntry& file = outcome.file;
        result.bytes_hashed += outcome.bytes;
        result.digest_by_id[file.id] = outcome.digest;
        by_digest[outcome.digest].push_back(file);
        size_by_digest[outcome.digest] = outcome.bytes;
    }

    for (auto& [hex, members] : by_digest) {
        if (members.size() > 1) {
            DuplicateGroup group;
            group.digest_hex = hex;
            group.size = size_by_digest[hex];
            group.files = std::move(members);
            std::sort(group.files.begin(), group.files.end(), entry_sort_key_less);
            result.groups.push_back(std::move(group));
        } else {
            result.unique_files.push_back(std::move(members.front()));
        }
    }

    std::sort(result.groups.begin(), result.groups.end(),
              [](const DuplicateGroup& left, const DuplicateGroup& right) {
                  return left.digest_hex < right.digest_hex;
              });
    std::sort(result.unique_files.begin(), result.unique_files.end(), entry_sort_key_less);
    std::sort(result.unreadable_files.begin(), result.unreadable_files.end(), entry_sort_key_less);
    return result;
}

Result<std::vector<DuplicateGrouper::Group>>
DuplicateGrouper::group_duplicates(const std::vector<std::filesystem::path>& paths) {
    std::map<std::string, Group> groups;
    for (const auto& path : paths) {
        auto is_file = m_fs.is_regular_file(path);
        if (!is_file.ok() || !is_file.value()) continue;

        auto opened = m_fs.open_read(path);
        if (opened.has_error()) continue;
        auto digest = m_hasher.hash_file(*opened.value());
        if (digest.has_error() || !digest.value().complete) continue;

        auto& group = groups[digest.value().hex];
        group.digest_hex = digest.value().hex;
        group.files.push_back(path);
        group.total_size += digest.value().bytes_hashed;
    }

    std::vector<Group> result;
    for (auto& [hex, group] : groups) {
        if (group.files.size() > 1) result.push_back(std::move(group));
    }
    return result;
}

} // namespace dupli
