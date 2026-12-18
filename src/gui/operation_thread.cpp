#include "dupli/gui/operation_thread.hpp"

#include "dupli/gui/image_io.hpp"
#include "dupli/gui/logger.hpp"
#include "dupli/gui/wx_utils.hpp"
#include "dupli/perceptual_hash.hpp"
#include "dupli/real_filesystem.hpp"
#include "dupli/storage.hpp"
#include "dupli/worker_pool.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace dupli {
namespace gui {

namespace {

bool is_image_path(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    static const std::set<std::string> kExtensions = {
        ".png", ".jpg", ".jpeg", ".gif", ".bmp", ".tif",  ".tiff", ".ico", ".xpm",
        ".tga", ".pcx", ".cur",  ".ani", ".webp"};
    return kExtensions.count(extension) != 0;
}

bool path_is_excluded(const std::filesystem::path& path,
                      const std::vector<std::filesystem::path>& excludes) {
    const std::string text = path_to_utf8(path.lexically_normal());
    for (const auto& exclude : excludes) {
        std::string prefix = path_to_utf8(exclude.lexically_normal());
        if (prefix.empty()) continue;
        if (text == prefix) return true;
        if (prefix.back() != '/') prefix += '/';
        if (text.compare(0, prefix.size(), prefix) == 0) return true;
    }
    return false;
}

void count_entries(const std::filesystem::path& directory, const OperationRequest& request,
                   size_t& files, size_t& folders, int depth = 0) {
    // The estimate is deliberately quick and approximate: it follows ordinary
    // subdirectories, ignores links, and stops runaway recursion.
    if (depth > 64 || path_is_excluded(directory, request.excludes)) return;
    std::error_code error;
    std::filesystem::directory_iterator iterator(
        directory, std::filesystem::directory_options::skip_permission_denied, error);
    if (error) return;
    for (const auto& entry : iterator) {
        if (error) break;
        const std::filesystem::path path = entry.path();
        std::error_code status_error;
        if (entry.is_symlink(status_error)) continue;
        const std::string name = path.filename().string();
        if (!request.include_hidden && !name.empty() && name[0] == '.') continue;
        if (entry.is_directory(status_error)) {
            if (status_error) continue;
            ++folders;
            count_entries(path, request, files, folders, depth + 1);
        } else if (entry.is_regular_file(status_error)) {
            if (!status_error) ++files;
        }
    }
}

struct WebpConversionResult {
    std::vector<std::string> log;
    std::vector<std::string> backup_dirs;
};

std::string unique_backup_name(const std::filesystem::path& folder, const std::string& filename) {
    std::filesystem::path candidate = folder / filename;
    if (!std::filesystem::exists(candidate)) return candidate.string();
    const std::filesystem::path original(filename);
    const std::string stem = original.stem().string();
    const std::string extension = original.extension().string();
    for (int attempt = 1; attempt < 10000; ++attempt) {
        candidate = folder / (stem + " (" + std::to_string(attempt) + ")" + extension);
        if (!std::filesystem::exists(candidate)) return candidate.string();
    }
    return candidate.string();
}

// Convert every WebP found under the selected roots before scanning: move the
// original into a webp_bkp folder beside it, then write a PNG where the WebP
// used to be. Every step is logged, and the moved original is restored if the
// PNG cannot be written so no image is lost.
void convert_webp_files(const OperationRequest& request, OperationResult& outcome,
                        std::vector<std::filesystem::path>& extra_excludes) {
    struct Found {
        std::filesystem::path path;
    };
    std::vector<std::filesystem::path> found;
    std::vector<std::filesystem::path> visited;
    std::function<void(const std::filesystem::path&, int)> walk =
        [&](const std::filesystem::path& directory, int depth) {
            if (depth > 64 || path_is_excluded(directory, request.excludes)) return;
            std::error_code error;
            std::filesystem::directory_iterator iterator(
                directory, std::filesystem::directory_options::skip_permission_denied, error);
            if (error) return;
            for (const auto& entry : iterator) {
                if (error) break;
                const std::filesystem::path path = entry.path();
                std::error_code statusError;
                if (entry.is_symlink(statusError)) continue;
                const std::string name = path.filename().string();
                if (!request.include_hidden && !name.empty() && name[0] == '.') continue;
                if (entry.is_directory(statusError)) {
                    if (statusError) continue;
                    if (name == "webp_bkp") {
                        extra_excludes.push_back(path);
                        continue;
                    }
                    walk(path, depth + 1);
                } else if (entry.is_regular_file(statusError) && !statusError) {
                    std::string extension = path.extension().string();
                    std::transform(extension.begin(), extension.end(), extension.begin(),
                                   [](unsigned char character) {
                                       return static_cast<char>(std::tolower(character));
                                   });
                    if (extension == ".webp") found.push_back(path);
                }
            }
        };
    for (const auto& root : request.roots) {
        std::error_code error;
        if (std::filesystem::is_directory(root, error)) {
            walk(root, 0);
        } else if (std::filesystem::is_regular_file(root, error)) {
            found.push_back(root);
        }
    }
    visited = found;
    for (const auto& webp : visited) {
        try {
            Logger::getInstance().log(LogLevel::Info,
                                      "WebP conversion started: " + webp.string());
            const std::filesystem::path backupDir = webp.parent_path() / "webp_bkp";
            std::error_code error;
            std::filesystem::create_directories(backupDir, error);
            if (error) {
                const std::string message =
                    "WebP conversion FAILED (could not create " + backupDir.string() +
                    "): " + webp.string() + ": " + error.message();
                outcome.webp_log.push_back(message);
                Logger::getInstance().log(LogLevel::Error, message);
                continue;
            }
            const std::filesystem::path backupPath =
                unique_backup_name(backupDir, webp.filename().string());
            std::filesystem::rename(webp, backupPath, error);
            if (error) {
                const std::string message = "WebP conversion FAILED (could not move to " +
                                            backupPath.string() + "): " + webp.string() + ": " +
                                            error.message();
                outcome.webp_log.push_back(message);
                Logger::getInstance().log(LogLevel::Error, message);
                continue;
            }
            std::string backupMessage = "Moved WebP to backup: " + webp.string() + " -> " +
                                        backupPath.string();
            outcome.webp_log.push_back(backupMessage);
            Logger::getInstance().log(LogLevel::Info, backupMessage);

            std::filesystem::path pngPath = webp.parent_path() / (webp.stem().string() + ".png");
            int suffix = 1;
            while (std::filesystem::exists(pngPath) && suffix < 10000) {
                pngPath = webp.parent_path() /
                          (webp.stem().string() + " (converted" +
                           (suffix > 1 ? " " + std::to_string(suffix) : std::string()) + ").png");
                ++suffix;
            }
            std::string conversionError;
            if (!convert_webp_to_png_in_memory(backupPath, pngPath, &conversionError)) {
                // Put the original WebP back so a failed conversion never removes it
                // from its expected place.
                std::error_code restoreError;
                std::filesystem::rename(backupPath, webp, restoreError);
                const std::string message = "WebP conversion FAILED: " + conversionError +
                                            (restoreError ? " (could not restore original: " +
                                                                restoreError.message() + ")"
                                                          : " (original restored)");
                outcome.webp_log.push_back(message);
                Logger::getInstance().log(LogLevel::Error, message);
                continue;
            }
            const std::string successMessage = "Converted WebP to PNG: " + pngPath.string() +
                                              " (original kept at " + backupPath.string() + ")";
            outcome.webp_log.push_back(successMessage);
            Logger::getInstance().log(LogLevel::Info, successMessage);
            const std::string backupDirText = backupDir.string();
            if (std::find(outcome.webp_backup_dirs.begin(), outcome.webp_backup_dirs.end(),
                          backupDirText) == outcome.webp_backup_dirs.end()) {
                outcome.webp_backup_dirs.push_back(backupDirText);
            }
            extra_excludes.push_back(backupDir);
        } catch (const std::exception& exception) {
            const std::string message = "WebP conversion exception for " + webp.string() + ": " +
                                        exception.what();
            outcome.webp_log.push_back(message);
            Logger::getInstance().log(LogLevel::Error, message);
        } catch (...) {
            const std::string message =
                "WebP conversion failed with an unknown error for " + webp.string();
            outcome.webp_log.push_back(message);
            Logger::getInstance().log(LogLevel::Error, message);
        }
    }
}

ReportCategory build_perceptual_category(const ScanResult& scan,
                                         const ClassificationResult& classification,
                                         int hash_size, bool keep_smaller, size_t worker_threads,
                                         std::set<std::string>& matched_paths) {
    ReportCategory category;
    category.id = "perceptual_similar_images";
    category.title = "Visually similar images (perceptual hash)";
    struct Candidate {
        std::filesystem::path path;
        uintmax_t size = 0;
        int width = 0;
        int height = 0;
        std::string digest;
        GrayscaleImage grayscale;
        PerceptualHash hash;
    };
    std::vector<const ScannedEntry*> image_entries;
    for (const auto& entry : scan.entries) {
        if (!entry.is_file || entry.excluded || !entry.error.empty()) continue;
        if (!is_image_path(entry.path)) continue;
        image_entries.push_back(&entry);
    }
    struct DecodedCandidate {
        bool ok = false;
        Candidate candidate;
    };
    std::vector<DecodedCandidate> decoded(image_entries.size());
    auto decode_candidate = [&](size_t index) {
        const ScannedEntry& entry = *image_entries[index];
        wxImage image;
        if (!decode_image(entry.path, image) || !image.IsOk()) return;
        const int width = image.GetWidth();
        const int height = image.GetHeight();
        if (width <= 0 || height <= 0) return;
        Candidate candidate;
        candidate.path = entry.path;
        candidate.size = entry.size;
        candidate.width = width;
        candidate.height = height;
        candidate.grayscale = PerceptualHasher::from_rgb(
            image.GetData(), width, height, static_cast<size_t>(width) * 3u);
        if (!candidate.grayscale.valid()) return;
        if (hash_size > 0) {
            candidate.hash = PerceptualHasher::compute(candidate.grayscale, hash_size);
            if (!candidate.hash.valid()) return;
        }
        auto digest = classification.grouping.digest_by_id.find(entry.id);
        if (digest != classification.grouping.digest_by_id.end()) candidate.digest = digest->second;
        decoded[index].candidate = std::move(candidate);
        decoded[index].ok = true;
    };
    // Image decoding and perceptual hashing are CPU/IO independent per file.
    // Run them across the worker pool when the storage strategy allows it,
    // then collect valid candidates in the original deterministic order.
    const size_t decode_workers = std::max<size_t>(1, worker_threads);
    if (decode_workers > 1 && image_entries.size() > 1) {
        WorkerPool pool(decode_workers);
        pool.run(image_entries.size(), decode_candidate);
    } else {
        for (size_t i = 0; i < image_entries.size(); ++i) decode_candidate(i);
    }
    std::vector<Candidate> candidates;
    candidates.reserve(image_entries.size());
    for (auto& item : decoded) {
        if (item.ok) candidates.push_back(std::move(item.candidate));
    }

    const wxString sizeText =
        hash_size > 0 ? wxString::Format("%d x %d", hash_size, hash_size)
                      : wxString("Actual image size (the larger image is resized in memory to the "
                                 "smaller image's size before hashing; this is computationally "
                                 "expensive)");
    category.description =
        ("Images with similar perceptual hashes at " + toUtf8(sizeText) +
         ". The suggested copy to keep follows the Options preference: " +
         (keep_smaller ? "the smaller image is suggested first."
                       : "the larger image is suggested first.") +
         " Perceptual similarity is only a review hint: these files are NOT proven "
         "byte-identical and are never acted on automatically.");

    auto pixel_count = [](const Candidate& candidate) {
        return static_cast<int64_t>(candidate.width) * static_cast<int64_t>(candidate.height);
    };
    auto keeper_first = [&](const Candidate& left, const Candidate& right) {
        const int64_t leftPixels = pixel_count(left);
        const int64_t rightPixels = pixel_count(right);
        if (leftPixels != rightPixels) {
            return keep_smaller ? leftPixels < rightPixels : leftPixels > rightPixels;
        }
        if (left.size != right.size) {
            return keep_smaller ? left.size < right.size : left.size > right.size;
        }
        return false;
    };

    constexpr size_t kMaxPairs = 300;
    size_t pairs = 0;
    for (size_t left = 0; left < candidates.size() && pairs < kMaxPairs; ++left) {
        for (size_t right = left + 1; right < candidates.size() && pairs < kMaxPairs; ++right) {
            const Candidate& first = candidates[left];
            const Candidate& second = candidates[right];
            if (!first.digest.empty() && first.digest == second.digest) continue; // exact duplicates
            PerceptualHash firstHash;
            PerceptualHash secondHash;
            if (hash_size == 0) {
                const auto pair = PerceptualHasher::compute_actual_pair(first.grayscale,
                                                                       second.grayscale);
                firstHash = pair.first;
                secondHash = pair.second;
            } else {
                firstHash = first.hash;
                secondHash = second.hash;
            }
            if (!firstHash.valid() || !secondHash.valid()) continue;
            if (!PerceptualHasher::is_match(firstHash, secondHash)) continue;
            const uint32_t distance = firstHash.hamming_distance(secondHash);
            const double percent = firstHash.similarity(secondHash) * 100.0;
            const Candidate* keeper = &first;
            const Candidate* other = &second;
            if (keeper_first(second, first)) {
                keeper = &second;
                other = &first;
            }
            std::string rule = "similar sizes";
            if (pixel_count(*keeper) != pixel_count(*other)) {
                rule = keep_smaller ? "smaller pixel size" : "larger pixel size";
            } else if (keeper->size != other->size) {
                rule = keep_smaller ? "smaller file size" : "larger file size";
            }
            const wxString gridLabel = hash_size > 0
                                           ? wxString::Format("%dx%d", hash_size, hash_size)
                                           : wxString::Format("actual image size (%dx%d, larger "
                                                              "resized in memory)",
                                                              firstHash.grid_width(),
                                                              firstHash.grid_height());
            ReportGroup group;
            group.title = path_to_utf8(keeper->path.filename()) + " <-> " +
                          path_to_utf8(other->path.filename());
            group.evidence =
                "Perceptually similar at " + toUtf8(gridLabel) + ": " +
                std::to_string(static_cast<int>(percent + 0.5)) + "% alike (" +
                std::to_string(distance) + " of " + std::to_string(firstHash.bit_count()) +
                " bits differ). Suggested copy to keep: " +
                path_to_utf8(keeper->path.filename()) + " (" + rule +
                "). Not byte-identical - review both files before any action.";
            group.requires_review = true;
            group.digest = firstHash.to_hex() + " / " + secondHash.to_hex();
            ReportItem keeperItem;
            keeperItem.path = path_to_utf8(keeper->path);
            keeperItem.size = keeper->size;
            keeperItem.note = std::to_string(keeper->width) + "x" + std::to_string(keeper->height) +
                              "; suggested copy to keep";
            ReportItem otherItem;
            otherItem.path = path_to_utf8(other->path);
            otherItem.size = other->size;
            otherItem.note = std::to_string(other->width) + "x" + std::to_string(other->height) +
                             "; visually similar copy";
            group.items.push_back(std::move(keeperItem));
            group.items.push_back(std::move(otherItem));
            category.groups.push_back(std::move(group));
            matched_paths.insert(path_to_utf8(keeper->path));
            matched_paths.insert(path_to_utf8(other->path));
            ++pairs;
        }
    }
    return category;
}

} // namespace

wxDEFINE_EVENT(EVT_DUPLI_OPERATION_DONE, wxThreadEvent);
wxDEFINE_EVENT(EVT_DUPLI_OPERATION_PROGRESS, wxThreadEvent);

OperationThread::OperationThread(wxEvtHandler* sink, OperationRequest request)
    : wxThread(wxTHREAD_JOINABLE), m_sink(sink), m_request(std::move(request)) {}

void OperationThread::wait_if_paused() {
    std::unique_lock<std::mutex> lock(m_pauseMutex);
    m_pauseCv.wait(lock, [this] { return !m_paused.load() || m_cancel.load(); });
}

wxThread::ExitCode OperationThread::Entry() {
    OperationResult outcome;
    outcome.kind = m_request.kind;

    try {
        run(outcome);
    } catch (const std::exception& error) {
        // A worker must never let an exception escape into wxWidgets' C code.
        outcome.success = false;
        outcome.error = std::string("Unexpected failure: ") + error.what();
    } catch (...) {
        outcome.success = false;
        outcome.error = "Unexpected failure";
    }

    // Marshal to the UI thread. The event owns a shared_ptr, so ownership is
    // unambiguous even if the user closes the window while it is queued.
    auto payload = std::make_shared<OperationResult>(std::move(outcome));
    auto* event = new wxThreadEvent(EVT_DUPLI_OPERATION_DONE);
    event->SetPayload(payload);
    wxQueueEvent(m_sink, event);
    return static_cast<wxThread::ExitCode>(nullptr);
}

void OperationThread::run(OperationResult& outcome) {
    dupli::RealFileSystem fs;
    dupli::Blake3Hasher hasher;
    dupli::SystemClock clock;

    if (m_request.kind == OperationKind::Scan) {
        // Optional WebP conversion runs before scanning so the new PNG copies are
        // the files that get hashed and compared. Two level of backups are added
        // to the excludes so the originals in webp_bkp are never scanned again.
        if (m_request.convert_webp_to_png) {
            std::vector<std::filesystem::path> extraExcludes;
            convert_webp_files(m_request, outcome, extraExcludes);
            for (const auto& exclude : extraExcludes) {
                if (std::find(m_request.excludes.begin(), m_request.excludes.end(), exclude) ==
                    m_request.excludes.end()) {
                    m_request.excludes.push_back(exclude);
                }
            }
        }
        wxEvtHandler* sink = m_sink;
        auto emit = [sink](dupli::gui::ScanProgressUpdate update) {
            auto payload = std::make_shared<dupli::gui::ScanProgressUpdate>(std::move(update));
            auto* event = new wxThreadEvent(EVT_DUPLI_OPERATION_PROGRESS);
            event->SetPayload(payload);
            wxQueueEvent(sink, event);
        };

        // Step 1: estimate how many files and folders are present, so the user
        // sees a total and a percentage before the slow hashing phase starts.
        dupli::gui::ScanProgressUpdate estimating;
        estimating.stage = dupli::gui::ScanProgressUpdate::Stage::Estimating;
        estimating.percent = 0;
        emit(estimating);
        size_t estimatedFiles = 0;
        size_t estimatedFolders = 0;
        for (const auto& root : m_request.roots) {
            std::error_code root_error;
            if (std::filesystem::is_directory(root, root_error)) {
                if (!path_is_excluded(root, m_request.excludes)) {
                    ++estimatedFolders;
                    count_entries(root, m_request, estimatedFiles, estimatedFolders);
                }
            } else if (std::filesystem::is_regular_file(root, root_error)) {
                ++estimatedFiles;
            }
        }
        const size_t entriesTotal =
            std::max<size_t>(1, estimatedFiles + estimatedFolders);
        const size_t filesTotal = std::max<size_t>(1, estimatedFiles);
        dupli::gui::ScanProgressUpdate estimateDone = estimating;
        estimateDone.files_estimated = estimatedFiles;
        estimateDone.folders_estimated = estimatedFolders;
        estimateDone.entries_total = entriesTotal;
        estimateDone.stage = dupli::gui::ScanProgressUpdate::Stage::Scanning;
        emit(estimateDone);

        size_t entriesSeen = 0;
        size_t filesHashed = 0;
        auto scanProgress = [this, &emit, estimatedFiles, estimatedFolders, entriesTotal,
                             &entriesSeen](const std::filesystem::path& path) {
            wait_if_paused();
            if (m_cancel.load()) return;
            dupli::gui::ScanProgressUpdate update;
            update.stage = dupli::gui::ScanProgressUpdate::Stage::Scanning;
            update.files_estimated = estimatedFiles;
            update.folders_estimated = estimatedFolders;
            update.entries_total = entriesTotal;
            update.entries_done = ++entriesSeen;
            update.percent = static_cast<int>(
                std::min<size_t>(20, update.entries_done * 20 / entriesTotal));
            update.path = dupli::path_to_utf8(path);
            emit(std::move(update));
        };
        auto hashProgress = [this, &emit, estimatedFiles, estimatedFolders, entriesTotal,
                             filesTotal, &filesHashed](const std::filesystem::path& path) {
            wait_if_paused();
            if (m_cancel.load()) return;
            dupli::gui::ScanProgressUpdate update;
            update.stage = dupli::gui::ScanProgressUpdate::Stage::Hashing;
            update.files_estimated = estimatedFiles;
            update.folders_estimated = estimatedFolders;
            update.entries_total = entriesTotal;
            update.files_done = ++filesHashed;
            update.percent = static_cast<int>(
                std::min<size_t>(95, 20 + update.files_done * 75 / filesTotal));
            update.path = dupli::path_to_utf8(path);
            emit(std::move(update));
        };

        const size_t worker_count =
            storage_worker_count(m_request.roots, m_request.multithreading_enabled);

        dupli::ScanOptions options;
        options.roots = m_request.roots;
        options.include_hidden = m_request.include_hidden;
        options.cross_filesystem_boundaries = m_request.cross_filesystem_boundaries;
        options.excludes = m_request.excludes;
        options.max_entries = 500000; // Safety valve for accidental huge scans.
        options.multithreading_enabled = m_request.multithreading_enabled;
        options.progress = scanProgress;
        options.should_cancel = [this]() { return m_cancel.load(); };

        dupli::FileJournal journal(m_request.journal_path, clock);
        dupli::DuplicateManagerService service(fs, hasher, journal, clock);

        auto scanned = service.scan(options);
        if (scanned.has_error()) {
            outcome.error = scanned.error().message;
            return;
        }
        if (m_cancel.load()) {
            outcome.cancelled = true;
            outcome.error = "Scan cancelled";
            return;
        }

        auto classification =
            service.classify(scanned.value(), hashProgress, m_request.multithreading_enabled);
        if (classification.has_error()) {
            outcome.error = classification.error().message;
            return;
        }
        if (m_cancel.load()) {
            outcome.cancelled = true;
            outcome.error = "Scan cancelled";
            return;
        }

        dupli::gui::ScanProgressUpdate finishing;
        finishing.stage = dupli::gui::ScanProgressUpdate::Stage::Finishing;
        finishing.files_estimated = estimatedFiles;
        finishing.folders_estimated = estimatedFolders;
        finishing.entries_total = entriesTotal;
        finishing.entries_done = entriesTotal;
        finishing.files_done = filesHashed;
        finishing.percent = 98;
        emit(finishing);

        // Perceptual matches count as matches for review purposes: remove those
        // images from the unique list before the report and summary are built, so
        // a visually similar image is never also shown as unique.
        std::optional<ReportCategory> perceptualCategory;
        size_t perceptualMatchedCount = 0;
        if (m_request.perceptual_hash_enabled) {
            int hashSize = m_request.perceptual_hash_size;
            if (hashSize != 0) {
                hashSize = std::clamp(hashSize, dupli::PerceptualHasher::kMinSize,
                                      dupli::PerceptualHasher::kMaxSize);
            }
            std::set<std::string> matchedPaths;
            ReportCategory built = build_perceptual_category(
                scanned.value(), classification.value(), hashSize,
                m_request.perceptual_keep_smaller, worker_count, matchedPaths);
            perceptualMatchedCount = matchedPaths.size();
            if (!matchedPaths.empty()) {
                auto& unique = classification.value().grouping.unique_files;
                unique.erase(std::remove_if(unique.begin(), unique.end(),
                                            [&matchedPaths](const ScannedEntry& entry) {
                                                return matchedPaths.count(
                                                           path_to_utf8(entry.path)) != 0;
                                            }),
                             unique.end());
            }
            if (!built.groups.empty()) perceptualCategory = std::move(built);
        }

        dupli::ReportBuilder builder(fs, hasher, clock, scanned.value(),
                                     classification.value().grouping);
        builder.set_containers(classification.value().containers);
        dupli::ReportOptions report_options;
        report_options.include_tree_fingerprints = m_request.include_tree_fingerprints;
        builder.set_options(report_options);

        // ReportBuilder keeps references to the scan and grouping, so finish the
        // report before moving either of them into the result. Building after
        // the move produced an empty summary and claimed no files were found.
        dupli::Report report = builder.build("scan");
        // Perceptually matched images were removed from the unique list, so add
        // them back to the scanned-file count without calling them unique.
        report.summary.files_scanned += perceptualMatchedCount;
        if (perceptualCategory && !perceptualCategory->groups.empty()) {
            report.categories.push_back(std::move(*perceptualCategory));
        }
        finishing.percent = 100;
        emit(finishing);
        outcome.scan = std::make_shared<dupli::ScanResult>(std::move(scanned.value()));
        outcome.classification =
            std::make_shared<dupli::ClassificationResult>(std::move(classification.value()));
        outcome.report = std::make_shared<dupli::Report>(std::move(report));
        outcome.success = true;
        return;
    }

    if (m_request.kind == OperationKind::Plan) {
        if (!m_request.previous_scan || !m_request.previous_classification) {
            outcome.error = "Run a scan before generating a plan";
            return;
        }
        if (m_cancel.load()) {
            outcome.cancelled = true;
            outcome.error = "Planning cancelled";
            return;
        }

        // Planning is read-only: the planner neither writes nor predicts that a
        // later execution will succeed. Execution re-validates every action.
        dupli::FileJournal journal(m_request.journal_path, clock);
        dupli::DuplicateManagerService service(fs, hasher, journal, clock);

        const auto& classification = *m_request.previous_classification;
        dupli::PlanRequest request;
        request.mode = m_request.mode;
        request.destination = m_request.destination;
        request.duplicate_groups =
            m_request.use_selection ? m_request.duplicate_groups : classification.grouping.groups;
        request.unique_files =
            m_request.use_selection ? m_request.unique_files : classification.grouping.unique_files;
        request.digest_by_id = classification.grouping.digest_by_id;
        request.git_roots = classification.git_roots;
        request.in_place = m_request.mode == dupli::ActionMode::InPlaceMerge;
        request.fs = &fs; // Only used to choose destination names that are free.

        auto plan = service.create_plan(request);
        if (plan.has_error()) {
            outcome.error = plan.error().message;
            return;
        }
        outcome.plan = std::make_shared<dupli::ActionPlan>(std::move(plan.value()));
        outcome.success = true;
        outcome.summary = std::to_string(outcome.plan->actions.size()) + " action(s) planned";
        return;
    }

    if (m_request.kind == OperationKind::Execute) {
        if (!m_request.plan) {
            outcome.error = "No action plan was supplied";
            return;
        }
        // Checked before the first mutation: a half-applied plan is worse than a
        // refusal, so cancellation never interrupts an execution.
        if (m_cancel.load()) {
            outcome.cancelled = true;
            outcome.error = "Execution cancelled before any change was made";
            return;
        }

        dupli::FileJournal journal(m_request.journal_path, clock);
        dupli::DuplicateManagerService service(fs, hasher, journal, clock);

        dupli::ApprovalSet approvals;
        approvals.plan_id = m_request.plan->plan_id;
        approvals.approvals = m_request.approvals;

        auto execution = service.execute(*m_request.plan, approvals);
        if (execution.has_error()) {
            outcome.error = execution.error().message;
            return;
        }
        outcome.execution = std::make_shared<dupli::ExecutionReport>(std::move(execution.value()));
        const auto& report = *outcome.execution;
        outcome.success = report.success;
        outcome.summary = std::to_string(report.succeeded_count()) + " succeeded, " +
                          std::to_string(report.failed_count()) + " failed, " +
                          std::to_string(report.skipped_count()) + " skipped";
        if (!report.errors.empty()) outcome.error = report.errors.front();
        return;
    }

    if (m_request.kind == OperationKind::Undo) {
        dupli::FileJournal journal(m_request.journal_path, clock);
        dupli::RecoveryEngine engine(fs, hasher);
        auto undone = engine.undo(journal, clock);
        if (undone.has_error()) {
            outcome.error = undone.error().message;
            return;
        }
        outcome.undo = std::make_shared<dupli::UndoReport>(std::move(undone.value()));
        outcome.success = outcome.undo->complete();
        outcome.summary = std::to_string(outcome.undo->undone) + " restored, " +
                          std::to_string(outcome.undo->failed) + " failed, " +
                          std::to_string(outcome.undo->skipped) + " skipped";
        return;
    }

    // Recover: inspect, never mutate.
    dupli::FileJournal journal(m_request.journal_path, clock);
    dupli::RecoveryEngine engine(fs, hasher);
    auto recovery = engine.inspect(journal);
    if (recovery.has_error()) {
        outcome.error = recovery.error().message;
        return;
    }
    outcome.recovery = std::make_shared<dupli::RecoveryReport>(std::move(recovery.value()));
    outcome.success = outcome.recovery->clean();
    outcome.summary = outcome.recovery->findings.empty()
                          ? "No interrupted operations"
                          : std::to_string(outcome.recovery->needs_attention) +
                                " operation(s) need manual review";
}

} // namespace gui
} // namespace dupli
