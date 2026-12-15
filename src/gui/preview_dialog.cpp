#include "dupli/gui/preview_dialog.hpp"

#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/filename.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/msgdlg.h>
#include <wx/filefn.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/statline.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace dupli {
namespace gui {

namespace {

constexpr wxUint32 kMaxTextPreviewBytes = 512 * 1024;
constexpr int kImageMaxWidth = 480;
constexpr int kImageMaxHeight = 320;
constexpr int kThumbWidth = 190;
constexpr int kThumbHeight = 130;

wxString extension_of(const std::filesystem::path& path) {
    wxString extension = wxFromPath(path.extension());
    return extension.Lower();
}

bool is_image_extension(const wxString& extension) {
    static const wxString kList[] = {".png",  ".jpg", ".jpeg", ".gif", ".bmp", ".tif",
                                     ".tiff", ".ico", ".xpm",  ".tga", ".pcx", ".cur",
                                     ".ani",  ".webp"};
    for (const auto& candidate : kList) {
        if (extension == candidate) return true;
    }
    return false;
}

bool is_text_extension(const wxString& extension) {
    static const wxString kList[] = {".txt", ".md",  ".markdown", ".csv", ".tsv", ".log",
                                     ".json", ".xml", ".html",    ".htm", ".css", ".js",
                                     ".ts",  ".c",   ".cpp",      ".h",   ".hpp", ".py",
                                     ".sh",  ".ini", ".cfg",      ".conf", ".yml", ".yaml",
                                     ".sql", ".tex", ".rtf",      ".nfo", ".srt", ".vtt"};
    for (const auto& candidate : kList) {
        if (extension == candidate) return true;
    }
    return false;
}

bool is_audio_extension(const wxString& extension) {
    static const wxString kList[] = {".mp3", ".flac", ".wav", ".ogg", ".opus",
                                     ".m4a", ".aac",  ".wma", ".mid", ".midi"};
    for (const auto& candidate : kList) {
        if (extension == candidate) return true;
    }
    return false;
}

bool is_video_extension(const wxString& extension) {
    static const wxString kList[] = {".mp4", ".mkv",  ".avi", ".mov", ".webm", ".flv",
                                     ".wmv", ".m4v",  ".mpg", ".mpeg", ".ogv", ".3gp",
                                     ".ts",  ".mts",  ".vob"};
    for (const auto& candidate : kList) {
        if (extension == candidate) return true;
    }
    return false;
}

wxString find_vlc() {
    wxPathList paths;
    paths.AddEnvList("PATH");
    wxString found = paths.FindAbsoluteValidPath("vlc");
#ifdef __WINDOWS__
    if (found.empty()) found = paths.FindAbsoluteValidPath("vlc.exe");
#endif
    return found;
}

/// Read at most `limit` bytes without loading a huge file into memory.
std::string read_prefix(const std::filesystem::path& path, size_t limit) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::string();
    std::string data;
    data.resize(limit);
    file.read(data.data(), static_cast<std::streamsize>(limit));
    data.resize(static_cast<size_t>(file.gcount()));
    return data;
}

wxImage load_image(const std::filesystem::path& path, int maxWidth, int maxHeight) {
    wxImage image;
    // Thumbnails are built for every duplicate, including text and other
    // non-image files. A failed decode is expected and must not pop a modal
    // error dialog (which would block the details window).
    wxLogNull silence_decoding_errors;
    if (!image.LoadFile(wxFromPath(path))) return wxImage();
    if (!image.IsOk()) return wxImage();
    const int width = image.GetWidth();
    const int height = image.GetHeight();
    if (width <= 0 || height <= 0) return image;
    const double scale = std::min({1.0, static_cast<double>(maxWidth) / width,
                                   static_cast<double>(maxHeight) / height});
    if (scale < 1.0) {
        image = image.Scale(std::max(1, static_cast<int>(width * scale)),
                            std::max(1, static_cast<int>(height * scale)),
                            wxIMAGE_QUALITY_HIGH);
    }
    return image;
}

} // namespace

// ---------------------------------------------------------------------------
// FilePreviewPanel
// ---------------------------------------------------------------------------

FilePreviewPanel::FilePreviewPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY) {
    theme::apply_page(this);
    auto* outer = new wxBoxSizer(wxVERTICAL);

    m_image = new wxStaticBitmap(this, wxID_ANY, wxBitmap());
    m_image->Hide();
    outer->Add(m_image, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 6);

    m_text = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, 190),
                            wxTE_MULTILINE | wxTE_READONLY);
    theme::apply_field(m_text);
    m_text->Hide();
    outer->Add(m_text, 1, wxEXPAND | wxALL, 6);

    m_message = theme::hint(this, "Select a file to see its preview.");
    m_message->Wrap(430);
    outer->Add(m_message, 0, wxEXPAND | wxALL, 6);

    m_mediaBar = new wxPanel(this, wxID_ANY);
    theme::apply_page(m_mediaBar);
    auto* mediaSizer = new wxBoxSizer(wxHORIZONTAL);
    m_playPause = theme::secondary_button(m_mediaBar, wxID_ANY, "Play");
    m_seek = new wxSlider(m_mediaBar, wxID_ANY, 0, 0, 100);
    m_seek->SetToolTip("Seek position");
    m_volume = new wxSlider(m_mediaBar, wxID_ANY, 80, 0, 256, wxDefaultPosition, wxSize(90, -1));
    m_volume->SetToolTip("Volume");
    mediaSizer->Add(m_playPause, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    mediaSizer->Add(m_seek, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    mediaSizer->Add(new wxStaticText(m_mediaBar, wxID_ANY, "Vol"), 0,
                    wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    mediaSizer->Add(m_volume, 0, wxALIGN_CENTER_VERTICAL);
    m_mediaBar->SetSizer(mediaSizer);
    m_mediaBar->Hide();
    outer->Add(m_mediaBar, 0, wxEXPAND | wxALL, 6);

    auto* externalRow = new wxBoxSizer(wxHORIZONTAL);
    m_external = theme::secondary_button(this, wxID_ANY, "Open with default application");
    externalRow->AddStretchSpacer(1);
    externalRow->Add(m_external, 0);
    outer->Add(externalRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

    SetSizer(outer);

    m_vlcPath = find_vlc();
    m_seek->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        send_player_command(wxString::Format("seek %d%%", m_seek->GetValue()));
    });
    m_volume->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        send_player_command(wxString::Format("volume %d", m_volume->GetValue()));
    });
    m_playPause->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!m_process) {
            start_player();
        } else {
            send_player_command("pause");
        }
    });
    m_external->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_external(); });
    Bind(wxEVT_END_PROCESS, [this](wxProcessEvent& event) {
        if (m_process && event.GetPid() == m_process->GetPid()) m_process = nullptr;
        update_media_controls(false);
    });
}

FilePreviewPanel::~FilePreviewPanel() { stop(); }

void FilePreviewPanel::stop() {
    if (m_process) {
        send_player_command("quit");
        m_process->Detach();
        m_process = nullptr;
    }
}

void FilePreviewPanel::show_message(const wxString& message) {
    if (m_image) m_image->Hide();
    if (m_text) m_text->Hide();
    if (m_mediaBar) m_mediaBar->Hide();
    if (m_message) {
        m_message->SetLabel(message);
        m_message->Wrap(430);
        m_message->Show();
    }
    Layout();
}

void FilePreviewPanel::show_file(const std::filesystem::path& path) {
    stop();
    m_path = path;
    m_isMedia = false;
    const wxString extension = extension_of(path);

    if (!std::filesystem::exists(path)) {
        show_message("This file no longer exists on disk.");
        return;
    }

    if (is_image_extension(extension)) {
        show_image(path);
    } else if (is_video_extension(extension) || is_audio_extension(extension)) {
        show_media(path);
    } else if (is_text_extension(extension) || extension == ".pdf") {
        show_text(path);
    } else {
        show_message("No inline preview for this file type. Use \"Open with default application\".");
    }
    Layout();
}

void FilePreviewPanel::show_image(const std::filesystem::path& path) {
    const wxImage image = load_image(path, kImageMaxWidth, kImageMaxHeight);
    if (!image.IsOk()) {
        show_message("This image could not be decoded. Use \"Open with default application\".");
        return;
    }
    if (m_text) m_text->Hide();
    if (m_mediaBar) m_mediaBar->Hide();
    if (m_message) m_message->Hide();
    m_image->SetBitmap(wxBitmap(image));
    m_image->Show();
}

void FilePreviewPanel::show_text(const std::filesystem::path& path) {
    if (extension_of(path) == ".pdf") {
        show_message("PDFs open in your document viewer. Text extraction inside the program is not "
                     "enabled in this build.");
        return;
    }
    const std::string data = read_prefix(path, kMaxTextPreviewBytes);
    if (data.empty()) {
        show_message("This file is empty or could not be read.");
        return;
    }
    if (data.find('\0') != std::string::npos) {
        show_message("This file looks binary and is not shown as text.");
        return;
    }
    wxString text = wxString::FromUTF8(data.data(), data.size());
    if (text.empty()) text = wxString(data.data(), wxConvISO8859_1, data.size());
    if (m_image) m_image->Hide();
    if (m_mediaBar) m_mediaBar->Hide();
    if (m_message) m_message->Hide();
    m_text->SetValue(text);
    m_text->Show();
}

void FilePreviewPanel::show_media(const std::filesystem::path& path) {
    m_isMedia = true;
    if (m_image) m_image->Hide();
    if (m_text) m_text->Hide();
    if (m_message) m_message->Hide();
    if (m_mediaBar) m_mediaBar->Show();

    if (m_vlcPath.empty()) {
        show_message("Audio and video need VLC for in-app controls. Install VLC, or use \"Open "
                     "with default application\".");
        return;
    }
    m_message->SetLabel("Audio and video play in VLC. Play/Pause, seek and volume below control "
                        "the player.");
    m_message->Show();
    m_playPause->SetLabel("Play");
    update_media_controls(false);
    (void)path;
}

void FilePreviewPanel::update_media_controls(bool running) {
    if (!m_mediaBar) return;
    m_playPause->SetLabel(running ? "Pause" : "Play");
    m_seek->Enable(running);
    m_volume->Enable(running);
}

void FilePreviewPanel::start_player() {
    if (m_vlcPath.empty() || m_path.empty()) {
        open_external();
        return;
    }
    wxArrayString arguments;
    arguments.Add(m_vlcPath);
    arguments.Add("--extraintf=rc");
    arguments.Add("--rc-fake-tty");
    arguments.Add("--no-video-title-show");
    arguments.Add(wxFromPath(m_path));

    // wxWidgets 3.0 has no wxArrayString overload; build the char* vector that
    // wxExecute expects. The buffers must outlive the call.
    std::vector<wxCharBuffer> buffers;
    buffers.reserve(arguments.size());
    for (const auto& argument : arguments) buffers.push_back(argument.utf8_str());
    std::vector<char*> argv;
    argv.reserve(buffers.size() + 1);
    for (auto& buffer : buffers) argv.push_back(const_cast<char*>(buffer.data()));
    argv.push_back(nullptr);

    m_process = new wxProcess(this);
    m_process->Redirect();
    const long pid = wxExecute(argv.data(), wxEXEC_ASYNC, m_process);
    if (pid == 0) {
        delete m_process;
        m_process = nullptr;
        show_message("VLC could not be started. Use \"Open with default application\".");
        return;
    }
    update_media_controls(true);
    send_player_command(wxString::Format("volume %d", m_volume->GetValue()));
}

void FilePreviewPanel::send_player_command(const wxString& command) {
    if (!m_process) return;
    wxOutputStream* stream = m_process->GetOutputStream();
    if (!stream) return;
    const wxScopedCharBuffer buffer = (command + "\n").ToUTF8();
    if (buffer) stream->Write(buffer.data(), buffer.length());
}

void FilePreviewPanel::open_external() {
    if (m_path.empty()) return;
    if (!wxLaunchDefaultApplication(wxFromPath(m_path))) {
        wxMessageBox("Could not open " + wxFromPath(m_path), "Open file", wxOK | wxICON_INFORMATION,
                     this);
    }
}

// ---------------------------------------------------------------------------
// DetailsDialog
// ---------------------------------------------------------------------------

DetailsDialog::DetailsDialog(wxWindow* parent, const wxString& title,
                             std::vector<PreviewEntry> entries, size_t initialCopy,
                             bool duplicates, DedupeHandler onDedupe)
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition,
               duplicates ? wxSize(1120, 700) : wxSize(680, 640),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      m_entries(std::move(entries)),
      m_duplicates(duplicates && m_entries.size() > 1),
      m_onDedupe(std::move(onDedupe)) {
    theme::apply_page(this);
    m_copyIndex = initialCopy;
    if (m_entries.size() > 1) m_copyIndex %= (m_entries.size() - 1);

    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(theme::page_title(this, title), 0, wxLEFT | wxRIGHT | wxTOP, 12);

    if (m_duplicates) {
        auto* splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                              wxSP_LIVE_UPDATE | wxSP_THIN_SASH);
        splitter->SetMinimumPaneSize(260);

        auto* left = new wxPanel(splitter, wxID_ANY);
        theme::apply_page(left);
        auto* leftSizer = new wxBoxSizer(wxVERTICAL);
        build_left(left, leftSizer);
        left->SetSizer(leftSizer);

        auto* right = new wxPanel(splitter, wxID_ANY);
        theme::apply_page(right);
        auto* rightSizer = new wxBoxSizer(wxVERTICAL);
        m_rightSizer = rightSizer;
        build_right(right, rightSizer);
        right->SetSizer(rightSizer);

        splitter->SplitVertically(left, right, 520);
        outer->Add(splitter, 1, wxEXPAND | wxALL, 12);
    } else {
        auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                            wxVSCROLL | wxHSCROLL);
        theme::apply_page(scroll);
        scroll->SetScrollRate(12, 12);
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        build_left(scroll, sizer);
        scroll->SetSizer(sizer);
        outer->Add(scroll, 1, wxEXPAND | wxALL, 12);
    }

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    if (m_duplicates) {
        auto* dedupe = theme::success_button(this, wxID_ANY, "De-duplicate");
        dedupe->SetToolTip("Apply the operation chosen in Options to this file and its duplicates");
        dedupe->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            std::vector<std::filesystem::path> paths;
            for (size_t index = 1; index < m_entries.size(); ++index) {
                paths.push_back(m_entries[index].path);
            }
            if (paths.empty()) return;
            if (m_onDedupe) m_onDedupe(paths);
            EndModal(wxID_OK);
        });
        buttons->Add(dedupe, 0);
    }
    buttons->AddStretchSpacer(1);
    buttons->Add(new wxButton(this, wxID_CANCEL, "Close"), 0);
    outer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

    SetSizer(outer);
    theme::apply_dark_labels(this);
    SetMinSize(duplicates ? wxSize(860, 560) : wxSize(520, 480));
    CentreOnParent();

    if (m_duplicates) {
        select_copy(m_copyIndex);
        show_slideshow();
    }
}

wxString DetailsDialog::describe(size_t index) const {
    if (index >= m_entries.size()) return wxEmptyString;
    const PreviewEntry& entry = m_entries[index];
    wxString text = entry.details;
    if (!entry.note.empty()) {
        text = "Role: " + entry.note + "\n" + text;
    }
    text += "\n\nFile: " + wxFromPath(entry.path);
    return text;
}

void DetailsDialog::build_left(wxWindow* parent, wxSizer* sizer) {
    auto* heading = new wxStaticText(parent, wxID_ANY,
                                     m_duplicates ? "Selected file" : "File details and preview");
    heading->SetFont(theme::section_font(parent));
    heading->SetForegroundColour(theme::kText);
    sizer->Add(heading, 0, wxLEFT | wxRIGHT | wxTOP, 6);

    m_leftPreview = new FilePreviewPanel(parent);
    sizer->Add(m_leftPreview, 0, wxEXPAND | wxALL, 6);

    m_leftDetails = new wxTextCtrl(parent, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 220), wxTE_MULTILINE | wxTE_READONLY);
    theme::apply_field(m_leftDetails);
    sizer->Add(m_leftDetails, 1, wxEXPAND | wxALL, 6);

    if (!m_entries.empty()) {
        m_leftPreview->show_file(m_entries[0].path);
        m_leftDetails->SetValue(describe(0));
    }
}

void DetailsDialog::build_right(wxWindow* parent, wxSizer* sizer) {
    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* heading = new wxStaticText(parent, wxID_ANY, "Duplicate copies");
    heading->SetFont(theme::section_font(parent));
    heading->SetForegroundColour(theme::kText);
    headerRow->Add(heading, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    headerRow->AddStretchSpacer(1);
    auto* slideshowButton = theme::secondary_button(parent, wxID_ANY, "Slideshow");
    auto* thumbnailButton = theme::secondary_button(parent, wxID_ANY, "Thumbnails");
    headerRow->Add(slideshowButton, 0, wxRIGHT, 6);
    headerRow->Add(thumbnailButton, 0);
    sizer->Add(headerRow, 0, wxEXPAND | wxALL, 6);

    m_slideshowPanel = new wxPanel(parent, wxID_ANY);
    theme::apply_page(m_slideshowPanel);
    auto* slideshowSizer = new wxBoxSizer(wxVERTICAL);
    m_copyPreview = new FilePreviewPanel(m_slideshowPanel);
    slideshowSizer->Add(m_copyPreview, 0, wxEXPAND | wxALL, 6);
    m_copyDetails = new wxTextCtrl(m_slideshowPanel, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 170), wxTE_MULTILINE | wxTE_READONLY);
    theme::apply_field(m_copyDetails);
    slideshowSizer->Add(m_copyDetails, 1, wxEXPAND | wxALL, 6);

    auto* navigation = new wxBoxSizer(wxHORIZONTAL);
    auto* previous = theme::icon_button(m_slideshowPanel, wxID_ANY, wxART_GO_BACK,
                                        "Previous duplicate");
    auto* next = theme::icon_button(m_slideshowPanel, wxID_ANY, wxART_GO_FORWARD,
                                    "Next duplicate");
    m_copyCounter = theme::hint(m_slideshowPanel);
    navigation->Add(previous, 0, wxRIGHT, 6);
    navigation->Add(next, 0, wxRIGHT, 10);
    navigation->Add(m_copyCounter, 1, wxALIGN_CENTER_VERTICAL);
    slideshowSizer->Add(navigation, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    m_slideshowPanel->SetSizer(slideshowSizer);
    sizer->Add(m_slideshowPanel, 1, wxEXPAND | wxALL, 6);

    m_thumbnailPanel = new wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                            wxVSCROLL | wxHSCROLL);
    theme::apply_page(m_thumbnailPanel);
    m_thumbnailPanel->SetScrollRate(12, 12);
    m_thumbnailSizer = new wxBoxSizer(wxVERTICAL);
    m_thumbnailPanel->SetSizer(m_thumbnailSizer);
    m_thumbnailPanel->Hide();
    sizer->Add(m_thumbnailPanel, 1, wxEXPAND | wxALL, 6);

    previous->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_entries.size() <= 1) return;
        const size_t count = m_entries.size() - 1;
        select_copy((m_copyIndex + count - 1) % count);
    });
    next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_entries.size() <= 1) return;
        const size_t count = m_entries.size() - 1;
        select_copy((m_copyIndex + 1) % count);
    });
    slideshowButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { show_slideshow(); });
    thumbnailButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { show_thumbnails(); });

    build_thumbnails(m_thumbnailPanel);
    refresh_slideshow();
}

void DetailsDialog::build_thumbnails(wxWindow* parent) {
    m_thumbnailSizer->Clear(true);
    for (size_t copy = 0; copy < m_entries.size() - 1; ++copy) {
        const size_t index = copy + 1;
        const wxImage image = load_image(m_entries[index].path, kThumbWidth, kThumbHeight);
        wxBitmap bitmap;
        if (image.IsOk()) {
            bitmap = wxBitmap(image);
        } else {
            wxBitmap placeholder(kThumbWidth, kThumbHeight, 24);
            wxMemoryDC dc(placeholder);
            dc.SetBackground(wxBrush(theme::kFieldBg));
            dc.Clear();
            dc.SetTextForeground(theme::kMuted);
            dc.DrawLabel(wxFromPath(m_entries[index].path.extension()).Upper(),
                         wxRect(0, 0, kThumbWidth, kThumbHeight), wxALIGN_CENTER);
            dc.SelectObject(wxNullBitmap);
            bitmap = placeholder;
        }

        auto* card = new wxPanel(parent, wxID_ANY);
        card->SetBackgroundColour(theme::kPanelBg);
        auto* cardSizer = new wxBoxSizer(wxVERTICAL);
        auto* picture = new wxStaticBitmap(card, wxID_ANY, bitmap);
        cardSizer->Add(picture, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 6);
        auto* label = new wxStaticText(card, wxID_ANY,
                                       wxFromPath(m_entries[index].path.filename()));
        label->SetForegroundColour(theme::kDuplicateOrange);
        label->Wrap(kThumbWidth);
        cardSizer->Add(label, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        auto* note = theme::hint(card, wxString::Format("Copy %zu", copy + 1));
        cardSizer->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        card->SetSizer(cardSizer);

        auto pick = [this, copy](wxEvent&) {
            select_copy(copy);
            show_slideshow();
        };
        card->Bind(wxEVT_LEFT_UP, pick);
        picture->Bind(wxEVT_LEFT_UP, pick);
        label->Bind(wxEVT_LEFT_UP, pick);
        note->Bind(wxEVT_LEFT_UP, pick);

        m_thumbnailSizer->Add(card, 0, wxALL, 6);
    }
    m_thumbnailPanel->Layout();
    m_thumbnailPanel->FitInside();
}

void DetailsDialog::select_copy(size_t index) {
    if (m_entries.size() <= 1) return;
    const size_t count = m_entries.size() - 1;
    m_copyIndex = count == 0 ? 0 : index % count;
    refresh_slideshow();
}

void DetailsDialog::refresh_slideshow() {
    if (!m_copyPreview || m_entries.size() <= 1) return;
    const size_t index = m_copyIndex + 1;
    m_copyPreview->show_file(m_entries[index].path);
    m_copyDetails->SetValue(describe(index));
    if (m_copyCounter) {
        m_copyCounter->SetLabel(wxString::Format("Copy %zu of %zu", m_copyIndex + 1,
                                                 m_entries.size() - 1));
    }
    Layout();
}

void DetailsDialog::show_slideshow() {
    if (!m_slideshowPanel || !m_thumbnailPanel) return;
    m_thumbnailPanel->Hide();
    m_slideshowPanel->Show();
    m_rightSizer->Layout();
    refresh_slideshow();
}

void DetailsDialog::show_thumbnails() {
    if (!m_slideshowPanel || !m_thumbnailPanel) return;
    m_slideshowPanel->Hide();
    m_thumbnailPanel->Show();
    m_thumbnailPanel->FitInside();
    m_rightSizer->Layout();
}

} // namespace gui
} // namespace dupli
