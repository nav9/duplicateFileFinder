#pragma once

#include <wx/event.h>
#include <wx/thread.h>

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "dupli/action_planner.hpp"
#include "dupli/executor.hpp"
#include "dupli/journal.hpp"
#include "dupli/report.hpp"
#include "dupli/service.hpp"

namespace dupli {
namespace gui {

enum class OperationKind { Scan, Plan, Execute, Undo, Recover };

// Immutable snapshot of everything an operation needs. It is captured on the UI
// thread when the user starts the task, so editing settings or folders while the
// task runs cannot change its behavior.
struct OperationRequest {
    OperationKind kind = OperationKind::Scan;
    std::vector<std::filesystem::path> roots;
    std::vector<std::filesystem::path> excludes;
    bool include_hidden = true;
    bool cross_filesystem_boundaries = false;
    bool include_tree_fingerprints = true;
    bool multithreading_enabled = true;
    bool perceptual_hash_enabled = false;
    int perceptual_hash_size = 16; // 0 means "Actual image size"
    bool perceptual_keep_smaller = false;
    bool convert_webp_to_png = false;
    size_t hash_buffer_size = 65536;
    dupli::ActionMode mode = dupli::ActionMode::PreviewOnly;
    std::filesystem::path destination;
    std::shared_ptr<dupli::ActionPlan> plan;
    std::vector<dupli::Approval> approvals;
    std::filesystem::path journal_path;
    std::shared_ptr<dupli::ScanResult> previous_scan;
    std::shared_ptr<dupli::ClassificationResult> previous_classification;
    /// When true, plan only the supplied selection instead of every result.
    bool use_selection = false;
    std::vector<dupli::DuplicateGroup> duplicate_groups;
    std::vector<dupli::ScannedEntry> unique_files;
};

// Everything the UI needs, delivered as one event. Pointers keep the payload
// cheap to copy through wxWidgets' event queue; the data is immutable to the UI
// thread once handed over.
struct OperationResult {
    OperationKind kind = OperationKind::Scan;
    bool success = false;
    bool cancelled = false;
    std::string error;
    std::string summary;
    std::shared_ptr<dupli::ScanResult> scan;
    std::shared_ptr<dupli::ClassificationResult> classification;
    std::shared_ptr<dupli::Report> report;
    std::shared_ptr<dupli::ActionPlan> plan;
    std::shared_ptr<dupli::ExecutionReport> execution;
    std::shared_ptr<dupli::UndoReport> undo;
    std::shared_ptr<dupli::RecoveryReport> recovery;
    /// WebP-to-PNG conversion activity for the workspace log and the popup.
    std::vector<std::string> webp_log;
    std::vector<std::string> webp_backup_dirs;
};

// Progress snapshot for a scan. The worker first estimates how many files and
// folders are under the chosen roots, then reports completed entries and
// hashed files so the page can show a real percentage instead of an endless
// pulsing bar. All fields are plain data so they can cross the event queue.
struct ScanProgressUpdate {
    enum class Stage { Estimating, Scanning, Hashing, Finishing };
    Stage stage = Stage::Estimating;
    size_t files_estimated = 0;
    size_t folders_estimated = 0;
    size_t entries_done = 0;
    size_t entries_total = 0;
    size_t files_done = 0;
    int percent = 0;
    std::string path;
};

wxDECLARE_EVENT(EVT_DUPLI_OPERATION_DONE, wxThreadEvent);
/// Carries a std::shared_ptr<ScanProgressUpdate> payload.
wxDECLARE_EVENT(EVT_DUPLI_OPERATION_PROGRESS, wxThreadEvent);

// Runs one operation on a worker thread and posts EVT_DUPLI_OPERATION_DONE to the
// sink. Workers never touch widgets: all UI work happens in the event handler.
//
// Cancellation is cooperative. A scan checks the flag between phases; an
// execution checks it before the first mutation so a mutation is never abandoned
// halfway because the user pressed Cancel.
class OperationThread : public wxThread {
public:
    OperationThread(wxEvtHandler* sink, OperationRequest request);
    ~OperationThread() override = default;

    ExitCode Entry() override;
    void Cancel() {
        m_cancel.store(true);
        m_pauseCv.notify_all();
    }

    /// Cooperative pause: the worker blocks at the next progress callback so no
    /// file is left half-analysed.
    void Pause() { m_paused.store(true); }
    void Resume() {
        {
            std::lock_guard<std::mutex> lock(m_pauseMutex);
            m_paused.store(false);
        }
        m_pauseCv.notify_all();
    }
    bool is_paused() const { return m_paused.load(); }

private:
    void run(OperationResult& outcome);
    void wait_if_paused();

    wxEvtHandler* m_sink;
    OperationRequest m_request;
    std::atomic<bool> m_cancel{false};
    std::atomic<bool> m_paused{false};
    std::mutex m_pauseMutex;
    std::condition_variable m_pauseCv;
};

} // namespace gui
} // namespace dupli
