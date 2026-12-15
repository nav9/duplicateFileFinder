#include "dupli/gui/result_view.hpp"

#include "dupli/gui/preview_dialog.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/dcbuffer.h>
#include <wx/sizer.h>

#include <algorithm>
#include <string>
#include <utility>

namespace dupli {
namespace gui {

namespace {

// Building an unbounded number of widgets would freeze the UI. The saved report
// always contains everything, so the view caps its own output and says so.
constexpr size_t kMaxGroups = 400;
constexpr size_t kMaxUniqueRows = 1200;
constexpr size_t kMaxReportGroups = 300;

const ReportCategory* find_category(const Report& report, const std::string& id) {
    for (const auto& category : report.categories) {
        if (category.id == id) return &category;
    }
    return nullptr;
}

} // namespace

/// One line of text split into before/match/after labels. The match is bold and
/// highlighted; the separate labels keep the row readable by screen readers
/// (AT-SPI can see each piece of text) instead of an owner-drawn panel with no
/// accessible content.
class FilterLabel : public wxPanel {
public:
    FilterLabel(wxWindow* parent, const wxString& text, const wxColour& colour,
                std::function<void()> on_click = {})
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
          m_text(text),
          m_colour(colour),
          m_onClick(std::move(on_click)) {
        SetBackgroundColour(theme::kFieldBg);
        SetForegroundColour(colour);
        SetName(text);
        SetToolTip(text);

        auto* sizer = new wxBoxSizer(wxHORIZONTAL);
        m_before = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_hit = new wxStaticText(this, wxID_ANY, wxEmptyString);
        m_after = new wxStaticText(this, wxID_ANY, wxEmptyString);
        sizer->Add(m_before, 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(m_hit, 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(m_after, 0, wxALIGN_CENTER_VERTICAL);
        SetSizer(sizer);

        if (m_onClick) {
            for (wxWindow* window : {static_cast<wxWindow*>(this), static_cast<wxWindow*>(m_before),
                                     static_cast<wxWindow*>(m_hit),
                                     static_cast<wxWindow*>(m_after)}) {
                window->SetCursor(wxCursor(wxCURSOR_HAND));
                window->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent&) { m_onClick(); });
            }
        }
        update_parts();
    }

    void set_needle(const wxString& needle) {
        const wxString lower = needle.Lower();
        if (lower == m_needle) return;
        m_needle = lower;
        update_parts();
    }

    void update_size() { update_parts(); }

private:
    void update_parts() {
        const wxFont base = GetFont();
        const int match =
            m_needle.empty() ? wxNOT_FOUND : m_text.Lower().Find(m_needle);
        const wxString before = match == wxNOT_FOUND
                                    ? m_text
                                    : m_text.Left(static_cast<size_t>(match));
        const wxString hit = match == wxNOT_FOUND
                                 ? wxString()
                                 : m_text.Mid(static_cast<size_t>(match), m_needle.length());
        const wxString after = match == wxNOT_FOUND
                                   ? wxString()
                                   : m_text.Mid(static_cast<size_t>(match) +
                                                m_needle.length());

        auto apply = [&](wxStaticText* label, const wxString& value, bool highlighted) {
            label->SetLabel(value);
            label->SetForegroundColour(highlighted ? theme::kHighlight : m_colour);
            wxFont font = base;
            if (highlighted) font.MakeBold();
            label->SetFont(font);
            label->Show(!value.empty());
        };
        apply(m_before, before, false);
        apply(m_hit, hit, true);
        apply(m_after, after, false);
        Layout();
        InvalidateBestSize();
    }

    wxString m_text;
    wxColour m_colour;
    wxString m_needle;
    std::function<void()> m_onClick;
    wxStaticText* m_before = nullptr;
    wxStaticText* m_hit = nullptr;
    wxStaticText* m_after = nullptr;
};

ResultView::ResultView(wxWindow* parent) : wxPanel(parent, wxID_ANY) {
    create_controls();
    clear(m_empty_message);
}

void ResultView::create_controls() {
    theme::apply_page(this);
    auto* sizer = new wxBoxSizer(wxVERTICAL);

    m_headline = new wxStaticText(this, wxID_ANY, m_empty_message);
    m_headline->SetForegroundColour(theme::kText);
    m_headline->Wrap(900);
    sizer->Add(m_headline, 0, wxALL | wxEXPAND, 6);

    auto* filterBar = new wxBoxSizer(wxHORIZONTAL);
    filterBar->Add(new wxStaticText(this, wxID_ANY, "Show:"), 0,
                   wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    m_section_filter = new wxChoice(this, wxID_ANY);
    m_section_filter->Append("Everything");
    m_section_filter->Append("Duplicate files");
    m_section_filter->Append("Duplicate trees");
    m_section_filter->Append("Unique files");
    m_section_filter->Append("Unreadable entries");
    m_section_filter->Append("Other findings");
    m_section_filter->SetSelection(0);
    m_section_filter->SetToolTip("Choose which result category to display");
    filterBar->Add(m_section_filter, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);

    filterBar->Add(new wxStaticText(this, wxID_ANY, "Filter:"), 0,
                   wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    m_search = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(240, -1));
    // No placeholder: the visible "Filter:" label already explains the field,
    // and wxGTK 3.0's hint handling interfered with the entry's text buffer.
    m_search->SetToolTip("Matching text is highlighted; the list updates as you type");
    filterBar->Add(m_search, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    m_clearFilter = theme::secondary_button(this, wxID_ANY, "Clear");
    m_clearFilter->SetToolTip("Remove the filter text");
    filterBar->Add(m_clearFilter, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(filterBar, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);

    m_rowsHost = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxVSCROLL | wxHSCROLL);
    m_rowsHost->SetBackgroundColour(theme::kFieldBg);
    m_rowsHost->SetScrollRate(12, 12);
    m_rows = new wxBoxSizer(wxVERTICAL);
    m_rowsHost->SetSizer(m_rows);
    sizer->Add(m_rowsHost, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

    SetSizer(sizer);

    m_section_filter->Bind(wxEVT_CHOICE, &ResultView::on_filter_changed, this);
    m_search->Bind(wxEVT_TEXT, &ResultView::on_filter_text, this);
    m_clearFilter->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_search->SetValue(wxEmptyString);
        rebuild();
    });
}

void ResultView::clear(const wxString& message) {
    m_scan.reset();
    m_classification.reset();
    m_report.reset();
    m_duplicateRows.clear();
    m_uniqueRows.clear();
    m_unchecked.clear();
    m_sectionHeaders.clear();
    if (m_rows) m_rows->Clear(true);
    m_empty_message = message;
    if (m_headline) {
        m_headline->SetLabel(message);
        m_headline->Wrap(900);
    }
    if (m_section_filter) m_section_filter->Enable(false);
    if (m_search) m_search->Enable(false);
    if (m_clearFilter) m_clearFilter->Enable(false);
    if (m_rowsHost) {
        m_rowsHost->Layout();
        m_rowsHost->FitInside();
    }
}

size_t ResultView::duplicate_group_count() const { return m_duplicateRows.size(); }

void ResultView::add_section_header(const wxString& text, const wxColour& colour,
                                    const wxString& helpTitle, const wxString& helpText) {
    auto* row = new wxPanel(m_rowsHost, wxID_ANY);
    row->SetBackgroundColour(theme::kFieldBg);
    auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);

    auto* label = new FilterLabel(row, text, colour);
    wxFont font = label->GetFont();
    font.MakeBold();
    font.SetPointSize(font.GetPointSize() + 1);
    label->SetFont(font);
    label->update_size();
    rowSizer->Add(label, 0, wxALIGN_CENTER_VERTICAL);

    if (!helpText.empty()) {
        auto* help = theme::help_button(row, helpTitle, helpText);
        help->SetName("Help: " + helpTitle);
        rowSizer->Add(help, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 6);
    }
    rowSizer->AddStretchSpacer(1);

    auto* up = theme::icon_button(row, wxID_ANY, wxART_GO_UP, "Previous section",
                                  wxSize(28, theme::kButtonHeight));
    auto* down = theme::icon_button(row, wxID_ANY, wxART_GO_DOWN, "Next section",
                                    wxSize(28, theme::kButtonHeight));
    up->SetName("Previous section");
    down->SetName("Next section");
    rowSizer->Add(up, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    rowSizer->Add(down, 0, wxALIGN_CENTER_VERTICAL);
    row->SetSizer(rowSizer);

    const int index = static_cast<int>(m_sectionHeaders.size());
    m_sectionHeaders.push_back({row, up, down});
    up->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) { scroll_to_section(index - 1); });
    down->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) { scroll_to_section(index + 1); });
    m_rows->Add(row, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM | wxEXPAND, 6);
}

void ResultView::refresh_section_arrows() {
    for (size_t index = 0; index < m_sectionHeaders.size(); ++index) {
        SectionHeader& header = m_sectionHeaders[index];
        if (header.up) header.up->Enable(index > 0);
        if (header.down) header.down->Enable(index + 1 < m_sectionHeaders.size());
    }
}

void ResultView::scroll_to_section(int index) {
    if (!m_rowsHost || index < 0 || static_cast<size_t>(index) >= m_sectionHeaders.size()) return;
    wxWindow* row = m_sectionHeaders[static_cast<size_t>(index)].row;
    if (!row) return;
    // Scroll rate is 12 pixels per unit; scroll so the section title sits at the
    // top edge (with a small margin) of the results area.
    const int y = std::max(0, row->GetPosition().y - 8);
    m_rowsHost->Scroll(0, y / 12);
    m_rowsHost->Refresh();
}

void ResultView::show_scan(std::shared_ptr<const ScanResult> scan,
                           std::shared_ptr<const ClassificationResult> classification,
                           std::shared_ptr<const Report> report) {
    m_scan = std::move(scan);
    m_classification = std::move(classification);
    m_report = std::move(report);
    m_unchecked.clear();
    if (m_section_filter) m_section_filter->Enable(true);
    if (m_search) m_search->Enable(true);
    if (m_clearFilter) m_clearFilter->Enable(true);
    rebuild();
    update_headline();
}

std::vector<DuplicateGroup> ResultView::selected_duplicate_groups() const {
    std::vector<DuplicateGroup> result;
    for (const auto& row : m_duplicateRows) {
        if (row.group.files.size() < 2) continue;
        DuplicateGroup selected;
        selected.digest_hex = row.group.digest_hex;
        selected.size = row.group.size;
        selected.files.push_back(row.group.files.front()); // keeper always stays
        for (size_t index = 1; index < row.group.files.size(); ++index) {
            const std::string key = path_to_utf8(row.group.files[index].path);
            if (m_unchecked.find(key) == m_unchecked.end()) {
                selected.files.push_back(row.group.files[index]);
            }
        }
        if (selected.files.size() > 1) result.push_back(std::move(selected));
    }
    return result;
}

std::vector<ScannedEntry> ResultView::selected_unique_files() const {
    std::vector<ScannedEntry> result;
    for (const auto& row : m_uniqueRows) {
        if (m_unchecked.find(path_to_utf8(row.entry.path)) == m_unchecked.end()) {
            result.push_back(row.entry);
        }
    }
    return result;
}

std::vector<std::filesystem::path> ResultView::selected_duplicate_paths() const {
    std::vector<std::filesystem::path> result;
    for (const auto& group : selected_duplicate_groups()) {
        for (size_t index = 1; index < group.files.size(); ++index) {
            result.push_back(group.files[index].path);
        }
    }
    return result;
}

void ResultView::update_headline() {
    if (!m_headline) return;
    if (!m_scan || !m_report || !m_classification) {
        m_headline->SetLabel(m_empty_message);
        return;
    }
    const ReportSummary& summary = m_report->summary;
    uintmax_t reclaimable = 0;
    for (const auto& group : m_classification->grouping.groups) {
        reclaimable += group.reclaimable_bytes();
    }

    // duplicate_files counts every member of a duplicate set, including the
    // copy that is kept, so the actionable duplicate count is the excess.
    const size_t redundant = summary.duplicate_files > summary.duplicate_groups
                                 ? summary.duplicate_files - summary.duplicate_groups
                                 : 0;
    // ASCII separators only: a narrow literal containing a non-ASCII character
    // can be dropped entirely by wxString's locale conversion on GTK, which
    // silently deleted whole parts of this headline.
    wxString text = format_count(summary.files_scanned) + " file(s) found  |  " +
                    format_count(redundant) + " duplicate(s) in " +
                    format_count(summary.duplicate_groups) + " set(s)  |  " +
                    format_count(summary.unique_files) + " unique  |  " +
                    format_bytes(reclaimable) + " reclaimable";
    if (!m_report->scan_complete) {
        text += "  |  scan incomplete (unreadable entries listed)";
    }
    m_headline->SetLabel(text);
    m_headline->Wrap(900);
    Layout();
}

void ResultView::toggle_group(DuplicateRowData& row, bool checked) {
    // Update every duplicate in the group, including copies hidden by the live
    // filter, then reflect the state in the checkboxes that are on screen.
    for (size_t index = 1; index < row.group.files.size(); ++index) {
        const std::string key = path_to_utf8(row.group.files[index].path);
        if (checked) {
            m_unchecked.erase(key);
        } else {
            m_unchecked.insert(key);
        }
    }
    for (auto& entry : row.duplicateChecks) {
        entry.first->SetValue(checked);
    }
    update_headline();
}

void ResultView::open_group_details(const DuplicateGroup& group, size_t initialCopy) {
    if (group.files.empty()) return;
    std::vector<PreviewEntry> entries;
    for (size_t index = 0; index < group.files.size(); ++index) {
        const ScannedEntry& file = group.files[index];
        PreviewEntry entry;
        entry.path = file.path;
        entry.size = file.size;
        entry.note = index == 0 ? "Suggested copy to keep" : "Duplicate";
        entry.details = "Path: " + wxFromPath(file.path) +
                        "\nRelative path: " + wxFromPath(file.relative_path) +
                        "\nSize: " + format_bytes(file.size) +
                        "\nRole: " + entry.note +
                        "\nDigest: " + fromUtf8(group.digest_hex) +
                        "\n\nIdentical bytes can still serve different purposes in different "
                        "project paths. The suggestion is only a suggestion; untick anything "
                        "you want to keep.";
        entries.push_back(std::move(entry));
    }

    DetailsDialog dialog(
        this, "Duplicate details", std::move(entries), initialCopy, true,
        [this, group](std::vector<std::filesystem::path> dedupePaths) {
            // The dialog can change which copy is kept and which copies are
            // de-duplicated. Rebuild the group in [keeper, duplicates...] order.
            std::set<std::string> dedupeKeys;
            for (const auto& path : dedupePaths) dedupeKeys.insert(path_to_utf8(path));
            DuplicateGroup selected;
            selected.digest_hex = group.digest_hex;
            selected.size = group.size;
            std::vector<ScannedEntry> duplicates;
            for (const auto& file : group.files) {
                if (dedupeKeys.find(path_to_utf8(file.path)) != dedupeKeys.end()) {
                    duplicates.push_back(file);
                } else if (selected.files.empty()) {
                    selected.files.push_back(file); // the chosen keeper
                }
            }
            for (auto& file : duplicates) selected.files.push_back(std::move(file));
            if (selected.files.size() > 1 && m_dedupeHandler) {
                m_dedupeHandler({selected});
            }
        });
    dialog.ShowModal();
}

void ResultView::open_details(const std::vector<std::filesystem::path>& paths,
                              const wxString& title, size_t initialCopy, bool duplicates) {
    std::vector<PreviewEntry> entries;
    for (const auto& path : paths) {
        PreviewEntry entry;
        entry.path = path;
        entry.note = duplicates ? "Duplicate" : "Entry";
        std::error_code size_error;
        const uintmax_t size = std::filesystem::file_size(path, size_error);
        if (!size_error) entry.size = size;
        entry.details = "Path: " + wxFromPath(path);
        if (m_classification) {
            for (const auto& file : m_classification->grouping.unique_files) {
                if (file.path == path) {
                    entry.note = "Unique file";
                    entry.details += "\nRelative path: " + wxFromPath(file.relative_path) +
                                     "\nSize: " + format_bytes(file.size);
                    break;
                }
            }
            for (const auto& file : m_classification->grouping.unreadable_files) {
                if (file.path == path) {
                    entry.note = "Unreadable entry";
                    entry.details += "\nError: " + fromUtf8(file.error);
                    break;
                }
            }
        }
        entries.push_back(std::move(entry));
    }
    if (entries.empty()) return;
    DetailsDialog dialog(this, title, std::move(entries), initialCopy, duplicates, {});
    dialog.ShowModal();
}

void ResultView::rebuild() {
    if (!m_rows || !m_scan || !m_classification || !m_report) return;

    m_rows->Clear(true);
    m_duplicateRows.clear();
    m_uniqueRows.clear();
    m_sectionHeaders.clear();
    m_rowsHost->Freeze();

    const int selected = m_section_filter ? m_section_filter->GetSelection() : 0;
    const wxString needle =
        m_search && !m_search->GetValue().empty() ? m_search->GetValue().Lower() : wxString();
    auto matches = [&needle](const wxString& text) {
        return needle.empty() || text.Lower().Contains(needle);
    };
    size_t renderedSections = 0;

    // --- Duplicate files ---------------------------------------------------
    const bool wantDuplicates = selected == 0 || selected == 1;
    if (wantDuplicates && !m_classification->grouping.groups.empty()) {
        const size_t groups = m_classification->grouping.groups.size();
        size_t renderedGroups = 0;

        add_section_header("Duplicate files (" + format_count(groups) + ")", theme::kText);
        ++renderedSections;

        for (const auto& group : m_classification->grouping.groups) {
            if (renderedGroups >= kMaxGroups) {
                auto* more = new FilterLabel(
                    m_rowsHost,
                    "... and " + format_count(groups - renderedGroups) +
                        " more set(s); use Workspace > Save report to see all",
                    theme::kMuted);
                m_rows->Add(more, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 6);
                break;
            }
            bool groupMatches = needle.empty();
            for (const auto& file : group.files) {
                if (matches(wxFromPath(file.path))) {
                    groupMatches = true;
                    break;
                }
            }
            if (!groupMatches) continue;
            ++renderedGroups;

            DuplicateRowData data;
            data.group = group;

            auto* groupRow = new wxPanel(m_rowsHost, wxID_ANY);
            groupRow->SetBackgroundColour(theme::kFieldBg);
            auto* groupSizer = new wxBoxSizer(wxHORIZONTAL);
            data.groupCheck = new wxCheckBox(groupRow, wxID_ANY, wxEmptyString);
            data.groupCheck->SetName("Include every duplicate in this set");
            data.groupCheck->SetToolTip("Include every duplicate in this set");
            data.groupCheck->SetValue(true);
            groupSizer->Add(data.groupCheck, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
            wxString title = format_count(group.files.size()) + " identical file(s), " +
                             format_bytes(group.size) + " each  -  " +
                             format_bytes(group.reclaimable_bytes()) + " reclaimable";
            auto* titleLabel = new FilterLabel(groupRow, title, theme::kText);
            titleLabel->set_needle(needle);
            groupSizer->Add(titleLabel, 0, wxALIGN_CENTER_VERTICAL);
            groupSizer->AddStretchSpacer(1);
            // A low-emphasis link-style button at the end of each duplicate set
            // opens the same Duplicate details window as clicking a file row.
            auto* detailsButton = new wxButton(groupRow, wxID_ANY, "View details",
                                               wxDefaultPosition, wxDefaultSize,
                                               wxBU_EXACTFIT | wxBORDER_NONE);
            detailsButton->SetBackgroundColour(theme::kFieldBg);
            detailsButton->SetForegroundColour(theme::kAccentSoft);
            wxFont linkFont = detailsButton->GetFont();
            linkFont.SetUnderlined(true);
            detailsButton->SetFont(linkFont);
            detailsButton->SetToolTip("Open the duplicate details window for this set");
            detailsButton->SetName("View details");
            detailsButton->SetMinSize(wxSize(-1, 22));
            detailsButton->Bind(wxEVT_BUTTON, [this, group](wxCommandEvent&) {
                open_group_details(group, 0);
            });
            groupSizer->Add(detailsButton, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 10);
            groupRow->SetSizer(groupSizer);
            m_rows->Add(groupRow, 0, wxLEFT | wxRIGHT | wxTOP | wxEXPAND, 8);

            bool anyUnchecked = false;
            for (size_t index = 0; index < group.files.size(); ++index) {
                const ScannedEntry& file = group.files[index];
                const bool keeper = index == 0;
                if (!keeper && m_unchecked.find(path_to_utf8(file.path)) != m_unchecked.end()) {
                    anyUnchecked = true;
                }
                if (!matches(wxFromPath(file.path))) continue;

                auto* row = new wxPanel(m_rowsHost, wxID_ANY);
                row->SetBackgroundColour(theme::kFieldBg);
                auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);
                if (keeper) {
                    rowSizer->AddSpacer(26);
                } else {
                    auto* check = new wxCheckBox(row, wxID_ANY, wxEmptyString);
                    const std::string key = path_to_utf8(file.path);
                    check->SetName("Include " + key);
                    check->SetToolTip("Include " + wxFromPath(file.path));
                    check->SetValue(m_unchecked.find(key) == m_unchecked.end());
                    data.duplicateChecks.emplace_back(check, key);
                    rowSizer->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
                }
                wxString label = wxFromPath(file.path);
                if (keeper) label += "   (suggested copy to keep)";
                const wxColour colour = keeper ? theme::kKeepGreen : theme::kDuplicateOrange;
                auto* pathLabel = new FilterLabel(
                    row, label, colour,
                    [this, group, keeper, index] {
                        open_group_details(group, keeper ? 0 : index - 1);
                    });
                pathLabel->set_needle(needle);
                rowSizer->Add(pathLabel, 0, wxALIGN_CENTER_VERTICAL);
                row->SetSizer(rowSizer);
                m_rows->Add(row, 0, wxLEFT | wxRIGHT, 12);

                if (!keeper) {
                    wxCheckBox* check = data.duplicateChecks.back().first;
                    const std::string key = data.duplicateChecks.back().second;
                    check->Bind(wxEVT_CHECKBOX, [this, check, key](wxCommandEvent&) {
                        if (check->IsChecked()) {
                            m_unchecked.erase(key);
                        } else {
                            m_unchecked.insert(key);
                        }
                        update_headline();
                    });
                }
            }

            data.groupCheck->SetValue(!anyUnchecked);

            // Bind through the vector index: the vector can reallocate while
            // later groups are built, so a reference to this local would dangle.
            const size_t groupIndex = m_duplicateRows.size();
            data.groupCheck->Bind(wxEVT_CHECKBOX, [this, groupIndex](wxCommandEvent& event) {
                if (groupIndex < m_duplicateRows.size()) {
                    toggle_group(m_duplicateRows[groupIndex], event.IsChecked());
                }
            });
            m_duplicateRows.push_back(std::move(data));
        }
    }

    // --- Unique files ------------------------------------------------------
    const bool wantUnique = selected == 0 || selected == 3;
    if (wantUnique && !m_classification->grouping.unique_files.empty()) {
        const size_t total = m_classification->grouping.unique_files.size();
        add_section_header("Unique files (" + format_count(total) + ")", theme::kText);
        ++renderedSections;
        size_t shown = 0;
        for (const auto& file : m_classification->grouping.unique_files) {
            if (shown >= kMaxUniqueRows) {
                auto* more = new FilterLabel(
                    m_rowsHost,
                    "... and " + format_count(total - shown) +
                        " more unique file(s); save the report to list them all",
                    theme::kMuted);
                m_rows->Add(more, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 6);
                break;
            }
            if (!matches(wxFromPath(file.path))) continue;
            ++shown;

            auto* row = new wxPanel(m_rowsHost, wxID_ANY);
            row->SetBackgroundColour(theme::kFieldBg);
            auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);
            auto* check = new wxCheckBox(row, wxID_ANY, wxEmptyString);
            const std::string key = path_to_utf8(file.path);
            check->SetName("Include " + key);
            check->SetToolTip("Include " + wxFromPath(file.path));
            check->SetValue(m_unchecked.find(key) == m_unchecked.end());
            rowSizer->Add(check, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
            auto* label = new FilterLabel(row, wxFromPath(file.path) + "   (" +
                                                   format_bytes(file.size) + ")",
                                          theme::kUniqueBlue,
                                          [this, file] {
                                              open_details({file.path}, "Unique file details", 0,
                                                           false);
                                          });
            label->set_needle(needle);
            rowSizer->Add(label, 0, wxALIGN_CENTER_VERTICAL);
            row->SetSizer(rowSizer);
            m_rows->Add(row, 0, wxLEFT | wxRIGHT, 12);

            UniqueRowData unique;
            unique.entry = file;
            unique.check = check;
            m_uniqueRows.push_back(unique);
            check->Bind(wxEVT_CHECKBOX, [this, check, key](wxCommandEvent&) {
                if (check->IsChecked()) {
                    m_unchecked.erase(key);
                } else {
                    m_unchecked.insert(key);
                }
            });
        }
    }

    // --- Unreadable entries ------------------------------------------------
    const bool wantUnreadable = selected == 0 || selected == 4;
    if (wantUnreadable && !m_classification->grouping.unreadable_files.empty()) {
        add_section_header("Unreadable entries (" +
                               format_count(m_classification->grouping.unreadable_files.size()) +
                               ")",
                           theme::kUnreadableRed);
        ++renderedSections;
        for (const auto& file : m_classification->grouping.unreadable_files) {
            if (!matches(wxFromPath(file.path))) continue;
            auto* label = new FilterLabel(
                m_rowsHost, wxFromPath(file.path) + "   -   " + fromUtf8(file.error),
                theme::kUnreadableRed,
                [this, file] { open_details({file.path}, "Unreadable entry", 0, false); });
            label->set_needle(needle);
            m_rows->Add(label, 0, wxLEFT | wxRIGHT, 14);
        }
    }

    // --- Report-backed categories -----------------------------------------
    if (m_report) {
        const bool wantTrees = selected == 0 || selected == 2;
        const bool wantOther = selected == 0 || selected == 5;
        struct Spec {
            const char* id;
            const char* title;
            bool trees;
        };
        const Spec specs[] = {
            {"tree_duplicates", "Duplicate directory trees", true},
            {"content_sets", "Content-set relationships", false},
            {"relative_path_conflicts", "Same relative path, different content", false},
            {"containers", "Special containers", false},
            {"skipped_links", "Symbolic links (never followed)", false},
            {"excluded_entries", "Excluded entries", false},
            {"empty_directories", "Empty directories", false},
            {"perceptual_similar_images", "Visually similar images (perceptual hash)", false},
            {"unreadable_entries", "Reported unreadable entries", false},
        };
        for (const auto& spec : specs) {
            if (spec.trees && !wantTrees) continue;
            if (!spec.trees && !wantOther) continue;
            if (std::string(spec.id) == "unreadable_entries") continue; // shown above
            const ReportCategory* category = find_category(*m_report, spec.id);
            if (!category || category->groups.empty()) continue;

            wxString helpTitle;
            wxString helpText;
            if (std::string(spec.id) == "content_sets") {
                helpTitle = "Content-set relationships";
                helpText =
                    "Content-set relationships compare whole selected roots by the contents they "
                    "hold, ignoring where files sit inside each root. They show whether two roots "
                    "share the same set of file contents (possibly in a different folder layout), "
                    "whether one is a strict subset of the other, or whether they only partly "
                    "overlap. A content-set match is different from an exact duplicate folder tree "
                    "and does not prove that the folders are identical.";
                if (!category->description.empty()) helpText += "\n\n" + fromUtf8(category->description);
            } else if (std::string(spec.id) == "perceptual_similar_images") {
                helpTitle = "Visually similar images";
                helpText = category->description.empty()
                               ? wxString("Images with similar perceptual hashes. They are not "
                                          "proven byte-identical and are never de-duplicated "
                                          "automatically.")
                               : fromUtf8(category->description);
            }
            add_section_header(fromUtf8(spec.title) + " (" + format_count(category->groups.size()) +
                                   ")",
                               spec.trees ? theme::kDuplicateOrange : theme::kText, helpTitle,
                               helpText);
            ++renderedSections;

            size_t rendered = 0;
            for (const auto& group : category->groups) {
                if (rendered >= kMaxReportGroups) break;
                bool groupMatches = needle.empty() || matches(fromUtf8(group.title)) ||
                                    matches(fromUtf8(group.evidence));
                for (const auto& item : group.items) {
                    if (matches(fromUtf8(item.path))) groupMatches = true;
                }
                if (!groupMatches) continue;
                ++rendered;

                auto* titleLabel = new FilterLabel(
                    m_rowsHost, fromUtf8(group.title) + "   -   " + fromUtf8(group.evidence),
                    theme::kText);
                titleLabel->set_needle(needle);
                m_rows->Add(titleLabel, 0, wxLEFT | wxRIGHT | wxTOP, 12);

                const bool perceptual =
                    std::string(spec.id) == "perceptual_similar_images";
                for (size_t itemIndex = 0; itemIndex < group.items.size(); ++itemIndex) {
                    const auto& item = group.items[itemIndex];
                    if (!matches(fromUtf8(item.path))) continue;
                    wxColour colour = spec.trees ? theme::kDuplicateOrange : theme::kMuted;
                    if (perceptual) {
                        colour = itemIndex == 0 ? theme::kKeepGreen : theme::kDuplicateOrange;
                    }
                    auto* label = new FilterLabel(
                        m_rowsHost, fromUtf8(item.path) +
                                        (item.note.empty() ? wxString()
                                                           : "   (" + fromUtf8(item.note) + ")"),
                        colour, [this, item] {
                            open_details({std::filesystem::path(item.path)},
                                         "Entry details", 0, false);
                        });
                    label->set_needle(needle);
                    m_rows->Add(label, 0, wxLEFT | wxRIGHT, 26);
                }
            }
        }
    }

    if (renderedSections == 0) {
        const wxString text = needle.empty() ? wxString("No results in this category.")
                                             : "No entries match \"" + m_search->GetValue() + "\".";
        auto* empty = new FilterLabel(m_rowsHost, text, theme::kMuted);
        m_rows->Add(empty, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 6);
    }

    refresh_section_arrows();
    m_rowsHost->Layout();
    m_rowsHost->FitInside();
    m_rowsHost->Thaw();
}

void ResultView::on_filter_changed(wxCommandEvent&) { rebuild(); }

void ResultView::on_filter_text(wxCommandEvent&) { rebuild(); }

} // namespace gui
} // namespace dupli
