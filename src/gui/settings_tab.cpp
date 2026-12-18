#include "dupli/gui/settings_tab.hpp"

#include "dupli/gui/file_dialog_helper.hpp"
#include "dupli/gui/logger.hpp"
#include "dupli/gui/platform_paths.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/workspace.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/wrapsizer.h>
#include <wx/utils.h>

#include <algorithm>
#include <string>
#include <utility>

namespace dupli {
namespace gui {

namespace {

constexpr int kMinBufferSize = 4096;
constexpr int kMaxBufferSize = 16 * 1024 * 1024;
constexpr int kLabelWidth = 330;
constexpr int kSpinWidth = 170;

constexpr size_t kMaxLogBytesToShow = 512 * 1024;
constexpr size_t kMaxLogLinesToShow = 5000;

std::string ascii_lower(std::string text) {
    for (char& character : text) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return text;
}

/// Log viewer with level and substring filtering. Clearing the log never touches
/// workspaces or their undo journals.
class LogViewerDialog : public wxDialog {
public:
    explicit LogViewerDialog(wxWindow* parent)
        : wxDialog(parent, wxID_ANY, "Application log", wxDefaultPosition, wxSize(920, 620),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::hint(this, wxFromPath(Logger::getInstance().log_path())), 0,
                   wxALL | wxEXPAND, 8);

        auto* row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, "Minimum level:"), 0,
                 wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        m_level = new wxChoice(this, wxID_ANY);
        for (const char* name : {"All", "Trace", "Debug", "Info", "Warning", "Error", "Critical"}) {
            m_level->Append(fromUtf8(name));
        }
        m_level->SetSelection(0);
        row->Add(m_level, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
        row->Add(new wxStaticText(this, wxID_ANY, "Contains:"), 0,
                 wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        m_search = new wxTextCtrl(this, wxID_ANY);
        m_search->SetHint("substring filter");
        row->Add(m_search, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        auto* clear = new wxButton(this, wxID_ANY, "Clear log...");
        row->Add(clear, 0);
        outer->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT, 8);

        m_view = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
        theme::apply_field(m_view);
        outer->Add(m_view, 1, wxEXPAND | wxALL, 8);

        m_info = theme::hint(this);
        outer->Add(m_info, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 8);
        // No bottom Close button: the dialog title bar already closes it.
        SetSizer(outer);
        SetEscapeId(wxID_CANCEL);
        theme::apply_dark_labels(this);

        m_level->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { refresh_view(); });
        m_search->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refresh_view(); });
        clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (wxMessageBox("Delete the contents of the application log?\n\nWorkspaces and their "
                             "undo journals are not affected.",
                             "Clear log", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) !=
                wxYES) {
                return;
            }
            (void)Logger::getInstance().clear();
            refresh_view();
        });
        refresh_view();
    }

private:
    void refresh_view() {
        const std::string content =
            read_log_tail(Logger::getInstance().log_path(), kMaxLogBytesToShow);
        const int level_index = m_level->GetSelection();
        LogLevel minimum = LogLevel::Trace;
        bool filter_level = level_index > 0;
        if (filter_level) {
            const char* names[] = {"Trace", "Debug", "Info", "Warning", "Error", "Critical"};
            parse_log_level(names[std::min(level_index - 1, 5)], minimum);
        }
        const std::string needle = ascii_lower(toUtf8(m_search->GetValue().Strip(wxString::both)));

        std::string shown;
        size_t lines = 0;
        size_t total = 0;
        size_t line_start = 0;
        while (line_start <= content.size()) {
            const size_t newline = content.find('\n', line_start);
            const size_t line_end = newline == std::string::npos ? content.size() : newline;
            const std::string line = content.substr(line_start, line_end - line_start);
            if (!line.empty()) {
                ++total;
                bool keep = true;
                if (filter_level) {
                    const size_t open = line.find('[');
                    const size_t close = line.find(']', open == std::string::npos ? 0 : open);
                    LogLevel level = LogLevel::Info;
                    if (open == std::string::npos || close == std::string::npos ||
                        !parse_log_level(line.substr(open + 1, close - open - 1), level)) {
                        keep = false;
                    } else if (static_cast<int>(level) < static_cast<int>(minimum)) {
                        keep = false;
                    }
                }
                if (keep && !needle.empty() && ascii_lower(line).find(needle) == std::string::npos) {
                    keep = false;
                }
                if (keep && lines < kMaxLogLinesToShow) {
                    shown += line;
                    shown += '\n';
                    ++lines;
                }
            }
            if (newline == std::string::npos) break;
            line_start = newline + 1;
        }

        m_view->SetValue(fromUtf8(shown));
        m_info->SetLabel(Logger::getInstance().enabled()
                             ? wxString::Format("Showing %zu of %zu line(s).", lines, total)
                             : "Logging is disabled; existing entries are shown.");
    }

    wxChoice* m_level = nullptr;
    wxTextCtrl* m_search = nullptr;
    wxTextCtrl* m_view = nullptr;
    wxStaticText* m_info = nullptr;
};

} // namespace

SettingsTab::SettingsTab(wxWindow* parent, std::function<void()> on_saved)
    : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                       wxVSCROLL | wxHSCROLL),
      m_onSaved(std::move(on_saved)) {
    theme::apply_page(this);
    SetScrollRate(12, 12);
    create_controls();
    load_controls();
}

size_t SettingsTab::add_section(wxBoxSizer* outer, const wxString& title) {
    Section section;
    section.heading = new wxStaticText(this, wxID_ANY, title);
    section.heading->SetFont(theme::section_font(this));
    section.heading->SetForegroundColour(theme::kText);
    section.line = new wxStaticLine(this, wxID_ANY);
    section.sizer = new wxBoxSizer(wxVERTICAL);

    outer->Add(section.heading, 0, wxLEFT | wxRIGHT | wxTOP, 16);
    outer->Add(section.line, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 12);
    outer->Add(section.sizer, 0, wxEXPAND | wxLEFT | wxRIGHT, 28);

    m_sections.push_back(std::move(section));
    return m_sections.size() - 1;
}

wxCheckBox* SettingsTab::add_check_row(size_t section, const wxString& label,
                                       const wxString& help) {
    auto& target = m_sections[section];
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* check = new wxCheckBox(this, wxID_ANY, label);
    row->Add(check, 0, wxALIGN_CENTER_VERTICAL);
    if (!help.empty()) {
        auto* helpButton = theme::help_button(this, label, help, wxSize(20, 20));
        helpButton->SetName("Help: " + label);
        row->Add(helpButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
    }
    row->AddStretchSpacer(1);
    target.sizer->Add(row, 0, wxEXPAND | wxTOP | wxBOTTOM, 6);
    return check;
}

wxWindow* SettingsTab::add_value_row(size_t section, const wxString& label,
                                     std::function<wxWindow*()> make_control) {
    auto& target = m_sections[section];
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* text = new wxStaticText(this, wxID_ANY, label);
    text->SetMinSize(wxSize(kLabelWidth, -1));
    text->SetForegroundColour(theme::kText);
    wxWindow* control = make_control();
    row->Add(text, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    row->Add(control, 0, wxALIGN_CENTER_VERTICAL);
    row->AddStretchSpacer(1);
    target.sizer->Add(row, 0, wxEXPAND | wxTOP | wxBOTTOM, 6);
    return control;
}

void SettingsTab::add_note(wxBoxSizer* outer, const wxString& text) {
    auto* note = theme::hint(this, text);
    m_wrappedNotes.push_back(note);
    outer->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 28);
}

void SettingsTab::create_controls() {
    auto* outer = new wxBoxSizer(wxVERTICAL);

    theme::add_page_header(
        this, outer, "Settings",
        "Saved atomically and applied to operations started after saving. Folders, destinations, "
        "patterns and sentence rules belong to each workspace and are edited in the tab that uses "
        "them.");

    // --- General -----------------------------------------------------------
    const size_t general = add_section(outer, "General");
    m_confirmations = add_check_row(
        general, "Ask for confirmation before applying a de-duplication plan",
        "When ticked, the program asks you to confirm before it moves or copies any duplicate "
        "files. You see how many files will change and where they go before anything happens.");
    add_note(outer, "The plan is always built and counted before anything changes. This extra "
                    "confirmation shows the action count, operation and destination so a plan is "
                    "never applied by a stray click.");

    m_multithreading = add_check_row(
        general, "Use multithreading when the storage medium supports it",
        "When ticked (default), the program inspects each selected folder's storage medium. On an "
        "SSD, NVMe, network share or RAM disk it uses several worker threads for folder traversal, "
        "file hashing, tree fingerprinting and image perceptual hashing. On a spinning HDD or an "
        "unidentifiable device it automatically uses one thread to avoid disk head thrashing. "
        "Untick this box to always use a single thread.");
    add_note(outer, "Multithreading is enabled by default and is chosen automatically per scan: "
                    "parallel worker threads are used only where the storage medium benefits from "
                    "them. Disabling this option forces sequential processing everywhere.");

    m_hashBuffer = static_cast<wxSpinCtrl*>(add_value_row(
        general, "Hash read buffer (bytes)",
        [this]() {
            auto* spin = new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                        wxSize(kSpinWidth, -1), wxSP_ARROW_KEYS, kMinBufferSize,
                                        kMaxBufferSize, 65536);
            spin->SetToolTip("Larger buffers read faster but use more memory");
            return spin;
        }));
    add_note(outer, "How many bytes are read at once while hashing. 64 KiB is a good default; "
                    "larger values are faster on very large files and use more memory. Allowed "
                    "range: 4 KiB - 16 MiB.");

    // --- Application log ---------------------------------------------------
    const size_t logs = add_section(outer, "Application log");
    m_loggingEnabled = add_check_row(    logs, "Write a diagnostic application log",
        "When ticked, the program keeps a text log of what it did to help find problems. The "
        "log is not needed for Undo and never contains your file contents or passwords. It is on "
        "by default; untick it if you do not want the program to write it.");
    add_note(outer, "Logging is for troubleshooting only. It never replaces a workspace or its "
                    "undo journal, and turning it off does not affect undo.");

    m_logLevel = static_cast<wxChoice*>(add_value_row(
        logs, "Minimum level",
        [this]() {
            auto* choice = new wxChoice(this, wxID_ANY);
            for (const char* level : {"Trace", "Debug", "Info", "Warning", "Error", "Critical"}) {
                choice->Append(fromUtf8(level));
            }
            choice->SetMinSize(wxSize(150, -1));
            return choice;
        }));
    add_note(outer, "Entries below this severity are not written. Info is normally enough; use "
                    "Debug when reporting a problem.");

    m_logMaxSizeKb = static_cast<wxSpinCtrl*>(add_value_row(
        logs, "Rotate at (KiB)",
        [this]() {
            return new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                  wxSize(kSpinWidth, -1), wxSP_ARROW_KEYS, 64, 1048576, 10240);
        }));
    add_note(outer, "The log rotates when it reaches this size, so it cannot grow without bound.");

    m_logMaxFiles = static_cast<wxSpinCtrl*>(add_value_row(
        logs, "Retain these many rotated files",
        [this]() {
            return new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                  wxSize(kSpinWidth, -1), wxSP_ARROW_KEYS, 1, 50, 5);
        }));
    add_note(outer, "How many old log files are retained after rotation.");

    auto* viewLog = static_cast<wxButton*>(add_value_row(
        logs, "Read the log inside the program",
        [this]() {
            auto* button = new wxButton(this, wxID_ANY, "View log...");
            button->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                LogViewerDialog dialog(this);
                dialog.ShowModal();
            });
            return button;
        }));
    viewLog->SetToolTip("Read, filter and clear the log without leaving the program");

    // --- Workspace ---------------------------------------------------------
    const size_t workspace = add_section(outer, "Workspace");
    auto* choose = static_cast<wxButton*>(add_value_row(
        workspace, "Workspace folder",
        [this]() {
            auto* button = new wxButton(this, wxID_ANY, "Choose folder...");
            button->Bind(wxEVT_BUTTON, &SettingsTab::on_choose_workspace, this);
            return button;
        }));
    choose->SetToolTip("Where workspace files and their undo journals are stored");
    add_note(outer, "A workspace remembers the folders, destination, policies and undo journal of "
                    "one piece of work, and is opened automatically next time. Changing this "
                    "folder affects new workspaces; existing ones stay where they are.");

    // --- Locations ---------------------------------------------------------
    const size_t locations = add_section(outer, "Locations");
    m_paths = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_paths->SetForegroundColour(theme::kMuted);
    auto* locationRow = new wxBoxSizer(wxHORIZONTAL);
    locationRow->Add(m_paths, 1, wxEXPAND);
    m_sections[locations].sizer->Add(locationRow, 0, wxEXPAND | wxTOP | wxBOTTOM, 6);
    add_note(outer, "Where this program keeps its settings, workspaces and log. Nothing here is "
                    "inside the folders you scan unless you choose that.");

    // --- Actions -----------------------------------------------------------
    // A wrap sizer keeps all action buttons inside the visible width when the
    // window is made smaller; they flow onto a second row instead of clipping.
    auto* buttonRow = new wxWrapSizer(wxHORIZONTAL);
    auto* saveButton = theme::primary_button(this, wxID_SAVE, "Save settings");
    auto* resetButton = theme::secondary_button(this, wxID_ANY, "Reset to defaults");
    auto* openConfig = new wxButton(this, wxID_ANY, "Open settings folder");
    auto* openWorkspaces = new wxButton(this, wxID_ANY, "Open workspace folder");
    auto* openLog = new wxButton(this, wxID_ANY, "Open log folder");
    buttonRow->Add(saveButton, 0, wxRIGHT | wxBOTTOM, 8);
    buttonRow->Add(resetButton, 0, wxRIGHT | wxBOTTOM, 16);
    buttonRow->Add(openConfig, 0, wxRIGHT | wxBOTTOM, 8);
    buttonRow->Add(openWorkspaces, 0, wxRIGHT | wxBOTTOM, 8);
    buttonRow->Add(openLog, 0, wxRIGHT | wxBOTTOM, 8);
    outer->Add(buttonRow, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 16);

    m_feedback = new wxStaticText(this, wxID_ANY, wxEmptyString);
    m_feedback->SetForegroundColour(theme::kMuted);
    outer->Add(m_feedback, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 14);

    SetSizer(outer);
    theme::apply_dark_labels(this);
    theme::preserve_scroll_position(this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        CallAfter([this] {
            rewrap_for_width();
            Layout();
            FitInside();
        });
    });
    CallAfter([this] {
        rewrap_for_width();
        FitInside();
    });

    saveButton->Bind(wxEVT_BUTTON, &SettingsTab::on_save, this);
    resetButton->Bind(wxEVT_BUTTON, &SettingsTab::on_reset, this);
    openConfig->Bind(wxEVT_BUTTON, &SettingsTab::on_open_config, this);
    openWorkspaces->Bind(wxEVT_BUTTON, &SettingsTab::on_open_workspaces, this);
    openLog->Bind(wxEVT_BUTTON, &SettingsTab::on_open_log, this);
}

void SettingsTab::rewrap_for_width() {
    int width = GetClientSize().x;
    if (width < 240) width = 760;
    const int wrap = std::max(220, width - 72);
    for (wxStaticText* note : m_wrappedNotes) {
        if (note) note->Wrap(wrap);
    }
    if (m_paths) m_paths->Wrap(wrap);
}

void SettingsTab::load_controls() {
    Settings& settings = Settings::getInstance();
    m_confirmations->SetValue(settings.confirmations_enabled);
    m_multithreading->SetValue(settings.multithreading_enabled);
    m_hashBuffer->SetValue(static_cast<int>(settings.hash_buffer_size));

    m_loggingEnabled->SetValue(settings.logging_enabled);
    const int level = m_logLevel->FindString(fromUtf8(settings.log_level));
    m_logLevel->SetSelection(level == wxNOT_FOUND ? 2 : level);
    m_logMaxSizeKb->SetValue(static_cast<int>(settings.log_max_file_size / 1024));
    m_logMaxFiles->SetValue(settings.log_max_files);

    wxString paths = "Settings: " + wxFromPath(std::filesystem::path(PlatformPaths::get_config_dir() /
                                                                    "settings.json")) +
                     "\nWorkspaces: " + wxFromPath(WorkspaceStore::directory()) +
                     "\nLog: " + wxFromPath(PlatformPaths::get_data_dir() / "app.log");
    m_paths->SetLabel(paths);
    rewrap_for_width();

    if (!settings.loadError().empty()) set_feedback(fromUtf8(settings.loadError()), true);
    Layout();
    FitInside();
}

void SettingsTab::set_feedback(const wxString& text, bool error) {
    m_feedback->SetLabel(text);
    m_feedback->SetForegroundColour(error ? theme::kUnreadableRed : theme::kSuccess);
    rewrap_for_width();
    Layout();
    FitInside();
}

void SettingsTab::on_save(wxCommandEvent&) {
    Settings& settings = Settings::getInstance();
    settings.confirmations_enabled = m_confirmations->IsChecked();
    settings.multithreading_enabled = m_multithreading->IsChecked();
    settings.hash_buffer_size = static_cast<size_t>(m_hashBuffer->GetValue());
    settings.logging_enabled = m_loggingEnabled->IsChecked();
    settings.log_level = toUtf8(m_logLevel->GetStringSelection());
    settings.log_max_file_size = static_cast<size_t>(m_logMaxSizeKb->GetValue()) * 1024;
    settings.log_max_files = m_logMaxFiles->GetValue();

    if (!settings.save()) {
        set_feedback("Settings could not be saved: " + fromUtf8(settings.saveError()), true);
        wxMessageBox("Settings could not be saved:\n" + fromUtf8(settings.saveError()),
                     "Save failed", wxOK | wxICON_ERROR, this);
        return;
    }
    Logger::getInstance().reload_settings();
    set_feedback("Settings saved. They apply to operations started from now on.", false);
    if (m_onSaved) m_onSaved();
}

void SettingsTab::on_reset(wxCommandEvent&) {
    if (wxMessageBox("Reset every global setting to its default value?\n\nWorkspaces, their saved "
                     "state and their files are not touched.",
                     "Reset settings", wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION, this) != wxYES) {
        return;
    }
    Settings& settings = Settings::getInstance();
    settings.resetToDefaults();
    if (!settings.save()) {
        set_feedback("Defaults were restored in memory but could not be saved: " +
                         fromUtf8(settings.saveError()),
                     true);
    } else {
        set_feedback("Defaults restored and saved.", false);
    }
    load_controls();
    if (m_onSaved) m_onSaved();
}

void SettingsTab::on_choose_workspace(wxCommandEvent&) {
    const std::string chosen =
        FileDialogHelper::ShowBrowseFolderDialog(this, "Choose the workspace folder");
    if (chosen.empty()) return;
    Settings& settings = Settings::getInstance();
    settings.workspace_folder = chosen;
    if (settings.save()) {
        set_feedback("Workspace folder saved. It applies to new workspaces.", false);
    } else {
        set_feedback("Could not save the workspace folder.", true);
    }
    load_controls();
}

void SettingsTab::on_open_config(wxCommandEvent&) {
    PlatformPaths::ensure_directories_exist();
    if (!wxLaunchDefaultApplication(wxFromPath(PlatformPaths::get_config_dir()))) {
        wxMessageBox("Could not open " + wxFromPath(PlatformPaths::get_config_dir()),
                     "Open folder", wxOK | wxICON_INFORMATION, this);
    }
}

void SettingsTab::on_open_workspaces(wxCommandEvent&) {
    std::error_code error;
    std::filesystem::create_directories(WorkspaceStore::directory(), error);
    if (!wxLaunchDefaultApplication(wxFromPath(WorkspaceStore::directory()))) {
        wxMessageBox("Could not open " + wxFromPath(WorkspaceStore::directory()), "Open folder",
                     wxOK | wxICON_INFORMATION, this);
    }
}

void SettingsTab::on_open_log(wxCommandEvent&) {
    PlatformPaths::ensure_directories_exist();
    if (!wxLaunchDefaultApplication(wxFromPath(PlatformPaths::get_data_dir()))) {
        wxMessageBox("Could not open " + wxFromPath(PlatformPaths::get_data_dir()), "Open folder",
                     wxOK | wxICON_INFORMATION, this);
    }
}

} // namespace gui
} // namespace dupli
