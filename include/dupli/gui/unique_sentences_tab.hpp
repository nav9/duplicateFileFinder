#pragma once

#include <wx/wx.h>
#include <wx/button.h>
#include <wx/listctrl.h>
#include <wx/panel.h>
#include <wx/stattext.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "dupli/gui/workspace.hpp"
#include "dupli/text_dedup.hpp"

namespace dupli {
namespace gui {

class AsyncTask;

/// One loaded text source: a file, or text pasted into the program.
struct TextSourceEntry {
    std::string label;
    std::filesystem::path path; // empty for pasted text
    dupli::TextEncoding encoding = dupli::TextEncoding::Auto;
    dupli::TextEncoding detected = dupli::TextEncoding::Utf8;
    std::string text;
};

// Unique Sentences: exact de-duplication of sentences across several text files
// and pasted text.
//
// The comparison runs automatically whenever the sources or the recognition
// rules change; there is no "Preview" button. The result table fills the page,
// and clicking a row opens a separate preview with every occurrence of that
// sentence and its source.
class UniqueSentencesTab : public wxPanel {
public:
    explicit UniqueSentencesTab(wxWindow* parent);
    ~UniqueSentencesTab() override;

    bool is_busy() const { return m_busy; }

    void reload_settings();
    void apply_workspace(const WorkspaceState& workspace);

private:
    struct PreviewOutcome {
        bool ok = false;
        std::string error;
        dupli::SentenceDedupResult result;
    };

    void create_controls();
    void on_add_sources(wxCommandEvent& event);
    void on_rules(wxCommandEvent& event);
    void on_comparison_policy(wxCommandEvent& event);
    void on_view_result(wxCommandEvent& event);
    void on_cancel(wxCommandEvent& event);
    void on_task_done(wxThreadEvent& event);
    void on_row_selected(wxListEvent& event);

    void schedule_recompute();
    void start_recompute();
    void apply_results();
    void refresh_source_snapshot();
    void persist_workspace();
    dupli::SentencePolicy policy() const;
    void set_status(const wxString& text, bool error = false);

    WorkspaceState m_workspace;
    std::vector<TextSourceEntry> m_entries;

    bool m_trim = true;
    bool m_collapse = false;
    bool m_caseInsensitive = false;
    bool m_lineMode = true;
    bool m_punctuation = false;
    std::string m_startMarker;
    std::string m_endMarker;

    wxButton* m_sourcesButton = nullptr;
    wxButton* m_rulesButton = nullptr;
    wxButton* m_policyButton = nullptr;
    wxButton* m_cancel = nullptr;
    wxButton* m_viewResult = nullptr;
    wxListCtrl* m_results = nullptr;
    wxStaticText* m_status = nullptr;
    wxStaticText* m_stats = nullptr;
    wxGauge* m_gauge = nullptr;

    std::shared_ptr<PreviewOutcome> m_outcome;
    std::shared_ptr<std::atomic<bool>> m_cancelFlag =
        std::make_shared<std::atomic<bool>>(false);
    AsyncTask* m_task = nullptr;
    bool m_busy = false;
    bool m_recomputePending = false;
};

} // namespace gui
} // namespace dupli
