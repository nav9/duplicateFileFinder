#include "dupli/gui/operation_thread.hpp"

#include "dupli/gui/wx_utils.hpp"
#include "dupli/perceptual_hash.hpp"
#include "dupli/real_filesystem.hpp"

#include <wx/image.h>
#include <wx/log.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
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

void append_perceptual_category(Report& report, const ScanResult& scan,
                                const ClassificationResult& classification, int hash_size,
                                bool keep_smaller) {
    struct Candidate {
        std::filesystem::path path;
        uintmax_t size = 0;
        int width = 0;
        int height = 0;
        std::string digest;
        PerceptualHash hash;
    };
    std::vector<Candidate> candidates;
    for (const auto& entry : scan.entries) {
        if (!entry.is_file || entry.excluded || !entry.error.empty()) continue;
        if (!is_image_path(entry.path)) continue;
        wxImage image;
        // A failed decode is an ordinary result for a corrupt or exotic image;
        // it must never pop up a dialog on the worker thread.
        wxLogNull silence;
        if (!image.LoadFile(wxFromPath(entry.path)) || !image.IsOk()) continue;
        const int width = image.GetWidth();
        const int height = image.GetHeight();
        if (width <= 0 || height <= 0) continue;
        const GrayscaleImage grayscale =
            PerceptualHasher::from_rgb(image.GetData(), width, height,
                                       static_cast<size_t>(width) * 3u);
        PerceptualHash hash = PerceptualHasher::compute(grayscale, hash_size);
        if (!hash.valid()) continue;
        Candidate candidate;
        candidate.path = entry.path;
        candidate.size = entry.size;
        candidate.width = width;
        candidate.height = height;
        candidate.hash = std::move(hash);
        auto digest = classification.grouping.digest_by_id.find(entry.id);
        if (digest != classification.grouping.digest_by_id.end()) candidate.digest = digest->second;
        candidates.push_back(std::move(candidate));
    }

    ReportCategory category;
    category.id = "perceptual_similar_images";
    category.title = "Visually similar images (perceptual hash)";
    category.description =
        "Images with similar perceptual hashes at the chosen " + std::to_string(hash_size) +
        "x" + std::to_string(hash_size) +
        " grid. The suggested copy to keep follows the Options preference: " +
        (keep_smaller ? "the smaller image is suggested first."
                      : "the larger image is suggested first.") +
        " Perceptual similarity is only a review hint: these files are NOT proven"
        " byte-identical and are never acted on automatically.";

    auto pixel_count = [](const Candidate& candidate) {
        return static_cast<int64_t>(candidate.width) * static_cast<int64_t>(candidate.height);
    };
    // Return true when `left` should be suggested to keep before `right`.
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
            if (!PerceptualHasher::is_match(first.hash, second.hash)) continue;
            const uint32_t distance = first.hash.hamming_distance(second.hash);
            const double percent = first.hash.similarity(second.hash) * 100.0;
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
            ReportGroup group;
            group.title = path_to_utf8(keeper->path.filename()) + " <-> " +
                          path_to_utf8(other->path.filename());
            group.evidence =
                "Perceptually similar at " + std::to_string(hash_size) + "x" +
                std::to_string(hash_size) + ": " + std::to_string(static_cast<int>(percent + 0.5)) +
                "% alike (" + std::to_string(distance) + " of " +
                std::to_string(first.hash.bit_count()) +
                " bits differ). Suggested copy to keep: " +
                path_to_utf8(keeper->path.filename()) + " (" + rule +
                "). Not byte-identical - review both files before any action.";
            group.requires_review = true;
            group.digest = first.hash.to_hex() + " / " + second.hash.to_hex();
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
            ++pairs;
        }
    }
    if (!category.groups.empty()) report.categories.push_back(std::move(category));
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

        dupli::ScanOptions options;
        options.roots = m_request.roots;
        options.include_hidden = m_request.include_hidden;
        options.cross_filesystem_boundaries = m_request.cross_filesystem_boundaries;
        options.excludes = m_request.excludes;
        options.max_entries = 500000; // Safety valve for accidental huge scans.
        options.progress = scanProgress;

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

        auto classification = service.classify(scanned.value(), hashProgress);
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
        if (m_request.perceptual_hash_enabled) {
            const int hashSize = std::clamp(m_request.perceptual_hash_size,
                                            dupli::PerceptualHasher::kMinSize,
                                            dupli::PerceptualHasher::kMaxSize);
            append_perceptual_category(report, scanned.value(), classification.value(), hashSize,
                                       m_request.perceptual_keep_smaller);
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
