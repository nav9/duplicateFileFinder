#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtkmm.h>

#include "core/logging/rotating_file_logger.hpp"

namespace dupli::gui {

// Input screen for the unique sentence search. The user can drop text files,
// browse for text files, or paste text into one or more multiline text fields.
// Pasted text longer than dupli::kMaxPastedLines lines is shortened and the
// field shows a warning with the original line count.
class SentenceInputPanel final : public Gtk::Box {
public:
    struct AddFilesSummary final {
        std::size_t added{0U};
        std::size_t alreadySelected{0U};
        std::size_t rejected{0U};
    };

    explicit SentenceInputPanel(RotatingFileLogger& logger);
    ~SentenceInputPanel() override;

    SentenceInputPanel(const SentenceInputPanel&) = delete;
    SentenceInputPanel& operator=(const SentenceInputPanel&) = delete;
    SentenceInputPanel(SentenceInputPanel&&) = delete;
    SentenceInputPanel& operator=(SentenceInputPanel&&) = delete;

    // Adds text files through validation, removal of duplicates and logging.
    AddFilesSummary addFiles(const std::vector<std::filesystem::path>& files,
                             std::string_view source);

    // Returns the texts of the selected files in order, then every non-empty
    // pasted text field in order. Read errors are added to errors and the
    // failed paths are added to failedFiles.
    [[nodiscard]] std::vector<std::string> collectSourceTexts(
        std::vector<std::string>* errors = nullptr,
        std::vector<std::filesystem::path>* failedFiles = nullptr);

    [[nodiscard]] std::size_t fileCount() const noexcept;
    // True when at least one text file or a non-empty pasted text exists.
    [[nodiscard]] bool hasContent() const;
    [[nodiscard]] std::vector<std::filesystem::path> selectedFiles() const;
    [[nodiscard]] std::size_t pasteFieldCount() const noexcept;
    [[nodiscard]] Gtk::TextView& pasteTextView(std::size_t index);
    [[nodiscard]] Gtk::Label& pasteWarning(std::size_t index);
    [[nodiscard]] Gtk::Label& description();
    [[nodiscard]] Gtk::Label& feedbackLabel();
    [[nodiscard]] Gtk::Button& browseButton();
    [[nodiscard]] Gtk::Button& addTextFieldButton();
    // Row with the page title. The parent page adds its Proceed button at the right.
    [[nodiscard]] Gtk::Box& titleRow();
    // Called when files or pasted text are added or removed.
    void setOnContentChanged(std::function<void()> callback);

    // Shows a short message below the sources. Used by the parent page.
    void showFeedback(const std::string& message);

private:
    struct FileRow final {
        Gtk::Box* box{nullptr};
        std::filesystem::path path;
    };

    struct PasteField final {
        Gtk::Box* box{nullptr};
        Gtk::Label* title{nullptr};
        Gtk::Button* removeButton{nullptr};
        Gtk::TextView* view{nullptr};
        Gtk::Label* warning{nullptr};
    };

    void buildLayout();
    void configureDragAndDrop();
    void refreshFileList();
    void updateEmptyState();
    void addPasteField();
    void removePasteField(Gtk::Box* box);
    void updatePasteFieldTitles();
    void onPasteChanged(Gtk::TextView* view, Gtk::Label* warning);
    void notifyContentChanged();
    void openFileDialog();
    void onFileDialogResponse(int responseId);
    [[nodiscard]] static std::string formatSummary(const AddFilesSummary& summary);

#if DUPLI_GTKMM_MAJOR >= 4
    bool onGtk4Drop(const Glib::ValueBase& value);
#else
    bool onDragMotion(const Glib::RefPtr<Gdk::DragContext>& context, guint time);
    void onDragLeave();
    void onDragDataReceived(const Glib::RefPtr<Gdk::DragContext>& context,
                            const Gtk::SelectionData& selectionData, guint time);
    void setDropHighlight(bool highlighted);
#endif

    RotatingFileLogger& m_logger;
    std::vector<FileRow> m_fileRows;
    std::vector<std::filesystem::path> m_files;
    std::vector<PasteField> m_pasteFields;
    std::function<void()> m_onContentChanged;
    bool m_updatingPasteText{false};

#if DUPLI_GTKMM_MAJOR >= 4
    Glib::RefPtr<Gtk::DropTarget> m_dropTarget;
    Gtk::Box m_dropArea;
#else
    Gtk::EventBox m_dropArea;
#endif
    Gtk::Box m_dropContent;
    Gtk::Box m_titleRow;
    Gtk::Label m_pageTitle;
    Gtk::Label m_pageDescription;
    Gtk::Label m_dropTitle;
    Gtk::Label m_dropHint;
    Gtk::Button m_browseButton;
    Gtk::Label m_filesSectionTitle;
    Gtk::Label m_emptyLabel;
    Gtk::Box m_fileList;
    Gtk::ScrolledWindow m_fileScroll;
    Gtk::Label m_pasteSectionTitle;
    Gtk::Label m_pasteHint;
    Gtk::Box m_pasteBox;
    Gtk::Button m_addTextFieldButton;
    Gtk::Label m_feedbackLabel;

    // Declared last so an open dialog is destroyed before the widgets that
    // its response handler can touch.
    std::unique_ptr<Gtk::FileChooserDialog> m_dialog;
};

} // namespace dupli::gui
