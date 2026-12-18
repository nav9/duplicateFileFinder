#pragma once

#include <wx/artprov.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/colour.h>
#include <wx/dcmemory.h>
#include <wx/font.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/radiobut.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/window.h>

#include <memory>
#include <string>

namespace dupli {
namespace gui {
namespace theme {

// One dark palette shared by every page and dialog. Keeping the colours in one
// place is what makes the tabs look like one program.
//
// Contrast was chosen so that body text keeps at least ~7:1 against the page
// background, muted hints ~4.5:1, and the accent colour ~4.5:1 with white text.
const wxColour kWindowBg(45, 45, 48);   // page background
const wxColour kPanelBg(58, 58, 63);    // grouped settings/cards
const wxColour kFieldBg(28, 28, 31);    // lists, tables, text areas
const wxColour kBorder(84, 84, 90);
const wxColour kText(236, 236, 241);
const wxColour kMuted(174, 174, 182);
const wxColour kAccent(58, 115, 201);    // the main action on a page
const wxColour kAccentSoft(76, 138, 226);
const wxColour kDanger(178, 64, 64);     // destructive / irreversible actions
const wxColour kWarning(242, 196, 116);
const wxColour kSuccess(136, 214, 158);
const wxColour kHighlight(255, 208, 102); // search hit inside a label

// Result colours. They carry meaning, so they are deliberately distinct from
// the accent: green = the copy to keep, orange = a redundant duplicate,
// blue = known unique, red = could not be read.
const wxColour kKeepGreen(122, 212, 145);
const wxColour kDuplicateOrange(243, 169, 86);
const wxColour kUniqueBlue(118, 176, 248);
const wxColour kUnreadableRed(240, 112, 112);

// Checkbox and radio captions sit directly on the page. A slightly lighter
// patch behind them (and the stock indicator) gives the unchecked box a visible
// edge against the dark background without turning it into a bright element.
const wxColour kCheckBg(60, 60, 65);

// All buttons share one compact height. The previous 34 px buttons made dense
// toolbars feel clumsy; 28 px still meets the minimum pointer target while
// leaving more room for results.
constexpr int kButtonHeight = 28;

/// Page heading: bold and one step larger than the body font.
inline wxFont title_font(const wxWindow* reference) {
    wxFont font = reference ? reference->GetFont() : wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
    font.MakeBold();
    font.SetPointSize(font.GetPointSize() + 3);
    return font;
}

/// Section heading used inside a page (slightly larger than body text).
inline wxFont section_font(const wxWindow* reference) {
    wxFont font = reference ? reference->GetFont() : wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
    font.MakeBold();
    font.SetPointSize(font.GetPointSize() + 1);
    return font;
}

/// Page title with the shared styling.
inline wxStaticText* page_title(wxWindow* parent, const wxString& text) {
    auto* label = new wxStaticText(parent, wxID_ANY, text);
    label->SetFont(title_font(parent));
    label->SetForegroundColour(kText);
    return label;
}

/// One-line explanation under a page title. Muted so the controls dominate.
inline wxStaticText* page_subtitle(wxWindow* parent, const wxString& text, int wrapWidth = 940) {
    auto* label = new wxStaticText(parent, wxID_ANY, text);
    label->SetForegroundColour(kMuted);
    if (wrapWidth > 0) label->Wrap(wrapWidth);
    return label;
}

/// Ordinary hint/status text.
inline wxStaticText* hint(wxWindow* parent, const wxString& text = wxEmptyString) {
    auto* label = new wxStaticText(parent, wxID_ANY, text);
    label->SetForegroundColour(kMuted);
    return label;
}

/// Apply the page background to a window (panels, scrolled windows, dialogs).
inline void apply_page(wxWindow* window) {
    if (window) window->SetBackgroundColour(kWindowBg);
}

/// Make every button in a horizontal row fill the row's height. Native, themed
/// and icon buttons otherwise keep their own best heights, which leaves rows
/// visibly ragged. The tallest item defines the shared height.
inline void normalize_button_rows(wxSizer* sizer) {
    if (!sizer) return;
    auto* box = dynamic_cast<wxBoxSizer*>(sizer);
    const bool horizontal = box && box->GetOrientation() == wxHORIZONTAL;
    for (size_t index = 0; index < sizer->GetItemCount(); ++index) {
        wxSizerItem* item = sizer->GetItem(index);
        if (!item) continue;
        if (horizontal && item->GetWindow() &&
            dynamic_cast<wxButton*>(item->GetWindow())) {
            int flags = item->GetFlag();
            flags &= ~(wxALIGN_TOP | wxALIGN_BOTTOM | wxALIGN_CENTER_VERTICAL);
            item->SetFlag(flags | wxEXPAND);
        }
        if (item->GetSizer()) normalize_button_rows(item->GetSizer());
    }
}

/// Colour every plain text element of a finished dialog or page so it stays
/// readable on the dark background, make the checkbox indicators visible, and
/// keep every button at the compact shared height.
///
/// Call this once the children exist. Setting the foreground on the dialog
/// instead would also reach native controls and turn a text field's own text
/// white on its own white background, so only labels, checkbox captions, radio
/// captions and group boxes are touched here. Elements that already chose a
/// colour (muted hints, warnings, highlighted matches) keep it.
inline void apply_dark_labels(wxWindow* root) {
    if (!root) return;
    const wxWindowList children = root->GetChildren();
    for (wxWindow* child : children) {
        if (dynamic_cast<wxCheckBox*>(child) || dynamic_cast<wxRadioButton*>(child)) {
            // The native caption often starts with a theme colour, not
            // wxNullColour, so set both colours explicitly on the dark page.
            child->SetBackgroundColour(kCheckBg);
            child->SetForegroundColour(kText);
        } else if (child->GetForegroundColour() == wxNullColour) {
            if (dynamic_cast<wxStaticText*>(child) || dynamic_cast<wxStaticBox*>(child)) {
                child->SetForegroundColour(kText);
            }
        }
        if (auto* button = dynamic_cast<wxButton*>(child)) {
            wxSize minimum = button->GetMinSize();
            if (minimum.GetHeight() > kButtonHeight) {
                minimum.SetHeight(kButtonHeight);
                button->SetMinSize(minimum);
            }
        }
        apply_dark_labels(child);
    }
    normalize_button_rows(root->GetSizer());
}

/// A group box whose title is readable on the dark page.
inline wxStaticBox* group_box(wxWindow* parent, const wxString& title) {
    auto* box = new wxStaticBox(parent, wxID_ANY, title);
    box->SetForegroundColour(kText);
    return box;
}

/// A list, table or multi-line text area that holds user data.
inline void apply_field(wxWindow* window) {
    if (!window) return;
    window->SetBackgroundColour(kFieldBg);
    window->SetForegroundColour(kText);
}

/// The single most important action on a page: filled with the accent colour,
/// bold, and compact.
inline wxButton* primary_button(wxWindow* parent, wxWindowID id, const wxString& label) {
    auto* button = new wxButton(parent, id, label);
    button->SetBackgroundColour(kAccent);
    button->SetForegroundColour(*wxWHITE);
    wxFont font = button->GetFont();
    font.MakeBold();
    button->SetFont(font);
    button->SetMinSize(wxSize(button->GetMinSize().GetWidth(), kButtonHeight));
    return button;
}

/// A successful, safe-to-run action (de-duplication).
inline wxButton* success_button(wxWindow* parent, wxWindowID id, const wxString& label) {
    auto* button = new wxButton(parent, id, label);
    button->SetBackgroundColour(wxColour(52, 140, 84));
    button->SetForegroundColour(*wxWHITE);
    wxFont font = button->GetFont();
    font.MakeBold();
    button->SetFont(font);
    button->SetMinSize(wxSize(button->GetMinSize().GetWidth(), kButtonHeight));
    return button;
}

/// An irreversible or destructive action (in-place merge).
inline wxButton* danger_button(wxWindow* parent, wxWindowID id, const wxString& label) {
    auto* button = new wxButton(parent, id, label);
    button->SetBackgroundColour(kDanger);
    button->SetForegroundColour(*wxWHITE);
    wxFont font = button->GetFont();
    font.MakeBold();
    button->SetFont(font);
    button->SetMinSize(wxSize(button->GetMinSize().GetWidth(), kButtonHeight));
    return button;
}

/// A lower-emphasis action that still needs to be easy to find.
inline wxButton* secondary_button(wxWindow* parent, wxWindowID id, const wxString& label) {
    auto* button = new wxButton(parent, id, label);
    button->SetBackgroundColour(kPanelBg);
    button->SetForegroundColour(kText);
    button->SetMinSize(wxSize(button->GetMinSize().GetWidth(), kButtonHeight));
    return button;
}

/// A compact icon button. `art` is a wxART_* id; `kind` chooses the icon set.
inline wxButton* icon_button(wxWindow* parent, wxWindowID id, const wxArtID& art,
                             const wxString& tooltip, const wxSize& size = wxSize(32, kButtonHeight),
                             const wxArtClient& kind = wxART_BUTTON) {
    auto* button = new wxButton(parent, id, wxEmptyString, wxDefaultPosition, size,
                                wxBU_EXACTFIT | wxBORDER_NONE);
    const wxBitmap bitmap = wxArtProvider::GetBitmap(art, kind, wxSize(16, 16));
    if (bitmap.IsOk()) button->SetBitmap(bitmap);
    button->SetToolTip(tooltip);
    button->SetMinSize(size);
    return button;
}

/// A tiny help button shown next to a control whose behaviour needs explaining,
/// so the page itself stays free of paragraphs of text.
inline wxButton* help_button(wxWindow* parent, const wxString& title, const wxString& text,
                             const wxSize& size = wxSize(24, 24)) {
    // Draw the question mark into a tiny bitmap: GTK does not reliably paint a
    // text caption inside a very small dark button, while button bitmaps render
    // the same way as the other toolbar icons.
    const int width = std::max(28, size.x);
    const int height = std::max(26, size.y);
    wxBitmap bitmap(18, 18, 24);
    {
        wxMemoryDC dc(bitmap);
        dc.SetBackground(wxBrush(kPanelBg));
        dc.Clear();
        wxFont font = parent ? parent->GetFont()
                             : wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
        font.MakeBold();
        font.SetPointSize(10);
        dc.SetFont(font);
        dc.SetTextForeground(kText);
        dc.DrawLabel("?", wxRect(0, 0, 18, 18), wxALIGN_CENTER);
        dc.SelectObject(wxNullBitmap);
    }
    auto* button = new wxButton(parent, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                wxSize(width, height), wxBU_EXACTFIT);
    button->SetBackgroundColour(kPanelBg);
    button->SetBitmap(bitmap);
    button->SetMinSize(wxSize(width, height));
    button->SetToolTip(title);
    button->Bind(wxEVT_BUTTON, [parent, title, text](wxCommandEvent&) {
        wxMessageBox(text, title, wxOK | wxICON_INFORMATION, parent);
    });
    return button;
}

/// A checkbox followed by a small help button at the end of its text. The help
/// text is written for a non-technical reader and opens only when clicked.
struct CheckBoxWithHelp {
    wxPanel* panel = nullptr;
    wxCheckBox* check = nullptr;
};

inline CheckBoxWithHelp checkbox_with_help(wxWindow* parent, const wxString& label,
                                           const wxString& title, const wxString& help) {
    CheckBoxWithHelp result;
    result.panel = new wxPanel(parent, wxID_ANY);
    result.panel->SetBackgroundColour(kWindowBg);
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    result.check = new wxCheckBox(result.panel, wxID_ANY, label);
    row->Add(result.check, 0, wxALIGN_CENTER_VERTICAL);
    if (!help.empty()) {
        auto* button = help_button(result.panel, title, help, wxSize(20, 20));
        button->SetName("Help: " + title);
        row->Add(button, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4);
    }
    result.panel->SetSizer(row);
    return result;
}

/// Remember the scroll position of a scrolled window across focus changes and
/// window activation, so returning to the window never jumps back to the top.
inline void preserve_scroll_position(wxScrolledWindow* view) {
    if (!view) return;
    auto position = std::make_shared<wxPoint>(view->GetViewStart());
    auto remember = [view, position]() {
        if (view) *position = wxPoint(view->GetViewStart());
    };
    auto rememberLater = [view, remember]() {
        if (view) view->CallAfter(remember);
    };
#define DUPLI_TRACK_SCROLL_EVENT(EVENT)                                              \
    view->Bind(EVENT, [view, rememberLater](wxScrollWinEvent& event) {              \
        event.Skip();                                                               \
        rememberLater();                                                            \
    });
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_TOP)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_BOTTOM)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_LINEUP)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_LINEDOWN)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_PAGEUP)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_PAGEDOWN)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_THUMBTRACK)
    DUPLI_TRACK_SCROLL_EVENT(wxEVT_SCROLLWIN_THUMBRELEASE)
#undef DUPLI_TRACK_SCROLL_EVENT
    view->Bind(wxEVT_KILL_FOCUS, [view, position](wxFocusEvent& event) {
        *position = wxPoint(view->GetViewStart());
        event.Skip();
    });
    auto restore = [view, position]() {
        if (!view) return;
        view->CallAfter([view, position] {
            if (view) view->Scroll(position->x, position->y);
        });
    };
    view->Bind(wxEVT_SET_FOCUS, [restore](wxFocusEvent& event) {
        event.Skip();
        restore();
    });
    view->Bind(wxEVT_CHILD_FOCUS, [restore](wxChildFocusEvent& event) {
        event.Skip();
        restore();
    });
}

/// Enable/disable a coloured button.
inline void set_action_enabled(wxButton* button, bool enabled) {
    if (!button) return;
    button->Enable(enabled);
    button->SetBackgroundColour(enabled ? kAccent : wxColour(64, 64, 70));
    button->SetForegroundColour(enabled ? *wxWHITE : wxColour(146, 146, 154));
    button->Refresh();
}

/// Enable/disable a green action button.
inline void set_success_enabled(wxButton* button, bool enabled) {
    if (!button) return;
    button->Enable(enabled);
    button->SetBackgroundColour(enabled ? wxColour(52, 140, 84) : wxColour(64, 64, 70));
    button->SetForegroundColour(enabled ? *wxWHITE : wxColour(146, 146, 154));
    button->Refresh();
}

/// Title + explanation header used by every tab.
inline void add_page_header(wxWindow* parent, wxBoxSizer* sizer, const wxString& title,
                            const wxString& subtitle) {
    sizer->Add(page_title(parent, title), 0, wxLEFT | wxRIGHT | wxTOP, 14);
    if (!subtitle.empty()) {
        sizer->Add(page_subtitle(parent, subtitle), 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM | wxEXPAND,
                   14);
    }
}

} // namespace theme
} // namespace gui
} // namespace dupli
