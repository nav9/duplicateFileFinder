#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <gtkmm.h>

#include "core/logging/rotating_file_logger.hpp"
#include "core/scan/duplicate_scanner.hpp"

namespace dupli::gui {

// Shows the duplicate search results as tabs, one tab for each searched folder.
// Each tab shows the folder hierarchy with folder icons, expanders, a checkbox
// for each folder, duplicate and unique file counts and a thin View button.
// The View button shows the files of the folder as an icon grid with duplicate
// files first. Duplicate files have a checkbox too. A double click on a
// duplicate file opens the file preview modal with its duplicate copies.
class ResultsView final : public Gtk::Box {
public:
    explicit ResultsView(RotatingFileLogger& logger);
    ~ResultsView() override;

    ResultsView(const ResultsView&) = delete;
    ResultsView& operator=(const ResultsView&) = delete;
    ResultsView(ResultsView&&) = delete;
    ResultsView& operator=(ResultsView&&) = delete;

    struct ColumnCounts final {
        std::filesystem::path root;
        std::uint64_t duplicateFiles{0};
        std::uint64_t uniqueFiles{0};
    };

    // Builds the tabs from the searched folders and the scan records.
    void setResults(const std::vector<std::filesystem::path>& roots,
                    const std::vector<ScanRecord>& records);
    void clear();

    // Duplicate and unique file counts for each searched folder.
    [[nodiscard]] std::vector<ColumnCounts> columnCounts() const;

    // Hex BLAKE3 hashes of files that the user excluded from de-duplication
    // with the folder or file checkboxes.
    [[nodiscard]] std::vector<std::string> excludedHashHex() const;

    // The modal that previews a file and its duplicate copies, or nullptr.
    [[nodiscard]] Gtk::Dialog* previewDialog() const;

    // Opens the preview modal for one file. Used by the double click handler
    // and by tests.
    void openPreviewFor(const std::filesystem::path& file);

    [[nodiscard]] std::size_t tabCount() const;
    [[nodiscard]] std::size_t folderRowCount() const;
    [[nodiscard]] std::size_t fileItemCount() const;
    [[nodiscard]] std::vector<std::filesystem::path> visibleFilePaths() const;
    [[nodiscard]] std::size_t uncheckedFolderCount() const;
    [[nodiscard]] std::size_t uncheckedFileCount() const;

    // Protected (atomic) folders shown in the section below the duplicate
    // results, and the complete duplicate folders that the user chose to move
    // as one unit. The list is empty until the user ticks such a folder.
    [[nodiscard]] std::size_t atomicUnitCount() const;
    [[nodiscard]] bool isAtomicSectionVisible() const;
    [[nodiscard]] std::vector<std::filesystem::path> selectedAtomicFolderMoves() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dupli::gui
