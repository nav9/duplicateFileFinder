#pragma once

#include <wx/wx.h>
#include <wx/button.h>
#include <wx/gauge.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/timer.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dupli/gui/operation_thread.hpp"
#include "dupli/gui/result_view.hpp"
#include "dupli/gui/workspace.hpp"

namespace dupli {
namespace gui {

// The "Duplicate Files" workbench: choose folders and a destination, search,
// review the findings, and de-duplicate the ticked entries.
//
// Everything the user configures lives in a workspace, which is written as it
// changes and reloaded automatically on the next start. The toolbar follows the
// user's journey: configure, search, then de-duplicate. Undo and Resume appear
// only when they have something to do.
class ScanTab : public wxPanel {
public:
    explicit ScanTab(wxWindow* parent);
    ~ScanTab() override;

    bool is_busy() const { return m_busy; }

    /// Re-read global defaults (called after the Settings tab saves).
    void reload_settings();

    /// Apply a workspace chosen elsewhere (the main frame forwards this to the
    /// other tabs so every page shows the same work).
    void apply_workspace(const WorkspaceState& workspace);

    /// Called when this tab switches to another workspace.
    void set_workspace_listener(std::function<void(const WorkspaceState&)> listener) {
        m_workspaceListener = std::move(listener);
    }

private:
    void create_controls();
    void create_toolbar(wxBoxSizer* outer);

    void on_select_folders(wxCommandEvent& event);
    void on_options(wxCommandEvent& event);
    void on_scan(wxCommandEvent& event);
    void on_pause(wxCommandEvent& event);
    void on_workspace(wxCommandEvent& event);
    void on_de_duplicate(wxCommandEvent& event);
    void on_undo(wxCommandEvent& event);
    void on_resume(wxCommandEvent& event);
    void on_operation_done(wxThreadEvent& event);
    void on_progress(wxThreadEvent& event);
    void on_pulse(wxTimerEvent& event);

    void start_operation(OperationRequest request, const wxString& status, bool cancellable,
                         bool isScan);
    void finish_operation();
    void refresh_controls();
    void refresh_status();
    void load_workspace();
    void persist_workspace();
    bool journal_has_undoable() const;
    bool journal_has_interrupted() const;
    void start_dedupe(std::vector<DuplicateGroup> groups, std::vector<ScannedEntry> uniqueFiles);
    void begin_execute(const std::shared_ptr<ActionPlan>& plan);
    std::vector<std::filesystem::path> roots() const;
    std::filesystem::path destination() const;
    ActionMode selected_mode() const;
    void set_status(const wxString& text, bool error = false);
    void mark_results_stale(const wxString& reason);

    WorkspaceState m_workspace;
    std::function<void(const WorkspaceState&)> m_workspaceListener;

    wxButton* m_selectFolders = nullptr;
    wxButton* m_optionsButton = nullptr;
    wxButton* m_scanButton = nullptr;
    wxButton* m_pauseButton = nullptr;
    wxButton* m_workspaceButton = nullptr;
    wxButton* m_deDuplicateButton = nullptr;
    wxButton* m_undoButton = nullptr;
    wxButton* m_resumeButton = nullptr;

    wxGauge* m_gauge = nullptr;
    wxStaticText* m_status = nullptr;
    ResultView* m_resultView = nullptr;

    OperationThread* m_thread = nullptr;
    bool m_busy = false;
    bool m_cancellable = false;
    bool m_paused = false;
    bool m_jobIsScan = false;
    bool m_results_stale = false;
    bool m_rescanAfterExecute = false;
    bool m_scanSilent = false;
    wxTimer m_pulseTimer;

    std::shared_ptr<ScanResult> m_scan;
    std::shared_ptr<ClassificationResult> m_classification;
    std::shared_ptr<Report> m_report;
};

} // namespace gui
} // namespace dupli
