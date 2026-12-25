#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

#include <gtkmm.h>

#include "core/image_hash/image_hash.hpp"
#include "core/logging/rotating_file_logger.hpp"

namespace dupli::gui {

// Shows one column for each searched image folder. Each column lists the
// folders that contain images with a perceptual hash match but a different
// BLAKE3 hash. Those folder rows show a thumbnail preview of each image.
class ImageResultsView final : public Gtk::Box {
public:
    explicit ImageResultsView(RotatingFileLogger& logger);
    ~ImageResultsView() override;

    ImageResultsView(const ImageResultsView&) = delete;
    ImageResultsView& operator=(const ImageResultsView&) = delete;
    ImageResultsView(ImageResultsView&&) = delete;
    ImageResultsView& operator=(ImageResultsView&&) = delete;

    // Builds the columns from the folders and the image scan result. Only
    // records with perceptualMatchOnly are shown.
    void setResults(const std::vector<std::filesystem::path>& roots,
                    const ImageScanResult& result);
    void clear();

    // Accessors used by tests and by the page feedback.
    [[nodiscard]] std::size_t thumbnailCount() const noexcept { return m_thumbnailCount; }
    [[nodiscard]] std::size_t folderRowCount() const noexcept { return m_folderRowCount; }
    [[nodiscard]] const std::vector<std::filesystem::path>& thumbnailPaths() const noexcept {
        return m_thumbnailPaths;
    }
    [[nodiscard]] const std::vector<std::filesystem::path>& folderPaths() const noexcept {
        return m_folderPaths;
    }

private:
    void addColumn(const std::filesystem::path& root, std::size_t index,
                   const ImageScanResult& result);
    Gtk::Box& addFolderRow(const std::filesystem::path& folder,
                           const std::vector<std::filesystem::path>& images);
    Gtk::Widget& makeThumbnail(const std::filesystem::path& image);

    RotatingFileLogger& m_logger;
    Gtk::ScrolledWindow m_scroll;
    Gtk::Box m_columnsBox;
    std::size_t m_thumbnailCount{0U};
    std::size_t m_folderRowCount{0U};
    std::vector<std::filesystem::path> m_thumbnailPaths;
    std::vector<std::filesystem::path> m_folderPaths;
};

} // namespace dupli::gui
