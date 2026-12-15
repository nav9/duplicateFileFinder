#pragma once

#include <wx/wx.h>
#include <wx/dirdlg.h>

#include <string>
#include <vector>

// Folder and file browsers that remember where the user last was.
//
// Every "Browse...", "Select folder..." and "Add files..." button in the program
// goes through this class. The folder the user picked is stored in the settings
// file, so the next dialog - in this session or after a restart - opens at that
// folder instead of dropping the user back at their home directory.
class FileDialogHelper {
public:
    /// Modal folder picker with an explicit "New folder" button. Returns an
    /// empty string when the user cancels.
    static std::string ShowBrowseFolderDialog(wxWindow* parent, const std::string& title);

    /// Modal file picker. Returns the chosen paths (empty when cancelled).
    static std::vector<std::string> ShowOpenFileDialog(wxWindow* parent, const std::string& title,
                                                       const wxString& wildcard,
                                                       bool allowMultiple);

    /// Modal save picker. Returns an empty string when the user cancels.
    static std::string ShowSaveFileDialog(wxWindow* parent, const std::string& title,
                                          const wxString& wildcard,
                                          const std::string& suggestedName);

    /// The remembered folder, or an empty string when nothing was remembered yet.
    static std::string GetLastBrowsedPath();

    /// Remember a folder (or a file, whose parent folder is remembered).
    static void SetLastBrowsedPath(const std::string& path);
};
