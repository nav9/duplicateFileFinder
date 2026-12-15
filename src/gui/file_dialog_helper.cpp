#include "dupli/gui/file_dialog_helper.hpp"

#include "dupli/gui/settings.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/dirctrl.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/statline.h>
#include <wx/textdlg.h>
#include <wx/textctrl.h>

#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace gui = dupli::gui;

/// Where a browser should open.
///
/// Order of preference: the remembered folder, the remembered entry's parent
/// folder, the user's home directory. A remembered path that no longer exists
/// (a removed drive, a renamed folder) is ignored rather than making the dialog
/// fail to open.
std::string remembered_directory() {
    const std::string remembered = gui::Settings::getInstance().last_browse_folder;
    if (remembered.empty()) return std::string();

    std::error_code error;
    const std::filesystem::path path = dupli::path_from_utf8(remembered);
    if (std::filesystem::is_directory(path, error)) return remembered;
    if (std::filesystem::is_regular_file(path, error) && path.has_parent_path()) {
        return dupli::path_to_utf8(path.parent_path());
    }
    return std::string();
}

wxString default_directory() {
    const std::string remembered = remembered_directory();
    return remembered.empty() ? wxGetHomeDir() : gui::fromUtf8(remembered);
}

/// Remember the folder that a selected file lives in, so reopening the dialog
/// starts next to that file instead of inside it.
void remember_selection(const std::string& selected) {
    if (selected.empty()) return;
    std::error_code error;
    const std::filesystem::path path = dupli::path_from_utf8(selected);
    if (std::filesystem::is_directory(path, error)) {
        FileDialogHelper::SetLastBrowsedPath(selected);
        return;
    }
    if (path.has_parent_path()) {
        FileDialogHelper::SetLastBrowsedPath(dupli::path_to_utf8(path.parent_path()));
    }
}

/// Folder chooser used everywhere a folder must be picked.
///
/// wxDirDialog relies on the platform dialog's own "new folder" affordance,
/// which several GTK and Windows themes hide or place behind a menu. The task
/// requires creating a folder in every destination chooser, so this dialog pairs
/// a directory tree with an explicit "New folder..." button and a path field
/// that accepts a folder that does not exist yet.
class FolderBrowserDialog : public wxDialog {
public:
    FolderBrowserDialog(wxWindow* parent, const std::string& title, const std::string& initial)
        : wxDialog(parent, wxID_ANY, gui::fromUtf8(title), wxDefaultPosition, wxSize(760, 560),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
        gui::theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);

        outer->Add(gui::theme::page_title(this, gui::fromUtf8(title)), 0,
                   wxLEFT | wxRIGHT | wxTOP, 12);

        wxString start = initial.empty() ? default_directory() : gui::fromUtf8(initial);
        std::error_code error;
        if (!std::filesystem::is_directory(dupli::path_from_utf8(gui::toUtf8(start)), error)) {
            start = default_directory();
        }

        auto* pathRow = new wxBoxSizer(wxHORIZONTAL);
        pathRow->Add(new wxStaticText(this, wxID_ANY, "Folder:"), 0,
                     wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_path = new wxTextCtrl(this, wxID_ANY, start);
        gui::theme::apply_field(m_path);
        pathRow->Add(m_path, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        auto* newFolder = gui::theme::secondary_button(this, wxID_ANY, "New folder...");
        newFolder->SetToolTip("Create a folder inside the one currently selected");
        pathRow->Add(newFolder, 0, wxALIGN_CENTER_VERTICAL);
        outer->Add(pathRow, 0, wxEXPAND | wxALL, 12);

        m_tree = new wxGenericDirCtrl(this, wxID_ANY, start, wxDefaultPosition, wxSize(-1, 320),
                                      wxDIRCTRL_DIR_ONLY | wxDIRCTRL_SELECT_FIRST);
        gui::theme::apply_field(m_tree);
        outer->Add(m_tree, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer(1);
        auto* ok = gui::theme::primary_button(this, wxID_OK, "Choose this folder");
        buttons->Add(ok, 0, wxRIGHT, 8);
        buttons->Add(new wxButton(this, wxID_CANCEL, "Cancel"), 0);
        outer->Add(buttons, 0, wxEXPAND | wxALL, 12);

        SetSizer(outer);
        gui::theme::apply_dark_labels(this);
        SetMinSize(wxSize(560, 420));
        ok->SetDefault();

        m_tree->Bind(wxEVT_DIRCTRL_SELECTIONCHANGED, [this](wxTreeEvent&) {
            const wxString selected = m_tree->GetPath();
            if (!selected.empty()) m_path->SetValue(selected);
        });
        newFolder->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { create_folder(); });
        ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent& event) { finish(event); });
        m_path->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent& event) { finish(event); });
        CentreOnParent();
    }

    std::string chosen() const { return m_chosen; }

private:
    void create_folder() {
        wxString base = m_path->GetValue().Strip(wxString::both);
        if (base.empty()) base = default_directory();
        std::error_code error;
        if (!std::filesystem::is_directory(dupli::path_from_utf8(gui::toUtf8(base)), error)) {
            base = base.BeforeLast('/');
            if (base.empty()) base = default_directory();
        }

        wxTextEntryDialog prompt(this, "Name for the new folder:", "New folder");
        if (prompt.ShowModal() != wxID_OK) return;
        const wxString name = prompt.GetValue().Strip(wxString::both);
        if (name.empty()) return;
        if (name.Find('/') != wxNOT_FOUND || name.Find('\\') != wxNOT_FOUND) {
            wxMessageBox("A folder name cannot contain a path separator.", "New folder",
                         wxOK | wxICON_WARNING, this);
            return;
        }

        const std::filesystem::path target =
            dupli::path_from_utf8(gui::toUtf8(base)) / gui::toUtf8(name);
        std::filesystem::create_directories(target, error);
        if (error) {
            wxMessageBox("Could not create the folder:\n" + gui::fromUtf8(error.message()),
                         "New folder", wxOK | wxICON_ERROR, this);
            return;
        }
        m_tree->ReCreateTree();
        m_tree->SetPath(gui::wxFromPath(target));
        m_path->SetValue(gui::wxFromPath(target));
    }

    void finish(wxCommandEvent&) {
        const wxString raw = m_path->GetValue().Strip(wxString::both);
        if (raw.empty()) {
            wxMessageBox("Choose a folder first.", "Choose a folder", wxOK | wxICON_INFORMATION,
                         this);
            return;
        }
        const std::filesystem::path path = dupli::path_from_utf8(gui::toUtf8(raw));
        std::error_code error;
        if (!std::filesystem::is_directory(path, error)) {
            if (wxMessageBox("That folder does not exist. Create it?", "Create folder",
                             wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION, this) != wxYES) {
                return;
            }
            std::filesystem::create_directories(path, error);
            if (error) {
                wxMessageBox("Could not create the folder:\n" + gui::fromUtf8(error.message()),
                             "Create folder", wxOK | wxICON_ERROR, this);
                return;
            }
        }
        m_chosen = gui::toUtf8(raw);
        FileDialogHelper::SetLastBrowsedPath(m_chosen);
        EndModal(wxID_OK);
    }

    wxGenericDirCtrl* m_tree = nullptr;
    wxTextCtrl* m_path = nullptr;
    std::string m_chosen;
};

} // namespace

std::string FileDialogHelper::ShowBrowseFolderDialog(wxWindow* parent, const std::string& title) {
    FolderBrowserDialog dialog(parent, title, remembered_directory());
    if (dialog.ShowModal() != wxID_OK) return std::string();
    return dialog.chosen();
}

std::vector<std::string> FileDialogHelper::ShowOpenFileDialog(wxWindow* parent,
                                                              const std::string& title,
                                                              const wxString& wildcard,
                                                              bool allowMultiple) {
    long style = wxFD_OPEN | wxFD_FILE_MUST_EXIST;
    if (allowMultiple) style |= wxFD_MULTIPLE;
    wxFileDialog dialog(parent, dupli::gui::fromUtf8(title), default_directory(), wxEmptyString,
                        wildcard, style);

    std::vector<std::string> chosen;
    if (dialog.ShowModal() != wxID_OK) return chosen;

    wxArrayString paths;
    dialog.GetPaths(paths);
    for (const auto& path : paths) chosen.push_back(dupli::gui::toUtf8(path));
    if (!chosen.empty()) remember_selection(chosen.front());
    return chosen;
}

std::string FileDialogHelper::ShowSaveFileDialog(wxWindow* parent, const std::string& title,
                                                 const wxString& wildcard,
                                                 const std::string& suggestedName) {
    wxFileDialog dialog(parent, dupli::gui::fromUtf8(title), default_directory(),
                        dupli::gui::fromUtf8(suggestedName), wildcard,
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return std::string();
    const std::string chosen = dupli::gui::toUtf8(dialog.GetPath());
    remember_selection(chosen);
    return chosen;
}

std::string FileDialogHelper::GetLastBrowsedPath() {
    return dupli::gui::Settings::getInstance().last_browse_folder;
}

void FileDialogHelper::SetLastBrowsedPath(const std::string& path) {
    dupli::gui::Settings& settings = dupli::gui::Settings::getInstance();
    if (settings.last_browse_folder == path) return;
    settings.last_browse_folder = path;
    // Best effort: a read-only configuration folder must not break browsing, so
    // a failed save only means the memory lasts until the program exits.
    (void)settings.save();
}
