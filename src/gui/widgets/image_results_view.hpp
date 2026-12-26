#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <gtkmm.h>

#include "core/image_hash/image_hash.hpp"
#include "core/logging/rotating_file_logger.hpp"

namespace dupli::gui {

// Shows image perceptual hash results with the same tab and row layout as the
// duplicate search results. Each row is a folder with a pre-selected checkbox,
// a folder icon, duplicate and unique counts and a View button. Folders with
// images that contain text get a yellowish orange folder icon and a warning at
// the top of the section.
class ImageResultsView final : public Gtk::Box {
public:
    explicit ImageResultsView(RotatingFileLogger& logger);
    ~ImageResultsView() override;

    ImageResultsView(const ImageResultsView&) = delete;
    ImageResultsView& operator=(const ImageResultsView&) = delete;
    ImageResultsView(ImageResultsView&&) = delete;
    ImageResultsView& operator=(ImageResultsView&&) = delete;

    // Builds the rows from the folders and the image scan result. Only
    // records with perceptualMatchOnly are shown.
    void setResults(const std::vector<std::filesystem::path>& roots,
                    const ImageScanResult& result);
    void clear();

    // Accessors used by tests and by the page feedback.
    [[nodiscard]] std::size_t thumbnailCount() const noexcept { return m_thumbnailCount; }
    [[nodiscard]] std::size_t folderRowCount() const noexcept { return m_folderRowCount; }
    [[nodiscard]] std::size_t textFolderCount() const noexcept { return m_textFolderCount; }
    [[nodiscard]] const std::vector<std::filesystem::path>& thumbnailPaths() const noexcept {
        return m_thumbnailPaths;
    }
    [[nodiscard]] const std::vector<std::filesystem::path>& folderPaths() const noexcept {
        return m_folderPaths;
    }
    [[nodiscard]] bool isTextWarningVisible() const noexcept { return m_textWarningVisible; }
    [[nodiscard]] std::size_t tabCount() const { return m_notebook.get_n_pages(); }
    [[nodiscard]] std::size_t atomicFolderCount() const noexcept { return m_atomicFolderCount; }
    [[nodiscard]] bool isAtomicSectionVisible() const noexcept { return m_atomicSectionVisible; }

private:
    void highlightRow(Gtk::Widget& row);

    struct FolderGroup final {
        std::filesystem::path folder;
        std::vector<const ImageRecord*> images;
        std::size_t duplicateCount{0U};
        std::size_t uniqueCount{0U};
        bool hasText{false};
    };

    RotatingFileLogger& m_logger;
    Gtk::Label m_textWarning;
    Gtk::ScrolledWindow m_scroll;
    Gtk::Notebook m_notebook;
    Gtk::Box m_atomicSection;
    Gtk::ScrolledWindow m_atomicScroll;
    Gtk::Box m_atomicList;
    std::unique_ptr<Gtk::Dialog> m_previewDialog;
    std::size_t m_thumbnailCount{0U};
    std::size_t m_folderRowCount{0U};
    std::size_t m_textFolderCount{0U};
    std::size_t m_atomicFolderCount{0U};
    bool m_textWarningVisible{false};
    bool m_atomicSectionVisible{false};
    std::vector<std::filesystem::path> m_thumbnailPaths;
    std::vector<std::filesystem::path> m_folderPaths;
    std::vector<ImageRecord> m_records;
    Gtk::Widget* m_highlightedRow{nullptr};
};

} // namespace dupli::gui
