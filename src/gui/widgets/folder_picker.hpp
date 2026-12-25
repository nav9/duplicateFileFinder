#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtkmm.h>

#include "core/filesystem/folder_selection.hpp"
#include "core/logging/rotating_file_logger.hpp"

namespace dupli {

struct FolderPickerTestAccess;

namespace gui {

// Reusable page section that lets the user choose one or more folders.
//
// The same FolderSelection model receives folders from all input methods:
//   - the file chooser opened by "Browse folders..."
//   - folders dragged from a file manager onto the drop area
//   - addFolders(), for code paths such as restoring a saved selection
//
// Removing a row updates the model, the list and the empty state together.
class FolderPicker final : public Gtk::Box {
public:
    FolderPicker(Gtk::Window& parent, FolderSelection& selection,
                 RotatingFileLogger& logger);
    ~FolderPicker() override;

    FolderPicker(const FolderPicker&) = delete;
    FolderPicker& operator=(const FolderPicker&) = delete;
    FolderPicker(FolderPicker&&) = delete;
    FolderPicker& operator=(FolderPicker&&) = delete;

    // Adds folders through the same validation, feedback and logging path as
    // the browser and drag-and-drop. The source is a short label for the log.
    FolderSelection::AddSummary addFolders(
        const std::vector<std::filesystem::path>& folders, std::string_view source);

    // Replaces the selected folders. Used when a saved workspace is restored.
    // Returns false when one or more folders are no longer valid directories.
    bool setFolders(const std::vector<std::filesystem::path>& folders);

    // Called after the selected folders change (add, remove or restore).
    void setOnSelectionChanged(std::function<void()> handler);

    // Changes the title and the description text of the picker section.
    void setTexts(const std::string& title, const std::string& description);

private:
    friend struct dupli::FolderPickerTestAccess;

    struct FolderRow final {
        Gtk::ListBoxRow* row{nullptr};
        Gtk::Label* pathLabel{nullptr};
        Gtk::Button* removeButton{nullptr};
        std::filesystem::path folder;
    };

    void buildLayout();
    void configureDragAndDrop();
    void openFolderDialog();
    void onFolderDialogResponse(int responseId);
    void onRemoveClicked(const std::filesystem::path& folder);

    FolderSelection::AddSummary handleIncomingFolders(
        const std::vector<std::filesystem::path>& folders, std::string_view source,
        std::size_t invalidItems);
    void notifySelectionChanged();
    void refreshFolderList();
    void scheduleListRefresh();
    void updateEmptyState();
    void showFeedback(const std::string& message);
    [[nodiscard]] static std::string formatSummary(
        const FolderSelection::AddSummary& summary, std::size_t invalidItems);

#if DUPLI_GTKMM_MAJOR >= 4
    bool onGtk4Drop(const Glib::ValueBase& value);
#else
    bool onDragMotion(const Glib::RefPtr<Gdk::DragContext>& context, guint time);
    void onDragLeave();
    void onDragDataReceived(const Glib::RefPtr<Gdk::DragContext>& context,
                            const Gtk::SelectionData& selectionData, guint time);
    void setDropHighlight(bool highlighted);
#endif

    Gtk::Window& m_parent;
    FolderSelection& m_selection;
    RotatingFileLogger& m_logger;
    std::function<void()> m_onSelectionChanged;
    std::vector<FolderRow> m_rows;
    // Last folder chosen by the user. The next browse dialog opens in its
    // parent folder.
    std::filesystem::path m_lastFolder;

#if DUPLI_GTKMM_MAJOR >= 4
    Glib::RefPtr<Gtk::DropTarget> m_dropTarget;
    Gtk::Box m_dropArea;
#else
    Gtk::EventBox m_dropArea;
#endif
    Gtk::Box m_dropContent;
    Gtk::Label m_pageTitle;
    Gtk::Label m_pageDescription;
    Gtk::Label m_dropTitle;
    Gtk::Label m_dropHint;
    Gtk::Button m_browseButton;
    Gtk::Label m_sectionTitle;
    Gtk::Label m_emptyLabel;
    Gtk::ListBox m_folderList;
    Gtk::ScrolledWindow m_folderScroll;
    Gtk::Label m_feedbackLabel;

    // Declared last so an open dialog is destroyed before the widgets that
    // its response handler can touch.
    std::unique_ptr<Gtk::FileChooserDialog> m_dialog;
    sigc::connection m_refreshConnection;
    bool m_refreshPending{false};
};

} // namespace gui
} // namespace dupli
