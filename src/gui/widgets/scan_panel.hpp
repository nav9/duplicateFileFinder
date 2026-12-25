#pragma once

#include <functional>
#include <string>

#include <gtkmm.h>

#include "core/scan/duplicate_scanner.hpp"

namespace dupli {

struct ScanPanelTestAccess;

namespace gui {

// Reusable panel that shows scan progress: a progress bar, files and folders
// found per root folder, remaining estimate, duplicate counts, and the
// Pause/Resume and Stop buttons.
class ScanPanel final : public Gtk::Box {
public:
    ScanPanel();
    ~ScanPanel() override = default;

    ScanPanel(const ScanPanel&) = delete;
    ScanPanel& operator=(const ScanPanel&) = delete;
    ScanPanel(ScanPanel&&) = delete;
    ScanPanel& operator=(ScanPanel&&) = delete;

    void setOnPause(std::function<void()> handler);
    void setOnStop(std::function<void()> handler);

    // Resets the panel to its idle state.
    void reset();
    // Shows a short message in the status line (for example an input warning).
    void showMessage(const std::string& message);

    // Updates labels, progress bar and buttons from a scan snapshot.
    void updateProgress(const ScanProgress& progress, bool active);

private:
    friend struct dupli::ScanPanelTestAccess;

    Gtk::Label m_statusLabel;
    Gtk::ProgressBar m_progressBar;
    Gtk::Label m_foldersLabel;
    Gtk::Label m_estimateLabel;
    Gtk::Label m_duplicatesLabel;
    Gtk::Label m_threadsLabel;
    Gtk::Button m_pauseButton;
    Gtk::Button m_stopButton;

    std::function<void()> m_onPause;
    std::function<void()> m_onStop;
};

} // namespace gui
} // namespace dupli
