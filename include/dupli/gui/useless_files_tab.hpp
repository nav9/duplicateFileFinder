#pragma once

#include <wx/wx.h>
#include <wx/button.h>
#include <wx/checklst.h>
#include <wx/gauge.h>
#include <wx/panel.h>
#include <wx/stattext.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "dupli/gui/workspace.hpp"
#include "dupli/useless_files.hpp"

namespace dupli {
namespace gui {

class AsyncTask;
class CheckRowList;
class OperationThread;

// Useless Files: find generated cache/metadata files and move the ones the user
// ticks into a quarantine folder.
//
// Nothing is deleted. Selected files go through the shared planner, validator
// and executor, so each source is re-hashed before the move and every move is
// journaled for undo. The workspace also keeps a per-file history so individual
// quarantined files can be restored later.
class UselessFilesTab : public wxPanel {
public:
    explicit UselessFilesTab(wxWindow* parent);
    ~UselessFilesTab() override;

    bool is_busy() const { return m_busy; }
    void reload_settings();
    void apply_workspace(const WorkspaceState& workspace);

private:
    /// Pause/stop gate shared with the worker. The scanner waits on it between
    /// entries, so pausing never interrupts a file mid-read.
    struct ScanGate {
        std::atomic<bool> paused{false};
        std::atomic<bool> cancelled{false};
        std::mutex mutex;
        std::condition_variable condition;

        void wait() {
            std::unique_lock<std::mutex> lock(mutex);
            condition.wait(lock, [this] { return !paused.load() || cancelled.load(); });
        }
        void pause() {
            paused.store(true);
        }
        void resume() {
            {
                std::lock_guard<std::mutex> lock(mutex);
                paused.store(false);
            }
            condition.notify_all();
        }
        void cancel() {
            cancelled.store(true);
            condition.notify_all();
        }
    };

    struct ScanOutcome {
        bool ok = false;
        bool cancelled = false;
        std::string error;
        dupli::UselessFileScanResult result;
    };
    struct PlanOutcome {
        bool ok = false;
        std::string error;
        std::shared_ptr<dupli::ActionPlan> plan;
    };
    enum class Pending { None, Scan, Plan };

    void create_controls();
    void on_select_folders(wxCommandEvent& event);
    void on_file_policy(wxCommandEvent& event);
    void on_scan(wxCommandEvent& event);
    void on_pause(wxCommandEvent& event);
    void on_stop(wxCommandEvent& event);
    void on_select_all(wxCommandEvent& event);
    void on_select_none(wxCommandEvent& event);
    void on_quarantine(wxCommandEvent& event);
    void on_undo_history(wxCommandEvent& event);
    void on_task_done(wxThreadEvent& event);
    void on_operation_done(wxThreadEvent& event);
    void on_progress(wxThreadEvent& event);

    std::vector<std::string> selected_patterns() const;
    std::vector<std::filesystem::path> roots() const;
    void apply_scan();
    void update_controls();
    void update_selection_summary();
    void persist_workspace();
    void set_status(const wxString& text, bool error = false);

    WorkspaceState m_workspace;
    std::vector<bool> m_presetEnabled;
    std::string m_customPatterns;
    bool m_includeHidden = true;
    bool m_crossBoundaries = false;
    std::string m_destination;

    wxButton* m_selectFolders = nullptr;
    wxButton* m_policyButton = nullptr;
    wxButton* m_scan = nullptr;
    wxButton* m_pause = nullptr;
    wxButton* m_stop = nullptr;
    wxButton* m_selectAll = nullptr;
    wxButton* m_selectNone = nullptr;
    wxButton* m_quarantine = nullptr;
    wxButton* m_undoHistory = nullptr;
    CheckRowList* m_matches = nullptr;
    wxStaticText* m_status = nullptr;
    wxStaticText* m_selectionSummary = nullptr;
    wxGauge* m_gauge = nullptr;

    std::shared_ptr<ScanOutcome> m_outcome;
    std::shared_ptr<PlanOutcome> m_planOutcome;
    Pending m_pending = Pending::None;
    std::shared_ptr<ScanGate> m_gate = std::make_shared<ScanGate>();
    AsyncTask* m_task = nullptr;
    OperationThread* m_operation = nullptr;
    bool m_busy = false;
    bool m_rescanAfterExecute = false;
};

} // namespace gui
} // namespace dupli
