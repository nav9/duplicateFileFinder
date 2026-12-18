#pragma once

#include <wx/wx.h>
#include <wx/choice.h>
#include <wx/scrolwin.h>
#include <wx/textctrl.h>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "dupli/grouping.hpp"
#include "dupli/report.hpp"
#include "dupli/service.hpp"

namespace dupli {
namespace gui {

class FilterLabel;
class ThumbnailPopup;

/// Categorized, filterable view of one scan.
///
/// Rows are real widgets rather than tree nodes so each entry can carry the
/// colour that explains it (green = keep, orange = duplicate, blue = unique,
/// red = unreadable), a real checkbox, and a filter highlight. The view renders
/// exactly what the backend reported; it never re-derives duplicate decisions.
class ResultView : public wxPanel {
public:
    using DedupeHandler = std::function<void(std::vector<DuplicateGroup>)>;

    explicit ResultView(wxWindow* parent);
    ~ResultView() override;

    void show_scan(std::shared_ptr<const ScanResult> scan,
                   std::shared_ptr<const ClassificationResult> classification,
                   std::shared_ptr<const Report> report);
    void clear(const wxString& message);

    bool has_data() const { return m_scan != nullptr; }
    size_t duplicate_group_count() const;
    size_t perceptual_group_count() const { return m_perceptualRows.size(); }

    /// Duplicate groups with only the duplicate files that are still ticked.
    /// The suggested keeper (first file) is always included.
    std::vector<DuplicateGroup> selected_duplicate_groups() const;
    /// Unique files whose checkbox is ticked.
    std::vector<ScannedEntry> selected_unique_files() const;
    std::vector<std::filesystem::path> selected_duplicate_paths() const;

    void set_dedupe_handler(DedupeHandler handler) { m_dedupeHandler = std::move(handler); }

private:
    struct DuplicateRowData {
        DuplicateGroup group;
        wxCheckBox* groupCheck = nullptr;
        /// A checkbox and the exact file it controls. Stored by path because a
        /// live filter can hide rows, so a checkbox's vector index is not the
        /// group's file index.
        std::vector<std::pair<wxCheckBox*, std::string>> duplicateChecks;
    };
    struct UniqueRowData {
        ScannedEntry entry;
        wxCheckBox* check = nullptr;
    };
    struct PerceptualRowData {
        DuplicateRowData row;
        ReportGroup reportGroup;
    };
    struct SectionHeader {
        wxWindow* row = nullptr;
        wxButton* up = nullptr;
        wxButton* down = nullptr;
    };

    void create_controls();
    void rebuild();
    void add_section_header(const wxString& text, const wxColour& colour,
                            const wxString& helpTitle = wxEmptyString,
                            const wxString& helpText = wxEmptyString);
    void scroll_to_section(int index);
    void refresh_section_arrows();
    void update_headline();
    void on_filter_changed(wxCommandEvent& event);
    void on_filter_text(wxCommandEvent& event);
    void toggle_group(DuplicateRowData& row, bool checked);
    void ignore_paths(const std::vector<std::filesystem::path>& paths);
    void open_group_details(const DuplicateGroup& group, size_t initialCopy);
    void open_perceptual_details(const ReportGroup& reportGroup, const DuplicateGroup& group,
                                 size_t initialCopy);
    void attach_image_hover(FilterLabel* label, const std::filesystem::path& path);
    void open_details(const std::vector<std::filesystem::path>& paths, const wxString& title,
                      size_t initialCopy, bool duplicates);

    wxStaticText* m_headline = nullptr;
    wxChoice* m_section_filter = nullptr;
    wxTextCtrl* m_search = nullptr;
    wxButton* m_clearFilter = nullptr;
    wxScrolledWindow* m_rowsHost = nullptr;
    wxBoxSizer* m_rows = nullptr;
    std::vector<SectionHeader> m_sectionHeaders;

    std::shared_ptr<const ScanResult> m_scan;
    std::shared_ptr<const ClassificationResult> m_classification;
    std::shared_ptr<const Report> m_report;
    std::vector<DuplicateRowData> m_duplicateRows;
    std::vector<PerceptualRowData> m_perceptualRows;
    std::vector<UniqueRowData> m_uniqueRows;
    ThumbnailPopup* m_hoverPreview = nullptr;

    /// Paths the user explicitly unticked. Kept across filter rebuilds.
    std::set<std::string> m_unchecked;
    DedupeHandler m_dedupeHandler;
    wxString m_empty_message = "Run a scan to see results here.";
};

} // namespace gui
} // namespace dupli
