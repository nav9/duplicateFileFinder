#include "dupli/gui/useless_files_tab.hpp"

#include "dupli/gui/async_task.hpp"
#include "dupli/gui/file_dialog_helper.hpp"
#include "dupli/gui/logger.hpp"
#include "dupli/gui/operation_thread.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"
#include "dupli/real_filesystem.hpp"

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/listbox.h>
#include <wx/listctrl.h>
#include <wx/msgdlg.h>
#include <wx/textdlg.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>

namespace dupli {
namespace gui {

/// A scrollable list of checkbox rows with an unmistakable selected-row
/// highlight, used wherever matches or quarantine entries are listed.
class CheckRowList : public wxScrolledWindow {
public:
    CheckRowList(wxWindow* parent, const wxString& helpTitle, const wxString& helpText)
        : wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxVSCROLL | wxHSCROLL),
          m_helpTitle(helpTitle),
          m_helpText(helpText) {
        theme::apply_field(this);
        SetScrollRate(12, 12);
        m_sizer = new wxBoxSizer(wxVERTICAL);
        SetSizer(m_sizer);
    }

    void Clear() {
        m_sizer->Clear(true);
        m_rows.clear();
        m_selected = -1;
        Layout();
        FitInside();
    }

    unsigned int GetCount() const { return static_cast<unsigned int>(m_rows.size()); }

    bool IsChecked(unsigned int index) const {
        return index < m_rows.size() && m_rows[index].check->IsChecked();
    }

    void Check(unsigned int index, bool value) {
        if (index < m_rows.size()) m_rows[index].check->SetValue(value);
    }

    void Append(const wxString& label, bool checked = false) {
        auto* panel = new wxPanel(this, wxID_ANY);
        panel->SetBackgroundColour(theme::kFieldBg);
        auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);
        auto* check = new wxCheckBox(panel, wxID_ANY, label);
        check->SetValue(checked);
        check->SetBackgroundColour(theme::kFieldBg);
        check->SetForegroundColour(theme::kText);
        rowSizer->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxALL, 4);
        if (!m_helpText.empty()) {
            auto* help = theme::help_button(panel, m_helpTitle, m_helpText, wxSize(20, 20));
            help->SetName("Help: " + m_helpTitle);
            rowSizer->Add(help, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 2);
        }
        rowSizer->AddStretchSpacer(1);
        panel->SetSizer(rowSizer);
        m_sizer->Add(panel, 0, wxEXPAND | wxTOP | wxBOTTOM, 2);
        const long index = static_cast<long>(m_rows.size());
        m_rows.push_back({panel, check});
        panel->Bind(wxEVT_LEFT_DOWN, [this, index](wxMouseEvent& event) {
            select(index);
            event.Skip();
        });
        check->Bind(wxEVT_LEFT_DOWN, [this, index](wxMouseEvent& event) {
            select(index);
            event.Skip();
        });
        check->Bind(wxEVT_CHECKBOX, [this, index](wxCommandEvent& event) {
            select(index);
            if (m_onChange) m_onChange();
            event.Skip();
        });
        Layout();
        FitInside();
    }

    void set_on_change(std::function<void()> callback) { m_onChange = std::move(callback); }

private:
    struct Row {
        wxPanel* panel = nullptr;
        wxCheckBox* check = nullptr;
    };

    void select(long index) {
        m_selected = index;
        for (size_t row = 0; row < m_rows.size(); ++row) {
            const bool active = static_cast<long>(row) == m_selected;
            const wxColour background = active ? theme::kAccent : theme::kFieldBg;
            m_rows[row].panel->SetBackgroundColour(background);
            m_rows[row].check->SetBackgroundColour(background);
            m_rows[row].check->SetForegroundColour(active ? *wxWHITE : theme::kText);
            m_rows[row].panel->Refresh();
            m_rows[row].check->Refresh();
        }
    }

    wxBoxSizer* m_sizer = nullptr;
    std::vector<Row> m_rows;
    std::function<void()> m_onChange;
    wxString m_helpTitle;
    wxString m_helpText;
    long m_selected = -1;
};

namespace {

wxBitmap transport_bitmap(bool pause) {
    wxBitmap bitmap(16, 16, 32);
    wxMemoryDC dc(bitmap);
    dc.SetBackground(wxBrush(theme::kPanelBg));
    dc.Clear();
    dc.SetBrush(wxBrush(theme::kText));
    dc.SetPen(*wxTRANSPARENT_PEN);
    if (pause) {
        dc.DrawRectangle(4, 3, 3, 10);
        dc.DrawRectangle(9, 3, 3, 10);
    } else {
        wxPoint triangle[3] = {wxPoint(5, 3), wxPoint(12, 8), wxPoint(5, 13)};
        dc.DrawPolygon(3, triangle);
    }
    dc.SelectObject(wxNullBitmap);
    return bitmap;
}

void style_folder_selection(wxListCtrl* list, long selected) {
    if (!list) return;
    for (long row = 0; row < list->GetItemCount(); ++row) {
        const bool active = row == selected;
        list->SetItemBackgroundColour(row, active ? theme::kAccent : theme::kFieldBg);
        list->SetItemTextColour(row, active ? *wxWHITE : theme::kText);
    }
    list->Refresh();
}

long selected_folder_row(wxListCtrl* list) {
    if (!list) return -1;
    return list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
}

/// Folder list for the useless-file search. Changes save immediately.
class UselessFoldersDialog : public wxDialog {
public:
    UselessFoldersDialog(wxWindow* parent, std::vector<std::string>& roots, bool& includeHidden,
                         bool& crossBoundaries, std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "Folders to search", wxDefaultPosition, wxSize(700, 560),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_roots(roots),
          m_includeHidden(includeHidden),
          m_crossBoundaries(crossBoundaries),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        SetEscapeId(wxID_CANCEL);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Folders to search"), 0, wxALL, 12);
        outer->Add(theme::hint(this, "Changes save immediately. Symlinks are never followed. "
                                     "Double-click a folder path to edit it."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        m_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 220),
                                wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_NO_HEADER);
        m_list->InsertColumn(0, "Folder", wxLIST_FORMAT_LEFT, 600);
        theme::apply_field(m_list);
        outer->Add(m_list, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* add = theme::secondary_button(this, wxID_ANY, "Add folder...");
        auto* remove = new wxButton(this, wxID_ANY, "Remove");
        auto* clear = new wxButton(this, wxID_ANY, "Clear");
        row->Add(add, 0, wxRIGHT, 6);
        row->Add(remove, 0, wxRIGHT, 6);
        row->Add(clear, 0);
        outer->Add(row, 0, wxALL, 12);

        auto* options = new wxStaticBoxSizer(theme::group_box(this, "Traversal"), wxVERTICAL);
        auto* optionsParent = options->GetStaticBox();
        auto* hidden = new wxCheckBox(optionsParent, wxID_ANY, "Include hidden files and folders");
        hidden->SetValue(includeHidden);
        auto* hiddenRow = new wxBoxSizer(wxHORIZONTAL);
        hiddenRow->Add(hidden, 0, wxALIGN_CENTER_VERTICAL);
        hiddenRow->Add(theme::help_button(
                           optionsParent, "Hidden files and folders",
                           "Hidden files and folders start with a dot, such as .cache. Tick this "
                           "to check them too; untick it to skip them."),
                       0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
        hiddenRow->AddStretchSpacer(1);
        options->Add(hiddenRow, 0, wxEXPAND | wxALL, 6);
        auto* cross =
            new wxCheckBox(optionsParent, wxID_ANY, "Cross filesystem/mount boundaries");
        cross->SetValue(crossBoundaries);
        auto* crossRow = new wxBoxSizer(wxHORIZONTAL);
        crossRow->Add(cross, 0, wxALIGN_CENTER_VERTICAL);
        crossRow->Add(theme::help_button(
                          optionsParent, "Cross filesystem boundaries",
                          "A filesystem is one disk or partition. Leave this unticked to search only "
                          "on the disk that contains each chosen folder; tick it to also search "
                          "other disks."),
                      0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
        crossRow->AddStretchSpacer(1);
        options->Add(crossRow, 0, wxEXPAND | wxALL, 6);
        outer->Add(options, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        // No bottom Close button: the title bar already provides one.
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(560, 480));
        CentreOnParent();
        refresh();

        m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& event) {
            style_folder_selection(m_list, event.GetIndex());
        });
        m_list->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) {
            style_folder_selection(m_list, selected_folder_row(m_list));
        });
        m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent& event) {
            edit_folder(event.GetIndex());
        });
        add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const std::string path =
                FileDialogHelper::ShowBrowseFolderDialog(this, "Choose a folder to search");
            if (path.empty()) return;
            if (std::find(m_roots.begin(), m_roots.end(), path) != m_roots.end()) return;
            m_roots.push_back(path);
            refresh();
            if (m_onChanged) m_onChanged();
        });
        remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const long selection = selected_folder_row(m_list);
            if (selection < 0 || static_cast<size_t>(selection) >= m_roots.size()) return;
            m_roots.erase(m_roots.begin() + selection);
            refresh();
            if (m_onChanged) m_onChanged();
        });
        clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_roots.clear();
            refresh();
            if (m_onChanged) m_onChanged();
        });
        hidden->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_includeHidden = event.IsChecked();
            if (m_onChanged) m_onChanged();
        });
        cross->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_crossBoundaries = event.IsChecked();
            if (m_onChanged) m_onChanged();
        });
    }

private:
    void refresh() {
        m_list->DeleteAllItems();
        for (size_t index = 0; index < m_roots.size(); ++index) {
            const long row = m_list->InsertItem(static_cast<long>(index), fromUtf8(m_roots[index]));
            m_list->SetItemBackgroundColour(row, theme::kFieldBg);
            m_list->SetItemTextColour(row, theme::kText);
        }
    }

    void edit_folder(long row) {
        if (row < 0 || static_cast<size_t>(row) >= m_roots.size()) return;
        const std::string original = m_roots[static_cast<size_t>(row)];
        wxTextEntryDialog prompt(this, "Edit the folder path (Enter confirms):", "Edit folder",
                                 fromUtf8(original));
        prompt.SetSize(wxSize(620, -1));
        if (prompt.ShowModal() != wxID_OK) return;
        const std::string edited = toUtf8(prompt.GetValue().Strip(wxString::both));
        std::error_code error;
        if (edited.empty() || !std::filesystem::is_directory(path_from_utf8(edited), error)) {
            wxMessageBox("That folder path is not valid. The earlier path was kept:\n" +
                             fromUtf8(original),
                         "Invalid folder", wxOK | wxICON_ERROR, this);
            return;
        }
        if (edited != original &&
            std::find(m_roots.begin(), m_roots.end(), edited) != m_roots.end()) {
            wxMessageBox("That folder is already in the list. The earlier path was kept.",
                         "Duplicate folder", wxOK | wxICON_WARNING, this);
            return;
        }
        m_roots[static_cast<size_t>(row)] = edited;
        refresh();
        if (m_onChanged) m_onChanged();
    }

    std::vector<std::string>& m_roots;
    bool& m_includeHidden;
    bool& m_crossBoundaries;
    std::function<void()> m_onChanged;
    wxListCtrl* m_list = nullptr;
};

/// Presets, custom globs and the quarantine folder. Every change is applied and
/// saved immediately; Close is the only button.
class UselessPolicyDialog : public wxDialog {
public:
    UselessPolicyDialog(wxWindow* parent, std::vector<bool>& enabled, std::string& custom,
                        std::string& destination, std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "File policy", wxDefaultPosition, wxSize(820, 700),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_enabled(enabled),
          m_custom(custom),
          m_destination(destination),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "File policy"), 0, wxALL, 12);
        outer->Add(theme::hint(this, "Patterns match file names only; they are globs, never shell "
                                     "commands. Every change saves immediately."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 320),
                                            wxVSCROLL | wxHSCROLL | wxBORDER_NONE);
        theme::apply_page(scroll);
        scroll->SetScrollRate(12, 12);
        auto* inner = new wxBoxSizer(wxVERTICAL);

        const auto& presets = builtin_useless_patterns();
        m_enabled.resize(presets.size(), false);
        const UselessPatternGroup groups[] = {UselessPatternGroup::Windows,
                                              UselessPatternGroup::MacOs,
                                              UselessPatternGroup::Linux,
                                              UselessPatternGroup::CrossPlatform};
        for (UselessPatternGroup group : groups) {
            bool heading_done = false;
            for (size_t index = 0; index < presets.size(); ++index) {
                const auto& preset = presets[index];
                if (preset.group != group) continue;
                if (!heading_done) {
                    auto* heading = new wxStaticText(scroll, wxID_ANY, fromUtf8(to_string(group)));
                    heading->SetFont(theme::section_font(scroll));
                    heading->SetForegroundColour(theme::kText);
                    inner->Add(heading, 0, wxLEFT | wxRIGHT | wxTOP, 8);
                    heading_done = true;
                }
                auto* check = new wxCheckBox(
                    scroll, wxID_ANY, fromUtf8(preset.pattern + "  -  " + preset.label));
                check->SetValue(m_enabled[index]);
                wxString explanation = fromUtf8(preset.description);
                if (!preset.warning.empty()) {
                    explanation += "\n\nCAUTION: " + fromUtf8(preset.warning);
                }
                check->SetToolTip(explanation);
                check->SetForegroundColour(theme::kText);
                auto* checkRow = new wxBoxSizer(wxHORIZONTAL);
                checkRow->Add(check, 0, wxALIGN_CENTER_VERTICAL);
                checkRow->Add(theme::help_button(scroll, preset.pattern, explanation,
                                                 wxSize(20, 20)),
                              0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
                checkRow->AddStretchSpacer(1);
                inner->Add(checkRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 16);
                check->Bind(wxEVT_CHECKBOX, [this, index](wxCommandEvent& event) {
                    if (index < m_enabled.size()) m_enabled[index] = event.IsChecked();
                    if (m_onChanged) m_onChanged();
                });
            }
        }
        scroll->SetSizer(inner);
        outer->Add(scroll, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* customBox =
            new wxStaticBoxSizer(theme::group_box(this, "Custom patterns"), wxVERTICAL);
        auto* customParent = customBox->GetStaticBox();
        auto* customRow = new wxBoxSizer(wxHORIZONTAL);
        m_customField = new wxTextCtrl(customParent, wxID_ANY, fromUtf8(custom));
        m_customField->SetHint("e.g. *.log, mytemp*, .cache-*");
        auto* help = theme::help_button(
            customParent, "Pattern syntax",
            "Patterns match the file name, not the path:\n\n  *.tmp    any name ending in .tmp\n  "
            ".bash*   any name starting with .bash\n  a?c      exactly one character between a and "
            "c\n\nCommas separate patterns. A pattern containing a path separator is rejected.");
        customRow->Add(m_customField, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        customRow->Add(help, 0, wxALIGN_CENTER_VERTICAL);
        customBox->Add(customRow, 0, wxEXPAND | wxALL, 6);
        m_problem = theme::hint(customParent);
        customBox->Add(m_problem, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(customBox, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* destinationBox =
            new wxStaticBoxSizer(theme::group_box(this, "Quarantine folder"), wxVERTICAL);
        auto* destinationParent = destinationBox->GetStaticBox();
        auto* destinationRow = new wxBoxSizer(wxHORIZONTAL);
        m_destinationField = new wxTextCtrl(destinationParent, wxID_ANY, fromUtf8(destination),
                                            wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
        theme::apply_field(m_destinationField);
        auto* browse = theme::secondary_button(destinationParent, wxID_ANY, "Choose folder...");
        destinationRow->Add(m_destinationField, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        destinationRow->Add(browse, 0, wxALIGN_CENTER_VERTICAL);
        destinationBox->Add(destinationRow, 0, wxEXPAND | wxALL, 6);
        outer->Add(destinationBox, 0, wxEXPAND | wxALL, 12);

        // No bottom Close button: the title bar already provides one.
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(640, 520));
        CentreOnParent();

        validate();
        m_customField->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_custom = toUtf8(m_customField->GetValue().Strip(wxString::both));
            validate();
            if (m_onChanged) m_onChanged();
        });
        browse->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const std::string path =
                FileDialogHelper::ShowBrowseFolderDialog(this, "Choose the quarantine folder");
            if (path.empty()) return;
            m_destination = path;
            m_destinationField->SetValue(fromUtf8(path));
            if (m_onChanged) m_onChanged();
        });
    }

private:
    void validate() {
        const auto parsed = parse_useless_pattern_list(m_custom);
        if (parsed.problems.empty()) {
            m_problem->SetLabel(wxEmptyString);
            m_problem->SetForegroundColour(theme::kMuted);
            return;
        }
        wxString text;
        for (const auto& problem : parsed.problems) text += fromUtf8(problem) + " ";
        m_problem->SetLabel(text);
        m_problem->SetForegroundColour(theme::kUnreadableRed);
    }

    std::vector<bool>& m_enabled;
    std::string& m_custom;
    std::string& m_destination;
    std::function<void()> m_onChanged;
    wxTextCtrl* m_customField = nullptr;
    wxTextCtrl* m_destinationField = nullptr;
    wxStaticText* m_problem = nullptr;
};

/// Pick the quarantined files to restore. Undo never overwrites an existing file.
class UndoQuarantineDialog : public wxDialog {
public:
    UndoQuarantineDialog(wxWindow* parent, const std::vector<QuarantinedEntry>& entries,
                         std::function<void(std::vector<QuarantinedEntry>)> onUndo)
        : wxDialog(parent, wxID_ANY, "Undo quarantine", wxDefaultPosition, wxSize(820, 540),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_entries(entries),
          m_onUndo(std::move(onUndo)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Restore quarantined files"), 0, wxALL, 12);
        outer->Add(theme::hint(this, "Tick the files to move back to their original paths. An "
                                     "existing file is never overwritten."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        m_list = new CheckRowList(
            this, "Restore this file",
            "Tick a file to move it back to its original path when you press Restore selected. "
            "Untick it to leave it in the quarantine folder.");
        m_list->SetMinSize(wxSize(-1, 300));
        for (size_t index = 0; index < m_entries.size(); ++index) {
            m_list->Append(wxFromPath(m_entries[index].source) + "   <-   " +
                               wxFromPath(m_entries[index].destination),
                           true);
        }
        outer->Add(m_list, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* footer = new wxBoxSizer(wxHORIZONTAL);
        auto* undo = theme::primary_button(this, wxID_ANY, "Restore selected");
        footer->Add(undo, 0, wxRIGHT, 8);
        footer->AddStretchSpacer(1);
        outer->Add(footer, 0, wxEXPAND | wxALL, 12);
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(640, 420));
        CentreOnParent();

        undo->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            std::vector<QuarantinedEntry> selected;
            for (unsigned int index = 0; index < m_list->GetCount(); ++index) {
                if (m_list->IsChecked(index) && index < m_entries.size()) {
                    selected.push_back(m_entries[index]);
                }
            }
            if (selected.empty()) return;
            if (m_onUndo) m_onUndo(std::move(selected));
            EndModal(wxID_OK);
        });
    }

private:
    std::vector<QuarantinedEntry> m_entries;
    std::function<void(std::vector<QuarantinedEntry>)> m_onUndo;
    CheckRowList* m_list = nullptr;
};

bool path_is_inside(const std::filesystem::path& parent, const std::filesystem::path& child) {
    const std::filesystem::path normal_parent = parent.lexically_normal();
    const std::filesystem::path normal_child = child.lexically_normal();
    auto parent_it = normal_parent.begin();
    for (auto child_it = normal_child.begin(); child_it != normal_child.end();
         ++child_it, ++parent_it) {
        if (parent_it == normal_parent.end()) return true;
        if (*parent_it != *child_it) return false;
    }
    return parent_it == normal_parent.end();
}

} // namespace

UselessFilesTab::UselessFilesTab(wxWindow* parent) : wxPanel(parent, wxID_ANY) {
    theme::apply_page(this);
    m_presetEnabled.assign(builtin_useless_patterns().size(), false);
    create_controls();
    m_workspace = WorkspaceStore::most_recent();
    apply_workspace(m_workspace);
}

UselessFilesTab::~UselessFilesTab() {
    if (m_task) {
        m_task->Wait();
        delete m_task;
        m_task = nullptr;
    }
    if (m_operation) {
        m_operation->Cancel();
        m_operation->Wait();
        delete m_operation;
        m_operation = nullptr;
    }
}

void UselessFilesTab::create_controls() {
    auto* outer = new wxBoxSizer(wxVERTICAL);

    auto* toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_selectFolders = theme::secondary_button(this, wxID_ANY, "Select folders...");
    m_policyButton = theme::secondary_button(this, wxID_ANY, "File policy...");
    m_scan = theme::primary_button(this, wxID_ANY, "Scan folders");
    m_pause = new wxButton(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(34, 28),
                           wxBU_EXACTFIT);
    m_pause->SetBitmap(transport_bitmap(false));
    m_pause->SetBackgroundColour(theme::kPanelBg);
    m_pause->SetToolTip("Pause the scan");
    m_stop = theme::icon_button(this, wxID_ANY, wxART_CROSS_MARK, "Stop the scan",
                                wxSize(34, 28));
    m_undoHistory = theme::secondary_button(this, wxID_ANY, "Undo quarantined...");
    m_selectAll = new wxButton(this, wxID_ANY, "Select all");
    m_selectNone = new wxButton(this, wxID_ANY, "Select none");
    m_quarantine = theme::success_button(this, wxID_ANY, "Quarantine selected");

    toolbar->Add(m_selectFolders, 0, wxRIGHT, 6);
    toolbar->Add(m_policyButton, 0, wxRIGHT, 12);
    toolbar->Add(m_scan, 0, wxRIGHT, 6);
    toolbar->Add(m_pause, 0, wxRIGHT, 4);
    toolbar->Add(m_stop, 0, wxRIGHT, 12);
    toolbar->AddStretchSpacer(1);
    toolbar->Add(m_undoHistory, 0, wxRIGHT, 12);
    toolbar->Add(m_selectAll, 0, wxRIGHT, 4);
    toolbar->Add(m_selectNone, 0, wxRIGHT, 4);
    toolbar->Add(m_quarantine, 0);
    outer->Add(toolbar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    auto* statusRow = new wxBoxSizer(wxHORIZONTAL);
    m_gauge = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, wxSize(140, 12));
    m_status = new wxStaticText(this, wxID_ANY, "Ready. Choose folders and a file policy.",
                                wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    m_status->SetForegroundColour(theme::kText);
    m_status->SetMinSize(wxSize(120, -1));
    statusRow->Add(m_gauge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    statusRow->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    outer->Add(statusRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    m_selectionSummary = theme::hint(this);
    outer->Add(m_selectionSummary, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 10);

    m_matches = new CheckRowList(
        this, "Quarantine this file",
        "Tick a found file to include it when you press Quarantine selected. Untick it to keep "
        "the file where it is.");
    m_matches->SetToolTip("Every match is pre-selected. Untick anything you want to keep.");
    outer->Add(m_matches, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    SetSizer(outer);
    theme::apply_dark_labels(this);

    m_selectFolders->Bind(wxEVT_BUTTON, &UselessFilesTab::on_select_folders, this);
    m_policyButton->Bind(wxEVT_BUTTON, &UselessFilesTab::on_file_policy, this);
    m_scan->Bind(wxEVT_BUTTON, &UselessFilesTab::on_scan, this);
    m_pause->Bind(wxEVT_BUTTON, &UselessFilesTab::on_pause, this);
    m_stop->Bind(wxEVT_BUTTON, &UselessFilesTab::on_stop, this);
    m_selectAll->Bind(wxEVT_BUTTON, &UselessFilesTab::on_select_all, this);
    m_selectNone->Bind(wxEVT_BUTTON, &UselessFilesTab::on_select_none, this);
    m_quarantine->Bind(wxEVT_BUTTON, &UselessFilesTab::on_quarantine, this);
    m_undoHistory->Bind(wxEVT_BUTTON, &UselessFilesTab::on_undo_history, this);
    Bind(EVT_DUPLI_ASYNC_DONE, &UselessFilesTab::on_task_done, this);
    Bind(EVT_DUPLI_OPERATION_DONE, &UselessFilesTab::on_operation_done, this);
    Bind(EVT_DUPLI_OPERATION_PROGRESS, &UselessFilesTab::on_progress, this);
    m_matches->set_on_change([this] {
        update_selection_summary();
        update_controls();
    });

    update_controls();
}

void UselessFilesTab::reload_settings() {}

void UselessFilesTab::apply_workspace(const WorkspaceState& workspace) {
    m_workspace = workspace;
    m_includeHidden = workspace.useless_include_hidden;
    m_crossBoundaries = workspace.useless_cross_boundaries;
    m_customPatterns = workspace.useless_custom_patterns;
    m_destination = workspace.quarantine_folder;
    m_presetEnabled.assign(builtin_useless_patterns().size(), false);
    for (int index : workspace.useless_presets) {
        if (index >= 0 && static_cast<size_t>(index) < m_presetEnabled.size()) {
            m_presetEnabled[static_cast<size_t>(index)] = true;
        }
    }
    m_matches->Clear();
    m_outcome.reset();
    m_selectionSummary->SetLabel(wxEmptyString);
    set_status("Ready. Choose folders and a file policy.");
    update_controls();
}

void UselessFilesTab::persist_workspace() {
    WorkspaceState latest = WorkspaceStore::load(m_workspace.id);
    if (latest.id.empty()) latest = m_workspace;
    latest.useless_roots = m_workspace.useless_roots;
    latest.useless_include_hidden = m_includeHidden;
    latest.useless_cross_boundaries = m_crossBoundaries;
    latest.useless_custom_patterns = m_customPatterns;
    latest.quarantine_folder = m_destination;
    latest.useless_presets.clear();
    for (size_t index = 0; index < m_presetEnabled.size(); ++index) {
        if (m_presetEnabled[index]) latest.useless_presets.push_back(static_cast<int>(index));
    }
    latest.quarantined = m_workspace.quarantined;
    (void)WorkspaceStore::save(latest);
    m_workspace = latest;
}

std::vector<std::filesystem::path> UselessFilesTab::roots() const {
    std::vector<std::filesystem::path> result;
    for (const auto& path : m_workspace.useless_roots) result.push_back(path_from_utf8(path));
    return result;
}

std::vector<std::string> UselessFilesTab::selected_patterns() const {
    std::vector<std::string> patterns;
    const auto& presets = builtin_useless_patterns();
    for (size_t index = 0; index < m_presetEnabled.size() && index < presets.size(); ++index) {
        if (m_presetEnabled[index]) patterns.push_back(presets[index].pattern);
    }
    const auto custom = parse_useless_pattern_list(m_customPatterns);
    patterns.insert(patterns.end(), custom.patterns.begin(), custom.patterns.end());
    std::vector<std::string> unique;
    for (const auto& pattern : patterns) {
        if (std::find(unique.begin(), unique.end(), pattern) == unique.end()) {
            unique.push_back(pattern);
        }
    }
    return unique;
}

void UselessFilesTab::set_status(const wxString& text, bool error) {
    m_status->SetLabel(text);
    m_status->SetForegroundColour(error ? theme::kUnreadableRed : theme::kText);
}

void UselessFilesTab::update_controls() {
    const bool idle = !m_busy;
    const bool scanning = m_busy && m_pending == Pending::Scan;
    const unsigned int count = m_matches->GetCount();
    unsigned int checked = 0;
    for (unsigned int index = 0; index < count; ++index) {
        if (m_matches->IsChecked(index)) ++checked;
    }

    m_selectFolders->Enable(idle);
    m_policyButton->Enable(idle);
    theme::set_action_enabled(m_scan, idle);
    m_pause->Show(scanning);
    m_stop->Show(scanning);
    m_pause->SetBitmap(transport_bitmap(!m_gate->paused.load()));
    m_pause->SetToolTip(m_gate->paused.load() ? "Resume the scan" : "Pause the scan");
    m_gauge->Show(m_busy);

    m_selectAll->Show(count > 0 && checked < count);
    m_selectNone->Show(count > 0 && checked > 0);
    m_quarantine->Show(count > 0 && checked > 0);
    theme::set_success_enabled(m_quarantine, idle && count > 0 && checked > 0);
    m_undoHistory->Show(!m_workspace.quarantined.empty());
    m_undoHistory->Enable(idle);
    Layout();
}

void UselessFilesTab::update_selection_summary() {
    if (!m_outcome || !m_outcome->ok) {
        m_selectionSummary->SetLabel(wxEmptyString);
        return;
    }
    unsigned int checked = 0;
    uintmax_t bytes = 0;
    for (unsigned int index = 0; index < m_matches->GetCount(); ++index) {
        if (!m_matches->IsChecked(index)) continue;
        ++checked;
        if (index < m_outcome->result.matches.size()) {
            bytes += m_outcome->result.matches[index].entry.size;
        }
    }
    m_selectionSummary->SetLabel(
        wxString::Format("%u of %u file(s) selected", checked, m_matches->GetCount()) + " (" +
        format_bytes(bytes) + "). Total found: " + format_bytes(m_outcome->result.total_bytes) +
        ".");
}

void UselessFilesTab::on_select_folders(wxCommandEvent&) {
    if (m_busy) return;
    const std::vector<std::string> before = m_workspace.useless_roots;
    UselessFoldersDialog dialog(
        this, m_workspace.useless_roots, m_includeHidden, m_crossBoundaries, [this] {
            persist_workspace();
            m_matches->Clear();
            m_outcome.reset();
            m_selectionSummary->SetLabel(wxEmptyString);
            update_controls();
        });
    dialog.ShowModal();
    persist_workspace();
    if (before != m_workspace.useless_roots) {
        m_matches->Clear();
        m_outcome.reset();
        m_selectionSummary->SetLabel(wxEmptyString);
        set_status("Folders changed. Scan again.");
    }
    update_controls();
}

void UselessFilesTab::on_file_policy(wxCommandEvent&) {
    if (m_busy) return;
    UselessPolicyDialog dialog(
        this, m_presetEnabled, m_customPatterns, m_destination, [this] { persist_workspace(); });
    dialog.ShowModal();
    persist_workspace();
    m_matches->Clear();
    m_outcome.reset();
    m_selectionSummary->SetLabel(wxEmptyString);
    set_status("File policy saved. Scan folders to list the current matches.");
    update_controls();
}

void UselessFilesTab::on_scan(wxCommandEvent&) {
    if (m_busy) return;
    if (m_workspace.useless_roots.empty()) {
        wxCommandEvent unused;
        on_select_folders(unused);
        if (m_workspace.useless_roots.empty()) return;
    }

    const auto custom = parse_useless_pattern_list(m_customPatterns);
    if (!custom.problems.empty()) {
        wxString text = "These custom patterns are invalid:\n";
        for (const auto& problem : custom.problems) text += "\n- " + fromUtf8(problem);
        wxMessageBox(text, "Invalid patterns", wxOK | wxICON_ERROR, this);
        return;
    }
    const auto patterns = selected_patterns();
    if (patterns.empty()) {
        wxMessageBox("Choose at least one file policy preset or enter a custom pattern.",
                     "No patterns", wxOK | wxICON_INFORMATION, this);
        wxCommandEvent unused;
        on_file_policy(unused);
        return;
    }

    ScanOptions options;
    options.roots = roots();
    options.include_hidden = m_includeHidden;
    options.cross_filesystem_boundaries = m_crossBoundaries;
    options.multithreading_enabled = Settings::getInstance().multithreading_enabled;
    if (!m_destination.empty()) options.excludes.push_back(path_from_utf8(m_destination));
    options.max_entries = 500000;

    m_gate = std::make_shared<ScanGate>();
    auto gate = m_gate;
    wxEvtHandler* sink = this;
    options.progress = [gate, sink](const std::filesystem::path& path) {
        gate->wait();
        if (gate->cancelled.load()) return;
        auto* event = new wxThreadEvent(EVT_DUPLI_OPERATION_PROGRESS);
        event->SetString(wxFromPath(path));
        wxQueueEvent(sink, event);
    };
    options.should_cancel = [gate] { return gate->cancelled.load(); };

    auto outcome = std::make_shared<ScanOutcome>();
    m_outcome = outcome;
    m_pending = Pending::Scan;
    m_busy = true;
    m_matches->Clear();
    m_selectionSummary->SetLabel(wxEmptyString);
    set_status("Scanning for matching files...");
    m_gauge->Pulse();
    update_controls();

    m_task = new AsyncTask(this, [outcome, options, patterns, gate] {
        RealFileSystem fs;
        UselessFileScanner scanner(fs);
        auto scanned = scanner.scan(options, patterns);
        if (gate->cancelled.load()) {
            outcome->cancelled = true;
            return;
        }
        if (scanned.has_error()) {
            outcome->error = scanned.error().message;
            return;
        }
        outcome->result = std::move(scanned.value());
        outcome->ok = true;
    });
    if (m_task->Run() != wxTHREAD_NO_ERROR) {
        delete m_task;
        m_task = nullptr;
        m_busy = false;
        m_pending = Pending::None;
        set_status("Could not start a background worker.", true);
        update_controls();
    }
}

void UselessFilesTab::on_pause(wxCommandEvent&) {
    if (!m_gate || !m_busy || m_pending != Pending::Scan) return;
    if (m_gate->paused.load()) {
        m_gate->resume();
        set_status("Scanning...");
    } else {
        m_gate->pause();
        set_status("Paused. Press play to resume.");
    }
    update_controls();
}

void UselessFilesTab::on_stop(wxCommandEvent&) {
    if (!m_gate || !m_busy || m_pending != Pending::Scan) return;
    m_gate->cancel();
    set_status("Stopping at the next file...");
}

void UselessFilesTab::on_progress(wxThreadEvent& event) {
    if (!m_busy) return;
    const wxString path = event.GetString();
    if (!path.empty()) set_status("Searching: " + path);
}

void UselessFilesTab::on_task_done(wxThreadEvent&) {
    if (m_task) {
        m_task->Wait();
        const std::string error = m_task->error();
        delete m_task;
        m_task = nullptr;
        if (!error.empty()) {
            if (m_pending == Pending::Scan && m_outcome && m_outcome->error.empty()) {
                m_outcome->error = error;
            }
            if (m_pending == Pending::Plan && m_planOutcome && m_planOutcome->error.empty()) {
                m_planOutcome->error = error;
            }
        }
    }
    const Pending pending = m_pending;
    m_pending = Pending::None;
    m_busy = false;

    if (pending == Pending::Scan) {
        if (m_outcome) {
            if (m_outcome->cancelled) {
                set_status("Scan stopped. Nothing was changed.");
            } else if (!m_outcome->ok) {
                set_status("Scan failed: " + fromUtf8(m_outcome->error), true);
                wxMessageBox("The folder scan failed:\n" + fromUtf8(m_outcome->error),
                             "Scan failed", wxOK | wxICON_ERROR, this);
            } else {
                apply_scan();
            }
        }
        update_controls();
        return;
    }

    if (pending == Pending::Plan) {
        if (!m_planOutcome || !m_planOutcome->ok || !m_planOutcome->plan) {
            set_status("The quarantine plan could not be built.", true);
            if (m_planOutcome) {
                wxMessageBox("The plan could not be built:\n" + fromUtf8(m_planOutcome->error),
                             "Planning failed", wxOK | wxICON_ERROR, this);
            }
            update_controls();
            return;
        }
        const auto plan = m_planOutcome->plan;
        const wxString question =
            "Move " + format_count(plan->actions.size()) + " file(s) to:\n" +
            wxFromPath(path_from_utf8(m_destination)) +
            "\n\nEvery source is re-verified before it is moved. Nothing is deleted, relative "
            "paths are preserved, and an existing file is never overwritten.";
        if (Settings::getInstance().confirmations_enabled &&
            wxMessageBox(question, "Quarantine files", wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES) {
            set_status("Quarantine cancelled. Nothing was changed.");
            update_controls();
            return;
        }

        OperationRequest request;
        request.kind = OperationKind::Execute;
        request.plan = plan;
        for (const auto& action : plan->actions) {
            if (!action.requires_approval) continue;
            Approval approval;
            approval.action_id = action.id;
            approval.source = path_to_utf8(action.source);
            approval.expected_digest = action.expected_digest;
            request.approvals.push_back(std::move(approval));
        }
        request.journal_path = m_workspace.journal_path();
        m_busy = true;
        m_gauge->Pulse();
        set_status("Quarantining: re-verifying each file before moving it...");
        update_controls();
        m_operation = new OperationThread(this, std::move(request));
        if (m_operation->Run() != wxTHREAD_NO_ERROR) {
            delete m_operation;
            m_operation = nullptr;
            m_busy = false;
            set_status("Could not start the background executor; nothing was changed.", true);
            update_controls();
        }
    }
}

void UselessFilesTab::apply_scan() {
    m_matches->Clear();
    if (!m_outcome || !m_outcome->ok) return;
    const auto& result = m_outcome->result;
    for (const auto& match : result.matches) {
        m_matches->Append(wxFromPath(match.entry.path) + "   -   " +
                              format_bytes(match.entry.size) + "   -   " + fromUtf8(match.reason),
                          true);
    }
    update_selection_summary();

    wxString summary = format_count(result.matches.size()) + " file(s) found, " +
                       format_bytes(result.total_bytes) + " total.";
    if (!result.complete) {
        summary += " The scan was NOT complete; some folders could not be read.";
    }
    wxString full = summary;
    for (const auto& warning : result.warnings) {
        full += "\n\n" + fromUtf8(warning);
    }
    // Show the complete message in a dialog instead of squeezing it into the
    // single status line, where an ellipsis could hide important warnings.
    set_status(summary, !result.complete);
    Logger::getInstance().log(result.complete ? LogLevel::Info : LogLevel::Warning,
                              "Useless files scan: " + toUtf8(full));
    wxMessageBox(full, "Useless files scan",
                 wxOK | (result.complete ? wxICON_INFORMATION : wxICON_WARNING), this);
    update_controls();
}

void UselessFilesTab::on_select_all(wxCommandEvent&) {
    for (unsigned int index = 0; index < m_matches->GetCount(); ++index) {
        m_matches->Check(index, true);
    }
    update_selection_summary();
    update_controls();
}

void UselessFilesTab::on_select_none(wxCommandEvent&) {
    for (unsigned int index = 0; index < m_matches->GetCount(); ++index) {
        m_matches->Check(index, false);
    }
    update_selection_summary();
    update_controls();
}

void UselessFilesTab::on_quarantine(wxCommandEvent&) {
    if (m_busy || !m_outcome || !m_outcome->ok) return;
    if (m_destination.empty()) {
        wxCommandEvent unused;
        on_file_policy(unused);
        if (m_destination.empty()) return;
    }

    std::vector<std::filesystem::path> sources;
    uintmax_t bytes = 0;
    const auto& matches = m_outcome->result.matches;
    for (unsigned int index = 0; index < m_matches->GetCount(); ++index) {
        if (!m_matches->IsChecked(index) || index >= matches.size()) continue;
        sources.push_back(matches[index].entry.path);
        bytes += matches[index].entry.size;
    }
    if (sources.empty()) return;

    UselessMoveRequest request;
    request.sources = sources;
    request.destination = path_from_utf8(m_destination);
    request.roots = roots();
    request.scan_roots = request.roots;

    auto outcome = std::make_shared<PlanOutcome>();
    m_planOutcome = outcome;
    m_pending = Pending::Plan;
    m_busy = true;
    set_status("Verifying " + format_count(sources.size()) + " file(s)...");
    m_gauge->Pulse();
    update_controls();
    (void)bytes;

    m_task = new AsyncTask(this, [outcome, request] {
        RealFileSystem fs;
        Blake3Hasher hasher;
        UselessFilePlanner planner(fs, hasher);
        auto planned = planner.plan_moves(request);
        if (planned.has_error()) {
            outcome->error = planned.error().message;
            return;
        }
        outcome->plan = std::make_shared<ActionPlan>(std::move(planned.value()));
        outcome->ok = true;
    });
    if (m_task->Run() != wxTHREAD_NO_ERROR) {
        delete m_task;
        m_task = nullptr;
        m_busy = false;
        m_pending = Pending::None;
        set_status("Could not start a background worker.", true);
        update_controls();
    }
}

void UselessFilesTab::on_undo_history(wxCommandEvent&) {
    if (m_busy) return;
    std::vector<QuarantinedEntry> entries = m_workspace.quarantined;
    UndoQuarantineDialog dialog(
        this, entries, [this](std::vector<QuarantinedEntry> selected) {
            const std::filesystem::path quarantineRoot = path_from_utf8(m_destination);
            size_t restored = 0;
            size_t skipped = 0;
            wxString problems;
            for (const auto& entry : selected) {
                const std::filesystem::path source = path_from_utf8(entry.source);
                const std::filesystem::path destination = path_from_utf8(entry.destination);
                std::error_code error;
                if (source.empty() || destination.empty() ||
                    !std::filesystem::exists(destination, error)) {
                    ++skipped;
                    problems += "\nMissing: " + wxFromPath(destination);
                    continue;
                }
                if (std::filesystem::exists(source, error)) {
                    ++skipped;
                    problems += "\nOriginal path is occupied: " + wxFromPath(source);
                    continue;
                }
                if (!quarantineRoot.empty() && !path_is_inside(quarantineRoot, destination)) {
                    ++skipped;
                    problems += "\nRefused (outside the quarantine folder): " +
                                wxFromPath(destination);
                    continue;
                }
                std::filesystem::create_directories(source.parent_path(), error);
                if (error) {
                    ++skipped;
                    problems += "\n" + fromUtf8(error.message()) + ": " +
                                wxFromPath(source);
                    continue;
                }
                std::filesystem::rename(destination, source, error);
                if (error) {
                    // A different filesystem cannot be renamed across; copy and
                    // verify the size before removing the quarantined copy.
                    std::error_code copyError;
                    std::filesystem::copy_file(destination, source,
                                               std::filesystem::copy_options::none, copyError);
                    if (copyError) {
                        ++skipped;
                        problems += "\n" + fromUtf8(copyError.message()) + ": " +
                                    wxFromPath(source);
                        continue;
                    }
                    const auto originalSize = std::filesystem::file_size(destination, error);
                    const auto copiedSize = std::filesystem::file_size(source, error);
                    if (error || originalSize != copiedSize) {
                        ++skipped;
                        problems += "\nSize verification failed: " + wxFromPath(source);
                        continue;
                    }
                    std::filesystem::remove(destination, error);
                }
                ++restored;
                m_workspace.quarantined.erase(
                    std::remove_if(m_workspace.quarantined.begin(), m_workspace.quarantined.end(),
                                   [&entry](const QuarantinedEntry& candidate) {
                                       return candidate.source == entry.source;
                                   }),
                    m_workspace.quarantined.end());
            }
            persist_workspace();
            m_matches->Clear();
            m_outcome.reset();
            m_selectionSummary->SetLabel(wxEmptyString);
            set_status(wxString::Format("Restored %zu file(s); %zu skipped.", restored, skipped),
                       skipped > 0);
            if (!problems.empty()) {
                wxMessageBox("Some files were not restored:" + problems, "Undo quarantine",
                             wxOK | wxICON_WARNING, this);
            }
            update_controls();
        });
    dialog.ShowModal();
    update_controls();
}

void UselessFilesTab::on_operation_done(wxThreadEvent& event) {
    auto payload = event.GetPayload<std::shared_ptr<OperationResult>>();
    if (m_operation) {
        m_operation->Wait();
        delete m_operation;
        m_operation = nullptr;
    }
    m_busy = false;
    m_gauge->SetValue(0);
    update_controls();
    if (!payload) return;
    const OperationResult& result = *payload;
    if (result.kind != OperationKind::Execute) return;

    if (!result.execution) {
        set_status("The plan was not applied.", true);
        wxMessageBox("The plan was not applied:\n" + fromUtf8(result.error), "Nothing was changed",
                     wxOK | wxICON_ERROR, this);
        return;
    }
    const ExecutionReport& execution = *result.execution;
    SystemClock clock;
    if (m_planOutcome && m_planOutcome->plan) {
        for (const auto& action : m_planOutcome->plan->actions) {
            const bool completed = std::find(execution.completed_actions.begin(),
                                             execution.completed_actions.end(),
                                             action.id) != execution.completed_actions.end();
            if (!completed) continue;
            QuarantinedEntry entry;
            entry.source = path_to_utf8(action.source);
            entry.destination = path_to_utf8(action.destination);
            entry.timestamp = clock.now_iso8601();
            m_workspace.quarantined.push_back(std::move(entry));
        }
        persist_workspace();
    }

    wxString text = "Succeeded: " + format_count(execution.succeeded_count()) + "\nFailed: " +
                    format_count(execution.failed_count()) + "\nSkipped: " +
                    format_count(execution.skipped_count()) + "\n";
    for (const auto& path : execution.sources_retained) {
        text += "\nSource kept (other filesystem): " + fromUtf8(path);
    }
    for (const auto& error : execution.errors) text += "\nError: " + fromUtf8(error);
    for (const auto& warning : execution.warnings) text += "\nWarning: " + fromUtf8(warning);
    text += "\n\nUse \"Undo quarantined...\" to restore any of these files.";
    set_status("Quarantine " +
                   wxString(execution.success ? "completed" : "partially completed") +
                   wxString::Format(": %zu succeeded, %zu failed, %zu skipped.",
                                    execution.succeeded_count(), execution.failed_count(),
                                    execution.skipped_count()),
               !execution.success);
    wxMessageBox(text, "Quarantine result",
                 wxOK | (execution.success ? wxICON_INFORMATION : wxICON_WARNING), this);

    if (execution.succeeded_count() > 0) {
        wxCommandEvent unused;
        on_scan(unused);
    } else {
        m_matches->Clear();
        m_outcome.reset();
        update_selection_summary();
        update_controls();
    }
}

} // namespace gui
} // namespace dupli
