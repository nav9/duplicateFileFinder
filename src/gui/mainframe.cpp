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
#include <wx/scrolwin.h>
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

    // Every tab lives inside a two-axis scrolled host so content that is wider
    // or taller than the window can still be reached with scrollbars.
    auto make_host = [this]() {
        auto* host = new wxScrolledWindow(m_notebook, wxID_ANY, wxDefaultPosition,
                                          wxDefaultSize, wxVSCROLL | wxHSCROLL);
        host->SetScrollRate(12, 12);
        host->SetMinSize(wxSize(200, 160));
        theme::preserve_scroll_position(host);
        host->Bind(wxEVT_SIZE, [host](wxSizeEvent& event) {
            event.Skip();
            host->CallAfter([host] {
                host->Layout();
                host->FitInside();
            });
        });
        return host;
    };
    auto finish_host = [this](wxScrolledWindow* host, wxWindow* page, const wxString& label,
                              bool selected) {
        auto* hostSizer = new wxBoxSizer(wxVERTICAL);
        hostSizer->Add(page, 1, wxEXPAND);
        host->SetSizer(hostSizer);
        m_notebook->AddPage(host, label, selected);
        host->Layout();
        host->FitInside();
    };

    wxScrolledWindow* scanHost = make_host();
    m_scanTab = new ScanTab(scanHost);
    finish_host(scanHost, m_scanTab, "Duplicate Files", true);

    wxScrolledWindow* sentencesHost = make_host();
    m_sentencesTab = new UniqueSentencesTab(sentencesHost);
    finish_host(sentencesHost, m_sentencesTab, "Unique Sentences", false);

    wxScrolledWindow* uselessHost = make_host();
    m_uselessTab = new UselessFilesTab(uselessHost);
    finish_host(uselessHost, m_uselessTab, "Useless Files", false);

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
        "  1. Select the folders to search and (for move/copy operations) the destination folder.\n"
        "  2. Open Options to choose what to search, what De-duplicate does, perceptual "
        "matching, and optional WebP conversion. Every option has a small help icon at the "
        "right of its row that explains it in plain language.\n"
        "  3. Press \"Search for duplicates\". The play/pause button pauses a running search, "
        "and Close warns if a task is still running.\n"
        "  4. Results are colour coded: green is the suggested copy to keep, orange a duplicate "
        "or visually similar image, blue a unique file, red an unreadable entry.\n"
        "  5. Use the search box and category selector to filter results. Every result set has "
        "a \"View\" button at its right edge; clicking a file path also opens Duplicate "
        "details with embedded previews. For image files (including WebP), hovering the "
        "mouse over the path shows a small floating thumbnail.\n"
        "  6. Untick anything that must not be de-duplicated. In Duplicate details, tick or "
        "untick copies, choose which copy to keep, then press De-duplicate. \"Ignore these\" "
        "closes the window and unticks that whole group in the results.\n"
        "  7. \"De-duplicate\" applies the chosen operation only to the ticked entries after "
        "confirmation. Undo appears when this workspace has completed changes to reverse.\n"
        "  8. Lists keep their selected-row highlight, and scrolled sections remember their "
        "scroll position when focus moves away and returns.\n\n"
        "Perceptual matching (visually similar images)\n"
        "  * Perceptual matching is OFF by default. Tick it in Options to find images that look "
        "similar even when they are not byte-identical. It runs only when ticked.\n"
        "  * By default the larger image is suggested as the copy to keep when sizes differ; "
        "Options can prefer the smaller image instead.\n"
        "  * Choose a hash grid size of 8, 16, 24, 32, 48, 64, 96, 128, a Custom size above 32 "
        "(using the - and + buttons), or Actual image size. Actual image size hashes the "
        "smaller image at its real pixel size and resizes the larger image in memory first; "
        "it is computationally expensive.\n"
        "  * \"Preview and test...\" lets you load two or more images (PNG, JPEG, BMP, GIF, "
        "TIFF, WebP) and see their hashes at each grid size, including actual image size. "
        "It shows MATCH in green and NO MATCH in red. The sample explanation collapses when "
        "you load images and can be reopened with \"Show sample\". The preview is fully "
        "scrollable in both directions.\n"
        "  * Visually similar images appear in their own section immediately after Duplicate "
        "files, are removed from the Unique files list, have checkboxes for de-duplication, "
        "and open Duplicate details with image previews.\n\n"
        "WebP images\n"
        "  * Options has an unchecked-by-default choice to convert WebP files to PNG "
        "automatically during a search. The original WebP is moved into a webp_bkp folder "
        "beside it and a PNG copy is saved in its place. Every step is written to the "
        "application log and the workspace log, and a dialog at the end lists the webp_bkp "
        "backup folders. If conversion fails the original WebP is restored.\n\n"
        "Workspaces\n"
        "  * A workspace stores folders, destination, options, text sources, quarantine "
        "history and the undo journal. It saves as you change it and the most recent one "
        "opens automatically.\n"
        "  * \"Workspace...\" lets you open, create or delete a workspace and save a report.\n"
        "  * Folder lists in Select folders and Useless Files let you double-click a path to "
        "edit it; Enter accepts only an existing folder, otherwise an error appears and the "
        "previous valid path is kept.\n\n"
        "Unique Sentences tab\n"
        "  * Add text files or pasted text. The comparison runs automatically when you close "
        "the source dialog.\n"
        "  * Each comparison option has a help icon that explains it. By default each "
        "non-empty line is one sentence; custom start/end markers can group several lines "
        "into one sentence.\n"
        "  * Click a result to preview the sentence and every occurrence and source. \"View "
        "result\" opens the unique sentences in an editable window with copy and save.\n\n"
        "Useless Files tab\n"
        "  * Choose folders and a file policy, then scan. Matches are listed pre-selected; "
        "untick anything to keep. Every checkbox has a help icon.\n"
        "  * When a scan finishes, the full message and every warning are shown in a dialog "
        "and written to the log, so warnings are never cut off by an ellipsis.\n"
        "  * Quarantine moves matches to a folder you choose, preserving relative paths and "
        "never overwriting. \"Undo quarantined...\" restores individual files.\n\n"
        "Settings tab\n"
        "  * Confirmation prompts, multithreading (on by default), diagnostic logging (on by "
        "default), how many rotated log files to retain, and the workspace folder can be "
        "changed here. The page adjusts with the window size and scrolls in both directions "
        "when needed.\n"
        "  * With multithreading enabled the program inspects each selected folder's storage "
        "medium: SSDs, NVMe drives, network shares and RAM disks use a worker pool, while "
        "spinning HDDs and unidentifiable devices stay single-threaded. Untick the option to "
        "force single-threaded processing everywhere.\n\n"
        "Safety\n"
        "  * Nothing is deleted. Duplicates are moved or copied, never removed.\n"
        "  * Every source is re-hashed immediately before it is touched; a changed file is "
        "refused. An existing destination file is never overwritten.\n"
        "  * Incomplete searches never claim that a file is unique; read the full warning "
        "message and unreadable-entry list before acting.\n"
        "  * Dialog box Close buttons are not repeated at the bottom: use the window title "
        "bar close control or Escape.";
    wxMessageBox(text, "How to use Duplicate Manager", wxOK | wxICON_INFORMATION, this);
}

} // namespace gui
} // namespace dupli
