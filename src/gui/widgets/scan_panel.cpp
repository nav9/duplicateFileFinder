#include "gui/widgets/scan_panel.hpp"

#include <sstream>
#include <utility>

#include "gui/gtk_helpers.hpp"

namespace dupli::gui {
namespace {

std::string plural(std::uint64_t count, const char* singular, const char* pluralWord) {
    return std::to_string(count) + " " + (count == 1U ? singular : pluralWord);
}

std::string formatRemaining(double seconds) {
    if (seconds < 0.0) {
        return "estimating...";
    }
    const auto total = static_cast<long long>(seconds + 0.5);
    if (total < 60) {
        return std::to_string(total) + " s";
    }
    const long long minutes = total / 60;
    const long long rest = total % 60;
    return std::to_string(minutes) + " min " + std::to_string(rest) + " s";
}

} // namespace

ScanPanel::ScanPanel() {
    set_orientation(kOrientationVertical);
    set_spacing(4);
    addCssClass(*this, "scan-panel");

    m_statusLabel.set_text("Ready to search.");
    m_statusLabel.set_xalign(0.0F);
    addCssClass(m_statusLabel, "scan-status");

    m_progressBar.set_show_text(true);
    m_progressBar.set_text("0%");
    m_progressBar.set_hexpand(true);

    m_foldersLabel.set_xalign(0.0F);
    m_foldersLabel.set_line_wrap(true);
    m_foldersLabel.set_max_width_chars(90);
    addCssClass(m_foldersLabel, "scan-muted");

    m_estimateLabel.set_xalign(0.0F);
    m_estimateLabel.set_line_wrap(true);
    addCssClass(m_estimateLabel, "scan-detail");

    m_duplicatesLabel.set_xalign(0.0F);
    addCssClass(m_duplicatesLabel, "scan-detail");

    m_threadsLabel.set_xalign(0.0F);
    m_threadsLabel.set_line_wrap(true);
    m_threadsLabel.set_max_width_chars(110);
    addCssClass(m_threadsLabel, "scan-muted");

    auto& buttons = makeManaged<Gtk::Box>();
    buttons.set_orientation(kOrientationHorizontal);
    buttons.set_spacing(6);

    m_pauseButton.set_label("Pause");
    addCssClass(m_pauseButton, "small-button");
    m_pauseButton.set_sensitive(false);
    m_pauseButton.signal_clicked().connect([this] {
        if (m_onPause) {
            m_onPause();
        }
    });

    m_stopButton.set_label("Stop");
    addCssClass(m_stopButton, "small-button");
    addCssClass(m_stopButton, "danger-button");
    m_stopButton.set_sensitive(false);
    m_stopButton.signal_clicked().connect([this] {
        if (m_onStop) {
            m_onStop();
        }
    });

    setInitiallyHidden(m_pauseButton);
    setInitiallyHidden(m_stopButton);
    appendToBox(buttons, m_pauseButton);
    appendToBox(buttons, m_stopButton);

    appendToBox(*this, m_statusLabel);
    appendToBox(*this, m_progressBar);
    appendToBox(*this, m_foldersLabel);
    appendToBox(*this, m_estimateLabel);
    appendToBox(*this, m_duplicatesLabel);
    appendToBox(*this, m_threadsLabel);
    appendToBox(*this, buttons);
}

void ScanPanel::setOnPause(std::function<void()> handler) {
    m_onPause = std::move(handler);
}

void ScanPanel::setOnStop(std::function<void()> handler) {
    m_onStop = std::move(handler);
}

void ScanPanel::reset() {
    m_statusLabel.set_text("Ready to search.");
    m_progressBar.set_fraction(0.0);
    m_progressBar.set_text("0%");
    m_foldersLabel.set_text("");
    m_estimateLabel.set_text("");
    m_duplicatesLabel.set_text("");
    m_threadsLabel.set_text("");
    m_pauseButton.set_label("Pause");
    m_pauseButton.set_sensitive(false);
    m_stopButton.set_sensitive(false);
    m_pauseButton.set_visible(false);
    m_stopButton.set_visible(false);
}

void ScanPanel::showMessage(const std::string& message) {
    m_statusLabel.set_text(message);
}

void ScanPanel::updateProgress(const ScanProgress& progress, bool active) {
    const double fraction = progress.fractionDone();
    m_progressBar.set_fraction(fraction);
    m_progressBar.set_text(std::to_string(static_cast<int>(fraction * 100.0 + 0.5)) + "%");

    switch (progress.phase) {
    case ScanPhase::Idle:
        m_statusLabel.set_text(active ? "Starting search..." : "Ready to search.");
        break;
    case ScanPhase::Discovering:
        m_statusLabel.set_text(progress.paused ? "Paused - finding files and folders"
                                               : "Finding files and folders...");
        break;
    case ScanPhase::Hashing:
        if (progress.paused) {
            m_statusLabel.set_text("Scan paused.");
        } else if (progress.itemsDone < progress.itemsTotal) {
            m_statusLabel.set_text("Hashing files and folders with BLAKE3...");
        } else {
            m_statusLabel.set_text("Finishing search...");
        }
        break;
    case ScanPhase::Stopped:
        m_statusLabel.set_text("Search stopped.");
        break;
    case ScanPhase::Completed:
        m_statusLabel.set_text("Search finished.");
        break;
    }

    std::ostringstream folderText;
    for (const RootCount& root : progress.rootCounts) {
        if (folderText.tellp() > 0) {
            folderText << '\n';
        }
        folderText << root.root.string() << ": " << plural(root.files, "file", "files")
                   << ", " << plural(root.folders, "folder", "folders") << " found";
    }
    m_foldersLabel.set_text(folderText.str());

    std::ostringstream estimate;
    estimate << "Items hashed: " << progress.itemsDone << " / " << progress.itemsTotal
             << "  |  Files found: " << progress.totalFilesFound
             << "  |  Folders found: " << progress.totalFoldersFound;
    if (progress.phase == ScanPhase::Hashing || progress.phase == ScanPhase::Discovering) {
        estimate << "  |  Time remaining: " << formatRemaining(progress.estimatedSecondsRemaining);
    }
    m_estimateLabel.set_text(estimate.str());

    m_duplicatesLabel.set_text(
        "Duplicate files found: " + std::to_string(progress.duplicateFiles) +
        "  |  Duplicate folders found: " + std::to_string(progress.duplicateFolders));

    std::ostringstream threads;
    if (progress.workerCount > 0U || progress.cpuCount > 0U) {
        threads << "Worker threads: " << progress.workerCount << " of " << progress.cpuCount
                << " CPU cores  |  GPUs available: " << progress.gpuCount;
        if (!progress.threads.empty()) {
            threads << '\n';
            for (const ThreadProgress& thread : progress.threads) {
                if (thread.index > 0U) {
                    threads << "  |  ";
                }
                threads << "Thread " << (thread.index + 1U) << ": " << thread.itemsDone
                        << " items";
            }
        }
    }
    m_threadsLabel.set_text(threads.str());

    m_pauseButton.set_sensitive(active);
    m_stopButton.set_sensitive(active);
    // The buttons are only useful while a search runs.
    m_pauseButton.set_visible(active);
    m_stopButton.set_visible(active);
    m_pauseButton.set_label(progress.paused ? "Resume" : "Pause");
}

} // namespace dupli::gui
