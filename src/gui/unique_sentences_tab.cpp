#include "dupli/gui/unique_sentences_tab.hpp"

#include "dupli/gui/async_task.hpp"
#include "dupli/gui/file_dialog_helper.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"
#include "dupli/real_filesystem.hpp"

#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clipbrd.h>
#include <wx/msgdlg.h>
#include <wx/radiobut.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/textctrl.h>
#include <wx/timer.h>

#include <algorithm>
#include <functional>
#include <sstream>
#include <string>
#include <utility>

namespace dupli {
namespace gui {

namespace {

constexpr size_t kMaxPreviewRows = 20000;

void refresh_list_selection(wxListCtrl* list, const std::function<wxColour(long)>& baseColour) {
    if (!list) return;
    const long selected = list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    for (long row = 0; row < list->GetItemCount(); ++row) {
        const bool active = row == selected;
        list->SetItemBackgroundColour(row, active ? theme::kAccent : theme::kFieldBg);
        list->SetItemTextColour(row, active ? *wxWHITE : baseColour(row));
    }
    list->Refresh();
}

void install_list_selection_highlight(wxListCtrl* list,
                                      const std::function<wxColour(long)>& baseColour) {
    if (!list) return;
    list->Bind(wxEVT_LIST_ITEM_SELECTED, [list, baseColour](wxListEvent& event) {
        event.Skip();
        list->CallAfter([list, baseColour] { refresh_list_selection(list, baseColour); });
    });
    list->Bind(wxEVT_LIST_ITEM_DESELECTED, [list, baseColour](wxListEvent& event) {
        event.Skip();
        list->CallAfter([list, baseColour] { refresh_list_selection(list, baseColour); });
    });
}

wxString encoding_label(TextEncoding encoding) {
    switch (encoding) {
    case TextEncoding::Auto: return "Automatic";
    case TextEncoding::Utf8: return "UTF-8";
    case TextEncoding::Utf16LE: return "UTF-16 LE";
    case TextEncoding::Utf16BE: return "UTF-16 BE";
    case TextEncoding::Latin1: return "Latin-1";
    }
    return "Automatic";
}

TextEncoding encoding_from_index(int index) {
    switch (index) {
    case 1: return TextEncoding::Utf8;
    case 2: return TextEncoding::Utf16LE;
    case 3: return TextEncoding::Utf16BE;
    case 4: return TextEncoding::Latin1;
    default: return TextEncoding::Auto;
    }
}

wxString snippet_of(const std::string& text) {
    std::string flat;
    flat.reserve(text.size());
    bool space = false;
    for (char character : text) {
        if (character == '\n' || character == '\r' || character == '\t') {
            if (!space) flat.push_back(' ');
            space = true;
        } else {
            flat.push_back(character);
            space = false;
        }
        if (flat.size() >= 160) break;
    }
    wxString snippet = fromUtf8(flat);
    if (text.size() > flat.size()) snippet += "...";
    return snippet;
}

/// Simple modal that shows the full text of one source.
class SourcePreviewDialog : public wxDialog {
public:
    SourcePreviewDialog(wxWindow* parent, const TextSourceEntry& entry)
        : wxDialog(parent, wxID_ANY, "Text source preview", wxDefaultPosition, wxSize(760, 560),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, entry.path.empty() ? fromUtf8(entry.label)
                                                             : wxFromPath(entry.path)),
                   0, wxALL, 10);
        auto* text = new wxTextCtrl(this, wxID_ANY, fromUtf8(entry.text), wxDefaultPosition,
                                    wxDefaultSize, wxTE_MULTILINE | wxTE_READONLY);
        theme::apply_field(text);
        outer->Add(text, 1, wxEXPAND | wxALL, 10);
        // No bottom Close button: the title bar already provides one.
        SetSizer(outer);
        SetEscapeId(wxID_CANCEL);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(520, 380));
        CentreOnParent();
    }
};

/// Text entry for pasted text.
class PasteDialog : public wxDialog {
public:
    explicit PasteDialog(wxWindow* parent)
        : wxDialog(parent, wxID_ANY, "Paste text", wxDefaultPosition, wxSize(700, 480),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
        theme::apply_page(this);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(theme::hint(this, "Paste text below. It is compared only; nothing is run."), 0,
                   wxALL | wxEXPAND, 10);
        m_text = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                wxTE_MULTILINE);
        theme::apply_field(m_text);
        sizer->Add(m_text, 1, wxEXPAND | wxLEFT | wxRIGHT, 10);
        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer(1);
        buttons->Add(new wxButton(this, wxID_CANCEL, "Cancel"), 0, wxRIGHT, 8);
        buttons->Add(theme::primary_button(this, wxID_OK, "Add text"), 0);
        sizer->Add(buttons, 0, wxEXPAND | wxALL, 10);
        SetSizer(sizer);
        theme::apply_dark_labels(this);
        m_text->SetFocus();
    }

    std::string text() const { return toUtf8(m_text->GetValue()); }

private:
    wxTextCtrl* m_text = nullptr;
};

/// Source manager. Changes are written to the tab (and its workspace) as they
/// happen; the dialog has no Done/Cancel pair, only Close.
class SourcesDialog : public wxDialog {
public:
    SourcesDialog(wxWindow* parent, std::vector<TextSourceEntry>& entries,
                  std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "Text sources", wxDefaultPosition, wxSize(860, 560),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_entries(entries),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Text sources (read-only)"), 0, wxALL, 10);
        outer->Add(theme::hint(this, "The first occurrence of a sentence is kept, so the order of "
                                     "these sources matters. Changes save immediately."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 10);

        m_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 300),
                                wxLC_REPORT | wxLC_SINGLE_SEL);
        m_list->InsertColumn(0, "Source", wxLIST_FORMAT_LEFT, 260);
        m_list->InsertColumn(1, "Preview", wxLIST_FORMAT_LEFT, 420);
        m_list->InsertColumn(2, "Encoding", wxLIST_FORMAT_LEFT, 110);
        theme::apply_field(m_list);
        outer->Add(m_list, 1, wxEXPAND | wxLEFT | wxRIGHT, 10);

        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* addFiles = theme::secondary_button(this, wxID_ANY, "Add text files...");
        auto* addPasted = theme::secondary_button(this, wxID_ANY, "Add pasted text...");
        m_preview = theme::secondary_button(this, wxID_ANY, "Preview");
        m_preview->Enable(false);
        auto* remove = new wxButton(this, wxID_ANY, "Remove");
        auto* clear = new wxButton(this, wxID_ANY, "Clear all");
        row->Add(addFiles, 0, wxRIGHT, 6);
        row->Add(addPasted, 0, wxRIGHT, 6);
        row->Add(m_preview, 0, wxRIGHT, 6);
        row->Add(remove, 0, wxRIGHT, 6);
        row->Add(clear, 0);
        row->AddStretchSpacer(1);
        outer->Add(row, 0, wxALL, 10);

        auto* encodingRow = new wxBoxSizer(wxHORIZONTAL);
        encodingRow->Add(new wxStaticText(this, wxID_ANY, "File encoding for newly added files:"), 0,
                         wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_encoding = new wxChoice(this, wxID_ANY);
        for (int index = 0; index < 5; ++index) {
            m_encoding->Append(encoding_label(encoding_from_index(index)));
        }
        m_encoding->SetSelection(0);
        encodingRow->Add(m_encoding, 0, wxALIGN_CENTER_VERTICAL);
        encodingRow->AddStretchSpacer(1);
        outer->Add(encodingRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

        // No bottom Close button: the title bar already provides one.
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetEscapeId(wxID_CANCEL);
        SetMinSize(wxSize(680, 440));
        CentreOnParent();
        refresh();

        addFiles->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add_files(); });
        addPasted->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add_pasted(); });
        m_preview->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { preview_selected(); });
        remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { remove_selected(); });
        clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { clear_all(); });
        install_list_selection_highlight(
            m_list, [](long) { return theme::kText; });
        m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) {
            m_preview->Enable(m_list->GetNextItem(-1, wxLIST_NEXT_ALL,
                                                  wxLIST_STATE_SELECTED) >= 0);
        });
        m_list->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) {
            m_preview->Enable(m_list->GetNextItem(-1, wxLIST_NEXT_ALL,
                                                  wxLIST_STATE_SELECTED) >= 0);
        });
        m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED,
                     [this](wxListEvent&) { preview_selected(); });
    }

private:
    void changed() {
        refresh();
        if (m_onChanged) m_onChanged();
    }

    void refresh() {
        m_list->Freeze();
        m_list->DeleteAllItems();
        for (const auto& entry : m_entries) {
            const long row = m_list->InsertItem(
                m_list->GetItemCount(),
                entry.path.empty() ? fromUtf8(entry.label) : wxFromPath(entry.path));
            m_list->SetItem(row, 1, snippet_of(entry.text));
            m_list->SetItem(row, 2, encoding_label(entry.detected));
        }
        m_list->Thaw();
        m_preview->Enable(false);
    }

    void add_files() {
        const std::vector<std::string> paths = FileDialogHelper::ShowOpenFileDialog(
            this, "Add text files",
            "Text files (*.txt;*.md;*.csv;*.log;*.json;*.xml;*.html)|*.txt;*.md;*.csv;*.log;*.json;"
            "*.xml;*.html|All files (*.*)|*.*",
            true);
        if (paths.empty()) return;

        const TextEncoding requested = encoding_from_index(m_encoding->GetSelection());
        RealFileSystem fs;
        wxString problems;
        size_t added = 0;
        for (const auto& raw : paths) {
            const std::filesystem::path file = path_from_utf8(raw);
            auto decoded = read_text_source(fs, file, requested);
            if (decoded.has_error()) {
                problems += "\n" + fromUtf8(raw) + ": " + fromUtf8(decoded.error().message);
                continue;
            }
            if (decoded.value().binary_looking) {
                problems += "\n" + fromUtf8(raw) + ": looks like a binary file.";
                continue;
            }
            TextSourceEntry entry;
            entry.path = file;
            entry.label = raw;
            entry.encoding = requested;
            entry.detected = decoded.value().encoding;
            entry.text = decoded.value().utf8;
            m_entries.push_back(std::move(entry));
            ++added;
        }
        if (!problems.empty()) {
            wxMessageBox("Some files could not be added:" + problems, "Text sources",
                         wxOK | wxICON_WARNING, this);
        }
        if (added == 0 && problems.empty()) {
            wxMessageBox("No file was added.", "Text sources", wxOK | wxICON_INFORMATION, this);
        }
        changed();
    }

    void add_pasted() {
        PasteDialog dialog(this);
        if (dialog.ShowModal() != wxID_OK) return;
        const std::string text = dialog.text();
        if (text.empty()) return;
        TextSourceEntry entry;
        entry.label = "Pasted text " + std::to_string(m_entries.size() + 1);
        entry.encoding = TextEncoding::Utf8;
        entry.detected = TextEncoding::Utf8;
        entry.text = text;
        m_entries.push_back(std::move(entry));
        changed();
    }

    void preview_selected() {
        const long selection = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
        if (selection < 0 || static_cast<size_t>(selection) >= m_entries.size()) return;
        SourcePreviewDialog dialog(this, m_entries[static_cast<size_t>(selection)]);
        dialog.ShowModal();
    }

    void remove_selected() {
        const long selection = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
        if (selection < 0 || static_cast<size_t>(selection) >= m_entries.size()) return;
        m_entries.erase(m_entries.begin() + selection);
        changed();
    }

    void clear_all() {
        if (m_entries.empty()) return;
        if (wxMessageBox("Remove every source from this tab?\n\nThe files themselves are untouched.",
                         "Clear sources", wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION,
                         this) != wxYES) {
            return;
        }
        m_entries.clear();
        changed();
    }

    std::vector<TextSourceEntry>& m_entries;
    std::function<void()> m_onChanged;
    wxListCtrl* m_list = nullptr;
    wxButton* m_preview = nullptr;
    wxChoice* m_encoding = nullptr;
};

/// How the program recognises sentences. Default is one non-empty line; custom
/// markers let structured records span lines. Every change is saved and applied
/// as soon as it is made.
class RulesDialog : public wxDialog {
public:
    RulesDialog(wxWindow* parent, bool lineMode, bool punctuation, const std::string& startMarker,
                const std::string& endMarker, std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "How sentences are split", wxDefaultPosition, wxSize(640, 0),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "How sentences are split"), 0, wxALL, 12);
        outer->Add(theme::hint(this, "The default treats each non-empty line as one sentence. This "
                                     "is predictable for logs, CSV and exported notes."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        auto* box = new wxStaticBoxSizer(theme::group_box(this, "Recognition"), wxVERTICAL);
        auto* boxParent = box->GetStaticBox();
        m_line = new wxRadioButton(boxParent, wxID_ANY,\
                                   "One sentence per non-empty line (recommended)",
                                   wxDefaultPosition, wxDefaultSize, wxRB_GROUP);
        m_punctuation = new wxRadioButton(boxParent, wxID_ANY,
                                          "Split prose on . ! ? using conservative rules");
        m_line->SetValue(!punctuation);
        m_punctuation->SetValue(punctuation);
        box->Add(m_line, 0, wxALL, 6);
        box->Add(m_punctuation, 0, wxALL, 6);
        box->Add(theme::hint(boxParent, "Punctuation mode does not split decimals, initials or "
                                        "common abbreviations."),
                 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* markerBox =
            new wxStaticBoxSizer(theme::group_box(this, "Custom start and end markers"), wxVERTICAL);
        auto* markerParent = markerBox->GetStaticBox();
        markerBox->Add(theme::hint(markerParent,
                                   "When both are set, text from the start marker to the end marker "
                                   "is one sentence even across several lines (for example "
                                   "BEGIN:VCARD and END:VCARD)."),
                       0, wxLEFT | wxRIGHT | wxTOP | wxEXPAND, 6);
        auto* startRow = new wxBoxSizer(wxHORIZONTAL);
        startRow->Add(new wxStaticText(markerParent, wxID_ANY, "Start marker:"), 0,
                      wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_start = new wxTextCtrl(markerParent, wxID_ANY, fromUtf8(startMarker));
        theme::apply_field(m_start);
        startRow->Add(m_start, 1, wxALIGN_CENTER_VERTICAL);
        markerBox->Add(startRow, 0, wxEXPAND | wxALL, 6);
        auto* endRow = new wxBoxSizer(wxHORIZONTAL);
        endRow->Add(new wxStaticText(markerParent, wxID_ANY, "End marker:"), 0,
                    wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_end = new wxTextCtrl(markerParent, wxID_ANY, fromUtf8(endMarker));
        theme::apply_field(m_end);
        endRow->Add(m_end, 1, wxALIGN_CENTER_VERTICAL);
        markerBox->Add(endRow, 0, wxEXPAND | wxALL, 6);
        outer->Add(markerBox, 0, wxEXPAND | wxALL, 12);

        SetSizerAndFit(outer);
        theme::apply_dark_labels(this);
        SetEscapeId(wxID_CANCEL);
        SetMinSize(wxSize(560, -1));
        CentreOnParent();

        auto changed = [this] {
            if (m_onChanged) m_onChanged();
        };
        m_line->Bind(wxEVT_RADIOBUTTON, [changed](wxCommandEvent&) { changed(); });
        m_punctuation->Bind(wxEVT_RADIOBUTTON, [changed](wxCommandEvent&) { changed(); });
        m_start->Bind(wxEVT_TEXT, [changed](wxCommandEvent&) { changed(); });
        m_end->Bind(wxEVT_TEXT, [changed](wxCommandEvent&) { changed(); });
    }

    bool line_mode() const { return m_line->GetValue(); }
    bool punctuation() const { return m_punctuation->GetValue(); }
    std::string start_marker() const { return toUtf8(m_start->GetValue()); }
    std::string end_marker() const { return toUtf8(m_end->GetValue()); }

private:
    std::function<void()> m_onChanged;
    wxRadioButton* m_line = nullptr;
    wxRadioButton* m_punctuation = nullptr;
    wxTextCtrl* m_start = nullptr;
    wxTextCtrl* m_end = nullptr;
};

/// Whitespace and case rules. Changes are saved immediately; Close only.
class ComparisonPolicyDialog : public wxDialog {
public:
    ComparisonPolicyDialog(wxWindow* parent, bool trim, bool collapse, bool caseInsensitive,
                           std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "Comparison policy", wxDefaultPosition, wxSize(620, 0),
                   wxDEFAULT_DIALOG_STYLE),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Comparison policy"), 0, wxALL, 12);
        outer->Add(theme::hint(this, "Two sentences are duplicates only when their text matches "
                                     "exactly under these rules. The output keeps the first "
                                     "spelling."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        auto* box =
            new wxStaticBoxSizer(theme::group_box(this, "When are two sentences the same?"), wxVERTICAL);
        auto* boxParent = box->GetStaticBox();
        m_trim = new wxCheckBox(boxParent, wxID_ANY,
                                "Trim whitespace at the start and end of each sentence");
        m_collapse = new wxCheckBox(boxParent, wxID_ANY,
                                    "Treat runs of internal whitespace as one space");
        m_case = new wxCheckBox(boxParent, wxID_ANY,
                                "Ignore letter case when comparing (ASCII letters only)");
        m_trim->SetValue(trim);
        m_collapse->SetValue(collapse);
        m_case->SetValue(caseInsensitive);
        auto add_check = [this, boxParent](wxCheckBox* check, const wxString& help) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            row->Add(check, 0, wxALIGN_CENTER_VERTICAL);
            row->Add(theme::help_button(boxParent, check->GetLabel(), help, wxSize(20, 20)), 0,
                     wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
            row->AddStretchSpacer(1);
            return row;
        };
        box->Add(add_check(m_trim, "Spaces at the start and end of a sentence are ignored when "
                                   "comparing. This stops accidental extra spaces from making a "
                                   "sentence look different."),
                 0, wxEXPAND | wxALL, 6);
        box->Add(add_check(m_collapse, "Two or more spaces inside a sentence count as one. This "
                                       "ignores spacing differences in copied text."),
                 0, wxEXPAND | wxALL, 6);
        box->Add(add_check(m_case, "UPPER CASE and lower case letters are treated as the same "
                                   "letter. This only applies to basic English letters."),
                 0, wxEXPAND | wxALL, 6);
        outer->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        // No bottom Close button: the title bar already provides one.
        SetSizerAndFit(outer);
        theme::apply_dark_labels(this);
        SetEscapeId(wxID_CANCEL);
        SetMinSize(wxSize(520, -1));
        CentreOnParent();

        auto changed = [this] {
            if (m_onChanged) m_onChanged();
        };
        m_trim->Bind(wxEVT_CHECKBOX, [changed](wxCommandEvent&) { changed(); });
        m_collapse->Bind(wxEVT_CHECKBOX, [changed](wxCommandEvent&) { changed(); });
        m_case->Bind(wxEVT_CHECKBOX, [changed](wxCommandEvent&) { changed(); });
    }

    bool trim() const { return m_trim->IsChecked(); }
    bool collapse() const { return m_collapse->IsChecked(); }
    bool case_insensitive() const { return m_case->IsChecked(); }

private:
    std::function<void()> m_onChanged;
    wxCheckBox* m_trim = nullptr;
    wxCheckBox* m_collapse = nullptr;
    wxCheckBox* m_case = nullptr;
};

/// Preview of one sentence and every occurrence of it across the sources.
class SentencePreviewDialog : public wxDialog {
public:
    SentencePreviewDialog(wxWindow* parent, const SentenceDedupResult& result, size_t index)
        : wxDialog(parent, wxID_ANY, "Sentence preview", wxDefaultPosition, wxSize(820, 560),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        const ExtractedSentence& sentence = result.sentences[index];
        outer->Add(theme::page_title(this, sentence.duplicate ? "Duplicate sentence"
                                                             : "Unique sentence"),
                   0, wxALL, 10);

        auto* text = new wxTextCtrl(this, wxID_ANY, fromUtf8(sentence.text), wxDefaultPosition,
                                    wxSize(-1, 120), wxTE_MULTILINE | wxTE_READONLY);
        theme::apply_field(text);
        outer->Add(text, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
        outer->Add(theme::hint(this, sentence.duplicate
                                         ? "This text occurs more than once. The first occurrence is "
                                           "kept; the others are listed below."
                                         : "This text occurs once. Its source is listed below."),
                   0, wxALL | wxEXPAND, 10);

        auto* occurrences = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 250),
                                           wxLC_REPORT | wxLC_SINGLE_SEL);
        occurrences->InsertColumn(0, "Role", wxLIST_FORMAT_LEFT, 90);
        occurrences->InsertColumn(1, "Source", wxLIST_FORMAT_LEFT, 240);
        occurrences->InsertColumn(2, "Position", wxLIST_FORMAT_LEFT, 90);
        occurrences->InsertColumn(3, "Text", wxLIST_FORMAT_LEFT, 340);
        theme::apply_field(occurrences);
        for (size_t position = 0; position < result.sentences.size(); ++position) {
            const ExtractedSentence& other = result.sentences[position];
            if (other.key != sentence.key) continue;
            const long row = occurrences->InsertItem(
                occurrences->GetItemCount(), other.duplicate ? "Duplicate" : "Keep");
            occurrences->SetItem(row, 1, fromUtf8(other.source_label));
            occurrences->SetItem(row, 2,
                                 wxString::Format("sentence %zu", other.sentence_index + 1));
            occurrences->SetItem(row, 3, fromUtf8(other.text));
            occurrences->SetItemTextColour(row, other.duplicate ? theme::kDuplicateOrange
                                                                : theme::kUniqueBlue);
        }
        outer->Add(occurrences, 1, wxEXPAND | wxALL, 10);
        install_list_selection_highlight(occurrences, [occurrences](long row) {
            return occurrences->GetItemText(row, 0) == "Duplicate" ? theme::kDuplicateOrange
                                                                    : theme::kUniqueBlue;
        });

        // No bottom Close button: the title bar already provides one.
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetEscapeId(wxID_CANCEL);
        SetMinSize(wxSize(640, 420));
        CentreOnParent();
    }
};

/// Large editable result window with copy and save.
class ViewResultDialog : public wxDialog {
public:
    ViewResultDialog(wxWindow* parent, const std::string& text, size_t uniqueCount)
        : wxDialog(parent, wxID_ANY, "Unique sentences", wxDefaultPosition, wxSize(940, 720),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_timer(this) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);

        auto* toolbar = new wxBoxSizer(wxHORIZONTAL);
        auto* copy = theme::secondary_button(this, wxID_ANY, "Copy to clipboard");
        auto* save = theme::secondary_button(this, wxID_ANY, "Save to disk...");
        m_message = theme::hint(this);
        toolbar->Add(copy, 0, wxRIGHT, 6);
        toolbar->Add(save, 0, wxRIGHT, 12);
        toolbar->Add(m_message, 1, wxALIGN_CENTER_VERTICAL);
        outer->Add(toolbar, 0, wxEXPAND | wxALL, 10);

        m_text = new wxTextCtrl(this, wxID_ANY, fromUtf8(text), wxDefaultPosition, wxDefaultSize,
                                wxTE_MULTILINE | wxTE_RICH2);
        theme::apply_field(m_text);
        outer->Add(m_text, 1, wxEXPAND | wxLEFT | wxRIGHT, 10);

        auto* footer = new wxBoxSizer(wxHORIZONTAL);
        footer->Add(theme::hint(this, format_count(uniqueCount) + " unique sentence(s). You can "
                                                   "edit the text before saving."),
                    1, wxALIGN_CENTER_VERTICAL);
        outer->Add(footer, 0, wxEXPAND | wxALL, 10);

        SetSizer(outer);
        SetEscapeId(wxID_CANCEL);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(700, 520));
        CentreOnParent();

        copy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (wxTheClipboard->Open()) {
                wxTheClipboard->SetData(new wxTextDataObject(m_text->GetValue()));
                wxTheClipboard->Close();
                m_message->SetLabel("Copied to clipboard");
                m_timer.StartOnce(2000);
            }
        });
        save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_to_disk(); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { m_message->SetLabel(wxEmptyString); });
    }

private:
    void save_to_disk() {
        const std::string chosen = FileDialogHelper::ShowSaveFileDialog(
            this, "Save the unique sentences", "Text file (*.txt)|*.txt|All files (*.*)|*.*",
            "unique-sentences.txt");
        if (chosen.empty()) return;
        RealFileSystem fs;
        auto written = write_text_output(fs, path_from_utf8(chosen), toUtf8(m_text->GetValue()),
                                         true);
        if (written.has_error()) {
            wxMessageBox("The output could not be written:\n" + fromUtf8(written.error().message),
                         "Save failed", wxOK | wxICON_ERROR, this);
            return;
        }
        m_message->SetLabel("Saved to " + fromUtf8(chosen));
    }

    wxTextCtrl* m_text = nullptr;
    wxStaticText* m_message = nullptr;
    wxTimer m_timer;
};

} // namespace

UniqueSentencesTab::UniqueSentencesTab(wxWindow* parent) : wxPanel(parent, wxID_ANY) {
    theme::apply_page(this);
    create_controls();
    m_workspace = WorkspaceStore::most_recent();
    apply_workspace(m_workspace);
}

UniqueSentencesTab::~UniqueSentencesTab() {
    if (m_task) {
        m_task->Wait();
        delete m_task;
        m_task = nullptr;
    }
}

void UniqueSentencesTab::create_controls() {
    auto* outer = new wxBoxSizer(wxVERTICAL);

    auto* toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_sourcesButton = theme::primary_button(this, wxID_ANY, "Add text sources...");
    m_rulesButton = theme::secondary_button(this, wxID_ANY, "How sentences are split...");
    m_policyButton = theme::secondary_button(this, wxID_ANY, "Comparison policy...");
    m_cancel = theme::secondary_button(this, wxID_ANY, "Cancel");
    m_cancel->SetToolTip("Stop the running comparison at its next safe point");
    m_viewResult = theme::primary_button(this, wxID_ANY, "View result");
    m_viewResult->SetToolTip("Open the unique sentences in a large editable window");
    m_viewResult->Enable(false);

    toolbar->Add(m_sourcesButton, 0, wxRIGHT, 6);
    toolbar->Add(m_rulesButton, 0, wxRIGHT, 6);
    toolbar->Add(m_policyButton, 0, wxRIGHT, 6);
    toolbar->Add(m_cancel, 0, wxRIGHT, 12);
    toolbar->AddStretchSpacer(1);
    toolbar->Add(m_viewResult, 0);
    outer->Add(toolbar, 0, wxEXPAND | wxALL, 10);

    auto* statusRow = new wxBoxSizer(wxHORIZONTAL);
    m_gauge = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, wxSize(140, 12));
    m_status = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                wxST_ELLIPSIZE_MIDDLE);
    m_status->SetForegroundColour(theme::kText);
    m_status->SetMinSize(wxSize(120, -1));
    statusRow->Add(m_gauge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    statusRow->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    outer->Add(statusRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    m_stats = theme::hint(this);
    outer->Add(m_stats, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 10);

    m_results = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 260),
                               wxLC_REPORT | wxLC_SINGLE_SEL);
    m_results->InsertColumn(0, "#", wxLIST_FORMAT_RIGHT, 60);
    m_results->InsertColumn(1, "Status", wxLIST_FORMAT_LEFT, 80);
    m_results->InsertColumn(2, "Sentence", wxLIST_FORMAT_LEFT, 560);
    m_results->InsertColumn(3, "Source", wxLIST_FORMAT_LEFT, 260);
    m_results->InsertColumn(4, "Kept occurrence", wxLIST_FORMAT_LEFT, 180);
    m_results->SetToolTip("Click a row to preview the sentence and every occurrence");
    theme::apply_field(m_results);
    outer->Add(m_results, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    SetSizer(outer);
    theme::apply_dark_labels(this);

    m_sourcesButton->Bind(wxEVT_BUTTON, &UniqueSentencesTab::on_add_sources, this);
    m_rulesButton->Bind(wxEVT_BUTTON, &UniqueSentencesTab::on_rules, this);
    m_policyButton->Bind(wxEVT_BUTTON, &UniqueSentencesTab::on_comparison_policy, this);
    m_viewResult->Bind(wxEVT_BUTTON, &UniqueSentencesTab::on_view_result, this);
    m_cancel->Bind(wxEVT_BUTTON, &UniqueSentencesTab::on_cancel, this);
    Bind(EVT_DUPLI_ASYNC_DONE, &UniqueSentencesTab::on_task_done, this);
    install_list_selection_highlight(m_results, [this](long row) {
        return m_results->GetItemText(row, 1) == "Duplicate" ? theme::kDuplicateOrange
                                                              : theme::kUniqueBlue;
    });
    m_results->Bind(wxEVT_LIST_ITEM_SELECTED, &UniqueSentencesTab::on_row_selected, this);
    m_results->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        const int width = m_results->GetClientSize().GetWidth();
        if (width > 900) m_results->SetColumnWidth(2, width - 580);
    });

    m_cancel->Show(false);
    m_gauge->Show(false);
}

void UniqueSentencesTab::reload_settings() {
    // Sentence defaults are per workspace now; the open workspace keeps them.
}

dupli::SentencePolicy UniqueSentencesTab::policy() const {
    dupli::SentencePolicy policy;
    policy.trim_boundary_whitespace = m_trim;
    policy.normalize_internal_whitespace = m_collapse;
    policy.case_sensitive = !m_caseInsensitive;
    policy.line_mode = m_lineMode;
    policy.punctuation_mode = m_punctuation;
    policy.start_marker = m_startMarker;
    policy.end_marker = m_endMarker;
    return policy;
}

void UniqueSentencesTab::set_status(const wxString& text, bool error) {
    m_status->SetLabel(text);
    m_status->SetForegroundColour(error ? theme::kUnreadableRed : theme::kText);
}

void UniqueSentencesTab::apply_workspace(const WorkspaceState& workspace) {
    m_workspace = workspace;
    m_trim = workspace.sentence_trim;
    m_collapse = workspace.sentence_collapse;
    m_caseInsensitive = workspace.sentence_case_insensitive;
    m_lineMode = workspace.sentence_line_mode;
    m_punctuation = workspace.sentence_punctuation_mode;
    m_startMarker = workspace.sentence_start_marker;
    m_endMarker = workspace.sentence_end_marker;

    m_entries.clear();
    RealFileSystem fs;
    wxString problems;
    for (const auto& raw : workspace.sentence_paths) {
        auto decoded = read_text_source(fs, path_from_utf8(raw));
        if (decoded.has_error()) {
            problems += "\n" + fromUtf8(raw) + ": " + fromUtf8(decoded.error().message);
            continue;
        }
        if (decoded.value().binary_looking) continue;
        TextSourceEntry entry;
        entry.path = path_from_utf8(raw);
        entry.label = raw;
        entry.detected = decoded.value().encoding;
        entry.text = decoded.value().utf8;
        m_entries.push_back(std::move(entry));
    }
    const size_t pasted = std::min(workspace.sentence_pasted_labels.size(),
                                   workspace.sentence_pasted_texts.size());
    for (size_t index = 0; index < pasted; ++index) {
        TextSourceEntry entry;
        entry.label = workspace.sentence_pasted_labels[index];
        entry.encoding = TextEncoding::Utf8;
        entry.detected = TextEncoding::Utf8;
        entry.text = workspace.sentence_pasted_texts[index];
        m_entries.push_back(std::move(entry));
    }

    m_outcome.reset();
    m_results->DeleteAllItems();
    m_stats->SetLabel(wxEmptyString);
    m_viewResult->Enable(false);
    if (!problems.empty()) {
        set_status("Some saved sources could not be reopened:" + problems, true);
    }
    if (m_entries.empty()) {
        set_status(wxEmptyString);
    } else {
        schedule_recompute();
    }
}

void UniqueSentencesTab::persist_workspace() {
    WorkspaceState latest = WorkspaceStore::load(m_workspace.id);
    if (latest.id.empty()) latest = m_workspace;
    latest.sentence_paths.clear();
    latest.sentence_pasted_labels.clear();
    latest.sentence_pasted_texts.clear();
    for (const auto& entry : m_entries) {
        if (!entry.path.empty()) {
            latest.sentence_paths.push_back(path_to_utf8(entry.path));
        } else {
            latest.sentence_pasted_labels.push_back(entry.label);
            latest.sentence_pasted_texts.push_back(entry.text);
        }
    }
    latest.sentence_trim = m_trim;
    latest.sentence_collapse = m_collapse;
    latest.sentence_case_insensitive = m_caseInsensitive;
    latest.sentence_line_mode = m_lineMode;
    latest.sentence_punctuation_mode = m_punctuation;
    latest.sentence_start_marker = m_startMarker;
    latest.sentence_end_marker = m_endMarker;
    (void)WorkspaceStore::save(latest);
    m_workspace = latest;
}

void UniqueSentencesTab::on_add_sources(wxCommandEvent&) {
    if (m_busy) return;
    SourcesDialog dialog(this, m_entries, [this] { persist_workspace(); });
    dialog.ShowModal();
    persist_workspace();
    schedule_recompute();
}

void UniqueSentencesTab::on_rules(wxCommandEvent&) {
    if (m_busy) return;
    RulesDialog dialog(this, m_lineMode, m_punctuation, m_startMarker, m_endMarker,
                       [this, &dialog] {
                           m_lineMode = dialog.line_mode();
                           m_punctuation = dialog.punctuation();
                           m_startMarker = dialog.start_marker();
                           m_endMarker = dialog.end_marker();
                           persist_workspace();
                       });
    dialog.ShowModal();
    m_lineMode = dialog.line_mode();
    m_punctuation = dialog.punctuation();
    m_startMarker = dialog.start_marker();
    m_endMarker = dialog.end_marker();
    persist_workspace();
    schedule_recompute();
}

void UniqueSentencesTab::on_comparison_policy(wxCommandEvent&) {
    if (m_busy) return;
    ComparisonPolicyDialog dialog(
        this, m_trim, m_collapse, m_caseInsensitive, [this, &dialog] {
            m_trim = dialog.trim();
            m_collapse = dialog.collapse();
            m_caseInsensitive = dialog.case_insensitive();
            persist_workspace();
        });
    dialog.ShowModal();
    m_trim = dialog.trim();
    m_collapse = dialog.collapse();
    m_caseInsensitive = dialog.case_insensitive();
    persist_workspace();
    schedule_recompute();
}

void UniqueSentencesTab::schedule_recompute() {
    if (m_entries.empty()) {
        m_outcome.reset();
        m_results->DeleteAllItems();
        m_stats->SetLabel(wxEmptyString);
        m_viewResult->Enable(false);
        set_status(wxEmptyString);
        return;
    }
    if (m_busy) {
        m_recomputePending = true;
        return;
    }
    start_recompute();
}

void UniqueSentencesTab::start_recompute() {
    std::vector<SentenceSource> snapshot;
    snapshot.reserve(m_entries.size());
    for (const auto& entry : m_entries) snapshot.push_back({entry.label, entry.text});

    auto outcome = std::make_shared<PreviewOutcome>();
    m_outcome = outcome;
    m_cancelFlag->store(false);
    m_busy = true;
    m_recomputePending = false;
    m_viewResult->Enable(false);
    m_cancel->Show(true);
    m_gauge->Show(true);
    m_gauge->Pulse();
    set_status("Comparing sentences...");
    Layout();

    const dupli::SentencePolicy current = policy();
    auto cancel = m_cancelFlag;
    m_task = new AsyncTask(this, [outcome, snapshot, current, cancel] {
        if (cancel && cancel->load()) {
            outcome->error = "Cancelled";
            return;
        }
        auto deduped = deduplicate_sentences(snapshot, current);
        if (deduped.has_error()) {
            outcome->error = deduped.error().message;
            return;
        }
        outcome->result = std::move(deduped.value());
        outcome->ok = true;
    });
    if (m_task->Run() != wxTHREAD_NO_ERROR) {
        delete m_task;
        m_task = nullptr;
        m_busy = false;
        m_cancel->Show(false);
        m_gauge->Show(false);
        set_status("Could not start a background worker; nothing was changed.", true);
        Layout();
    }
}

void UniqueSentencesTab::on_cancel(wxCommandEvent&) {
    if (!m_busy) return;
    m_cancelFlag->store(true);
    set_status("Cancelling... the current comparison must reach a safe point first.");
}

void UniqueSentencesTab::on_task_done(wxThreadEvent&) {
    if (m_task) {
        m_task->Wait();
        const std::string error = m_task->error();
        delete m_task;
        m_task = nullptr;
        if (!error.empty() && m_outcome && m_outcome->error.empty()) m_outcome->error = error;
    }
    m_busy = false;
    m_cancel->Show(false);
    m_gauge->Show(false);
    apply_results();
    Layout();
    if (m_recomputePending) {
        m_recomputePending = false;
        schedule_recompute();
    }
}

void UniqueSentencesTab::apply_results() {
    m_results->Freeze();
    m_results->DeleteAllItems();

    if (!m_outcome) {
        m_results->Thaw();
        return;
    }
    if (!m_outcome->ok) {
        m_results->Thaw();
        set_status("Comparison failed: " + fromUtf8(m_outcome->error), true);
        m_stats->SetLabel(wxEmptyString);
        m_viewResult->Enable(false);
        return;
    }

    const auto& result = m_outcome->result;
    size_t shown = 0;
    for (size_t index = 0; index < result.sentences.size() && shown < kMaxPreviewRows;
         ++index, ++shown) {
        const auto& sentence = result.sentences[index];
        const long row = m_results->InsertItem(
            m_results->GetItemCount(), wxString::Format("%zu", index + 1));
        m_results->SetItem(row, 1, sentence.duplicate ? "Duplicate" : "Unique");
        wxString text = fromUtf8(sentence.text);
        if (text.length() > 400) text = text.Left(397) + "...";
        m_results->SetItem(row, 2, text);
        m_results->SetItem(row, 3, fromUtf8(sentence.source_label));
        m_results->SetItem(row, 4, fromUtf8(sentence.kept_source_label) +
                                       wxString::Format(" #%zu", sentence.kept_sentence_index + 1));
        m_results->SetItemTextColour(row, sentence.duplicate ? theme::kDuplicateOrange
                                                             : theme::kUniqueBlue);
        m_results->SetItemData(row, static_cast<long>(index));
    }
    m_results->Thaw();

    wxString stats = format_count(result.total_sentences) + " sentence(s): " +
                     format_count(result.unique_sentences) + " unique, " +
                     format_count(result.duplicate_sentences) + " duplicate(s).";
    if (result.sentences.size() > kMaxPreviewRows) {
        stats += wxString::Format(" Only the first %zu are listed.", kMaxPreviewRows);
    }
    m_stats->SetLabel(stats);

    wxString warnings;
    for (const auto& warning : result.warnings) warnings += " " + fromUtf8(warning);
    set_status("Comparison complete. Nothing has been written." + warnings,
               !result.warnings.empty());
    m_viewResult->Enable(result.unique_sentences > 0);
}

void UniqueSentencesTab::on_view_result(wxCommandEvent&) {
    if (!m_outcome || !m_outcome->ok) return;
    ViewResultDialog dialog(this, m_outcome->result.output(),
                            m_outcome->result.unique_sentences);
    dialog.ShowModal();
}

void UniqueSentencesTab::on_row_selected(wxListEvent& event) {
    if (!m_outcome || !m_outcome->ok) return;
    const long row = event.GetIndex();
    if (row < 0) return;
    const long index = m_results->GetItemData(row);
    if (index < 0 || static_cast<size_t>(index) >= m_outcome->result.sentences.size()) return;
    // Open after the selection event finishes so the list is not modified while
    // it is dispatching.
    const size_t sentence = static_cast<size_t>(index);
    CallAfter([this, sentence] {
        if (!m_outcome || !m_outcome->ok ||
            sentence >= m_outcome->result.sentences.size()) {
            return;
        }
        SentencePreviewDialog dialog(this, m_outcome->result, sentence);
        dialog.ShowModal();
    });
}

} // namespace gui
} // namespace dupli
