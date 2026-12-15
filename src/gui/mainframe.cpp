#include "dupli/gui/mainframe.hpp"

#include "dupli/gui/app_icon.hpp"
#include "dupli/gui/platform_paths.hpp"
#include "dupli/gui/scan_tab.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/gui/settings_tab.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/unique_sentences_tab.hpp"
#include "dupli/gui/useless_files_tab.hpp"
#include "dupli/gui/workspace.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/msgdlg.h>
#include <wx/utils.h>
#include <wx/version.h>

#include <cstdlib>

namespace dupli {
namespace gui {

namespace {

enum {
    ID_OPEN_WORKSPACE_FOLDER = wxID_HIGHEST + 100,
    ID_USAGE_HELP,
};

} // namespace

DupliMainFrame::DupliMainFrame(const wxString& title)
    : wxFrame(nullptr, wxID_ANY, title, wxDefaultPosition, wxSize(1000, 720)) {
    dupli::gui::PlatformPaths::ensure_directories_exist();
    SetBackgroundColour(theme::kWindowBg);
    SetMinSize(wxSize(780, 540));
    SetIcon(dupli::gui::app_icon());

    create_menu_bar();
    create_tabs();

    CreateStatusBar(2);
    SetStatusText("Ready. Choose folders on the Duplicate Files tab to begin.", 0);
    const WorkspaceState recent = WorkspaceStore::most_recent();
    SetStatusText("Workspace: " + fromUtf8(recent.name), 1);
    if (auto* bar = GetStatusBar()) bar->SetBackgroundColour(theme::kPanelBg);

    Bind(wxEVT_CLOSE_WINDOW, &DupliMainFrame::on_close, this);
    Centre();
}

void DupliMainFrame::create_menu_bar() {
    auto* fileMenu = new wxMenu();
    fileMenu->Append(ID_OPEN_WORKSPACE_FOLDER, "Open workspace folder",
                     "Open the folder that holds workspace files and undo journals");
    fileMenu->AppendSeparator();
    fileMenu->Append(wxID_EXIT, "Exit", "Close the application");

    auto* helpMenu = new wxMenu();
    helpMenu->Append(ID_USAGE_HELP, "How to use this program",
                     "What each tab does and how the safety checks work");
    helpMenu->Append(wxID_ABOUT, "About", "Version and build information");

    auto* menuBar = new wxMenuBar();
    menuBar->Append(fileMenu, "&File");
    menuBar->Append(helpMenu, "&Help");
    SetMenuBar(menuBar);

    Bind(wxEVT_MENU, &DupliMainFrame::on_exit, this, wxID_EXIT);
    Bind(wxEVT_MENU, &DupliMainFrame::on_about, this, wxID_ABOUT);
    Bind(wxEVT_MENU, &DupliMainFrame::on_usage_help, this, ID_USAGE_HELP);
    Bind(wxEVT_MENU, &DupliMainFrame::on_open_workspace_folder, this, ID_OPEN_WORKSPACE_FOLDER);
}

void DupliMainFrame::create_tabs() {
    m_notebook = new wxNotebook(this, wxID_ANY);
    m_notebook->SetBackgroundColour(theme::kWindowBg);
    m_notebook->SetForegroundColour(theme::kText);

    m_scanTab = new ScanTab(m_notebook);
    m_notebook->AddPage(m_scanTab, "Duplicate Files", true);

    m_sentencesTab = new UniqueSentencesTab(m_notebook);
    m_notebook->AddPage(m_sentencesTab, "Unique Sentences");

    m_uselessTab = new UselessFilesTab(m_notebook);
    m_notebook->AddPage(m_uselessTab, "Useless Files");

    m_settingsTab = new SettingsTab(m_notebook, [this]() {
        if (m_scanTab) m_scanTab->reload_settings();
        if (m_sentencesTab) m_sentencesTab->reload_settings();
        if (m_uselessTab) m_uselessTab->reload_settings();
    });
    m_notebook->AddPage(m_settingsTab, "Settings");

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(m_notebook, 1, wxEXPAND);
    SetSizer(sizer);

    // One workspace drives every tab: opening another one in Duplicate Files
    // repopulates the sentence and useless-file pages too.
    m_scanTab->set_workspace_listener([this](const WorkspaceState& workspace) {
        if (m_sentencesTab) m_sentencesTab->apply_workspace(workspace);
        if (m_uselessTab) m_uselessTab->apply_workspace(workspace);
        SetStatusText("Workspace: " + fromUtf8(workspace.name), 1);
    });

    if (const char* start = std::getenv("DUPLI_GUI_START_TAB")) {
        const long index = std::strtol(start, nullptr, 10);
        if (index >= 0 && index < static_cast<long>(m_notebook->GetPageCount())) {
            m_notebook->SetSelection(static_cast<size_t>(index));
        }
    }
}

bool DupliMainFrame::has_running_task() const {
    return (m_scanTab && m_scanTab->is_busy()) || (m_sentencesTab && m_sentencesTab->is_busy()) ||
           (m_uselessTab && m_uselessTab->is_busy());
}

void DupliMainFrame::on_close(wxCloseEvent& event) {
    if (has_running_task()) {
        wxMessageBox("An operation is still running.\n\nWait for it to finish, or stop/pause it on "
                     "its tab, before closing.",
                     "Please wait", wxOK | wxICON_INFORMATION, this);
        event.Veto();
        return;
    }
    event.Skip();
}

void DupliMainFrame::on_exit(wxCommandEvent&) { Close(); }

void DupliMainFrame::on_open_workspace_folder(wxCommandEvent&) {
    std::error_code error;
    std::filesystem::create_directories(WorkspaceStore::directory(), error);
    if (!wxLaunchDefaultApplication(wxFromPath(WorkspaceStore::directory()))) {
        wxMessageBox("Could not open " + wxFromPath(WorkspaceStore::directory()), "Open folder",
                     wxOK | wxICON_INFORMATION, this);
    }
}

void DupliMainFrame::on_about(wxCommandEvent&) {
    wxString text = "Duplicate Manager\n\n"
                    "Finds duplicate files by complete file content (BLAKE3), previews a plan, and "
                    "moves or copies only what you approve. Workspaces save the state of each "
                    "piece of work automatically, and every completed change can be undone.\n\n"
                    "The same engine is available headlessly as dupli_cli.\n\n";
    text += "wxWidgets " + wxString(wxVERSION_STRING);
    wxMessageBox(text, "About Duplicate Manager", wxOK | wxICON_INFORMATION, this);
}

void DupliMainFrame::on_usage_help(wxCommandEvent&) {
    const wxString text =
        "Duplicate Files tab\n"
        "  1. Select the folders to search and the destination for moved or copied files.\n"
        "  2. Set search options and the operation, then press \"Search for duplicates\".\n"
        "  3. Review the colour-coded results: green is the suggested copy to keep, orange a "
        "duplicate, blue a unique file, red an unreadable entry.\n"
        "  4. Untick anything that must not be de-duplicated, then press \"De-duplicate\".\n"
        "  5. The play/pause button pauses a running search; Undo appears when there is "
        "something to reverse.\n\n"
        "Workspaces\n"
        "  * A workspace stores folders, destination, options and the undo journal. It is saved as "
        "you change it and the most recent one opens automatically.\n"
        "  * \"Workspace...\" lets you open, create or delete a workspace and save a report.\n"
        "  * The workspace folder can be changed in Options or Settings.\n\n"
        "Safety\n"
        "  * Nothing is deleted. Duplicates are moved, never removed.\n"
        "  * Every source is re-hashed immediately before it is touched; a changed file is refused.\n"
        "  * An existing destination file is never overwritten; a free name is chosen.\n"
        "  * Incomplete searches never claim that a file is unique.\n\n"
        "Unique Sentences tab\n"
        "  * Add text files or pasted text. The comparison runs automatically when you close the "
        "source dialog.\n"
        "  * By default each non-empty line is one sentence. Custom start/end markers can group "
        "several lines into one sentence.\n"
        "  * Click a result to see every occurrence and its source. \"View result\" opens the unique "
        "sentences in an editable window with copy and save.\n\n"
        "Useless Files tab\n"
        "  * Choose folders and a file policy, then scan. Matches are listed pre-selected; untick "
        "anything to keep.\n"
        "  * Quarantine moves them to a folder you choose, preserving relative paths and never "
        "overwriting.\n"
        "  * \"Undo quarantined...\" restores individual files that this workspace quarantined.";
    wxMessageBox(text, "How to use Duplicate Manager", wxOK | wxICON_INFORMATION, this);
}

} // namespace gui
} // namespace dupli
