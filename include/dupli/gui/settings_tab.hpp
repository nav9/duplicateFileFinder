#pragma once

#include <wx/wx.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <functional>
#include <string>
#include <vector>

namespace dupli {
namespace gui {

// Settings tab: edits the durable, versioned settings file.
//
// Only genuinely global preferences live here. Per-workflow choices (folders,
// destination, patterns, sentence rules) belong to the workspace and are edited
// in the tab that uses them. Every setting carries a short explanation.
class SettingsTab : public wxScrolledWindow {
public:
    explicit SettingsTab(wxWindow* parent, std::function<void()> on_saved);

private:
    struct Section {
        wxStaticText* heading = nullptr;
        wxStaticLine* line = nullptr;
        wxBoxSizer* sizer = nullptr;
    };

    void create_controls();
    size_t add_section(wxBoxSizer* outer, const wxString& title);
    wxCheckBox* add_check_row(size_t section, const wxString& label,
                              const wxString& help = wxEmptyString);
    wxWindow* add_value_row(size_t section, const wxString& label,
                            std::function<wxWindow*()> make_control);
    void add_note(wxBoxSizer* outer, const wxString& text);
    void load_controls();
    void set_feedback(const wxString& text, bool error);
    void on_save(wxCommandEvent& event);
    void on_reset(wxCommandEvent& event);
    void on_choose_workspace(wxCommandEvent& event);
    void on_open_config(wxCommandEvent& event);
    void on_open_workspaces(wxCommandEvent& event);
    void on_open_log(wxCommandEvent& event);
    void rewrap_for_width();

    std::function<void()> m_onSaved;
    std::vector<Section> m_sections;
    std::vector<wxStaticText*> m_wrappedNotes;

    wxCheckBox* m_confirmations = nullptr;
    wxCheckBox* m_multithreading = nullptr;
    wxSpinCtrl* m_hashBuffer = nullptr;
    wxCheckBox* m_loggingEnabled = nullptr;
    wxChoice* m_logLevel = nullptr;
    wxSpinCtrl* m_logMaxSizeKb = nullptr;
    wxSpinCtrl* m_logMaxFiles = nullptr;
    wxStaticText* m_paths = nullptr;
    wxStaticText* m_feedback = nullptr;
};

} // namespace gui
} // namespace dupli
