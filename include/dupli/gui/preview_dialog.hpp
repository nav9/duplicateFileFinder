#pragma once

#include <wx/wx.h>
#include <wx/checkbox.h>
#include <wx/radiobut.h>
#include <wx/scrolwin.h>
#include <wx/slider.h>
#include <wx/statbmp.h>
#include <wx/textctrl.h>
#include <wx/timer.h>
#include <wx/wrapsizer.h>

#include <cstdint>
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
    wxString details; // full text details shown at the bottom of the window
    uintmax_t size = 0;
};

/// In-window video player backed by OpenCV VideoCapture. Frames are decoded
/// with OpenCV and copied into a wxBitmap inside the panel; no player window is
/// opened. OpenCV cannot output audio, so video sound is left to an external
/// application.
class OpenCvVideoPlayer {
public:
    OpenCvVideoPlayer();
    ~OpenCvVideoPlayer();
    OpenCvVideoPlayer(const OpenCvVideoPlayer&) = delete;
    OpenCvVideoPlayer& operator=(const OpenCvVideoPlayer&) = delete;

    bool available() const;
    bool load(const std::filesystem::path& path);
    void close();

    void set_paused(bool paused);
    bool paused() const;
    void toggle_pause();
    void seek_absolute(double seconds);

    double duration() const;
    double time_pos() const;

    /// Returns the current video frame when a new one is ready. Returns true
    /// when `rgb` and the dimensions now hold a fresh frame (three bytes per
    /// pixel).
    bool render_frame(std::vector<uint8_t>& rgb, int& width, int& height);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// Thin dynamic wrapper around libmpv for audio-only playback. The library is
/// loaded at runtime so the program still starts when libmpv is not installed;
/// in that case available() is false and the preview panel shows an explanatory
/// fallback. Video preview uses OpenCV and does not depend on libmpv.
class MpvAudioPlayer {
public:
    MpvAudioPlayer();
    ~MpvAudioPlayer();
    MpvAudioPlayer(const MpvAudioPlayer&) = delete;
    MpvAudioPlayer& operator=(const MpvAudioPlayer&) = delete;

    bool available() const;
    bool load(const std::filesystem::path& path);
    void close();

    void set_paused(bool paused);
    bool paused() const;
    void toggle_pause();
    void set_volume(int volume); // 0..100
    int volume() const;
    void seek_absolute(double seconds);

    double duration() const;
    double time_pos() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

/// Shows images, text, video frames and an audio card inside the panel. Images
/// and video frames are decoded by OpenCV into bitmaps, so media stays inside
/// the details window instead of opening a separate player; audio uses the
/// optional embedded libmpv player with its own card and transport controls.
class FilePreviewPanel : public wxPanel {
public:
    explicit FilePreviewPanel(wxWindow* parent);
    ~FilePreviewPanel() override;

    void show_file(const std::filesystem::path& path);
    void stop();

private:
    void create_controls();
    void reset_visibility();
    void show_image(const std::filesystem::path& path);
    void show_text(const std::filesystem::path& path);
    void show_media(const std::filesystem::path& path);
    void show_message(const wxString& message);
    void update_external_controls();
    void open_external();
    void choose_application();
    void open_with_application();
    bool media_ready() const;
    bool media_paused() const;
    double media_duration() const;
    double media_position() const;
    void toggle_media_pause();
    void seek_media(double seconds);
    void update_media_controls();
    void update_media_time();
    void on_media_timer(wxTimerEvent& event);
    void set_original_size(bool original);
    void refresh_image();
    void refresh_video_display();

    wxPanel* m_topRow = nullptr;
    wxButton* m_originalSize = nullptr;
    wxScrolledWindow* m_imageHost = nullptr;
    wxStaticBitmap* m_image = nullptr;
    wxScrolledWindow* m_videoHost = nullptr;
    wxStaticBitmap* m_videoFrame = nullptr;
    wxPanel* m_audioHost = nullptr;
    wxStaticText* m_audioName = nullptr;
    wxStaticText* m_audioMeta = nullptr;
    wxTextCtrl* m_text = nullptr;
    wxStaticText* m_message = nullptr;

    wxPanel* m_mediaBar = nullptr;
    wxButton* m_playPause = nullptr;
    wxSlider* m_seek = nullptr;
    wxSlider* m_volume = nullptr;
    wxStaticText* m_time = nullptr;

    wxButton* m_external = nullptr;
    wxButton* m_chooseApp = nullptr;
    wxButton* m_openWithApp = nullptr;

    wxTimer m_mediaTimer;
    std::unique_ptr<OpenCvVideoPlayer> m_videoPlayer;
    std::unique_ptr<MpvAudioPlayer> m_audioPlayer;
    std::filesystem::path m_path;
    wxImage m_fullImage;
    std::vector<uint8_t> m_videoRgb;
    int m_videoWidth = 0;
    int m_videoHeight = 0;
    int m_lastFitWidth = 0;
    int m_lastFitHeight = 0;
    bool m_hasImage = false;
    bool m_hasVideoFrame = false;
    bool m_isMedia = false;
    bool m_mediaIsVideo = false;
    bool m_originalSizeMode = false;
    bool m_updatingControls = false;
};

/// Full-screen comparison window for a duplicate set (or a single file).
///
/// The selected copy is on the left and a duplicate copy is on the right, each
/// with a large in-window media preview. The splitter is draggable. File
/// metadata sits along the bottom. The user can keep either copy and tick which
/// copies to de-duplicate; the green De-duplicate button is at the top right.
class DetailsDialog : public wxDialog {
public:
    using DedupeHandler = std::function<void(std::vector<std::filesystem::path>)>;
    using IgnoreHandler = std::function<void()>;

    DetailsDialog(wxWindow* parent, const wxString& title, std::vector<PreviewEntry> entries,
                  size_t initialCopy, bool duplicates, DedupeHandler onDedupe,
                  IgnoreHandler onIgnore = {});

private:
    void build_duplicates(wxWindow* parent, wxSizer* outer);
    void build_single(wxWindow* parent, wxSizer* outer);
    void build_left(wxWindow* parent, wxSizer* sizer);
    void build_right(wxWindow* parent, wxSizer* sizer);
    void build_thumbnails();
    void refresh_all();
    void refresh_right();
    void set_keeper(size_t index);
    void select_copy(size_t entryIndex);
    void step_copy(int delta);
    void show_slideshow();
    void show_thumbnails();
    void on_dedupe();
    void on_ignore();
    std::vector<size_t> copy_indices() const;
    wxString describe(size_t index) const;

    std::vector<PreviewEntry> m_entries;
    size_t m_keepIndex = 0;
    size_t m_viewIndex = 0;
    std::vector<bool> m_dedupeMarked;
    bool m_duplicates = false;
    DedupeHandler m_onDedupe;
    IgnoreHandler m_onIgnore;

    // Header controls for the left (kept) and right (copy) previews.
    wxStaticText* m_leftName = nullptr;
    wxStaticText* m_leftMeta = nullptr;
    wxRadioButton* m_leftKeep = nullptr;
    wxStaticText* m_copyName = nullptr;
    wxStaticText* m_copyMeta = nullptr;
    wxButton* m_copyKeep = nullptr;
    wxCheckBox* m_copyDedupe = nullptr;
    wxButton* m_previousCopy = nullptr;
    wxButton* m_nextCopy = nullptr;

    FilePreviewPanel* m_leftPreview = nullptr;
    FilePreviewPanel* m_copyPreview = nullptr;
    wxTextCtrl* m_leftDetails = nullptr;
    wxTextCtrl* m_copyDetails = nullptr;
    wxStaticText* m_copyCounter = nullptr;
    wxBoxSizer* m_rightSizer = nullptr;
    wxPanel* m_slideshowPanel = nullptr;
    wxScrolledWindow* m_thumbnailPanel = nullptr;
    wxPanel* m_thumbnailHost = nullptr;
    wxWrapSizer* m_thumbnailSizer = nullptr;
    std::vector<wxPanel*> m_thumbnailCards;
    std::vector<size_t> m_thumbnailEntries;
};

} // namespace gui
} // namespace dupli
