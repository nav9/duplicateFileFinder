#pragma once

#include <wx/wx.h>
#include <wx/slider.h>
#include <wx/statbmp.h>
#include <wx/textctrl.h>
#include <wx/timer.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dupli {
namespace gui {

/// One file offered in the details window.
struct PreviewEntry {
    std::filesystem::path path;
    wxString note;    // "Suggested copy to keep", "Duplicate", or "Unique file"
    wxString details; // full text details shown under the preview
};

class MpvPlayer;

/// Shows images, text, video frames and an audio card inside the panel. Video is
/// decoded by libmpv's software renderer into a bitmap, so it stays inside the
/// details window instead of opening a separate player; audio uses the same
/// embedded player with its own card and transport controls.
class FilePreviewPanel : public wxPanel {
public:
    explicit FilePreviewPanel(wxWindow* parent);
    ~FilePreviewPanel() override;

    void show_file(const std::filesystem::path& path);
    void stop();

private:
    void show_image(const std::filesystem::path& path);
    void show_text(const std::filesystem::path& path);
    void show_media(const std::filesystem::path& path);
    void show_message(const wxString& message);
    void open_external();
    void start_embedded();
    void refresh_media();
    void update_media_controls();
    void display_video_frame();

    wxPanel* m_videoHost = nullptr;
    wxStaticBitmap* m_videoFrame = nullptr;
    wxStaticText* m_videoStatus = nullptr;
    wxPanel* m_audioHost = nullptr;
    wxStaticText* m_audioName = nullptr;
    wxStaticText* m_audioMeta = nullptr;

    wxStaticBitmap* m_image = nullptr;
    wxTextCtrl* m_text = nullptr;
    wxStaticText* m_message = nullptr;
    wxPanel* m_mediaBar = nullptr;
    wxButton* m_playPause = nullptr;
    wxSlider* m_seek = nullptr;
    wxSlider* m_volume = nullptr;
    wxStaticText* m_time = nullptr;
    wxButton* m_external = nullptr;
    wxTimer m_mediaTimer;
    std::unique_ptr<MpvPlayer> m_player;
    std::filesystem::path m_path;
    bool m_isMedia = false;
    bool m_mediaIsVideo = false;
    int m_mediaTicks = 0;
};

/// Separate window for "Details of the selected entry".
///
/// A unique file gets one preview and its details. A duplicate group gets a wide
/// window: the selected file on the left, and the other copies on the right in
/// either a slideshow (one copy at a time with arrows) or a scrollable thumbnail
/// grid. The vertical separator is draggable.
class DetailsDialog : public wxDialog {
public:
    using DedupeHandler = std::function<void(std::vector<std::filesystem::path>)>;

    DetailsDialog(wxWindow* parent, const wxString& title, std::vector<PreviewEntry> entries,
                  size_t initialCopy, bool duplicates, DedupeHandler onDedupe);

private:
    void build_left(wxWindow* parent, wxSizer* sizer);
    void build_right(wxWindow* parent, wxSizer* sizer);
    void build_thumbnails(wxWindow* parent);
    void show_slideshow();
    void show_thumbnails();
    void select_copy(size_t index);
    void refresh_slideshow();
    wxString describe(size_t index) const;

    std::vector<PreviewEntry> m_entries; // [0] is the kept/selected file
    size_t m_copyIndex = 0;              // index among m_entries[1..]
    bool m_duplicates = false;
    DedupeHandler m_onDedupe;

    FilePreviewPanel* m_leftPreview = nullptr;
    wxTextCtrl* m_leftDetails = nullptr;
    FilePreviewPanel* m_copyPreview = nullptr;
    wxTextCtrl* m_copyDetails = nullptr;
    wxStaticText* m_copyCounter = nullptr;
    wxBoxSizer* m_rightSizer = nullptr;
    wxPanel* m_slideshowPanel = nullptr;
    wxScrolledWindow* m_thumbnailPanel = nullptr;
    wxPanel* m_thumbnailHost = nullptr;
    wxBoxSizer* m_thumbnailSizer = nullptr;
};

} // namespace gui
} // namespace dupli
