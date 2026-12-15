#include "dupli/gui/scan_tab.hpp"

#include "dupli/gui/file_dialog_helper.hpp"
#include "dupli/gui/platform_paths.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"
#include "dupli/perceptual_hash.hpp"
#include "dupli/real_filesystem.hpp"

#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/dcmemory.h>
#include <wx/image.h>
#include <wx/listbox.h>
#include <wx/log.h>
#include <wx/spinctrl.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/statline.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>

#include <algorithm>
#include <string>
#include <utility>

namespace dupli {
namespace gui {

namespace {

struct ModeEntry {
    const char* label;
    ActionMode mode;
    const char* id;
};

const ModeEntry kModes[] = {
    {"Move duplicates to a quarantine folder", ActionMode::QuarantineDuplicates, "quarantine"},
    {"Copy unique files into a collection folder", ActionMode::CreateUniqueCollection, "unique"},
    {"Merge folders in place (advanced)", ActionMode::InPlaceMerge, "merge"},
};

constexpr size_t kModeCount = sizeof(kModes) / sizeof(kModes[0]);

int mode_index_from_id(const std::string& id) {
    for (size_t index = 0; index < kModeCount; ++index) {
        if (id == kModes[index].id) return static_cast<int>(index);
    }
    return 0;
}

wxString mode_hint(ActionMode mode) {
    switch (mode) {
    case ActionMode::CreateUniqueCollection:
        return "Copies files whose content appears exactly once into the destination. Duplicates "
               "stay where they are.";
    case ActionMode::InPlaceMerge:
        return "Advanced: merges folders in place. Each affected action is approved by this final "
               "confirmation and cannot be reversed by re-running the program.";
    case ActionMode::QuarantineDuplicates:
    default:
        return "Moves every selected duplicate into the destination, keeping enough information to "
               "undo the move. Nothing is deleted.";
    }
}

wxString human_result(bool success, bool partial) {
    if (success) return "completed";
    return partial ? "partially completed" : "failed";
}

wxBitmap transport_bitmap(bool pause) {
    // The pause/resume button is the same accent blue as the other blue action
    // buttons. Matching its bitmap background to the accent stops the icon from
    // showing a dark square inside the blue face.
    wxBitmap bitmap(16, 16, 32);
    wxMemoryDC dc(bitmap);
    dc.SetBackground(wxBrush(theme::kAccent));
    dc.Clear();
    dc.SetBrush(wxBrush(*wxWHITE));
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

/// Folders, exclusions and the destination. Every change is applied and saved
/// immediately; the dialog only has a Close button.
class FoldersDialog : public wxDialog {
public:
    FoldersDialog(wxWindow* parent, WorkspaceState& state, std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "Folders and destination", wxDefaultPosition,
                   wxSize(760, 640), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_state(state),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Folders and destination"), 0, wxALL, 12);
        outer->Add(theme::page_subtitle(this, "Every change here is saved as soon as you make it.",
                                        700),
                   0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

        auto* rootsBox = new wxStaticBoxSizer(theme::group_box(this, "Folders to search"), wxVERTICAL);
        m_rootList = new wxListBox(rootsBox->GetStaticBox(), wxID_ANY, wxDefaultPosition,
                                   wxSize(-1, 150));
        theme::apply_field(m_rootList);
        rootsBox->Add(m_rootList, 1, wxEXPAND | wxALL, 6);
        auto* rootButtons = new wxBoxSizer(wxHORIZONTAL);
        auto* add = theme::secondary_button(rootsBox->GetStaticBox(), wxID_ANY, "Add folder...");
        auto* remove = new wxButton(rootsBox->GetStaticBox(), wxID_ANY, "Remove");
        auto* clear = new wxButton(rootsBox->GetStaticBox(), wxID_ANY, "Clear");
        rootButtons->Add(add, 0, wxRIGHT, 6);
        rootButtons->Add(remove, 0, wxRIGHT, 6);
        rootButtons->Add(clear, 0);
        rootsBox->Add(rootButtons, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        outer->Add(rootsBox, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* excludesBox = new wxStaticBoxSizer(
            theme::group_box(this, "Excluded paths (never searched)"), wxVERTICAL);
        m_excludeList = new wxListBox(excludesBox->GetStaticBox(), wxID_ANY, wxDefaultPosition,
                                      wxSize(-1, 80));
        theme::apply_field(m_excludeList);
        excludesBox->Add(m_excludeList, 1, wxEXPAND | wxALL, 6);
        auto* excludeButtons = new wxBoxSizer(wxHORIZONTAL);
        auto* addExclude =
            theme::secondary_button(excludesBox->GetStaticBox(), wxID_ANY, "Add exclusion...");
        auto* removeExclude = new wxButton(excludesBox->GetStaticBox(), wxID_ANY, "Remove");
        excludeButtons->Add(addExclude, 0, wxRIGHT, 6);
        excludeButtons->Add(removeExclude, 0);
        excludesBox->Add(excludeButtons, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        outer->Add(excludesBox, 0, wxEXPAND | wxALL, 12);

        auto* destinationBox =
            new wxStaticBoxSizer(theme::group_box(this, "Destination folder"), wxVERTICAL);
        auto* destinationParent = destinationBox->GetStaticBox();
        auto* destinationRow = new wxBoxSizer(wxHORIZONTAL);
        m_destination = new wxTextCtrl(destinationParent, wxID_ANY, fromUtf8(state.destination),
                                       wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
        theme::apply_field(m_destination);
        auto* browse = theme::secondary_button(destinationParent, wxID_ANY, "Choose folder...");
        destinationRow->Add(m_destination, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        destinationRow->Add(browse, 0, wxALIGN_CENTER_VERTICAL);
        destinationBox->Add(destinationRow, 0, wxEXPAND | wxALL, 6);
        destinationBox->Add(theme::hint(destinationParent,
                                        "Moved duplicates and copied unique files go here. You can "
                                        "create a new folder in the chooser."),
                            0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(destinationBox, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer(1);
        auto* close = new wxButton(this, wxID_CANCEL, "Close");
        buttons->Add(close, 0);
        outer->Add(buttons, 0, wxEXPAND | wxALL, 12);
        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(600, 520));
        close->SetDefault();

        add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add_root(); });
        remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { remove_root(); });
        clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_state.roots.clear();
            changed();
        });
        addExclude->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { add_exclude(); });
        removeExclude->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { remove_exclude(); });
        browse->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const std::string chosen =
                FileDialogHelper::ShowBrowseFolderDialog(this, "Choose the destination folder");
            if (chosen.empty()) return;
            m_state.destination = chosen;
            m_destination->SetValue(fromUtf8(chosen));
            changed();
        });
        refresh();
        CentreOnParent();
    }

private:
    void changed() {
        if (m_onChanged) m_onChanged();
        refresh();
    }

    void refresh() {
        m_rootList->Clear();
        for (const auto& path : m_state.roots) m_rootList->Append(fromUtf8(path));
        m_excludeList->Clear();
        for (const auto& path : m_state.excludes) m_excludeList->Append(fromUtf8(path));
    }

    void add_root() {
        const std::string path =
            FileDialogHelper::ShowBrowseFolderDialog(this, "Choose a folder to search");
        if (path.empty()) return;
        if (std::find(m_state.roots.begin(), m_state.roots.end(), path) != m_state.roots.end()) {
            return;
        }
        m_state.roots.push_back(path);
        changed();
    }

    void remove_root() {
        const int selection = m_rootList->GetSelection();
        if (selection == wxNOT_FOUND || static_cast<size_t>(selection) >= m_state.roots.size()) {
            return;
        }
        m_state.roots.erase(m_state.roots.begin() + selection);
        changed();
    }

    void add_exclude() {
        const std::string path =
            FileDialogHelper::ShowBrowseFolderDialog(this, "Choose a folder to exclude");
        if (path.empty()) return;
        if (std::find(m_state.excludes.begin(), m_state.excludes.end(), path) !=
            m_state.excludes.end()) {
            return;
        }
        m_state.excludes.push_back(path);
        changed();
    }

    void remove_exclude() {
        const int selection = m_excludeList->GetSelection();
        if (selection == wxNOT_FOUND ||
            static_cast<size_t>(selection) >= m_state.excludes.size()) {
            return;
        }
        m_state.excludes.erase(m_state.excludes.begin() + selection);
        changed();
    }

    WorkspaceState& m_state;
    std::function<void()> m_onChanged;
    wxListBox* m_rootList = nullptr;
    wxListBox* m_excludeList = nullptr;
    wxTextCtrl* m_destination = nullptr;
};

std::filesystem::path find_gallery_sample() {
    std::vector<std::filesystem::path> candidates;
#ifdef DUPLI_SOURCE_DIR
    candidates.emplace_back(std::filesystem::path(DUPLI_SOURCE_DIR) / "gallery" /
                            "sphx_glr_plot_general_005.png");
#endif
    candidates.emplace_back("gallery/sphx_glr_plot_general_005.png");
    candidates.emplace_back("../gallery/sphx_glr_plot_general_005.png");
    candidates.emplace_back("../../gallery/sphx_glr_plot_general_005.png");
    for (const auto& candidate : candidates) {
        std::error_code exists_error;
        if (std::filesystem::is_regular_file(candidate, exists_error)) return candidate;
    }
    return {};
}

wxImage pixelated_preview(const wxImage& source, int grid, int display_size) {
    if (!source.IsOk() || grid <= 0) return wxImage();
    wxImage small = source.Scale(std::max(1, grid), std::max(1, grid), wxIMAGE_QUALITY_NORMAL);
    return small.Scale(display_size, display_size, wxIMAGE_QUALITY_NEAREST);
}

wxImage fit_preview(const wxImage& source, int max_size) {
    if (!source.IsOk()) return wxImage();
    const int width = source.GetWidth();
    const int height = source.GetHeight();
    if (width <= 0 || height <= 0) return wxImage();
    const double scale = std::min(static_cast<double>(max_size) / width,
                                  static_cast<double>(max_size) / height);
    const int newWidth = std::max(1, static_cast<int>(width * scale + 0.5));
    const int newHeight = std::max(1, static_cast<int>(height * scale + 0.5));
    if (newWidth == width && newHeight == height) return source;
    return source.Scale(newWidth, newHeight, wxIMAGE_QUALITY_HIGH);
}

/// Preview how the gallery sample looks at each perceptual hash size, and let
/// the user load one or more images. Each loaded image gets a scrollable row
/// that shows the image reduced to every tested grid size, followed by
/// match/no-match results for each pair at every size. Results are a
/// similarity hint and never claim byte identity.
class PerceptualPreviewDialog : public wxDialog {
public:
    PerceptualPreviewDialog(wxWindow* parent, int custom_size)
        : wxDialog(parent, wxID_ANY, "Perceptual hash preview and test", wxDefaultPosition,
                   wxSize(1000, 840), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_customSize(custom_size) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Perceptual hash preview and test"), 0,
                   wxLEFT | wxRIGHT | wxTOP, 12);
        auto* intro = theme::page_subtitle(
            this,
            "The sample shows how one picture is reduced to 8x8, 16x16, 24x24, 32x32 and "
            "larger grids (48x48, 64x64, 96x96 and 128x128) cells. Load one or more images "
            "to see a scrollable row of their perceptual hashes at each size, then compare "
            "the match results below to choose an effective grid size. A match is only a "
            "visual-similarity hint, not proof of identical bytes.",
            950);
        outer->Add(intro, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM | wxEXPAND, 12);

        m_sizes = {8, 16, 24, 32, 48, 64, 96, 128};
        if (m_customSize > 32 && m_customSize <= PerceptualHasher::kMaxSize &&
            std::find(m_sizes.begin(), m_sizes.end(), m_customSize) == m_sizes.end()) {
            m_sizes.push_back(m_customSize);
        }
        std::sort(m_sizes.begin(), m_sizes.end());

        auto* sampleRow = new wxBoxSizer(wxHORIZONTAL);
        const std::filesystem::path samplePath = find_gallery_sample();
        wxImage sample;
        if (!samplePath.empty()) {
            wxLogNull silent;
            sample.LoadFile(wxFromPath(samplePath));
        }
        for (int size : m_sizes) {
            auto* card = new wxPanel(this, wxID_ANY);
            card->SetBackgroundColour(theme::kPanelBg);
            auto* cardSizer = new wxBoxSizer(wxVERTICAL);
            auto* title = new wxStaticText(card, wxID_ANY,
                                           wxString::Format("%d x %d", size, size));
            title->SetFont(theme::section_font(card));
            title->SetForegroundColour(theme::kText);
            cardSizer->Add(title, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 6);
            constexpr int kSampleDisplay = 88;
            const wxImage preview = pixelated_preview(sample, size, kSampleDisplay);
            wxBitmap bitmap;
            if (preview.IsOk()) {
                bitmap = wxBitmap(preview);
            } else {
                bitmap.Create(kSampleDisplay, kSampleDisplay, 24);
                wxMemoryDC dc(bitmap);
                dc.SetBackground(wxBrush(theme::kFieldBg));
                dc.Clear();
                dc.SetTextForeground(theme::kMuted);
                dc.DrawLabel("No sample", wxRect(0, 0, kSampleDisplay, kSampleDisplay),
                             wxALIGN_CENTER);
                dc.SelectObject(wxNullBitmap);
            }
            cardSizer->Add(new wxStaticBitmap(card, wxID_ANY, bitmap), 0,
                           wxALIGN_CENTER_HORIZONTAL | wxALL, 6);
            card->SetSizer(cardSizer);
            sampleRow->Add(card, 0, wxRIGHT | wxBOTTOM, 10);
        }
        outer->Add(sampleRow, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);
        if (samplePath.empty()) {
            outer->Add(theme::hint(this, "The gallery sample gallery/sphx_glr_plot_general_005.png "
                                         "was not found; loaded images still work."),
                       0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);
        }

        auto* loadRow = new wxBoxSizer(wxHORIZONTAL);
        auto* load = theme::primary_button(this, wxID_ANY, "Load images to compare...");
        auto* clear = theme::secondary_button(this, wxID_ANY, "Clear loaded images");
        m_status = theme::hint(this, "No images loaded yet.");
        loadRow->Add(load, 0, wxRIGHT, 8);
        loadRow->Add(clear, 0, wxRIGHT, 12);
        loadRow->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
        outer->Add(loadRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

        outer->Add(theme::hint(this,
                               "Loaded images - each row shows the perceptual hash preview at "
                               "every tested grid size:"),
                   0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
        m_rowsHost = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition,
                                          wxSize(-1, 230), wxVSCROLL | wxHSCROLL);
        theme::apply_field(m_rowsHost);
        m_rowsHost->SetScrollRate(12, 12);
        m_rowsSizer = new wxBoxSizer(wxVERTICAL);
        m_rowsHost->SetSizer(m_rowsSizer);
        outer->Add(m_rowsHost, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

        m_results = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 190), wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
        theme::apply_field(m_results);
        outer->Add(m_results, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);
        outer->Add(theme::hint(this, "Match rule: at most 10% of the hash bits may differ. "
                                     "Larger grids keep more detail but produce more bits."),
                   0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(860, 640));
        CentreOnParent();

        load->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const auto paths = FileDialogHelper::ShowOpenFileDialog(
                this, "Load images to compare",
                "Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp)|*.png;*.jpg;"
                "*.jpeg;*.bmp;*.gif;*.tif;*.tiff;*.webp|All files (*.*)|*.*",
                true);
            if (paths.empty()) return;
            for (const auto& path : paths) load_image(path_from_utf8(path));
            refresh_results();
        });
        clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_images.clear();
            refresh_results();
        });
        refresh_results();
    }

private:
    struct LoadedImage {
        std::filesystem::path path;
        wxImage image;
        std::vector<uint8_t> luminance;
        int width = 0;
        int height = 0;
        bool ok = false;
    };

    void load_image(const std::filesystem::path& path) {
        LoadedImage loaded;
        loaded.path = path;
        wxLogNull silent;
        if (loaded.image.LoadFile(wxFromPath(path)) && loaded.image.IsOk()) {
            loaded.width = loaded.image.GetWidth();
            loaded.height = loaded.image.GetHeight();
            const GrayscaleImage gray = PerceptualHasher::from_rgb(
                loaded.image.GetData(), loaded.width, loaded.height,
                static_cast<size_t>(loaded.width) * 3u);
            loaded.luminance = gray.pixels;
            loaded.ok = gray.valid();
        }
        m_images.push_back(std::move(loaded));
    }

    wxBitmap placeholder_bitmap(int size, const wxString& text) {
        wxBitmap bitmap(size, size, 24);
        wxMemoryDC dc(bitmap);
        dc.SetBackground(wxBrush(theme::kFieldBg));
        dc.Clear();
        dc.SetTextForeground(theme::kMuted);
        dc.DrawLabel(text, wxRect(0, 0, size, size), wxALIGN_CENTER);
        dc.SelectObject(wxNullBitmap);
        return bitmap;
    }

    wxPanel* make_hash_card(wxWindow* parent, const wxString& titleText, const wxImage& preview,
                            int displaySize, const wxString& tooltip) {
        auto* card = new wxPanel(parent, wxID_ANY);
        card->SetBackgroundColour(theme::kPanelBg);
        auto* cardSizer = new wxBoxSizer(wxVERTICAL);
        auto* title = new wxStaticText(card, wxID_ANY, titleText);
        wxFont titleFont = title->GetFont();
        titleFont.SetWeight(wxFONTWEIGHT_BOLD);
        title->SetFont(titleFont);
        title->SetForegroundColour(theme::kText);
        // Give each card fixed room for its title and bitmap so labels such as
        // "Original" and "128 x 128" are never clipped.
        title->SetMinSize(wxSize(displaySize, -1));
        cardSizer->Add(title, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxTOP, 4);
        wxBitmap bitmap = preview.IsOk() ? wxBitmap(preview)
                                         : placeholder_bitmap(displaySize, "No image");
        cardSizer->Add(new wxStaticBitmap(card, wxID_ANY, bitmap), 0,
                       wxALIGN_CENTER_HORIZONTAL | wxALL, 4);
        card->SetSizer(cardSizer);
        card->SetMinSize(wxSize(displaySize + 16, -1));
        if (!tooltip.empty()) {
            card->SetToolTip(tooltip);
            title->SetToolTip(tooltip);
        }
        return card;
    }

    void build_loaded_rows() {
        m_rowsSizer->Clear(true);
        if (m_images.empty()) {
            auto* empty = theme::hint(m_rowsHost,
                                      "No images loaded yet. Load one or more images to see "
                                      "their perceptual hashes at each grid size.");
            m_rowsSizer->Add(empty, 0, wxALL, 10);
            m_rowsHost->FitInside();
            return;
        }
        constexpr int kHashDisplay = 64;
        for (size_t index = 0; index < m_images.size(); ++index) {
            const LoadedImage& loaded = m_images[index];
            auto* rowPanel = new wxPanel(m_rowsHost, wxID_ANY);
            rowPanel->SetBackgroundColour(theme::kPanelBg);
            auto* rowSizer = new wxBoxSizer(wxVERTICAL);
            wxString header = wxString::Format("Image %zu: %s", index + 1,
                                               wxFromPath(loaded.path.filename()));
            if (loaded.ok) {
                header += wxString::Format("   (%dx%d)", loaded.width, loaded.height);
            } else {
                header += "   (could not decode)";
            }
            auto* headerLabel = new wxStaticText(rowPanel, wxID_ANY, header);
            headerLabel->SetFont(theme::section_font(rowPanel));
            headerLabel->SetForegroundColour(theme::kText);
            rowSizer->Add(headerLabel, 0, wxLEFT | wxRIGHT | wxTOP, 6);

            auto* cards = new wxBoxSizer(wxHORIZONTAL);
            const wxImage originalPreview = fit_preview(loaded.image, kHashDisplay);
            cards->Add(make_hash_card(rowPanel, "Original", originalPreview, kHashDisplay,
                                      wxFromPath(loaded.path)),
                       0, wxRIGHT | wxBOTTOM, 6);
            if (loaded.ok) {
                GrayscaleImage gray;
                gray.width = loaded.width;
                gray.height = loaded.height;
                gray.pixels = loaded.luminance;
                for (int size : m_sizes) {
                    const PerceptualHash hash = PerceptualHasher::compute(gray, size);
                    const wxString label = wxString::Format("%d x %d", size, size);
                    wxString tooltip = wxString::Format("%zu hash bits", hash.bit_count());
                    const wxImage preview = pixelated_preview(loaded.image, size, kHashDisplay);
                    cards->Add(make_hash_card(rowPanel, label, preview, kHashDisplay, tooltip),
                               0, wxRIGHT | wxBOTTOM, 6);
                }
            }
            rowSizer->Add(cards, 0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
            rowPanel->SetSizer(rowSizer);
            m_rowsSizer->Add(rowPanel, 0, wxEXPAND | wxALL, 8);
        }
        m_rowsSizer->Layout();
        m_rowsHost->FitInside();
        m_rowsHost->Scroll(0, 0);
    }

    void refresh_results() {
        build_loaded_rows();
        m_status->SetLabel(m_images.empty()
                               ? wxString("No images loaded yet.")
                               : wxString::Format("%zu image(s) loaded.", m_images.size()));
        if (m_images.size() < 2) {
            m_results->SetValue("Load at least two images to compare their perceptual hashes.");
            Layout();
            return;
        }

        wxString text;
        for (size_t left = 0; left < m_images.size(); ++left) {
            for (size_t right = left + 1; right < m_images.size(); ++right) {
                const LoadedImage& firstImage = m_images[left];
                const LoadedImage& secondImage = m_images[right];
                text += wxFromPath(firstImage.path.filename()) + "  vs  " +
                        wxFromPath(secondImage.path.filename()) + "\n";
                if (!firstImage.ok || !secondImage.ok) {
                    text += "  One or both images could not be decoded.\n\n";
                    continue;
                }
                GrayscaleImage first;
                first.width = firstImage.width;
                first.height = firstImage.height;
                first.pixels = firstImage.luminance;
                GrayscaleImage second;
                second.width = secondImage.width;
                second.height = secondImage.height;
                second.pixels = secondImage.luminance;
                for (int size : m_sizes) {
                    const PerceptualHash firstHash = PerceptualHasher::compute(first, size);
                    const PerceptualHash secondHash = PerceptualHasher::compute(second, size);
                    if (!firstHash.valid() || !secondHash.valid()) {
                        text += wxString::Format("  %d x %d: could not compare\n", size, size);
                        continue;
                    }
                    const uint32_t distance = firstHash.hamming_distance(secondHash);
                    const bool match = PerceptualHasher::is_match(firstHash, secondHash);
                    text += wxString::Format("  %d x %d: %s  (%d of %zu bits differ, %d%% similar)\n",
                                             size, size, match ? "MATCH" : "no match",
                                             static_cast<int>(distance), firstHash.bit_count(),
                                             static_cast<int>(
                                                 firstHash.similarity(secondHash) * 100.0 + 0.5));
                }
                text += "\n";
            }
        }
        m_results->SetValue(text);
        Layout();
    }

    int m_customSize = 0;
    std::vector<int> m_sizes;
    std::vector<LoadedImage> m_images;
    wxStaticText* m_status = nullptr;
    wxScrolledWindow* m_rowsHost = nullptr;
    wxBoxSizer* m_rowsSizer = nullptr;
    wxTextCtrl* m_results = nullptr;
};

/// Scan options and the duplicate-handling decision. The destination now lives
/// with the folders; this dialog is options only, and saves each change at once.
class OptionsDialog : public wxDialog {
public:
    OptionsDialog(wxWindow* parent, WorkspaceState& state, std::function<void()> onChanged)
        : wxDialog(parent, wxID_ANY, "Search options", wxDefaultPosition, wxSize(620, 0),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_state(state),
          m_onChanged(std::move(onChanged)) {
        theme::apply_page(this);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Search options"), 0, wxALL, 12);
        outer->Add(theme::page_subtitle(this, "Changes are saved immediately.", 560), 0,
                   wxLEFT | wxRIGHT | wxBOTTOM, 12);

        auto* optionsBox = new wxStaticBoxSizer(theme::group_box(this, "What to search"), wxVERTICAL);
        auto* optionsParent = optionsBox->GetStaticBox();
        m_hidden = new wxCheckBox(optionsParent, wxID_ANY, "Include hidden files and folders");
        m_hidden->SetValue(state.include_hidden);
        m_cross = new wxCheckBox(optionsParent, wxID_ANY, "Cross filesystem/mount boundaries");
        m_cross->SetValue(state.cross_boundaries);
        m_trees = new wxCheckBox(optionsParent, wxID_ANY, "Compare whole directory trees as well");
        m_trees->SetValue(state.compare_trees);
        optionsBox->Add(m_hidden, 0, wxALL, 6);
        optionsBox->Add(m_cross, 0, wxALL, 6);
        optionsBox->Add(m_trees, 0, wxALL, 6);
        outer->Add(optionsBox, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* modeBox =
            new wxStaticBoxSizer(theme::group_box(this, "What to do with duplicates"), wxVERTICAL);
        auto* modeParent = modeBox->GetStaticBox();
        auto* modeRow = new wxBoxSizer(wxHORIZONTAL);
        modeRow->Add(new wxStaticText(modeParent, wxID_ANY, "Operation:"), 0,
                     wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_mode = new wxChoice(modeParent, wxID_ANY);
        for (const auto& entry : kModes) m_mode->Append(fromUtf8(entry.label));
        m_mode->SetSelection(mode_index_from_id(state.mode));
        modeRow->Add(m_mode, 1, wxALIGN_CENTER_VERTICAL);
        modeBox->Add(modeRow, 0, wxEXPAND | wxALL, 6);
        m_hint = theme::hint(modeParent, mode_hint(selected_mode()));
        m_hint->Wrap(520);
        modeBox->Add(m_hint, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(modeBox, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* perceptualBox = new wxStaticBoxSizer(
            theme::group_box(this, "Visually similar images (perceptual hash)"), wxVERTICAL);
        auto* perceptualParent = perceptualBox->GetStaticBox();
        m_perceptualEnabled = new wxCheckBox(
            perceptualParent, wxID_ANY, "Find visually similar images as well as exact duplicates");
        m_perceptualEnabled->SetValue(state.perceptual_hash_enabled);
        perceptualBox->Add(m_perceptualEnabled, 0, wxALL, 6);

        auto* perceptualRow = new wxBoxSizer(wxHORIZONTAL);
        perceptualRow->Add(new wxStaticText(perceptualParent, wxID_ANY, "Hash grid size:"), 0,
                           wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_perceptualSize = new wxChoice(perceptualParent, wxID_ANY);
        m_perceptualSize->Append("8 x 8");
        m_perceptualSize->Append("16 x 16");
        m_perceptualSize->Append("24 x 24");
        m_perceptualSize->Append("32 x 32");
        m_perceptualSize->Append("Custom (larger than 32)");
        int sizeIndex = 1;
        if (state.perceptual_hash_size == 8) sizeIndex = 0;
        else if (state.perceptual_hash_size == 16) sizeIndex = 1;
        else if (state.perceptual_hash_size == 24) sizeIndex = 2;
        else if (state.perceptual_hash_size == 32) sizeIndex = 3;
        else if (state.perceptual_hash_size > 32) sizeIndex = 4;
        m_perceptualSize->SetSelection(sizeIndex);
        perceptualRow->Add(m_perceptualSize, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
        m_perceptualCustom = new wxSpinCtrl(
            perceptualParent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(90, -1),
            wxSP_ARROW_KEYS, 33, PerceptualHasher::kMaxSize,
            state.perceptual_hash_size > 32 ? state.perceptual_hash_size : 48);
        m_perceptualCustom->SetToolTip("Custom grid size (33 to 128)");
        m_perceptualCustom->Enable(sizeIndex == 4);
        perceptualRow->Add(m_perceptualCustom, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
        auto* perceptualPreview = theme::secondary_button(perceptualParent, wxID_ANY,
                                                          "Preview and test...");
        perceptualPreview->SetToolTip(
            "Preview the gallery sample at 8, 16, 24 and 32, and test your own images");
        perceptualRow->Add(perceptualPreview, 0, wxALIGN_CENTER_VERTICAL);
        perceptualBox->Add(perceptualRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

        auto* keepPreferenceRow = new wxBoxSizer(wxHORIZONTAL);
        keepPreferenceRow->Add(
            new wxStaticText(perceptualParent, wxID_ANY,
                             "When image sizes differ, suggest keeping:"),
            0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        m_perceptualKeep = new wxChoice(perceptualParent, wxID_ANY);
        m_perceptualKeep->Append("Larger image");
        m_perceptualKeep->Append("Smaller image");
        m_perceptualKeep->SetSelection(state.perceptual_keep_smaller ? 1 : 0);
        m_perceptualKeep->SetToolTip(
            "Image size means pixel width x height; if equal, file size decides");
        keepPreferenceRow->Add(m_perceptualKeep, 0, wxALIGN_CENTER_VERTICAL);
        perceptualBox->Add(keepPreferenceRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

        auto* perceptualHint = theme::hint(
            perceptualParent,
            "Perceptual matching is off by default and only runs when you tick this box. It "
            "compares a small grayscale fingerprint of each image. It finds visually similar "
            "images that are not byte-identical, so they are listed separately and are never "
            "de-duplicated automatically. The suggested copy to keep follows the size "
            "preference above. Larger grids compare finer detail.");
        perceptualHint->Wrap(540);
        perceptualBox->Add(perceptualHint, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(perceptualBox, 0, wxEXPAND | wxLEFT | wxRIGHT, 12);

        auto* workspaceBox =
            new wxStaticBoxSizer(theme::group_box(this, "Workspace folder"), wxVERTICAL);
        auto* workspaceParent = workspaceBox->GetStaticBox();
        auto* workspaceRow = new wxBoxSizer(wxHORIZONTAL);
        const std::string current = Settings::getInstance().workspace_folder;
        m_workspacePath = new wxTextCtrl(
            workspaceParent, wxID_ANY,
            current.empty() ? wxFromPath(WorkspaceStore::directory()) : fromUtf8(current),
            wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
        theme::apply_field(m_workspacePath);
        auto* browse = theme::secondary_button(workspaceParent, wxID_ANY, "Choose folder...");
        workspaceRow->Add(m_workspacePath, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        workspaceRow->Add(browse, 0, wxALIGN_CENTER_VERTICAL);
        workspaceBox->Add(workspaceRow, 0, wxEXPAND | wxALL, 6);
        workspaceBox->Add(theme::hint(workspaceParent,
                                      "Where workspace files are stored. Changing it affects new "
                                      "workspaces; existing ones stay where they are."),
                            0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 6);
        outer->Add(workspaceBox, 0, wxEXPAND | wxALL, 12);

        auto* buttons = new wxBoxSizer(wxHORIZONTAL);
        buttons->AddStretchSpacer(1);
        buttons->Add(new wxButton(this, wxID_CANCEL, "Close"), 0);
        outer->Add(buttons, 0, wxEXPAND | wxALL, 12);
        SetSizerAndFit(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(560, -1));
        CentreOnParent();

        m_hidden->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_state.include_hidden = event.IsChecked();
            changed();
        });
        m_cross->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_state.cross_boundaries = event.IsChecked();
            changed();
        });
        m_trees->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_state.compare_trees = event.IsChecked();
            changed();
        });
        m_mode->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            const int index = m_mode->GetSelection();
            m_state.mode = kModes[index < 0 || index >= static_cast<int>(kModeCount) ? 0 : index].id;
            m_hint->SetLabel(mode_hint(selected_mode()));
            m_hint->Wrap(520);
            changed();
            Layout();
        });
        m_perceptualEnabled->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
            m_state.perceptual_hash_enabled = event.IsChecked();
            changed();
        });
        m_perceptualKeep->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            m_state.perceptual_keep_smaller = m_perceptualKeep->GetSelection() == 1;
            changed();
        });
        m_perceptualSize->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
            const int index = m_perceptualSize->GetSelection();
            m_perceptualCustom->Enable(index == 4);
            if (index >= 0 && index <= 3) {
                static const int kSizes[] = {8, 16, 24, 32};
                m_state.perceptual_hash_size = kSizes[index];
            } else {
                m_state.perceptual_hash_size = m_perceptualCustom->GetValue();
            }
            changed();
        });
        m_perceptualCustom->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
            if (m_perceptualSize->GetSelection() != 4) return;
            m_state.perceptual_hash_size = m_perceptualCustom->GetValue();
            changed();
        });
        perceptualPreview->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const int custom = m_perceptualSize->GetSelection() == 4
                                   ? m_perceptualCustom->GetValue()
                                   : m_state.perceptual_hash_size;
            PerceptualPreviewDialog dialog(this, custom);
            dialog.ShowModal();
        });
        browse->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const std::string chosen =
                FileDialogHelper::ShowBrowseFolderDialog(this, "Choose the workspace folder");
            if (chosen.empty()) return;
            Settings& settings = Settings::getInstance();
            settings.workspace_folder = chosen;
            (void)settings.save();
            m_workspacePath->SetValue(fromUtf8(chosen));
        });
    }

private:
    ActionMode selected_mode() const {
        const int index = m_mode->GetSelection();
        if (index < 0 || index >= static_cast<int>(kModeCount)) {
            return ActionMode::QuarantineDuplicates;
        }
        return kModes[index].mode;
    }

    WorkspaceState& m_state;
    std::function<void()> m_onChanged;
    void changed() {
        if (m_onChanged) m_onChanged();
    }

    wxCheckBox* m_hidden = nullptr;
    wxCheckBox* m_cross = nullptr;
    wxCheckBox* m_trees = nullptr;
    wxChoice* m_mode = nullptr;
    wxStaticText* m_hint = nullptr;
    wxCheckBox* m_perceptualEnabled = nullptr;
    wxChoice* m_perceptualSize = nullptr;
    wxSpinCtrl* m_perceptualCustom = nullptr;
    wxChoice* m_perceptualKeep = nullptr;
    wxTextCtrl* m_workspacePath = nullptr;
};

/// Workspace manager: open, create or delete a workspace; save a report; run
/// Undo or Resume when they have something to do. Rows are real panels so the
/// selected row has an unmistakable highlight on every platform, and there is
/// no bottom Close button because the dialog's title bar already closes it.
class WorkspaceDialog : public wxDialog {
public:
    WorkspaceDialog(wxWindow* parent,
                    const std::vector<WorkspaceState>& workspaces,
                    const std::string& currentId, bool undoable, bool interrupted,
                    std::function<void(const WorkspaceState&)> onOpen,
                    std::function<void(const std::string&)> onDelete,
                    std::function<void()> onUndo,
                    std::function<void()> onResume,
                    std::function<void()> onSaveReport)
        : wxDialog(parent, wxID_ANY, "Workspaces", wxDefaultPosition, wxSize(720, 520),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
          m_workspaces(workspaces),
          m_currentId(currentId),
          m_onOpen(std::move(onOpen)),
          m_onDelete(std::move(onDelete)),
          m_onUndo(std::move(onUndo)),
          m_onResume(std::move(onResume)),
          m_onSaveReport(std::move(onSaveReport)) {
        theme::apply_page(this);
        SetEscapeId(wxID_CANCEL);
        auto* outer = new wxBoxSizer(wxVERTICAL);
        outer->Add(theme::page_title(this, "Workspaces"), 0, wxALL, 12);
        outer->Add(theme::page_subtitle(this,
                                        "A workspace stores the folders, destination, policies and "
                                        "undo journal of one piece of work. The most recent one is "
                                        "opened automatically.",
                                        640),
                   0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

        m_listHost = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 260),
                                          wxVSCROLL);
        theme::apply_field(m_listHost);
        m_listHost->SetScrollRate(10, 10);
        m_listSizer = new wxBoxSizer(wxVERTICAL);
        m_listHost->SetSizer(m_listSizer);
        outer->Add(m_listHost, 1, wxEXPAND | wxLEFT | wxRIGHT, 12);

        // Open, New, Delete and Save report share one row.
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* open = theme::primary_button(this, wxID_ANY, "Open");
        auto* create = theme::secondary_button(this, wxID_ANY, "New workspace...");
        auto* remove = new wxButton(this, wxID_ANY, "Delete");
        auto* report = theme::secondary_button(this, wxID_ANY, "Save report...");
        row->Add(open, 0, wxRIGHT, 6);
        row->Add(create, 0, wxRIGHT, 6);
        row->Add(remove, 0, wxRIGHT, 6);
        row->Add(report, 0);
        outer->Add(row, 0, wxLEFT | wxRIGHT | wxTOP, 12);

        auto* utility = new wxBoxSizer(wxHORIZONTAL);
        auto* undo = theme::secondary_button(this, wxID_ANY, "Undo");
        auto* resume = theme::secondary_button(this, wxID_ANY, "Resume");
        undo->Show(undoable);
        resume->Show(interrupted);
        utility->Add(undo, 0, wxRIGHT, 6);
        utility->Add(resume, 0);
        utility->AddStretchSpacer(1);
        outer->Add(utility, 0, wxEXPAND | wxALL, 12);

        SetSizer(outer);
        theme::apply_dark_labels(this);
        SetMinSize(wxSize(600, 420));
        CentreOnParent();
        refresh();

        open->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_selected(); });
        create->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { create_new(); });
        remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { delete_selected(); });
        report->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_onSaveReport) m_onSaveReport();
        });
        undo->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            EndModal(wxID_OK);
            if (m_onUndo) m_onUndo();
        });
        resume->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            EndModal(wxID_OK);
            if (m_onResume) m_onResume();
        });
        m_report = report;
    }

private:
    struct RowWidgets {
        wxPanel* panel = nullptr;
        wxStaticText* name = nullptr;
        wxStaticText* meta = nullptr;
    };

    void refresh() {
        m_listSizer->Clear(true);
        m_rows.clear();
        if (m_workspaces.empty()) {
            auto* empty = theme::hint(m_listHost, "No saved workspaces yet.");
            m_listSizer->Add(empty, 0, wxALL, 10);
        }
        for (size_t index = 0; index < m_workspaces.size(); ++index) {
            const WorkspaceState& workspace = m_workspaces[index];
            auto* rowPanel = new wxPanel(m_listHost, wxID_ANY);
            rowPanel->SetBackgroundColour(theme::kFieldBg);
            auto* rowSizer = new wxBoxSizer(wxHORIZONTAL);
            wxString nameLabel = fromUtf8(workspace.name);
            if (workspace.id == m_currentId) nameLabel += "   (current)";
            auto* name = new wxStaticText(rowPanel, wxID_ANY, nameLabel);
            wxFont nameFont = name->GetFont();
            nameFont.MakeBold();
            name->SetFont(nameFont);
            name->SetForegroundColour(theme::kText);
            auto* meta = theme::hint(rowPanel,
                                     "updated " + fromUtf8(workspace.updated_at));
            rowSizer->Add(name, 1, wxALIGN_CENTER_VERTICAL | wxALL, 8);
            rowSizer->Add(meta, 0, wxALIGN_CENTER_VERTICAL | wxALL, 8);
            rowPanel->SetSizer(rowSizer);
            rowPanel->SetMinSize(wxSize(-1, 42));
            rowPanel->SetCursor(wxCursor(wxCURSOR_HAND));
            rowPanel->SetName(nameLabel);
            m_listSizer->Add(rowPanel, 0, wxEXPAND | wxTOP | wxBOTTOM, 3);
            m_rows.push_back({rowPanel, name, meta});

            auto pick = [this, index](wxMouseEvent&) { select_row(static_cast<int>(index)); };
            auto invoke = [this, index](wxMouseEvent&) {
                select_row(static_cast<int>(index));
                open_selected();
            };
            for (wxWindow* target : {static_cast<wxWindow*>(rowPanel),
                                     static_cast<wxWindow*>(name),
                                     static_cast<wxWindow*>(meta)}) {
                target->Bind(wxEVT_LEFT_UP, pick);
                target->Bind(wxEVT_LEFT_DCLICK, invoke);
            }
        }
        int selection = 0;
        if (!m_workspaces.empty()) {
            for (size_t index = 0; index < m_workspaces.size(); ++index) {
                if (m_workspaces[index].id == m_currentId) selection = static_cast<int>(index);
            }
            select_row(selection);
        } else {
            m_selected = -1;
        }
        m_listHost->Layout();
        m_listHost->FitInside();
    }

    void select_row(int index) {
        if (index < 0 || static_cast<size_t>(index) >= m_rows.size()) return;
        m_selected = index;
        for (size_t row = 0; row < m_rows.size(); ++row) {
            const bool chosen = static_cast<int>(row) == m_selected;
            RowWidgets& widgets = m_rows[row];
            widgets.panel->SetBackgroundColour(chosen ? theme::kAccent : theme::kFieldBg);
            widgets.name->SetForegroundColour(chosen ? *wxWHITE : theme::kText);
            widgets.meta->SetForegroundColour(chosen ? wxColour(224, 236, 255) : theme::kMuted);
            widgets.panel->Refresh();
            widgets.name->Refresh();
            widgets.meta->Refresh();
        }
    }

    int selected_index() const {
        if (m_selected < 0 || static_cast<size_t>(m_selected) >= m_workspaces.size()) return -1;
        return m_selected;
    }

    void open_selected() {
        const int selection = selected_index();
        if (selection < 0) return;
        const WorkspaceState& chosen = m_workspaces[static_cast<size_t>(selection)];
        const WorkspaceState state = WorkspaceStore::load(chosen.id);
        if (state.id.empty()) {
            wxMessageBox("That workspace could not be read.", "Workspace", wxOK | wxICON_ERROR,
                         this);
            return;
        }
        if (!m_currentId.empty()) {
            wxString currentName = fromUtf8(m_currentId);
            for (const auto& workspace : m_workspaces) {
                if (workspace.id == m_currentId) {
                    currentName = fromUtf8(workspace.name);
                    break;
                }
            }
            wxString question;
            if (chosen.id == m_currentId) {
                question = "The workspace \"" + currentName +
                           "\" is already open. Reloading it will discard any data or changes "
                           "in the workspace that is currently open; those changes would be "
                           "lost.\n\nContinue?";
            } else {
                question = "The workspace \"" + currentName +
                           "\" is currently open. Opening \"" + fromUtf8(chosen.name) +
                           "\" will discard any data or changes in the workspace that is "
                           "open now; those changes would be lost.\n\nContinue?";
            }
            if (wxMessageBox(question, "Open workspace",
                             wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES) {
                return;
            }
        }
        EndModal(wxID_OK);
        if (m_onOpen) m_onOpen(state);
    }

    void create_new() {
        wxTextEntryDialog prompt(this, "Name for the new workspace:", "New workspace");
        if (prompt.ShowModal() != wxID_OK) return;
        WorkspaceState state = WorkspaceStore::create(toUtf8(prompt.GetValue().Strip(wxString::both)));
        if (!WorkspaceStore::save(state)) {
            wxMessageBox("The workspace could not be created.", "Workspace", wxOK | wxICON_ERROR,
                         this);
            return;
        }
        EndModal(wxID_OK);
        if (m_onOpen) m_onOpen(state);
    }

    void delete_selected() {
        const int selection = selected_index();
        if (selection < 0) return;
        const WorkspaceState& state = m_workspaces[static_cast<size_t>(selection)];
        if (state.id == m_currentId) {
            wxMessageBox("The workspace that is currently open cannot be deleted. Open another "
                         "one first.",
                         "Workspace", wxOK | wxICON_INFORMATION, this);
            return;
        }
        if (wxMessageBox("Delete the workspace \"" + fromUtf8(state.name) +
                             "\"?\n\nThis removes its saved state and undo journal, not the "
                             "files it refers to.",
                         "Delete workspace", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) !=
            wxYES) {
            return;
        }
        if (m_onDelete) m_onDelete(state.id);
        m_workspaces.erase(m_workspaces.begin() + selection);
        m_selected = 0;
        refresh();
    }

    std::vector<WorkspaceState> m_workspaces;
    std::string m_currentId;
    std::function<void(const WorkspaceState&)> m_onOpen;
    std::function<void(const std::string&)> m_onDelete;
    std::function<void()> m_onUndo;
    std::function<void()> m_onResume;
    std::function<void()> m_onSaveReport;
    wxScrolledWindow* m_listHost = nullptr;
    wxBoxSizer* m_listSizer = nullptr;
    std::vector<RowWidgets> m_rows;
    int m_selected = -1;
    wxButton* m_report = nullptr;
};

} // namespace

ScanTab::ScanTab(wxWindow* parent) : wxPanel(parent, wxID_ANY), m_pulseTimer(this) {
    theme::apply_page(this);
    create_controls();
    load_workspace();
    refresh_controls();
    refresh_status();
}

ScanTab::~ScanTab() {
    m_pulseTimer.Stop();
    if (m_thread) {
        m_thread->Cancel();
        m_thread->Wait();
        delete m_thread;
        m_thread = nullptr;
    }
}

void ScanTab::create_controls() {
    auto* outer = new wxBoxSizer(wxVERTICAL);
    create_toolbar(outer);

    m_resultView = new ResultView(this);
    m_resultView->set_dedupe_handler([this](std::vector<DuplicateGroup> groups) {
        start_dedupe(std::move(groups), {});
    });
    outer->Add(m_resultView, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    SetSizer(outer);
    theme::apply_dark_labels(this);

    m_selectFolders->Bind(wxEVT_BUTTON, &ScanTab::on_select_folders, this);
    m_optionsButton->Bind(wxEVT_BUTTON, &ScanTab::on_options, this);
    m_scanButton->Bind(wxEVT_BUTTON, &ScanTab::on_scan, this);
    m_pauseButton->Bind(wxEVT_BUTTON, &ScanTab::on_pause, this);
    m_workspaceButton->Bind(wxEVT_BUTTON, &ScanTab::on_workspace, this);
    m_deDuplicateButton->Bind(wxEVT_BUTTON, &ScanTab::on_de_duplicate, this);
    m_undoButton->Bind(wxEVT_BUTTON, &ScanTab::on_undo, this);
    m_resumeButton->Bind(wxEVT_BUTTON, &ScanTab::on_resume, this);
    Bind(EVT_DUPLI_OPERATION_DONE, &ScanTab::on_operation_done, this);
    Bind(EVT_DUPLI_OPERATION_PROGRESS, &ScanTab::on_progress, this);
    Bind(wxEVT_TIMER, &ScanTab::on_pulse, this);
}

void ScanTab::create_toolbar(wxBoxSizer* outer) {
    auto* toolbar = new wxBoxSizer(wxHORIZONTAL);
    m_selectFolders = theme::secondary_button(this, wxID_ANY, "Select folders...");
    m_optionsButton = theme::secondary_button(this, wxID_ANY, "Options...");
    m_scanButton = theme::primary_button(this, wxID_ANY, "Search for duplicates");
    m_pauseButton = new wxButton(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(34, 28),
                                 wxBU_EXACTFIT);
    m_pauseButton->SetBitmap(transport_bitmap(false));
    m_pauseButton->SetBackgroundColour(theme::kAccent);
    m_pauseButton->SetForegroundColour(*wxWHITE);
    m_pauseButton->SetToolTip("Pause the search");
    m_workspaceButton = theme::secondary_button(this, wxID_ANY, "Workspace...");
    m_workspaceButton->SetToolTip("Open, create or delete a workspace; save a report; undo");
    m_deDuplicateButton = theme::success_button(this, wxID_ANY, "De-duplicate");
    m_deDuplicateButton->SetToolTip(
        "Apply the chosen operation to the ticked duplicates after a final confirmation");

    toolbar->Add(m_selectFolders, 0, wxRIGHT, 6);
    toolbar->Add(m_optionsButton, 0, wxRIGHT, 12);
    toolbar->Add(m_scanButton, 0, wxRIGHT, 6);
    toolbar->Add(m_pauseButton, 0, wxRIGHT, 12);
    toolbar->AddStretchSpacer(1);
    toolbar->Add(m_workspaceButton, 0, wxRIGHT, 6);
    toolbar->Add(m_deDuplicateButton, 0);
    outer->Add(toolbar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    auto* secondRow = new wxBoxSizer(wxHORIZONTAL);
    m_undoButton = theme::secondary_button(this, wxID_ANY, "Undo");
    m_undoButton->SetToolTip("Reverse the completed operations in this workspace's journal");
    m_resumeButton = theme::secondary_button(this, wxID_ANY, "Resume");
    m_resumeButton->SetToolTip("Inspect and continue an interrupted operation");
    secondRow->Add(m_undoButton, 0, wxRIGHT, 6);
    secondRow->Add(m_resumeButton, 0);
    secondRow->AddStretchSpacer(1);
    outer->Add(secondRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

    auto* statusRow = new wxBoxSizer(wxHORIZONTAL);
    m_gauge = new wxGauge(this, wxID_ANY, 100, wxDefaultPosition, wxSize(140, 12));
    m_status = new wxStaticText(this, wxID_ANY, "Ready. Choose folders, then search for duplicates.",
                                wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    m_status->SetForegroundColour(theme::kText);
    m_status->SetMinSize(wxSize(120, -1));
    statusRow->Add(m_gauge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    statusRow->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    outer->Add(statusRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
}

void ScanTab::load_workspace() {
    m_workspace = WorkspaceStore::most_recent();
    if (m_workspace.id.empty()) m_workspace = WorkspaceStore::create("My workspace");
    m_scan.reset();
    m_classification.reset();
    m_report.reset();
    m_resultView->clear("Run a search to see results here.");
    refresh_controls();
    refresh_status();
}

void ScanTab::apply_workspace(const WorkspaceState& workspace) {
    m_workspace = workspace;
    m_scan.reset();
    m_classification.reset();
    m_report.reset();
    m_resultView->clear("Run a search to see results here.");
    refresh_controls();
    refresh_status();
}

void ScanTab::persist_workspace() {
    // The other tabs write their own fields to the same workspace file. Merge
    // this tab's fields into the newest on-disk copy instead of writing back a
    // whole stale snapshot, which would discard their sources and quarantine
    // history.
    WorkspaceState latest = WorkspaceStore::load(m_workspace.id);
    if (!latest.id.empty()) {
        latest.roots = m_workspace.roots;
        latest.excludes = m_workspace.excludes;
        latest.destination = m_workspace.destination;
        latest.include_hidden = m_workspace.include_hidden;
        latest.cross_boundaries = m_workspace.cross_boundaries;
        latest.compare_trees = m_workspace.compare_trees;
        latest.mode = m_workspace.mode;
        latest.perceptual_hash_enabled = m_workspace.perceptual_hash_enabled;
        latest.perceptual_hash_size = m_workspace.perceptual_hash_size;
        latest.perceptual_keep_smaller = m_workspace.perceptual_keep_smaller;
        latest.scan_interrupted = m_workspace.scan_interrupted;
        m_workspace = latest;
    }

    std::string error;
    if (!WorkspaceStore::save(m_workspace, &error)) {
        set_status("Workspace could not be saved: " + fromUtf8(error), true);
    }
}

void ScanTab::reload_settings() {
    // Global defaults affect new workspaces; the open workspace keeps its own
    // choices so a settings change cannot silently alter saved work.
    refresh_controls();
}

void ScanTab::set_status(const wxString& text, bool error) {
    if (!m_status) return;
    m_status->SetLabel(text);
    m_status->SetForegroundColour(error ? theme::kUnreadableRed : theme::kText);
}

void ScanTab::refresh_status() {
    if (!m_status) return;
    if (m_busy) return;
    if (m_scan && m_classification && m_report && !m_results_stale) {
        // The result headline already carries the counts. Do not repeat the
        // same summary here; this line only reports the task state.
        set_status("Search complete.");
        return;
    }
    if (m_workspace.roots.empty()) {
        set_status("Ready. Choose folders, then search for duplicates.");
    } else {
        set_status(format_count(m_workspace.roots.size()) +
                   " folder(s) ready. Search for duplicates.");
    }
}

std::vector<std::filesystem::path> ScanTab::roots() const {
    std::vector<std::filesystem::path> result;
    result.reserve(m_workspace.roots.size());
    for (const auto& path : m_workspace.roots) result.push_back(path_from_utf8(path));
    return result;
}

std::filesystem::path ScanTab::destination() const {
    if (m_workspace.destination.empty()) return {};
    return path_from_utf8(m_workspace.destination);
}

ActionMode ScanTab::selected_mode() const {
    return kModes[static_cast<size_t>(mode_index_from_id(m_workspace.mode))].mode;
}

bool ScanTab::journal_has_undoable() const {
    SystemClock clock;
    FileJournal journal(m_workspace.journal_path(), clock);
    auto entries = journal.entries();
    if (entries.has_error()) return false;
    for (const auto& record : latest_records(entries.value())) {
        if (record.state == JournalState::Completed) return true;
    }
    return false;
}

bool ScanTab::journal_has_interrupted() const {
    SystemClock clock;
    FileJournal journal(m_workspace.journal_path(), clock);
    auto entries = journal.entries();
    if (entries.has_error()) return false;
    for (const auto& record : latest_records(entries.value())) {
        if (record.state == JournalState::Started) return true;
    }
    return false;
}

void ScanTab::refresh_controls() {
    const bool idle = !m_busy;
    const bool haveResults = m_scan != nullptr && m_classification != nullptr && !m_results_stale;
    const bool actionable =
        haveResults &&
        (selected_mode() == ActionMode::CreateUniqueCollection
             ? !m_classification->grouping.unique_files.empty()
             : !m_classification->grouping.groups.empty());
    const bool undoable = journal_has_undoable();
    const bool interrupted = journal_has_interrupted();

    if (m_selectFolders) m_selectFolders->Enable(idle);
    if (m_optionsButton) m_optionsButton->Enable(idle);
    theme::set_action_enabled(m_scanButton, idle);
    if (m_workspaceButton) m_workspaceButton->Enable(idle);
    theme::set_success_enabled(m_deDuplicateButton, idle && actionable);
    if (m_deDuplicateButton) m_deDuplicateButton->Show(actionable);
    if (m_undoButton) {
        m_undoButton->Show(undoable);
        m_undoButton->Enable(idle);
    }
    if (m_resumeButton) {
        m_resumeButton->Show(interrupted);
        m_resumeButton->Enable(idle);
    }

    if (m_pauseButton) {
        m_pauseButton->Show(m_busy && m_jobIsScan);
        m_pauseButton->SetBitmap(transport_bitmap(!m_paused));
        m_pauseButton->SetToolTip(m_paused ? "Resume the search" : "Pause the search");
    }
    if (m_gauge) m_gauge->Show(m_busy);

    if (m_pauseButton) Layout();
    Layout();
}

void ScanTab::start_operation(OperationRequest request, const wxString& status, bool cancellable,
                              bool isScan) {
    if (m_busy) return;
    m_busy = true;
    m_cancellable = cancellable;
    m_jobIsScan = isScan;
    m_paused = false;
    set_status(status);
    m_gauge->SetValue(0);
    // Scans report a real percentage, so only non-scan jobs use a pulse.
    if (!isScan) m_pulseTimer.Start(200);
    refresh_controls();

    m_thread = new OperationThread(this, std::move(request));
    if (m_thread->Run() != wxTHREAD_NO_ERROR) {
        delete m_thread;
        m_thread = nullptr;
        finish_operation();
        set_status("Could not start a background worker; nothing was changed.", true);
    }
}

void ScanTab::finish_operation() {
    m_busy = false;
    m_cancellable = false;
    m_jobIsScan = false;
    m_paused = false;
    m_pulseTimer.Stop();
    m_gauge->SetValue(0);
    refresh_controls();
}

void ScanTab::on_pulse(wxTimerEvent&) {
    if (m_busy && !m_paused && !m_jobIsScan) m_gauge->Pulse();
}

void ScanTab::on_progress(wxThreadEvent& event) {
    if (!m_busy) return;
    auto update = event.GetPayload<std::shared_ptr<ScanProgressUpdate>>();
    if (!update) return;
    m_gauge->SetValue(std::clamp(update->percent, 0, 100));

    const wxString estimate =
        format_count(update->files_estimated) + " file(s) and " +
        format_count(update->folders_estimated) + " folder(s)";
    switch (update->stage) {
    case ScanProgressUpdate::Stage::Estimating:
        set_status("Estimating the number of files and folders...");
        break;
    case ScanProgressUpdate::Stage::Scanning:
        if (update->entries_done == 0) {
            set_status("Estimated " + estimate + ". Scanning... 0%");
        } else {
            set_status("Estimated " + estimate + " - scanning " +
                       wxString::Format("%d%%", update->percent) + ": " +
                       fromUtf8(update->path));
        }
        break;
    case ScanProgressUpdate::Stage::Hashing:
        set_status("Estimated " + estimate + " - hashing files " +
                   wxString::Format("%d%%", update->percent) + " (" +
                   format_count(update->files_done) + " of " +
                   format_count(update->files_estimated) + "): " + fromUtf8(update->path));
        break;
    case ScanProgressUpdate::Stage::Finishing:
        set_status("Estimated " + estimate + " - finishing results... " +
                   wxString::Format("%d%%", update->percent));
        break;
    }
    Layout();
}

void ScanTab::on_select_folders(wxCommandEvent&) {
    if (m_busy) return;
    const std::vector<std::string> rootsBefore = m_workspace.roots;
    const std::vector<std::string> excludesBefore = m_workspace.excludes;
    FoldersDialog dialog(
        this, m_workspace, [this] {
            persist_workspace();
            refresh_controls();
            refresh_status();
        });
    dialog.ShowModal();
    persist_workspace();
    if (rootsBefore != m_workspace.roots || excludesBefore != m_workspace.excludes) {
        mark_results_stale("Folders or exclusions changed. Search again to refresh the results.");
    }
    refresh_controls();
    refresh_status();
}

void ScanTab::on_options(wxCommandEvent&) {
    if (m_busy) return;
    const bool hiddenBefore = m_workspace.include_hidden;
    const bool crossBefore = m_workspace.cross_boundaries;
    const bool treesBefore = m_workspace.compare_trees;
    OptionsDialog dialog(
        this, m_workspace, [this] {
            persist_workspace();
            refresh_controls();
        });
    dialog.ShowModal();
    persist_workspace();
    if (hiddenBefore != m_workspace.include_hidden || crossBefore != m_workspace.cross_boundaries ||
        treesBefore != m_workspace.compare_trees) {
        mark_results_stale("Search options changed. Search again to refresh the results.");
    }
    refresh_controls();
}

void ScanTab::on_scan(wxCommandEvent&) {
    if (m_busy) return;
    if (m_workspace.roots.empty()) {
        wxCommandEvent unused;
        on_select_folders(unused);
        if (m_workspace.roots.empty()) return;
    }

    OperationRequest request;
    request.kind = OperationKind::Scan;
    request.roots = roots();
    for (const auto& path : m_workspace.excludes) request.excludes.push_back(path_from_utf8(path));
    request.include_hidden = m_workspace.include_hidden;
    request.cross_filesystem_boundaries = m_workspace.cross_boundaries;
    request.include_tree_fingerprints = m_workspace.compare_trees;
    request.hash_buffer_size = Settings::getInstance().hash_buffer_size;
    request.perceptual_hash_enabled = m_workspace.perceptual_hash_enabled;
    request.perceptual_hash_size = m_workspace.perceptual_hash_size;
    request.perceptual_keep_smaller = m_workspace.perceptual_keep_smaller;
    request.journal_path = m_workspace.journal_path();

    // A rescan that follows an operation refreshes the list quietly; only a
    // search the user asked for should interrupt them with a completion box.
    m_scanSilent = m_rescanAfterExecute;
    m_rescanAfterExecute = false;

    // Never leave the previous scan's rows actionable while a new one runs: if
    // the new search fails, the old rows would no longer describe the folders.
    m_scan.reset();
    m_classification.reset();
    m_report.reset();
    m_results_stale = true;
    m_resultView->clear("Searching the selected folders...");
    m_workspace.scan_interrupted = true;
    persist_workspace();
    start_operation(std::move(request),
                    "Estimating files and folders, then searching with BLAKE3...", true, true);
}

void ScanTab::on_pause(wxCommandEvent&) {
    if (!m_thread || !m_busy || !m_jobIsScan) return;
    if (m_paused) {
        m_thread->Resume();
        m_paused = false;
        set_status("Searching...");
    } else {
        m_thread->Pause();
        m_paused = true;
        set_status("Paused. Press the play button to resume.");
    }
    refresh_controls();
}

void ScanTab::on_workspace(wxCommandEvent&) {
    if (m_busy) return;
    WorkspaceDialog dialog(
        this, WorkspaceStore::list(), m_workspace.id, journal_has_undoable(),
        journal_has_interrupted(),
        [this](const WorkspaceState& state) {
            apply_workspace(state);
            if (m_workspaceListener) m_workspaceListener(m_workspace);
        },
        [this](const std::string& id) { (void)WorkspaceStore::remove(id); },
        [this] {
            wxCommandEvent unused;
            on_undo(unused);
        },
        [this] {
            wxCommandEvent unused;
            on_resume(unused);
        },
        [this] {
            if (!m_report) {
                wxMessageBox("Run a search first, then save the report.", "Save report",
                             wxOK | wxICON_INFORMATION, this);
                return;
            }
            const std::string path = FileDialogHelper::ShowSaveFileDialog(
                this, "Save the scan report", "JSON report (*.json)|*.json|All files (*.*)|*.*",
                "dupli-report.json");
            if (path.empty()) return;
            RealFileSystem fs;
            auto saved = m_report->save(fs, path_from_utf8(path));
            if (saved.has_error()) {
                wxMessageBox("Could not write the report:\n" + fromUtf8(saved.error().message),
                             "Save failed", wxOK | wxICON_ERROR, this);
                return;
            }
            set_status("Report written to " + fromUtf8(path));
        });
    dialog.ShowModal();
}

void ScanTab::on_de_duplicate(wxCommandEvent&) {
    if (m_busy || !m_classification) return;
    if (selected_mode() == ActionMode::CreateUniqueCollection) {
        start_dedupe({}, m_resultView->selected_unique_files());
    } else {
        start_dedupe(m_resultView->selected_duplicate_groups(), {});
    }
}

void ScanTab::start_dedupe(std::vector<DuplicateGroup> groups,
                           std::vector<ScannedEntry> uniqueFiles) {
    if (!m_classification) return;
    if (selected_mode() != ActionMode::InPlaceMerge && m_workspace.destination.empty()) {
        wxCommandEvent unused;
        on_select_folders(unused);
        if (m_workspace.destination.empty()) {
            wxMessageBox("Choose a destination folder first. It is in \"Select folders...\".",
                         "Destination required", wxOK | wxICON_INFORMATION, this);
            return;
        }
    }

    size_t count = 0;
    if (selected_mode() == ActionMode::CreateUniqueCollection) {
        count = uniqueFiles.size();
    } else {
        for (const auto& group : groups) {
            if (group.files.size() > 1) count += group.files.size() - 1;
        }
    }
    if (count == 0) {
        wxMessageBox("Tick at least one entry in the results first.", "Nothing selected",
                     wxOK | wxICON_INFORMATION, this);
        return;
    }

    OperationRequest request;
    request.kind = OperationKind::Plan;
    request.mode = selected_mode();
    request.destination = destination();
    request.previous_scan = m_scan;
    request.previous_classification = m_classification;
    request.journal_path = m_workspace.journal_path();
    request.use_selection = true;
    request.duplicate_groups = std::move(groups);
    request.unique_files = std::move(uniqueFiles);
    start_operation(std::move(request), "Building the de-duplication plan...", false, false);
}

void ScanTab::begin_execute(const std::shared_ptr<ActionPlan>& plan) {
    if (!plan || plan->actions.empty()) {
        wxMessageBox("There is nothing to do with the current selection.", "De-duplicate",
                     wxOK | wxICON_INFORMATION, this);
        return;
    }

    wxString text = "Apply " + format_count(plan->actions.size()) + " action(s)?\n\n";
    text += "Operation: " + fromUtf8(to_string(plan->mode)) + "\n";
    if (!plan->destination.empty()) text += "Destination: " + fromUtf8(plan->destination) + "\n";
    text += "\nEvery source is re-verified immediately before it is touched. Files that changed "
            "since the search are refused instead of being changed.\n\n"
            "Completed actions are journaled in this workspace and can be undone with Undo.";
    if (Settings::getInstance().confirmations_enabled) {
        if (wxMessageBox(text, "De-duplicate", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) !=
            wxYES) {
            set_status("De-duplication cancelled. Nothing was changed.");
            return;
        }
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
    start_operation(std::move(request),
                    "Applying the plan: re-verifying each file, then moving or copying...", false,
                    false);
}

void ScanTab::on_undo(wxCommandEvent&) {
    if (m_busy) return;
    if (!journal_has_undoable()) {
        set_status("There is nothing to undo in this workspace.");
        refresh_controls();
        return;
    }
    const wxString question =
        "Reverse the completed changes in this workspace, newest first?\n\n"
        "Moves are renamed back and copies are removed only after their content still matches the "
        "recorded digest. An occupied original path is never overwritten; such an entry is skipped "
        "and reported.";
    if (wxMessageBox(question, "Undo", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES) {
        return;
    }
    OperationRequest request;
    request.kind = OperationKind::Undo;
    request.journal_path = m_workspace.journal_path();
    start_operation(std::move(request), "Undoing completed changes...", false, false);
}

void ScanTab::on_resume(wxCommandEvent&) {
    if (m_busy) return;
    OperationRequest request;
    request.kind = OperationKind::Recover;
    request.journal_path = m_workspace.journal_path();
    start_operation(std::move(request), "Inspecting interrupted work...", false, false);
}

void ScanTab::mark_results_stale(const wxString& reason) {
    m_results_stale = true;
    m_scan.reset();
    m_classification.reset();
    m_report.reset();
    m_resultView->clear(reason);
    refresh_controls();
}

void ScanTab::on_operation_done(wxThreadEvent& event) {
    auto payload = event.GetPayload<std::shared_ptr<OperationResult>>();
    if (m_thread) {
        m_thread->Wait();
        delete m_thread;
        m_thread = nullptr;
    }
    finish_operation();
    if (!payload) return;
    const OperationResult& result = *payload;

    if (result.kind == OperationKind::Scan) {
        if (result.cancelled) {
            set_status("Search cancelled. Nothing was changed.");
            return;
        }
        if (!result.success || !result.scan || !result.classification || !result.report) {
            set_status("The search failed.", true);
            wxMessageBox("The search could not be completed:\n" + fromUtf8(result.error),
                         "Search failed", wxOK | wxICON_ERROR, this);
            refresh_controls();
            return;
        }
        m_scan = result.scan;
        m_classification = result.classification;
        m_report = result.report;
        m_results_stale = false;
        m_workspace.scan_interrupted = false;
        persist_workspace();
        m_resultView->show_scan(m_scan, m_classification, m_report);

        const ReportSummary& summary = m_report->summary;
        uintmax_t reclaimable = 0;
        for (const auto& group : m_classification->grouping.groups) {
            reclaimable += group.reclaimable_bytes();
        }
        refresh_status();
        refresh_controls();

        const size_t redundant = summary.duplicate_files > summary.duplicate_groups
                                     ? summary.duplicate_files - summary.duplicate_groups
                                     : 0;
        wxString message;
        if (summary.duplicate_groups > 0) {
            message = "Search complete.\n\nFound " + format_count(redundant) +
                      " duplicate file(s) in " + format_count(summary.duplicate_groups) +
                      " duplicate set(s) out of " + format_count(summary.files_scanned) +
                      " file(s) found.\n" + format_count(summary.unique_files) +
                      " file(s) are unique. " + format_bytes(reclaimable) +
                      " can be reclaimed by moving the duplicates.";
        } else if (m_report->scan_complete) {
            message = "No duplicate files were found in the selected folders. " +
                      format_count(summary.files_scanned) + " file(s) were searched; " +
                      format_count(summary.unique_files) + " are unique.";
        } else {
            message = "No duplicate files were found, but the search could not read every entry, "
                      "so this is not proof that the folders contain no duplicates. Check the "
                      "unreadable entries.";
        }
        if (!m_report->scan_complete && summary.duplicate_groups > 0) {
            message += "\n\nThe search was NOT complete - see the unreadable entries before "
                       "de-duplicating.";
        }
        if (!m_scanSilent) {
            wxMessageBox(message, "Search complete",
                         wxOK | (m_report->scan_complete ? wxICON_INFORMATION : wxICON_WARNING),
                         this);
        }
        return;
    }

    if (result.kind == OperationKind::Plan) {
        if (result.cancelled) {
            set_status("Planning cancelled.");
            refresh_controls();
            return;
        }
        if (!result.success || !result.plan) {
            set_status("Could not build the plan.", true);
            wxMessageBox("The plan could not be built:\n" + fromUtf8(result.error), "Planning failed",
                         wxOK | wxICON_ERROR, this);
            refresh_controls();
            return;
        }
        begin_execute(result.plan);
        return;
    }

    if (result.kind == OperationKind::Execute) {
        if (result.cancelled) {
            set_status("Execution cancelled before any change was made.");
            refresh_controls();
            return;
        }
        if (!result.execution) {
            set_status("Nothing was changed.", true);
            wxMessageBox("The plan was not applied:\n" + fromUtf8(result.error),
                         "Nothing was changed", wxOK | wxICON_ERROR, this);
            refresh_controls();
            return;
        }
        const ExecutionReport& execution = *result.execution;
        wxString text = "Result: " + human_result(execution.success, execution.partial) +
                        "\n\nSucceeded: " + format_count(execution.succeeded_count()) +
                        "\nFailed: " + format_count(execution.failed_count()) +
                        "\nSkipped: " + format_count(execution.skipped_count()) + "\n";
        if (execution.bytes_transferred > 0) {
            text += "Bytes copied: " + format_bytes(execution.bytes_transferred) + "\n";
        }
        for (const auto& path : execution.sources_retained) {
            text += "\nSource kept (destination is on another filesystem): " + fromUtf8(path);
        }
        for (const auto& error : execution.errors) text += "\nError: " + fromUtf8(error);
        for (const auto& warning : execution.warnings) text += "\nWarning: " + fromUtf8(warning);
        text += "\n\nUse Undo to reverse the completed moves.";
        set_status("De-duplication " +
                       wxString(execution.success ? "completed" : "partially completed") +
                       wxString::Format(": %zu succeeded, %zu failed, %zu skipped.",
                                        execution.succeeded_count(), execution.failed_count(),
                                        execution.skipped_count()),
                   !execution.success);
        wxMessageBox(text, "De-duplication result",
                     wxOK | (execution.success ? wxICON_INFORMATION : wxICON_WARNING), this);

        if (execution.succeeded_count() > 0) {
            // Refresh the list from disk so the rows reflect what is actually
            // there now, instead of the pre-operation scan.
            wxCommandEvent unused;
            m_rescanAfterExecute = true;
            on_scan(unused);
        } else {
            mark_results_stale("The operation did not change the files; the results are unchanged.");
        }
        refresh_controls();
        return;
    }

    if (result.kind == OperationKind::Undo) {
        if (!result.undo) {
            set_status("Undo failed: " + fromUtf8(result.error), true);
            wxMessageBox("Undo could not run:\n" + fromUtf8(result.error), "Undo failed",
                         wxOK | wxICON_ERROR, this);
            refresh_controls();
            return;
        }
        const UndoReport& undo = *result.undo;
        wxString text = "Restored: " + format_count(undo.undone) + "\nFailed: " +
                        format_count(undo.failed) + "\nSkipped: " + format_count(undo.skipped);
        for (const auto& outcome : undo.outcomes) {
            if (!outcome.message.empty()) text += "\n" + fromUtf8(outcome.message);
        }
        set_status("Undo finished: " + format_count(undo.undone) + " restored.");
        wxMessageBox(text, "Undo result",
                     wxOK | (undo.complete() ? wxICON_INFORMATION : wxICON_WARNING), this);
        if (m_scan) {
            wxCommandEvent unused;
            m_rescanAfterExecute = true;
            on_scan(unused);
        }
        refresh_controls();
        return;
    }

    // Recover
    if (!result.recovery) {
        set_status("Could not inspect the journal.", true);
        wxMessageBox("The journal could not be inspected:\n" + fromUtf8(result.error),
                     "Inspection failed", wxOK | wxICON_ERROR, this);
        refresh_controls();
        return;
    }
    const RecoveryReport& recovery = *result.recovery;
    if (recovery.findings.empty()) {
        m_workspace.scan_interrupted = false;
        persist_workspace();
        set_status("No interrupted work was found.");
        refresh_controls();
        if (!m_workspace.roots.empty()) {
            wxCommandEvent unused;
            on_scan(unused);
        }
        return;
    }
    if (recovery.clean()) {
        m_workspace.scan_interrupted = false;
        persist_workspace();
        wxMessageBox("Interrupted work can be retried safely. A new search will start now.",
                     "Resume", wxOK | wxICON_INFORMATION, this);
        refresh_controls();
        if (!m_workspace.roots.empty()) {
            wxCommandEvent unused;
            on_scan(unused);
        }
        return;
    }
    wxString text = "These operations were interrupted and need a decision:\n";
    for (const auto& finding : recovery.findings) {
        text += "\n" + fromUtf8(finding.record.action_id) + " (" +
                fromUtf8(finding.record.kind) + ")\n  " + wxFromPath(finding.record.source) +
                "\n  -> " + wxFromPath(finding.record.destination) + "\n  " +
                fromUtf8(finding.explanation);
    }
    set_status(format_count(recovery.needs_attention) + " interrupted operation(s) need review.",
               true);
    wxMessageBox(text, "Interrupted work", wxOK | wxICON_WARNING, this);
    refresh_controls();
}

} // namespace gui
} // namespace dupli
