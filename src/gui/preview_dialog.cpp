#include "dupli/gui/preview_dialog.hpp"

#include "dupli/gui/file_dialog_helper.hpp"
#include "dupli/gui/image_io.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/gui/theme.hpp"
#include "dupli/gui/wx_utils.hpp"

#include <wx/dcmemory.h>
#include <wx/display.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/statline.h>
#include <wx/utils.h>

#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#ifdef __WINDOWS__
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace dupli {
namespace gui {

namespace {

constexpr wxUint32 kMaxTextPreviewBytes = 512 * 1024;
constexpr int kThumbWidth = 190;
constexpr int kThumbHeight = 130;
constexpr int kMaxVideoDimension = 1920;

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
    // OpenCV decodes all formats we support, including WebP, from memory.
    if (!decode_image(path, image) || !image.IsOk()) return wxImage();
    return scale_image_to_fit(image, maxWidth, maxHeight);
}

wxString format_media_time(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) return "--:--";
    const long total = static_cast<long>(seconds + 0.5);
    return wxString::Format("%ld:%02ld", total / 60, total % 60);
}

// ---------------------------------------------------------------------------
// Minimal dynamic libmpv C API (audio playback only).
//
// OpenCV decodes video frames and has no audio output API, so audio preview
// uses libmpv when available. The program does not link libmpv at build time:
// some target machines do not have the development package, and missing audio
// support must not stop the rest of the application from starting.
// ---------------------------------------------------------------------------

constexpr int MPV_FORMAT_FLAG = 3;
constexpr int MPV_FORMAT_DOUBLE = 5;

using mpv_create_t = void* (*)();
using mpv_initialize_t = int (*)(void*);
using mpv_set_option_string_t = int (*)(void*, const char*, const char*);
using mpv_set_property_string_t = int (*)(void*, const char*, const char*);
using mpv_set_property_t = int (*)(void*, const char*, int, void*);
using mpv_get_property_t = int (*)(void*, const char*, int, void*);
using mpv_command_t = int (*)(void*, const char**);
using mpv_terminate_destroy_t = void (*)(void*);

struct MpvApi {
    void* library = nullptr;
    mpv_create_t create = nullptr;
    mpv_initialize_t initialize = nullptr;
    mpv_set_option_string_t set_option_string = nullptr;
    mpv_set_property_string_t set_property_string = nullptr;
    mpv_set_property_t set_property = nullptr;
    mpv_get_property_t get_property = nullptr;
    mpv_command_t command = nullptr;
    mpv_terminate_destroy_t terminate_destroy = nullptr;
    bool ok = false;

    MpvApi() {
#ifdef __WINDOWS__
        const char* names[] = {"libmpv-2.dll", "mpv-2.dll", "libmpv.dll", "mpv-1.dll"};
        for (const char* name : names) {
            library = reinterpret_cast<void*>(LoadLibraryA(name));
            if (library) break;
        }
#elif defined(__APPLE__)
        const char* names[] = {"libmpv.2.dylib", "libmpv.dylib",
                               "/opt/homebrew/lib/libmpv.2.dylib",
                               "/usr/local/lib/libmpv.2.dylib"};
        for (const char* name : names) {
            library = dlopen(name, RTLD_LAZY | RTLD_LOCAL);
            if (library) break;
        }
#else
        const char* names[] = {"libmpv.so.2", "libmpv.so.1", "libmpv.so"};
        for (const char* name : names) {
            library = dlopen(name, RTLD_LAZY | RTLD_LOCAL);
            if (library) break;
        }
#endif
        if (!library) return;
        create = reinterpret_cast<mpv_create_t>(resolve("mpv_create"));
        initialize = reinterpret_cast<mpv_initialize_t>(resolve("mpv_initialize"));
        set_option_string =
            reinterpret_cast<mpv_set_option_string_t>(resolve("mpv_set_option_string"));
        set_property_string =
            reinterpret_cast<mpv_set_property_string_t>(resolve("mpv_set_property_string"));
        set_property = reinterpret_cast<mpv_set_property_t>(resolve("mpv_set_property"));
        get_property = reinterpret_cast<mpv_get_property_t>(resolve("mpv_get_property"));
        command = reinterpret_cast<mpv_command_t>(resolve("mpv_command"));
        terminate_destroy =
            reinterpret_cast<mpv_terminate_destroy_t>(resolve("mpv_terminate_destroy"));
        ok = create && initialize && set_option_string && set_property_string && set_property &&
             get_property && command && terminate_destroy;
    }

    ~MpvApi() {
#ifdef __WINDOWS__
        if (library) FreeLibrary(reinterpret_cast<HMODULE>(library));
#else
        if (library) dlclose(library);
#endif
    }

private:
    void* resolve(const char* name) const {
#ifdef __WINDOWS__
        return reinterpret_cast<void*>(
            GetProcAddress(reinterpret_cast<HMODULE>(library), name));
#else
        return dlsym(library, name);
#endif
    }
};

MpvApi& mpv_api() {
    static MpvApi api;
    return api;
}

} // namespace

// ---------------------------------------------------------------------------
// MpvAudioPlayer
// ---------------------------------------------------------------------------

struct MpvAudioPlayer::Impl {
    void* handle = nullptr;

    void destroy() {
        MpvApi& api = mpv_api();
        if (handle && api.terminate_destroy) api.terminate_destroy(handle);
        handle = nullptr;
    }

    ~Impl() { destroy(); }
};

MpvAudioPlayer::MpvAudioPlayer() : m_impl(std::make_unique<Impl>()) {}
MpvAudioPlayer::~MpvAudioPlayer() { close(); }

bool MpvAudioPlayer::available() const { return mpv_api().ok; }

bool MpvAudioPlayer::load(const std::filesystem::path& path) {
    close();
    MpvApi& api = mpv_api();
    if (!api.ok || path.empty()) return false;
    Impl& impl = *m_impl;
    impl.handle = api.create();
    if (!impl.handle) return false;

    auto set_option = [&](const char* name, const char* value) {
        (void)api.set_option_string(impl.handle, name, value);
    };
    set_option("terminal", "no");
    set_option("msg-level", "all=warn");
    set_option("pause", "yes");
    set_option("keep-open", "yes");
    set_option("idle", "yes");
    set_option("force-window", "no");
    set_option("audio-display", "no");
    set_option("vid", "no");
    set_option("volume", "80");

    if (api.initialize(impl.handle) < 0) {
        impl.destroy();
        return false;
    }

    const std::string utf8_path = path_to_utf8(path);
    const char* command[] = {"loadfile", utf8_path.c_str(), "replace", nullptr};
    if (api.command(impl.handle, command) < 0) {
        impl.destroy();
        return false;
    }
    return true;
}

void MpvAudioPlayer::close() { m_impl->destroy(); }

void MpvAudioPlayer::set_paused(bool paused) {
    MpvApi& api = mpv_api();
    Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.set_property_string) return;
    (void)api.set_property_string(impl.handle, "pause", paused ? "yes" : "no");
}

bool MpvAudioPlayer::paused() const {
    MpvApi& api = mpv_api();
    const Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.get_property) return true;
    int flag = 1;
    if (api.get_property(impl.handle, "pause", MPV_FORMAT_FLAG, &flag) < 0) return true;
    return flag != 0;
}

void MpvAudioPlayer::toggle_pause() { set_paused(!paused()); }

void MpvAudioPlayer::set_volume(int volume) {
    MpvApi& api = mpv_api();
    Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.set_property) return;
    double value = static_cast<double>(std::clamp(volume, 0, 100));
    (void)api.set_property(impl.handle, "volume", MPV_FORMAT_DOUBLE, &value);
}

int MpvAudioPlayer::volume() const {
    MpvApi& api = mpv_api();
    const Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.get_property) return 80;
    double value = 80.0;
    if (api.get_property(impl.handle, "volume", MPV_FORMAT_DOUBLE, &value) < 0) return 80;
    return static_cast<int>(std::lround(value));
}

void MpvAudioPlayer::seek_absolute(double seconds) {
    MpvApi& api = mpv_api();
    Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.command) return;
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    char position[64];
    std::snprintf(position, sizeof(position), "%.3f", seconds);
    const char* command[] = {"seek", position, "absolute", "exact", nullptr};
    (void)api.command(impl.handle, command);
}

double MpvAudioPlayer::duration() const {
    MpvApi& api = mpv_api();
    const Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.get_property) return 0.0;
    double value = 0.0;
    if (api.get_property(impl.handle, "duration", MPV_FORMAT_DOUBLE, &value) < 0) return 0.0;
    if (!std::isfinite(value) || value <= 0.0) return 0.0;
    return value;
}

double MpvAudioPlayer::time_pos() const {
    MpvApi& api = mpv_api();
    const Impl& impl = *m_impl;
    if (!api.ok || !impl.handle || !api.get_property) return 0.0;
    double value = 0.0;
    if (api.get_property(impl.handle, "time-pos", MPV_FORMAT_DOUBLE, &value) < 0) return 0.0;
    if (!std::isfinite(value) || value < 0.0) return 0.0;
    return value;
}

// ---------------------------------------------------------------------------
// OpenCvVideoPlayer
// ---------------------------------------------------------------------------

struct OpenCvVideoPlayer::Impl {
    cv::VideoCapture capture;
    cv::Mat frameRgb;
    bool loaded = false;
    bool paused = true;
    bool frameFresh = false;
    double fps = 25.0;
    double duration = 0.0;
    double position = 0.0;
    double playStartPosition = 0.0;
    std::chrono::steady_clock::time_point playStarted;
    long long nextFrameIndex = 1;

    void destroy() {
        if (capture.isOpened()) capture.release();
        frameRgb.release();
        loaded = false;
        paused = true;
        frameFresh = false;
        fps = 25.0;
        duration = 0.0;
        position = 0.0;
        playStartPosition = 0.0;
        nextFrameIndex = 1;
    }

    double current_position(std::chrono::steady_clock::time_point now) const {
        if (paused) return position;
        const double elapsed = std::chrono::duration<double>(now - playStarted).count();
        const double current = playStartPosition + std::max(0.0, elapsed);
        if (duration > 0.0) return std::clamp(current, 0.0, duration);
        return std::max(0.0, current);
    }

    bool read_frame() {
        if (!capture.isOpened()) return false;
        cv::Mat bgr;
        if (!capture.read(bgr) || bgr.empty()) return false;
        cv::Mat rgb;
        if (bgr.channels() == 1) {
            cv::cvtColor(bgr, rgb, cv::COLOR_GRAY2RGB);
        } else if (bgr.channels() == 4) {
            cv::cvtColor(bgr, rgb, cv::COLOR_BGRA2RGB);
        } else {
            cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
        }
        if (rgb.empty()) return false;
        const int longest = std::max(rgb.cols, rgb.rows);
        if (longest > kMaxVideoDimension) {
            const double factor = static_cast<double>(kMaxVideoDimension) / longest;
            cv::Mat resized;
            cv::resize(rgb, resized,
                       cv::Size(std::max(1, static_cast<int>(std::lround(rgb.cols * factor))),
                                std::max(1, static_cast<int>(std::lround(rgb.rows * factor)))),
                       0, 0, cv::INTER_AREA);
            rgb = resized;
        }
        frameRgb = rgb;
        frameFresh = true;
        return true;
    }
};

OpenCvVideoPlayer::OpenCvVideoPlayer() : m_impl(std::make_unique<Impl>()) {}
OpenCvVideoPlayer::~OpenCvVideoPlayer() { close(); }

bool OpenCvVideoPlayer::available() const { return m_impl->loaded; }

void OpenCvVideoPlayer::close() { m_impl->destroy(); }

bool OpenCvVideoPlayer::load(const std::filesystem::path& path) {
    close();
    if (path.empty()) return false;
    Impl& impl = *m_impl;
    const std::string utf8_path = path_to_utf8(path);
    if (!impl.capture.open(utf8_path) || !impl.capture.isOpened()) {
        impl.destroy();
        return false;
    }
    const double fps = impl.capture.get(cv::CAP_PROP_FPS);
    impl.fps = (std::isfinite(fps) && fps > 0.0 && fps <= 1000.0) ? fps : 25.0;
    const double frame_count = impl.capture.get(cv::CAP_PROP_FRAME_COUNT);
    impl.duration = (std::isfinite(frame_count) && frame_count > 0.0)
                        ? frame_count / impl.fps
                        : 0.0;
    if (!impl.read_frame()) {
        impl.destroy();
        return false;
    }
    impl.loaded = true;
    impl.paused = true;
    impl.frameFresh = true;
    impl.position = 0.0;
    impl.playStartPosition = 0.0;
    impl.nextFrameIndex = 1;
    return true;
}

void OpenCvVideoPlayer::set_paused(bool paused) {
    Impl& impl = *m_impl;
    if (!impl.loaded) return;
    if (paused) {
        if (!impl.paused) {
            impl.position = impl.current_position(std::chrono::steady_clock::now());
            impl.paused = true;
        }
        return;
    }
    if (!impl.paused) return;
    if (impl.duration > 0.0 && impl.position >= impl.duration - 0.001) {
        impl.capture.set(cv::CAP_PROP_POS_MSEC, 0.0);
        impl.position = 0.0;
        impl.nextFrameIndex = 1;
        impl.read_frame();
    }
    impl.playStartPosition = impl.position;
    impl.playStarted = std::chrono::steady_clock::now();
    impl.paused = false;
}

bool OpenCvVideoPlayer::paused() const { return !m_impl->loaded || m_impl->paused; }

void OpenCvVideoPlayer::toggle_pause() { set_paused(!paused()); }

double OpenCvVideoPlayer::duration() const { return m_impl->duration; }

double OpenCvVideoPlayer::time_pos() const {
    const Impl& impl = *m_impl;
    if (!impl.loaded) return 0.0;
    const double current = impl.current_position(std::chrono::steady_clock::now());
    if (impl.duration > 0.0) return std::clamp(current, 0.0, impl.duration);
    return std::max(0.0, current);
}

void OpenCvVideoPlayer::seek_absolute(double seconds) {
    Impl& impl = *m_impl;
    if (!impl.loaded) return;
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    if (impl.duration > 0.0) seconds = std::min(seconds, impl.duration);
    impl.capture.set(cv::CAP_PROP_POS_MSEC, seconds * 1000.0);
    if (!impl.read_frame()) {
        impl.paused = true;
        return;
    }
    impl.position = seconds;
    impl.playStartPosition = seconds;
    impl.nextFrameIndex = static_cast<long long>(std::llround(seconds * impl.fps)) + 1;
    if (!impl.paused) impl.playStarted = std::chrono::steady_clock::now();
}

bool OpenCvVideoPlayer::render_frame(std::vector<uint8_t>& rgb, int& width, int& height) {
    Impl& impl = *m_impl;
    if (!impl.loaded || impl.frameRgb.empty()) return false;
    if (!impl.paused) {
        const double target = impl.current_position(std::chrono::steady_clock::now());
        const long long totalFrames =
            impl.duration > 0.0
                ? static_cast<long long>(std::llround(impl.duration * impl.fps))
                : std::numeric_limits<long long>::max();
        // Decode frames whose timestamps are due now. If the UI timer was late,
        // this catches up and drops intermediate frames without changing speed.
        while (impl.nextFrameIndex <= totalFrames &&
               static_cast<double>(impl.nextFrameIndex) / impl.fps <= target + 0.5 / impl.fps) {
            if (!impl.read_frame()) {
                impl.position = impl.duration > 0.0
                                    ? impl.duration
                                    : static_cast<double>(impl.nextFrameIndex) / impl.fps;
                impl.playStartPosition = impl.position;
                impl.paused = true;
                break;
            }
            ++impl.nextFrameIndex;
        }
    }
    if (!impl.frameFresh) return false;
    const cv::Mat& frame = impl.frameRgb;
    if (frame.empty() || frame.channels() != 3 || !frame.isContinuous()) return false;
    rgb.resize(static_cast<size_t>(frame.rows) * static_cast<size_t>(frame.cols) * 3u);
    std::memcpy(rgb.data(), frame.data, rgb.size());
    width = frame.cols;
    height = frame.rows;
    impl.frameFresh = false;
    return true;
}

// ---------------------------------------------------------------------------
// FilePreviewPanel
// ---------------------------------------------------------------------------

FilePreviewPanel::FilePreviewPanel(wxWindow* parent)
    : wxPanel(parent, wxID_ANY), m_mediaTimer(this) {
    create_controls();

    // The timer event goes to the panel (the timer's owner), so the handler
    // must be bound on the panel, not on the timer object itself.
    Bind(wxEVT_TIMER, &FilePreviewPanel::on_media_timer, this);
    m_originalSize->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        set_original_size(!m_originalSizeMode);
    });
    m_playPause->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (media_ready()) {
            toggle_media_pause();
            update_media_controls();
        }
    });
    m_seek->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        if (m_updatingControls || !media_ready()) return;
        const double duration = media_duration();
        if (duration <= 0.0) return;
        seek_media(static_cast<double>(m_seek->GetValue()) / 1000.0 * duration);
    });
    m_volume->Bind(wxEVT_SLIDER, [this](wxCommandEvent&) {
        if (m_updatingControls || m_mediaIsVideo || !m_audioPlayer ||
            !m_audioPlayer->available()) {
            return;
        }
        m_audioPlayer->set_volume(m_volume->GetValue());
    });
    m_external->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_external(); });
    m_chooseApp->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { choose_application(); });
    m_openWithApp->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { open_with_application(); });
}

FilePreviewPanel::~FilePreviewPanel() {
    stop();
    m_videoPlayer.reset();
    m_audioPlayer.reset();
}

void FilePreviewPanel::create_controls() {
    theme::apply_page(this);
    auto* outer = new wxBoxSizer(wxVERTICAL);

    m_topRow = new wxPanel(this, wxID_ANY);
    theme::apply_page(m_topRow);
    auto* topSizer = new wxBoxSizer(wxHORIZONTAL);
    topSizer->AddStretchSpacer(1);
    m_originalSize = new wxButton(m_topRow, wxID_ANY, "1:1", wxDefaultPosition,
                                  wxSize(38, theme::kButtonHeight), wxBU_EXACTFIT);
    m_originalSize->SetBackgroundColour(theme::kPanelBg);
    m_originalSize->SetForegroundColour(theme::kText);
    {
        wxFont originalFont = m_originalSize->GetFont();
        originalFont.MakeBold();
        m_originalSize->SetFont(originalFont);
    }
    m_originalSize->SetToolTip("View original size");
    m_originalSize->SetName("View original size");
    topSizer->Add(m_originalSize, 0, wxALIGN_CENTER_VERTICAL);
    m_topRow->SetSizer(topSizer);
    m_topRow->Hide();
    outer->Add(m_topRow, 0, wxEXPAND | wxTOP | wxRIGHT, 4);

    // Images live in a scrolled host so original-size mode can scroll without
    // changing the dialog size.
    m_imageHost = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxVSCROLL | wxHSCROLL);
    theme::apply_field(m_imageHost);
    m_imageHost->SetScrollRate(12, 12);
    m_image = new wxStaticBitmap(m_imageHost, wxID_ANY, wxBitmap());
    {
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->AddStretchSpacer(1);
        auto* center = new wxBoxSizer(wxHORIZONTAL);
        center->AddStretchSpacer(1);
        center->Add(m_image, 0, wxALIGN_CENTER_VERTICAL);
        center->AddStretchSpacer(1);
        sizer->Add(center, 0, wxALIGN_CENTER_HORIZONTAL);
        sizer->AddStretchSpacer(1);
        m_imageHost->SetSizer(sizer);
    }
    m_imageHost->Hide();
    outer->Add(m_imageHost, 1, wxEXPAND | wxALL, 6);
    m_imageHost->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        if (m_hasImage && !m_originalSizeMode) {
            CallAfter([this] {
                if (m_hasImage && !m_originalSizeMode) refresh_image();
            });
        }
    });

    m_videoHost = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxVSCROLL | wxHSCROLL);
    theme::apply_field(m_videoHost);
    m_videoHost->SetScrollRate(12, 12);
    m_videoFrame = new wxStaticBitmap(m_videoHost, wxID_ANY, wxBitmap());
    {
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->AddStretchSpacer(1);
        auto* center = new wxBoxSizer(wxHORIZONTAL);
        center->AddStretchSpacer(1);
        center->Add(m_videoFrame, 0, wxALIGN_CENTER_VERTICAL);
        center->AddStretchSpacer(1);
        sizer->Add(center, 0, wxALIGN_CENTER_HORIZONTAL);
        sizer->AddStretchSpacer(1);
        m_videoHost->SetSizer(sizer);
    }
    m_videoHost->Hide();
    outer->Add(m_videoHost, 1, wxEXPAND | wxALL, 6);
    m_videoHost->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        if (m_hasVideoFrame && !m_originalSizeMode) {
            CallAfter([this] {
                if (m_hasVideoFrame && !m_originalSizeMode) refresh_video_display();
            });
        }
    });

    m_audioHost = new wxPanel(this, wxID_ANY);
    theme::apply_page(m_audioHost);
    {
        auto* audioSizer = new wxBoxSizer(wxVERTICAL);
        audioSizer->AddStretchSpacer(1);
        auto* badge = new wxStaticText(m_audioHost, wxID_ANY, "AUDIO");
        wxFont badgeFont = theme::title_font(m_audioHost);
        badge->SetFont(badgeFont);
        badge->SetForegroundColour(theme::kAccentSoft);
        audioSizer->Add(badge, 0, wxALIGN_CENTER_HORIZONTAL | wxBOTTOM, 10);
        m_audioName = new wxStaticText(m_audioHost, wxID_ANY, wxEmptyString);
        m_audioName->SetFont(theme::section_font(m_audioHost));
        m_audioName->SetForegroundColour(theme::kText);
        audioSizer->Add(m_audioName, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxBOTTOM, 8);
        m_audioMeta = theme::hint(m_audioHost, "Audio file");
        audioSizer->Add(m_audioMeta, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxBOTTOM, 8);
        audioSizer->AddStretchSpacer(1);
        m_audioHost->SetSizer(audioSizer);
    }
    m_audioHost->Hide();
    outer->Add(m_audioHost, 1, wxEXPAND | wxALL, 6);

    m_text = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, 190),
                            wxTE_MULTILINE | wxTE_READONLY);
    theme::apply_field(m_text);
    m_text->Hide();
    outer->Add(m_text, 1, wxEXPAND | wxALL, 6);

    m_message = theme::hint(this, "Select a file to see its preview.");
    m_message->Wrap(430);
    m_message->Hide();
    outer->Add(m_message, 0, wxEXPAND | wxALL, 12);

    m_mediaBar = new wxPanel(this, wxID_ANY);
    theme::apply_page(m_mediaBar);
    {
        auto* mediaSizer = new wxBoxSizer(wxHORIZONTAL);
        m_playPause = theme::secondary_button(m_mediaBar, wxID_ANY, "Play");
        m_playPause->SetToolTip("Play or pause this file inside the window");
        m_seek = new wxSlider(m_mediaBar, wxID_ANY, 0, 0, 1000);
        m_seek->SetToolTip("Seek position");
        m_time = theme::hint(m_mediaBar, "--:-- / --:--");
        m_time->SetMinSize(wxSize(100, -1));
        m_volume = new wxSlider(m_mediaBar, wxID_ANY, 80, 0, 100, wxDefaultPosition,
                                wxSize(90, -1));
        m_volume->SetToolTip("Volume");
        mediaSizer->Add(m_playPause, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        mediaSizer->Add(m_seek, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
        mediaSizer->Add(m_time, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
        mediaSizer->Add(new wxStaticText(m_mediaBar, wxID_ANY, "Vol"), 0,
                        wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        mediaSizer->Add(m_volume, 0, wxALIGN_CENTER_VERTICAL);
        m_mediaBar->SetSizer(mediaSizer);
    }
    m_mediaBar->Hide();
    outer->Add(m_mediaBar, 0, wxEXPAND | wxALL, 6);

    auto* externalRow = new wxBoxSizer(wxHORIZONTAL);
    m_external = theme::secondary_button(this, wxID_ANY, "Open with default application");
    m_external->SetToolTip("Open this file outside the window with the system default application");
    m_chooseApp = theme::secondary_button(this, wxID_ANY, "Choose application...");
    m_chooseApp->SetToolTip(
        "Choose an executable once; the same application is used for every file previewed here");
    m_openWithApp = theme::secondary_button(this, wxID_ANY, "Open with chosen application");
    m_openWithApp->SetToolTip("Open this file with the chosen application");
    m_openWithApp->Hide();
    externalRow->Add(m_external, 0, wxRIGHT, 6);
    externalRow->Add(m_chooseApp, 0, wxRIGHT, 6);
    externalRow->Add(m_openWithApp, 0, wxRIGHT, 6);
    externalRow->AddStretchSpacer(1);
    outer->Add(externalRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);

    SetSizer(outer);
}

void FilePreviewPanel::stop() {
    m_mediaTimer.Stop();
    if (m_videoPlayer) m_videoPlayer->close();
    if (m_audioPlayer) m_audioPlayer->close();
    m_isMedia = false;
    m_mediaIsVideo = false;
    m_hasVideoFrame = false;
    m_videoRgb.clear();
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_lastFitWidth = 0;
    m_lastFitHeight = 0;
}

void FilePreviewPanel::reset_visibility() {
    if (m_topRow) m_topRow->Hide();
    if (m_imageHost) m_imageHost->Hide();
    if (m_videoHost) m_videoHost->Hide();
    if (m_audioHost) m_audioHost->Hide();
    if (m_text) m_text->Hide();
    if (m_message) m_message->Hide();
    if (m_mediaBar) m_mediaBar->Hide();
}

void FilePreviewPanel::show_message(const wxString& message) {
    reset_visibility();
    if (m_message) {
        m_message->SetLabel(message);
        const int width = GetClientSize().x;
        m_message->Wrap(width > 120 ? width - 24 : 430);
        m_message->Show();
    }
    Layout();
}

void FilePreviewPanel::show_file(const std::filesystem::path& path) {
    stop();
    m_path = path;
    m_hasImage = false;
    m_hasVideoFrame = false;
    m_originalSizeMode = false;
    m_fullImage = wxImage();
    m_videoRgb.clear();
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_lastFitWidth = 0;
    m_lastFitHeight = 0;
    reset_visibility();
    update_external_controls();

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
        show_message("No inline preview for this file type. Use the buttons below to open it "
                     "with another application.");
    }
    Layout();
}

void FilePreviewPanel::show_image(const std::filesystem::path& path) {
    wxImage image;
    if (decode_image(path, image) && image.IsOk()) {
        m_fullImage = image;
        m_hasImage = true;
        m_originalSizeMode = false;
        m_originalSize->SetToolTip("View original size");
        m_originalSize->SetName("View original size");
        m_topRow->Show();
        m_imageHost->Show();
        refresh_image();
        Layout();
        return;
    }
    show_message("This image could not be decoded. Use the buttons below to open it with "
                 "another application.");
}

void FilePreviewPanel::show_text(const std::filesystem::path& path) {
    if (extension_of(path) == ".pdf") {
        show_message("PDFs open in your document viewer. Text extraction inside the program is "
                     "not enabled in this build.");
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
    m_text->SetValue(text);
    m_text->SetInsertionPoint(0);
    m_text->Show();
}

void FilePreviewPanel::show_media(const std::filesystem::path& path) {
    m_isMedia = true;
    m_mediaIsVideo = is_video_extension(extension_of(path));
    m_mediaTimer.Stop();

    if (m_mediaIsVideo) {
        if (m_audioPlayer) m_audioPlayer->close();
        if (!m_videoPlayer) m_videoPlayer = std::make_unique<OpenCvVideoPlayer>();
        if (!m_videoPlayer->load(path)) {
            m_isMedia = false;
            show_message("This video could not be opened with OpenCV. Use the buttons below "
                         "to open this file with another application.");
            return;
        }
    } else {
        if (m_videoPlayer) m_videoPlayer->close();
        if (!m_audioPlayer) m_audioPlayer = std::make_unique<MpvAudioPlayer>();
        if (!m_audioPlayer->load(path)) {
            m_isMedia = false;
            show_message("Audio preview inside the window needs the libmpv library. Install "
                         "libmpv, or use the buttons below to open this file with another "
                         "application.");
            return;
        }
    }

    m_topRow->Show(m_mediaIsVideo);
    if (m_mediaIsVideo) {
        m_originalSize->SetToolTip("View original size");
        m_originalSize->SetName("View original size");
        m_videoHost->Show();
        m_audioHost->Hide();
        m_hasVideoFrame = false;
        m_videoFrame->Hide();
        m_videoRgb.clear();
        m_videoWidth = 0;
        m_videoHeight = 0;
        m_lastFitWidth = 0;
        m_lastFitHeight = 0;
    } else {
        m_videoHost->Hide();
        m_audioHost->Show();
        m_audioName->SetLabel(wxFromPath(path.filename()));
        m_audioMeta->SetLabel("Audio file  -  loading...");
        m_audioHost->Layout();
    }
    m_mediaBar->Show();

    m_updatingControls = true;
    m_playPause->SetLabel("Play");
    m_seek->SetRange(0, 1000);
    m_seek->SetValue(0);
    m_seek->Enable(false);
    const int volume = std::clamp(m_volume->GetValue(), 0, 100);
    m_volume->SetValue(volume);
    m_time->SetLabel("--:-- / --:--");
    m_updatingControls = false;
    if (m_mediaIsVideo) {
        m_videoPlayer->set_paused(true);
    } else {
        m_audioPlayer->set_paused(true);
        m_audioPlayer->set_volume(volume);
    }
    m_mediaTimer.Start(m_mediaIsVideo ? 20 : 60);
    update_external_controls();
    Layout();
}

void FilePreviewPanel::set_original_size(bool original) {
    m_originalSizeMode = original;
    m_originalSize->SetToolTip(original ? "Fit to window" : "View original size");
    m_originalSize->SetName(original ? "Fit to window" : "View original size");
    if (m_hasImage) refresh_image();
    if (m_hasVideoFrame) refresh_video_display();
}

void FilePreviewPanel::refresh_image() {
    if (!m_hasImage || !m_fullImage.IsOk() || !m_image || !m_imageHost) return;
    const int fullWidth = m_fullImage.GetWidth();
    const int fullHeight = m_fullImage.GetHeight();
    if (fullWidth <= 0 || fullHeight <= 0) return;

    int targetWidth = fullWidth;
    int targetHeight = fullHeight;
    if (!m_originalSizeMode) {
        int availableWidth = m_imageHost->GetClientSize().x - 8;
        int availableHeight = m_imageHost->GetClientSize().y - 8;
        if (availableWidth < 80) availableWidth = 480;
        if (availableHeight < 80) availableHeight = 320;
        const double scale = std::min(static_cast<double>(availableWidth) / fullWidth,
                                      static_cast<double>(availableHeight) / fullHeight);
        targetWidth = std::max(1, static_cast<int>(std::lround(fullWidth * scale)));
        targetHeight = std::max(1, static_cast<int>(std::lround(fullHeight * scale)));
    }
    const wxBitmap currentBitmap = m_image->GetBitmap();
    if (currentBitmap.IsOk() && m_image->IsShown()) {
        const wxSize current = currentBitmap.GetSize();
        if (current.x == targetWidth && current.y == targetHeight) return;
    }

    wxImage shown;
    if (targetWidth == fullWidth && targetHeight == fullHeight) {
        shown = m_fullImage;
    } else {
        shown = scale_image(m_fullImage, targetWidth, targetHeight);
    }
    if (!shown.IsOk()) return;
    m_image->SetBitmap(wxBitmap(shown));
    m_image->Show();
    m_imageHost->Layout();
    m_imageHost->FitInside();
    m_imageHost->Refresh();
}

void FilePreviewPanel::refresh_video_display() {
    if (!m_hasVideoFrame || m_videoRgb.empty() || m_videoWidth <= 0 || m_videoHeight <= 0 ||
        !m_videoFrame || !m_videoHost) {
        return;
    }
    int targetWidth = m_videoWidth;
    int targetHeight = m_videoHeight;
    if (!m_originalSizeMode) {
        int availableWidth = m_videoHost->GetClientSize().x - 8;
        int availableHeight = m_videoHost->GetClientSize().y - 8;
        if (availableWidth < 80) availableWidth = 640;
        if (availableHeight < 80) availableHeight = 360;
        const double scale = std::min(static_cast<double>(availableWidth) / m_videoWidth,
                                      static_cast<double>(availableHeight) / m_videoHeight);
        targetWidth = std::max(1, static_cast<int>(std::lround(m_videoWidth * scale)));
        targetHeight = std::max(1, static_cast<int>(std::lround(m_videoHeight * scale)));
    }
    wxImage image(m_videoWidth, m_videoHeight);
    if (!image.IsOk()) return;
    std::memcpy(image.GetData(), m_videoRgb.data(),
                static_cast<size_t>(m_videoWidth) * static_cast<size_t>(m_videoHeight) * 3u);
    if (targetWidth != m_videoWidth || targetHeight != m_videoHeight) {
        image = scale_image(image, targetWidth, targetHeight);
    }
    if (!image.IsOk()) return;
    m_videoFrame->SetBitmap(wxBitmap(image));
    m_videoFrame->Show();
    m_videoFrame->Refresh();
    m_videoHost->Layout();
    m_videoHost->FitInside();
    m_videoHost->Refresh();
}

bool FilePreviewPanel::media_ready() const {
    if (m_mediaIsVideo) return m_videoPlayer && m_videoPlayer->available();
    return m_audioPlayer && m_audioPlayer->available();
}

bool FilePreviewPanel::media_paused() const {
    if (m_mediaIsVideo) return !m_videoPlayer || m_videoPlayer->paused();
    return !m_audioPlayer || m_audioPlayer->paused();
}

double FilePreviewPanel::media_duration() const {
    if (m_mediaIsVideo) return m_videoPlayer ? m_videoPlayer->duration() : 0.0;
    return m_audioPlayer ? m_audioPlayer->duration() : 0.0;
}

double FilePreviewPanel::media_position() const {
    if (m_mediaIsVideo) return m_videoPlayer ? m_videoPlayer->time_pos() : 0.0;
    return m_audioPlayer ? m_audioPlayer->time_pos() : 0.0;
}

void FilePreviewPanel::toggle_media_pause() {
    if (m_mediaIsVideo) {
        if (m_videoPlayer) m_videoPlayer->toggle_pause();
    } else if (m_audioPlayer) {
        m_audioPlayer->toggle_pause();
    }
}

void FilePreviewPanel::seek_media(double seconds) {
    if (m_mediaIsVideo) {
        if (m_videoPlayer) m_videoPlayer->seek_absolute(seconds);
    } else if (m_audioPlayer) {
        m_audioPlayer->seek_absolute(seconds);
    }
}

void FilePreviewPanel::update_media_controls() {
    if (!m_mediaBar) return;
    const bool ready = media_ready();
    m_playPause->Enable(ready);
    // OpenCV decodes video frames but has no audio output; volume applies only
    // to the optional libmpv audio player.
    m_volume->Enable(ready && !m_mediaIsVideo);
    m_volume->SetToolTip(m_mediaIsVideo
                             ? "Video preview has no sound; open with another application for audio"
                             : "Volume");
    const double duration = ready ? media_duration() : 0.0;
    m_seek->Enable(ready && duration > 0.0);
    m_playPause->SetLabel(ready && !media_paused() ? "Pause" : "Play");
}

void FilePreviewPanel::update_media_time() {
    const double duration = media_duration();
    const double position = media_position();
    m_updatingControls = true;
    if (duration > 0.0) {
        const double clamped = std::clamp(position, 0.0, duration);
        m_seek->SetValue(static_cast<int>(std::lround(clamped / duration * 1000.0)));
        m_time->SetLabel(format_media_time(clamped) + " / " + format_media_time(duration));
    } else {
        m_seek->SetValue(0);
        m_time->SetLabel("--:-- / --:--");
    }
    if (!m_mediaIsVideo && m_audioMeta && duration > 0.0) {
        m_audioMeta->SetLabel("Audio file  -  " + format_media_time(duration));
        m_audioHost->Layout();
    }
    m_updatingControls = false;
}

void FilePreviewPanel::on_media_timer(wxTimerEvent&) {
    if (!m_isMedia) return;
    if (m_mediaIsVideo) {
        std::vector<uint8_t> rgb;
        int width = 0;
        int height = 0;
        if (m_videoPlayer && m_videoPlayer->render_frame(rgb, width, height) && width > 0 &&
            height > 0) {
            m_videoRgb = std::move(rgb);
            m_videoWidth = width;
            m_videoHeight = height;
            m_hasVideoFrame = true;
            refresh_video_display();
        }
    }
    update_media_controls();
    update_media_time();
}

void FilePreviewPanel::update_external_controls() {
    if (!m_external) return;
    const std::string application = Settings::getInstance().external_application;
    if (application.empty()) {
        if (m_openWithApp) m_openWithApp->Hide();
    } else {
        const wxString appPath = wxFromPath(path_from_utf8(application));
        if (m_openWithApp) {
            m_openWithApp->SetLabel("Open with " + wxFromPath(path_from_utf8(application).filename()));
            m_openWithApp->SetToolTip("Open this file with " + appPath);
            m_openWithApp->Show();
        }
    }
    Layout();
}

void FilePreviewPanel::open_external() {
    if (m_path.empty()) return;
    if (!wxLaunchDefaultApplication(wxFromPath(m_path))) {
        wxMessageBox("Could not open " + wxFromPath(m_path) +
                         ".\n\nTry \"Choose application...\" to pick an executable.",
                     "Open file", wxOK | wxICON_INFORMATION, this);
    }
}

void FilePreviewPanel::choose_application() {
#ifdef __WINDOWS__
    const wxString wildcard = "Applications (*.exe)|*.exe|All files (*.*)|*.*";
#else
    const wxString wildcard = "All files (*.*)|*.*";
#endif
    wxFileDialog dialog(this, "Choose an application to open files", wxEmptyString, wxEmptyString,
                        wildcard, wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() != wxID_OK) return;
    const wxString chosen = dialog.GetPath();
    if (chosen.empty()) return;
    Settings& settings = Settings::getInstance();
    settings.external_application = toUtf8(chosen);
    if (!settings.save()) {
        wxMessageBox("The application was selected, but the choice could not be saved:\n" +
                         fromUtf8(settings.saveError()),
                     "Choose application", wxOK | wxICON_WARNING, this);
    }
    update_external_controls();
}

void FilePreviewPanel::open_with_application() {
    if (m_path.empty()) return;
    std::string application = Settings::getInstance().external_application;
    if (application.empty()) {
        choose_application();
        application = Settings::getInstance().external_application;
        if (application.empty()) return;
    }
    wxArrayString arguments;
    arguments.Add(wxFromPath(path_from_utf8(application)));
    arguments.Add(wxFromPath(m_path));
    std::vector<wxCharBuffer> buffers;
    buffers.reserve(arguments.size());
    for (const auto& argument : arguments) buffers.push_back(argument.utf8_str());
    std::vector<char*> argv;
    argv.reserve(buffers.size() + 1);
    for (auto& buffer : buffers) argv.push_back(const_cast<char*>(buffer.data()));
    argv.push_back(nullptr);
    const long pid = wxExecute(argv.data(), wxEXEC_ASYNC);
    if (pid == 0) {
        wxMessageBox("Could not start " + wxFromPath(path_from_utf8(application)) +
                         ".\n\nChoose another application and try again.",
                     "Open file", wxOK | wxICON_ERROR, this);
    }
}

// ---------------------------------------------------------------------------
// DetailsDialog
// ---------------------------------------------------------------------------

DetailsDialog::DetailsDialog(wxWindow* parent, const wxString& title,
                             std::vector<PreviewEntry> entries, size_t initialCopy,
                             bool duplicates, DedupeHandler onDedupe, IgnoreHandler onIgnore)
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX),
      m_entries(std::move(entries)),
      m_duplicates(duplicates && m_entries.size() > 1),
      m_onDedupe(std::move(onDedupe)),
      m_onIgnore(std::move(onIgnore)) {
    theme::apply_page(this);
    m_dedupeMarked.assign(m_entries.size(), true);
    if (m_entries.size() > 1) {
        const size_t others = m_entries.size() - 1;
        m_keepIndex = 0;
        m_viewIndex = 1 + (initialCopy % others);
    } else {
        m_keepIndex = 0;
        m_viewIndex = 0;
    }

    auto* outer = new wxBoxSizer(wxVERTICAL);
    if (m_duplicates) {
        build_duplicates(this, outer);
    } else {
        build_single(this, outer);
    }
    SetSizer(outer);
    theme::apply_dark_labels(this);
    SetEscapeId(wxID_CANCEL);
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event) {
        if (event.GetKeyCode() == WXK_ESCAPE) {
            EndModal(wxID_CANCEL);
            return;
        }
        event.Skip();
    });

    SetMinSize(wxSize(820, 560));
    const int display_index = wxDisplay::GetFromWindow(parent);
    wxDisplay display(display_index == wxNOT_FOUND ? 0 : display_index);
    const wxRect area = display.IsOk() ? display.GetClientArea() : wxRect(0, 0, 1366, 768);
    SetSize(area);
    Move(area.GetTopLeft());

    if (m_duplicates) {
        refresh_all();
        show_slideshow();
    } else if (!m_entries.empty()) {
        m_leftPreview->show_file(m_entries[0].path);
        m_leftDetails->SetValue(describe(0));
    }
}

void DetailsDialog::build_duplicates(wxWindow* parent, wxSizer* outer) {
    auto* topRow = new wxBoxSizer(wxHORIZONTAL);
    auto* hint = theme::hint(
        parent,
        "Compare the media. Choose which copy to keep, tick the duplicates to de-duplicate, "
        "then press De-duplicate.");
    topRow->Add(hint, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    auto* dedupe = theme::success_button(parent, wxID_ANY, "De-duplicate");
    dedupe->SetToolTip(
        "Apply the operation chosen in Options to the ticked duplicates, keeping the chosen copy");
    dedupe->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_dedupe(); });
    topRow->Add(dedupe, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    auto* ignore = theme::secondary_button(parent, wxID_ANY, "Ignore these");
    ignore->SetToolTip("Close this window and untick this image group in the results list");
    ignore->SetName("Ignore these");
    ignore->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_ignore(); });
    topRow->Add(ignore, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    auto* splitter = new wxSplitterWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                          wxSP_LIVE_UPDATE | wxSP_THIN_SASH);
    splitter->SetMinimumPaneSize(300);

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

    const int display_index = wxDisplay::GetFromWindow(parent);
    wxDisplay display(display_index == wxNOT_FOUND ? 0 : display_index);
    const int half = display.IsOk() ? display.GetClientArea().width / 2 : 640;
    splitter->SplitVertically(left, right, std::max(360, half));
    outer->Add(splitter, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 10);

    // Metadata for both compared files sits along the bottom edge.
    auto* detailsPanel = new wxPanel(parent, wxID_ANY);
    theme::apply_page(detailsPanel);
    auto* detailsSizer = new wxBoxSizer(wxHORIZONTAL);

    auto* leftColumn = new wxBoxSizer(wxVERTICAL);
    auto* leftLabel = new wxStaticText(detailsPanel, wxID_ANY, "Copy to keep  -  file details");
    leftLabel->SetFont(theme::section_font(detailsPanel));
    leftLabel->SetForegroundColour(theme::kKeepGreen);
    leftColumn->Add(leftLabel, 0, wxBOTTOM, 4);
    m_leftDetails = new wxTextCtrl(detailsPanel, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 112), wxTE_MULTILINE | wxTE_READONLY | wxVSCROLL);
    theme::apply_field(m_leftDetails);
    leftColumn->Add(m_leftDetails, 1, wxEXPAND);
    detailsSizer->Add(leftColumn, 1, wxEXPAND | wxRIGHT, 8);

    auto* rightColumn = new wxBoxSizer(wxVERTICAL);
    auto* rightLabel = new wxStaticText(detailsPanel, wxID_ANY, "Duplicate copy  -  file details");
    rightLabel->SetFont(theme::section_font(detailsPanel));
    rightLabel->SetForegroundColour(theme::kDuplicateOrange);
    rightColumn->Add(rightLabel, 0, wxBOTTOM, 4);
    m_copyDetails = new wxTextCtrl(detailsPanel, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 112),
                                   wxTE_MULTILINE | wxTE_READONLY | wxVSCROLL);
    theme::apply_field(m_copyDetails);
    rightColumn->Add(m_copyDetails, 1, wxEXPAND);
    detailsSizer->Add(rightColumn, 1, wxEXPAND | wxLEFT, 8);

    detailsPanel->SetSizer(detailsSizer);
    outer->Add(detailsPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);
}

void DetailsDialog::build_single(wxWindow* parent, wxSizer* outer) {
    auto* panel = new wxPanel(parent, wxID_ANY);
    theme::apply_page(panel);
    auto* panelSizer = new wxBoxSizer(wxVERTICAL);

    m_leftPreview = new FilePreviewPanel(panel);
    panelSizer->Add(m_leftPreview, 1, wxEXPAND | wxALL, 8);

    auto* label = new wxStaticText(panel, wxID_ANY, "File details");
    label->SetFont(theme::section_font(panel));
    label->SetForegroundColour(theme::kText);
    panelSizer->Add(label, 0, wxLEFT | wxRIGHT | wxTOP, 8);
    m_leftDetails = new wxTextCtrl(panel, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(-1, 130),
                                   wxTE_MULTILINE | wxTE_READONLY | wxVSCROLL);
    theme::apply_field(m_leftDetails);
    panelSizer->Add(m_leftDetails, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    panel->SetSizer(panelSizer);
    outer->Add(panel, 1, wxEXPAND | wxALL, 8);
}

void DetailsDialog::build_left(wxWindow* parent, wxSizer* sizer) {
    auto* nameRow = new wxBoxSizer(wxHORIZONTAL);
    m_leftName = new wxStaticText(parent, wxID_ANY, wxEmptyString);
    m_leftName->SetFont(theme::section_font(parent));
    m_leftName->SetForegroundColour(theme::kKeepGreen);
    m_leftMeta = theme::hint(parent);
    nameRow->Add(m_leftName, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    nameRow->Add(m_leftMeta, 0, wxALIGN_CENTER_VERTICAL);
    nameRow->AddStretchSpacer(1);
    sizer->Add(nameRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

    auto* keepRow = new wxBoxSizer(wxHORIZONTAL);
    m_leftKeep = new wxRadioButton(parent, wxID_ANY, "Keep this file", wxDefaultPosition,
                                   wxDefaultSize, wxRB_GROUP);
    m_leftKeep->SetValue(true);
    m_leftKeep->SetToolTip("This copy is kept; the other ticked copies are de-duplicated");
    keepRow->Add(m_leftKeep, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    keepRow->Add(theme::hint(parent, "Green = copy to keep"), 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(keepRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 8);

    m_leftPreview = new FilePreviewPanel(parent);
    sizer->Add(m_leftPreview, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
}

void DetailsDialog::build_right(wxWindow* parent, wxSizer* sizer) {
    auto* nameRow = new wxBoxSizer(wxHORIZONTAL);
    m_copyName = new wxStaticText(parent, wxID_ANY, wxEmptyString);
    m_copyName->SetFont(theme::section_font(parent));
    m_copyName->SetForegroundColour(theme::kDuplicateOrange);
    m_copyMeta = theme::hint(parent);
    nameRow->Add(m_copyName, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    nameRow->Add(m_copyMeta, 0, wxALIGN_CENTER_VERTICAL);
    nameRow->AddStretchSpacer(1);
    sizer->Add(nameRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

    auto* controlsRow = new wxBoxSizer(wxHORIZONTAL);
    m_copyKeep = theme::secondary_button(parent, wxID_ANY, "Keep this copy instead");
    m_copyKeep->SetToolTip("Swap the kept copy with the copy shown on the right");
    m_copyDedupe = new wxCheckBox(parent, wxID_ANY, "De-duplicate this copy");
    m_copyDedupe->SetToolTip("Tick to include this copy in the de-duplication plan");
    auto* slideshowButton = theme::secondary_button(parent, wxID_ANY, "Slideshow");
    auto* thumbnailButton = theme::secondary_button(parent, wxID_ANY, "Thumbnails");
    controlsRow->Add(m_copyKeep, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    controlsRow->Add(m_copyDedupe, 0, wxALIGN_CENTER_VERTICAL);
    controlsRow->Add(theme::help_button(
                         parent, "De-duplicate this copy",
                         "When this box is ticked, this copy is included when you press "
                         "De-duplicate. Untick it to keep this copy untouched."),
                     0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    controlsRow->AddStretchSpacer(1);
    controlsRow->Add(slideshowButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    controlsRow->Add(thumbnailButton, 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(controlsRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    m_slideshowPanel = new wxPanel(parent, wxID_ANY);
    theme::apply_page(m_slideshowPanel);
    auto* slideshowSizer = new wxBoxSizer(wxVERTICAL);
    m_copyPreview = new FilePreviewPanel(m_slideshowPanel);
    slideshowSizer->Add(m_copyPreview, 1, wxEXPAND | wxALL, 4);

    auto* navigation = new wxBoxSizer(wxHORIZONTAL);
    m_previousCopy = theme::icon_button(m_slideshowPanel, wxID_ANY, wxART_GO_BACK,
                                        "Previous duplicate");
    m_nextCopy = theme::icon_button(m_slideshowPanel, wxID_ANY, wxART_GO_FORWARD,
                                    "Next duplicate");
    m_previousCopy->SetName("Previous duplicate");
    m_nextCopy->SetName("Next duplicate");
    m_copyCounter = theme::hint(m_slideshowPanel);
    navigation->Add(m_previousCopy, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    navigation->Add(m_nextCopy, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    navigation->Add(m_copyCounter, 1, wxALIGN_CENTER_VERTICAL);
    slideshowSizer->Add(navigation, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    m_slideshowPanel->SetSizer(slideshowSizer);
    sizer->Add(m_slideshowPanel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    m_thumbnailPanel = new wxScrolledWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                            wxVSCROLL | wxHSCROLL);
    theme::apply_field(m_thumbnailPanel);
    m_thumbnailPanel->SetScrollRate(12, 12);
    m_thumbnailSizer = new wxWrapSizer(wxHORIZONTAL);
    m_thumbnailPanel->SetSizer(m_thumbnailSizer);
    m_thumbnailPanel->Hide();
    sizer->Add(m_thumbnailPanel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    m_previousCopy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { step_copy(-1); });
    m_nextCopy->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { step_copy(1); });
    slideshowButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { show_slideshow(); });
    thumbnailButton->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { show_thumbnails(); });
    m_copyKeep->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_viewIndex != m_keepIndex) set_keeper(m_viewIndex);
    });
    m_copyDedupe->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent& event) {
        if (m_viewIndex < m_dedupeMarked.size() && m_viewIndex != m_keepIndex) {
            m_dedupeMarked[m_viewIndex] = event.IsChecked();
        }
    });
}

std::vector<size_t> DetailsDialog::copy_indices() const {
    std::vector<size_t> result;
    for (size_t index = 0; index < m_entries.size(); ++index) {
        if (index != m_keepIndex) result.push_back(index);
    }
    return result;
}

wxString DetailsDialog::describe(size_t index) const {
    if (index >= m_entries.size()) return wxEmptyString;
    const PreviewEntry& entry = m_entries[index];
    wxString text = entry.details;
    if (!entry.note.empty() && !text.Contains("Role:")) {
        text = "Role: " + entry.note + "\n" + text;
    }
    if (!text.Contains("File:")) {
        text += "\n\nFile: " + wxFromPath(entry.path);
    }
    return text;
}

void DetailsDialog::refresh_all() {
    if (!m_duplicates || m_entries.empty()) return;
    if (m_keepIndex >= m_entries.size()) m_keepIndex = 0;
    const PreviewEntry& keep = m_entries[m_keepIndex];
    if (m_leftName) {
        m_leftName->SetLabel(wxFromPath(keep.path.filename()));
        m_leftName->SetToolTip(wxFromPath(keep.path));
    }
    if (m_leftMeta) {
        wxString meta = keep.size > 0 ? format_bytes(keep.size) : wxString();
        if (!keep.note.empty()) meta += (meta.empty() ? "" : "  -  ") + keep.note;
        m_leftMeta->SetLabel(meta);
    }
    if (m_leftKeep) m_leftKeep->SetValue(true);
    if (m_leftPreview) m_leftPreview->show_file(keep.path);
    if (m_leftDetails) m_leftDetails->SetValue(describe(m_keepIndex));

    build_thumbnails();
    refresh_right();
    // Refreshing a label can change its width (for example after swapping the
    // kept copy); lay out the panels that hold the name rows so labels never
    // overlap the metadata next to them.
    if (m_leftName && m_leftName->GetParent()) m_leftName->GetParent()->Layout();
    if (m_copyName && m_copyName->GetParent()) m_copyName->GetParent()->Layout();
    Layout();
}

void DetailsDialog::refresh_right() {
    if (!m_duplicates || m_entries.size() < 2) return;
    const std::vector<size_t> copies = copy_indices();
    if (copies.empty()) return;
    if (std::find(copies.begin(), copies.end(), m_viewIndex) == copies.end()) {
        m_viewIndex = copies.front();
    }
    const PreviewEntry& copy = m_entries[m_viewIndex];
    if (m_copyName) {
        m_copyName->SetLabel(wxFromPath(copy.path.filename()));
        m_copyName->SetToolTip(wxFromPath(copy.path));
    }
    if (m_copyMeta) {
        wxString meta = copy.size > 0 ? format_bytes(copy.size) : wxString();
        if (!copy.note.empty()) meta += (meta.empty() ? "" : "  -  ") + copy.note;
        m_copyMeta->SetLabel(meta);
    }
    if (m_copyDedupe) m_copyDedupe->SetValue(m_dedupeMarked[m_viewIndex]);
    if (m_copyPreview) m_copyPreview->show_file(copy.path);
    if (m_copyDetails) m_copyDetails->SetValue(describe(m_viewIndex));

    const auto position = std::find(copies.begin(), copies.end(), m_viewIndex);
    const size_t ordinal =
        position == copies.end() ? 0 : static_cast<size_t>(position - copies.begin()) + 1;
    if (m_copyCounter) {
        m_copyCounter->SetLabel(wxString::Format("Copy %zu of %zu", ordinal, copies.size()));
    }
    // Arrows are useful only when the slideshow has more than one image.
    const bool multipleCopies = copies.size() > 1;
    if (m_previousCopy) m_previousCopy->Show(multipleCopies);
    if (m_nextCopy) m_nextCopy->Show(multipleCopies);
    if (m_slideshowPanel) m_slideshowPanel->Layout();
    for (size_t row = 0; row < m_thumbnailCards.size() && row < m_thumbnailEntries.size(); ++row) {
        const bool shown = m_thumbnailEntries[row] == m_viewIndex;
        m_thumbnailCards[row]->SetBackgroundColour(shown ? wxColour(76, 76, 86) : theme::kPanelBg);
        m_thumbnailCards[row]->Refresh();
    }
    if (m_copyName && m_copyName->GetParent()) m_copyName->GetParent()->Layout();
    Layout();
}

void DetailsDialog::build_thumbnails() {
    if (!m_thumbnailSizer || !m_thumbnailPanel) return;
    m_thumbnailSizer->Clear(true);
    m_thumbnailCards.clear();
    m_thumbnailEntries.clear();
    const std::vector<size_t> copies = copy_indices();
    for (size_t copyNumber = 0; copyNumber < copies.size(); ++copyNumber) {
        const size_t index = copies[copyNumber];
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

        auto* card = new wxPanel(m_thumbnailPanel, wxID_ANY);
        card->SetBackgroundColour(theme::kPanelBg);
        auto* cardSizer = new wxBoxSizer(wxVERTICAL);
        auto* picture = new wxStaticBitmap(card, wxID_ANY, bitmap);
        cardSizer->Add(picture, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, 6);
        auto* label = new wxStaticText(card, wxID_ANY,
                                       wxFromPath(m_entries[index].path.filename()));
        label->SetForegroundColour(theme::kDuplicateOrange);
        label->Wrap(kThumbWidth);
        cardSizer->Add(label, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        wxString noteText = "Copy " + wxString::Format("%zu", copyNumber + 1);
        if (m_entries[index].size > 0) noteText += "  -  " + format_bytes(m_entries[index].size);
        auto* note = theme::hint(card, noteText);
        cardSizer->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, 6);
        card->SetSizer(cardSizer);
        card->SetMinSize(wxSize(kThumbWidth + 12, -1));
        card->SetCursor(wxCursor(wxCURSOR_HAND));

        auto pick = [this, index](wxEvent&) {
            select_copy(index);
            show_slideshow();
        };
        for (wxWindow* target : {static_cast<wxWindow*>(card), static_cast<wxWindow*>(picture),
                                 static_cast<wxWindow*>(label), static_cast<wxWindow*>(note)}) {
            target->Bind(wxEVT_LEFT_UP, pick);
        }
        m_thumbnailSizer->Add(card, 0, wxALL, 6);
        m_thumbnailCards.push_back(card);
        m_thumbnailEntries.push_back(index);
    }
    m_thumbnailPanel->Layout();
    m_thumbnailPanel->FitInside();
}

void DetailsDialog::set_keeper(size_t index) {
    if (index >= m_entries.size() || index == m_keepIndex) {
        refresh_right();
        return;
    }
    const size_t previousKeeper = m_keepIndex;
    m_keepIndex = index;
    // Show the previous keeper on the right so the two files stay easy to compare.
    m_viewIndex = previousKeeper;
    refresh_all();
}

void DetailsDialog::select_copy(size_t entryIndex) {
    if (entryIndex >= m_entries.size() || entryIndex == m_keepIndex) return;
    m_viewIndex = entryIndex;
    refresh_right();
}

void DetailsDialog::step_copy(int delta) {
    const std::vector<size_t> copies = copy_indices();
    if (copies.empty()) return;
    auto it = std::find(copies.begin(), copies.end(), m_viewIndex);
    const size_t current = it == copies.end() ? 0 : static_cast<size_t>(it - copies.begin());
    const size_t count = copies.size();
    const size_t next =
        static_cast<size_t>((static_cast<long>(current) + delta + static_cast<long>(count)) %
                            static_cast<long>(count));
    select_copy(copies[next]);
}

void DetailsDialog::show_slideshow() {
    if (!m_slideshowPanel || !m_thumbnailPanel) return;
    m_thumbnailPanel->Hide();
    m_slideshowPanel->Show();
    if (m_rightSizer) m_rightSizer->Layout();
    refresh_right();
}

void DetailsDialog::show_thumbnails() {
    if (!m_slideshowPanel || !m_thumbnailPanel) return;
    m_slideshowPanel->Hide();
    m_thumbnailPanel->Show();
    m_thumbnailPanel->FitInside();
    if (m_rightSizer) m_rightSizer->Layout();
}

void DetailsDialog::on_ignore() {
    if (m_onIgnore) m_onIgnore();
    EndModal(wxID_CANCEL);
}

void DetailsDialog::on_dedupe() {
    if (m_entries.size() < 2) return;
    std::vector<std::filesystem::path> dedupePaths;
    for (size_t index = 0; index < m_entries.size(); ++index) {
        if (index == m_keepIndex) continue;
        if (m_dedupeMarked[index]) dedupePaths.push_back(m_entries[index].path);
    }
    if (dedupePaths.empty()) {
        wxMessageBox("Tick at least one duplicate copy to de-duplicate. The copy chosen to keep "
                     "is never de-duplicated.",
                     "De-duplicate", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (m_onDedupe) m_onDedupe(dedupePaths);
    EndModal(wxID_OK);
}

} // namespace gui
} // namespace dupli
