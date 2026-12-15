#pragma once

#include <wx/wx.h>
#include <wx/notebook.h>

namespace dupli {
namespace gui {

class ScanTab;
class SettingsTab;
class UniqueSentencesTab;
class UselessFilesTab;

// Main window: a tab row mapping one-to-one onto the program's capabilities.
//
//  * Duplicate Files - search, review, de-duplicate (workspace-backed)
//  * Unique Sentences - exact sentence de-duplication across text sources
//  * Useless Files    - OS cache/thumbnail cleanup into a quarantine folder
//  * Settings         - global user configuration
//
// Undo and Resume live in the tab that owns the work; there is no separate
// Task History page. All destructive work happens behind the same core API the
// CLI uses, on worker threads. The frame refuses to close while an operation is
// running so no worker can post a result to a destroyed window.
class DupliMainFrame : public wxFrame {
public:
    explicit DupliMainFrame(const wxString& title);

    bool has_running_task() const;

private:
    void create_menu_bar();
    void create_tabs();
    void on_close(wxCloseEvent& event);
    void on_exit(wxCommandEvent& event);
    void on_about(wxCommandEvent& event);
    void on_usage_help(wxCommandEvent& event);
    void on_open_workspace_folder(wxCommandEvent& event);

    wxNotebook* m_notebook = nullptr;
    ScanTab* m_scanTab = nullptr;
    UniqueSentencesTab* m_sentencesTab = nullptr;
    UselessFilesTab* m_uselessTab = nullptr;
    SettingsTab* m_settingsTab = nullptr;
};

} // namespace gui
} // namespace dupli
