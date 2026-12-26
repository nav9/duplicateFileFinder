#include "gui/widgets/sentence_input.hpp"

#include <algorithm>
#include <exception>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include "core/app/safe_action.hpp"
#include "core/sentences/sentence_processor.hpp"
#include "gui/folder_drop.hpp"
#include "gui/gtk_helpers.hpp"

#if DUPLI_GTKMM_MAJOR >= 4
#include <gdk/gdk.h>
#endif

namespace dupli::gui {
namespace {

std::string displayPath(const std::filesystem::path& file) {
    try {
        return Glib::filename_display_name(file.string()).raw();
    } catch (const std::exception&) {
        return file.string();
    }
}

std::string normalizedKey(const std::filesystem::path& file) {
    return file.lexically_normal().string();
}

Gtk::Button& makeSmallIconButton(const Glib::ustring& iconName, const Glib::ustring& tooltip,
                                 const Glib::ustring& cssClass) {
    auto& button = makeManaged<Gtk::Button>();
    addCssClass(button, "small-button");
    addCssClass(button, cssClass);
    button.set_tooltip_text(tooltip);
    auto& image = makeManaged<Gtk::Image>();
#if DUPLI_GTKMM_MAJOR >= 4
    image.set_from_icon_name(iconName);
    image.set_pixel_size(12);
    button.set_child(image);
#else
    image.set_from_icon_name(iconName, Gtk::ICON_SIZE_MENU);
    image.set_pixel_size(12);
    button.set_image(image);
    button.set_always_show_image(true);
#endif
    return button;
}

std::string pluralCount(std::size_t count, const char* singular, const char* plural) {
    return std::to_string(count) + " " + (count == 1U ? singular : plural);
}

} // namespace

SentenceInputPanel::SentenceInputPanel(RotatingFileLogger& logger) : m_logger(logger) {
    set_orientation(kOrientationVertical);
    set_spacing(6);
    applyPageMargins(*this);
    set_hexpand(true);
    set_vexpand(true);

    buildLayout();
    configureDragAndDrop();
    addPasteField();
    updateEmptyState();
}

SentenceInputPanel::~SentenceInputPanel() = default;

void SentenceInputPanel::buildLayout() {
    m_pageTitle.set_text("Find unique sentences");
    m_pageTitle.set_xalign(0.0F);
    addCssClass(m_pageTitle, "page-title");

    m_pageDescription.set_text(
        "Drop text files here, browse for text files, or paste text into one or more text "
        "fields. Click Proceed in the top bar to collect the unique sentences.");
    m_pageDescription.set_xalign(0.0F);
    m_pageDescription.set_line_wrap(true);
    m_pageDescription.set_max_width_chars(95);
    addCssClass(m_pageDescription, "page-description");

    m_titleRow.set_orientation(kOrientationHorizontal);
    m_titleRow.set_spacing(6);
    appendToBox(m_titleRow, m_pageTitle, true);
    appendToBox(*this, m_titleRow);
    appendToBox(*this, m_pageDescription);

    addCssClass(m_dropArea, "drop-zone");
    m_dropArea.set_hexpand(true);
    m_dropArea.set_size_request(-1, 84);
#if DUPLI_GTKMM_MAJOR < 4
    m_dropArea.set_visible_window(true);
    m_dropArea.set_above_child(false);
#endif

    m_dropContent.set_orientation(kOrientationVertical);
    m_dropContent.set_spacing(3);
    m_dropContent.set_halign(kAlignCenter);
    m_dropContent.set_valign(kAlignCenter);
    m_dropContent.set_margin_start(10);
    m_dropContent.set_margin_end(10);
    m_dropContent.set_margin_top(6);
    m_dropContent.set_margin_bottom(6);

    m_dropTitle.set_text("Drop text files here");
    m_dropTitle.set_halign(kAlignCenter);
    addCssClass(m_dropTitle, "drop-zone-title");

    m_dropHint.set_text("Drag one or more text files from your file manager.");
    m_dropHint.set_halign(kAlignCenter);
    m_dropHint.set_justify(kJustifyCenter);
    m_dropHint.set_line_wrap(true);
    m_dropHint.set_max_width_chars(64);
    addCssClass(m_dropHint, "drop-zone-hint");

    m_browseButton.set_label("Browse text files...");
    m_browseButton.set_halign(kAlignCenter);
    m_browseButton.set_size_request(150, 28);
    addCssClass(m_browseButton, "browse-button");
    m_browseButton.signal_clicked().connect([this] {
        runSafely("open text file browser", m_logger, [this] { openFileDialog(); });
    });

    appendToBox(m_dropContent, m_dropTitle);
    appendToBox(m_dropContent, m_dropHint);
    appendToBox(m_dropContent, m_browseButton);
#if DUPLI_GTKMM_MAJOR >= 4
    m_dropArea.append(m_dropContent);
#else
    m_dropArea.add(m_dropContent);
#endif
    appendToBox(*this, m_dropArea);

    m_filesSectionTitle.set_text("Selected text files");
    m_filesSectionTitle.set_xalign(0.0F);
    addCssClass(m_filesSectionTitle, "section-title");
    appendToBox(*this, m_filesSectionTitle);

    m_emptyLabel.set_text("No text files selected yet.");
    m_emptyLabel.set_xalign(0.0F);
    addCssClass(m_emptyLabel, "empty-label");
    setInitiallyHidden(m_emptyLabel);
    appendToBox(*this, m_emptyLabel);

    m_fileList.set_orientation(kOrientationVertical);
    m_fileList.set_spacing(1);
    addCssClass(m_fileList, "sentence-file-list");
    m_fileScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    m_fileScroll.set_overlay_scrolling(false);
    m_fileScroll.set_hexpand(true);
    m_fileScroll.set_vexpand(false);
    m_fileScroll.set_min_content_height(64);
#if DUPLI_GTKMM_MAJOR >= 4
    m_fileScroll.set_child(m_fileList);
#else
    m_fileScroll.add(m_fileList);
#endif
    setInitiallyHidden(m_fileScroll);
    appendToBox(*this, m_fileScroll);

    m_pasteSectionTitle.set_text("Pasted text");
    m_pasteSectionTitle.set_xalign(0.0F);
    addCssClass(m_pasteSectionTitle, "section-title");
    appendToBox(*this, m_pasteSectionTitle);

    m_pasteHint.set_text("Text longer than " + std::to_string(kMaxPastedLines) +
                         " lines is shortened. Add more text fields to paste more text.");
    m_pasteHint.set_xalign(0.0F);
    m_pasteHint.set_line_wrap(true);
    m_pasteHint.set_max_width_chars(95);
    addCssClass(m_pasteHint, "page-description");
    appendToBox(*this, m_pasteHint);

    m_pasteBox.set_orientation(kOrientationVertical);
    m_pasteBox.set_spacing(5);
    appendToBox(*this, m_pasteBox);

    m_addTextFieldButton.set_label("Add text field");
    m_addTextFieldButton.set_halign(kAlignEnd);
    addCssClass(m_addTextFieldButton, "browse-button");
    m_addTextFieldButton.set_tooltip_text("Add another multiline text field to paste text");
    m_addTextFieldButton.signal_clicked().connect([this] {
        runSafely("add paste text field", m_logger, [this] { addPasteField(); });
    });
    appendToBox(*this, m_addTextFieldButton);

    m_feedbackLabel.set_xalign(0.0F);
    m_feedbackLabel.set_line_wrap(true);
    m_feedbackLabel.set_max_width_chars(95);
    addCssClass(m_feedbackLabel, "feedback-label");
    setInitiallyHidden(m_feedbackLabel);
    appendToBox(*this, m_feedbackLabel);
}

void SentenceInputPanel::configureDragAndDrop() {
#if DUPLI_GTKMM_MAJOR >= 4
    m_dropTarget = Gtk::DropTarget::create(GDK_TYPE_FILE_LIST, Gdk::DragAction::COPY);
    m_dropTarget->signal_drop().connect(
        [this](const Glib::ValueBase& value, double, double) {
            return onGtk4Drop(value);
        },
        false);
    m_dropArea.add_controller(m_dropTarget);
#else
    const std::vector<Gtk::TargetEntry> targets{Gtk::TargetEntry("text/uri-list")};
    m_dropArea.drag_dest_set(targets, Gtk::DEST_DEFAULT_ALL, Gdk::ACTION_COPY);
    m_dropArea.signal_drag_motion().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>& context, int, int, guint time) {
            return onDragMotion(context, time);
        });
    m_dropArea.signal_drag_leave().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>&, guint) { onDragLeave(); });
    m_dropArea.signal_drag_data_received().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>& context, int, int,
               const Gtk::SelectionData& selectionData, guint, guint time) {
            onDragDataReceived(context, selectionData, time);
        });
#endif
}

SentenceInputPanel::AddFilesSummary SentenceInputPanel::addFiles(
    const std::vector<std::filesystem::path>& files, std::string_view source) {
    AddFilesSummary summary;
    std::set<std::string> known;
    for (const std::filesystem::path& file : m_files) {
        known.insert(normalizedKey(file));
    }

    for (const std::filesystem::path& file : files) {
        std::error_code error;
        if (file.empty() || !std::filesystem::is_regular_file(file, error) || error) {
            ++summary.rejected;
            continue;
        }
        const std::string key = normalizedKey(file);
        if (known.find(key) != known.end()) {
            ++summary.alreadySelected;
            continue;
        }
        known.insert(key);
        m_files.push_back(file);
        ++summary.added;
    }

    if (summary.added > 0U) {
        refreshFileList();
    }
    showFeedback(formatSummary(summary));
    m_logger.info("Unique sentence files (" + std::string(source) + "): added " +
                  std::to_string(summary.added) + ", already selected " +
                  std::to_string(summary.alreadySelected) + ", rejected " +
                  std::to_string(summary.rejected));
    return summary;
}

std::vector<std::string> SentenceInputPanel::collectSourceTexts(
    std::vector<std::string>* errors, std::vector<std::filesystem::path>* failedFiles) {
    std::vector<std::string> texts;
    for (const std::filesystem::path& file : m_files) {
        std::string text;
        std::string error;
        if (!readTextFile(file, text, error)) {
            const std::string message = "Could not read " + file.string() + ": " + error;
            if (errors != nullptr) {
                errors->push_back(message);
            }
            if (failedFiles != nullptr) {
                failedFiles->push_back(file);
            }
            m_logger.warning("Unique sentence file read failed: " + message);
            continue;
        }
        texts.push_back(std::move(text));
    }
    for (const PasteField& field : m_pasteFields) {
        if (field.view == nullptr) {
            continue;
        }
        std::string text = field.view->get_buffer()->get_text().raw();
        if (!text.empty()) {
            texts.push_back(std::move(text));
        }
    }
    return texts;
}

std::size_t SentenceInputPanel::fileCount() const noexcept {
    return m_files.size();
}

std::vector<std::filesystem::path> SentenceInputPanel::selectedFiles() const {
    return m_files;
}

bool SentenceInputPanel::hasContent() const {
    if (!m_files.empty()) {
        return true;
    }
    for (const PasteField& field : m_pasteFields) {
        if (field.view != nullptr && !field.view->get_buffer()->get_text().empty()) {
            return true;
        }
    }
    return false;
}

std::size_t SentenceInputPanel::pasteFieldCount() const noexcept {
    return m_pasteFields.size();
}

Gtk::TextView& SentenceInputPanel::pasteTextView(std::size_t index) {
    if (index >= m_pasteFields.size()) {
        throw std::out_of_range("Paste text field index is out of range");
    }
    return *m_pasteFields[index].view;
}

Gtk::Label& SentenceInputPanel::pasteWarning(std::size_t index) {
    if (index >= m_pasteFields.size()) {
        throw std::out_of_range("Paste text field index is out of range");
    }
    return *m_pasteFields[index].warning;
}

Gtk::Label& SentenceInputPanel::description() {
    return m_pageDescription;
}

Gtk::Label& SentenceInputPanel::feedbackLabel() {
    return m_feedbackLabel;
}

Gtk::Button& SentenceInputPanel::browseButton() {
    return m_browseButton;
}

Gtk::Button& SentenceInputPanel::addTextFieldButton() {
    return m_addTextFieldButton;
}

Gtk::Box& SentenceInputPanel::titleRow() {
    return m_titleRow;
}

void SentenceInputPanel::setOnContentChanged(std::function<void()> callback) {
    m_onContentChanged = std::move(callback);
}

void SentenceInputPanel::notifyContentChanged() {
    if (m_onContentChanged) {
        m_onContentChanged();
    }
}

void SentenceInputPanel::showFeedback(const std::string& message) {
    m_feedbackLabel.set_text(message);
    m_feedbackLabel.set_visible(!message.empty());
}

void SentenceInputPanel::refreshFileList() {
    for (FileRow& row : m_fileRows) {
        if (row.box != nullptr) {
            m_fileList.remove(*row.box);
        }
    }
    m_fileRows.clear();

    for (const std::filesystem::path& file : m_files) {
        auto& rowBox = makeManaged<Gtk::Box>();
        rowBox.set_orientation(kOrientationHorizontal);
        rowBox.set_spacing(4);
        addCssClass(rowBox, "sentence-file-row");

        auto& label = makeManaged<Gtk::Label>();
        label.set_text(displayPath(file));
        label.set_xalign(0.0F);
        label.set_ellipsize(kEllipsizeMiddle);
        label.set_hexpand(true);
        label.set_tooltip_text(file.string());
        addCssClass(label, "sentence-file-path");

        Gtk::Button& removeButton =
            makeSmallIconButton("list-remove", "Remove " + file.string(), "sentence-file-remove");
        removeButton.signal_clicked().connect([this, file] {
            m_files.erase(std::remove(m_files.begin(), m_files.end(), file), m_files.end());
            refreshFileList();
            showFeedback("Removed text file: " + displayPath(file));
            m_logger.info("Removed unique sentence text file: " + file.string());
        });

        appendToBox(rowBox, label, true);
        appendToBox(rowBox, removeButton);
        appendToBox(m_fileList, rowBox);
        m_fileRows.push_back(FileRow{&rowBox, file});
    }
    showWidgetTree(m_fileList);
    updateEmptyState();
    notifyContentChanged();
}

void SentenceInputPanel::updateEmptyState() {
    const bool empty = m_files.empty();
    m_emptyLabel.set_visible(empty);
    m_fileScroll.set_visible(!empty);
}

void SentenceInputPanel::addPasteField() {
    auto& box = makeManaged<Gtk::Box>();
    box.set_orientation(kOrientationVertical);
    box.set_spacing(2);
    addCssClass(box, "paste-field");

    auto& header = makeManaged<Gtk::Box>();
    header.set_orientation(kOrientationHorizontal);
    header.set_spacing(4);

    auto& title = makeManaged<Gtk::Label>();
    title.set_xalign(0.0F);
    title.set_hexpand(true);
    addCssClass(title, "paste-field-title");

    Gtk::Button& removeButton =
        makeSmallIconButton("list-remove", "Remove this text field", "paste-remove-button");
    removeButton.signal_clicked().connect([this, &box] { removePasteField(&box); });

    appendToBox(header, title, true);
    appendToBox(header, removeButton);
    appendToBox(box, header);

    auto& scroll = makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    scroll.set_overlay_scrolling(false);
    scroll.set_hexpand(true);
    scroll.set_min_content_height(92);
    addCssClass(scroll, "paste-field-scroll");

    auto& view = makeManaged<Gtk::TextView>();
    view.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
    view.set_left_margin(6);
    view.set_right_margin(6);
    view.set_top_margin(4);
    view.set_bottom_margin(4);
    view.set_size_request(-1, 84);
    addCssClass(view, "paste-text-view");
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(view);
#else
    scroll.add(view);
#endif
    appendToBox(box, scroll);

    auto& warning = makeManaged<Gtk::Label>();
    warning.set_xalign(0.0F);
    warning.set_line_wrap(true);
    warning.set_max_width_chars(95);
    addCssClass(warning, "paste-warning");
    setInitiallyHidden(warning);
    appendToBox(box, warning);

    Gtk::TextView* viewPtr = &view;
    Gtk::Label* warningPtr = &warning;
    view.get_buffer()->signal_changed().connect(
        [this, viewPtr, warningPtr] { onPasteChanged(viewPtr, warningPtr); });

    appendToBox(m_pasteBox, box);
    m_pasteFields.push_back(PasteField{&box, &title, &removeButton, &view, &warning});
    updatePasteFieldTitles();
    showWidgetTree(box);
}

void SentenceInputPanel::removePasteField(Gtk::Box* box) {
    if (box == nullptr || m_pasteFields.size() <= 1U) {
        return;
    }
    const auto it = std::find_if(m_pasteFields.begin(), m_pasteFields.end(),
                                 [box](const PasteField& field) { return field.box == box; });
    if (it == m_pasteFields.end()) {
        return;
    }
    m_pasteBox.remove(*box);
    m_pasteFields.erase(it);
    updatePasteFieldTitles();
    notifyContentChanged();
    showFeedback("Removed a text field.");
    m_logger.info("Removed unique sentence paste text field");
}

void SentenceInputPanel::updatePasteFieldTitles() {
    for (std::size_t index = 0U; index < m_pasteFields.size(); ++index) {
        PasteField& field = m_pasteFields[index];
        if (field.title != nullptr) {
            field.title->set_text("Pasted text " + std::to_string(index + 1U));
        }
        if (field.removeButton != nullptr) {
            field.removeButton->set_visible(index > 0U);
        }
    }
}

void SentenceInputPanel::onPasteChanged(Gtk::TextView* view, Gtk::Label* warning) {
    if (m_updatingPasteText || view == nullptr || warning == nullptr) {
        return;
    }
    const Glib::RefPtr<Gtk::TextBuffer> buffer = view->get_buffer();
    const PastedTextResult limited = limitPastedText(buffer->get_text().raw());
    if (!limited.truncated) {
        warning->set_text("");
        warning->set_visible(false);
        notifyContentChanged();
        return;
    }

    m_updatingPasteText = true;
    buffer->set_text(limited.text);
    m_updatingPasteText = false;
    notifyContentChanged();

    std::ostringstream message;
    message << "Pasted text has " << limited.totalLines << " lines. Only " << limited.usedLines
            << " lines were used without truncation. To use the full text, paste it into a file "
               "and load the file.";
    warning->set_text(message.str());
    warning->set_visible(true);
    m_logger.warning("Pasted text truncated from " + std::to_string(limited.totalLines) +
                     " lines to " + std::to_string(limited.usedLines) + " lines");
}

void SentenceInputPanel::openFileDialog() {
    m_dialog = std::make_unique<Gtk::FileChooserDialog>(
        *dynamic_cast<Gtk::Window*>(get_toplevel()), "Choose text files", kFileChooserOpen);
    m_dialog->set_modal(true);
    m_dialog->set_select_multiple(true);
    m_dialog->add_button("Cancel", Gtk::RESPONSE_CANCEL);
    m_dialog->add_button("Add files", Gtk::RESPONSE_ACCEPT);
    m_dialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("Text files");
    filter->add_pattern("*.txt");
    filter->add_pattern("*.text");
    filter->add_pattern("*.md");
    filter->add_pattern("*.log");
    m_dialog->add_filter(filter);
    m_dialog->signal_response().connect(
        [this](int responseId) { onFileDialogResponse(responseId); });

    m_logger.info("Text file browser opened");
    showDialog(*m_dialog);
}

void SentenceInputPanel::onFileDialogResponse(int responseId) {
    if (!m_dialog) {
        return;
    }
    hideWindow(*m_dialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Text file selection (browse): cancelled");
        return;
    }

    std::vector<std::filesystem::path> files;
#if DUPLI_GTKMM_MAJOR >= 4
    for (const auto& file : m_dialog->get_files2()) {
        if (!file) {
            continue;
        }
        const std::string path = file->get_path();
        if (!path.empty()) {
            files.emplace_back(path);
        }
    }
#else
    for (const std::string& filename : m_dialog->get_filenames()) {
        if (!filename.empty()) {
            files.emplace_back(filename);
        }
    }
#endif
    if (files.empty()) {
        m_logger.info("Text file selection (browse): no files selected");
        showFeedback("No text files were selected.");
        return;
    }
    static_cast<void>(addFiles(files, "browse"));
}

std::string SentenceInputPanel::formatSummary(const AddFilesSummary& summary) {
    std::string message;
    if (summary.added > 0U) {
        message = "Added " + pluralCount(summary.added, "text file", "text files") + ".";
    }
    if (summary.alreadySelected > 0U) {
        if (!message.empty()) {
            message += " ";
        }
        message += "Skipped " + pluralCount(summary.alreadySelected, "already selected file",
                                            "already selected files") + ".";
    }
    if (summary.rejected > 0U) {
        if (!message.empty()) {
            message += " ";
        }
        message += "Skipped " + pluralCount(summary.rejected, "item", "items") +
                   " because it is not a text file.";
    }
    if (message.empty()) {
        return "No text files were added.";
    }
    return message;
}

#if DUPLI_GTKMM_MAJOR >= 4

bool SentenceInputPanel::onGtk4Drop(const Glib::ValueBase& value) {
    if (!G_VALUE_HOLDS(value.gobj(), GDK_TYPE_FILE_LIST)) {
        return false;
    }
    auto* fileList = static_cast<GdkFileList*>(g_value_get_boxed(value.gobj()));
    if (fileList == nullptr) {
        return false;
    }
    std::vector<std::filesystem::path> paths;
    GSList* files = gdk_file_list_get_files(fileList);
    for (GSList* item = files; item != nullptr; item = item->next) {
        auto* file = G_FILE(item->data);
        char* localPath = file != nullptr ? g_file_get_path(file) : nullptr;
        if (localPath != nullptr) {
            paths.emplace_back(localPath);
            g_free(localPath);
        }
    }
    g_slist_free(files);
    static_cast<void>(addFiles(paths, "drag-and-drop"));
    return true;
}

#else

bool SentenceInputPanel::onDragMotion(const Glib::RefPtr<Gdk::DragContext>& context,
                                      guint time) {
    setDropHighlight(true);
    context->drag_status(Gdk::ACTION_COPY, time);
    return true;
}

void SentenceInputPanel::onDragLeave() {
    setDropHighlight(false);
}

void SentenceInputPanel::onDragDataReceived(const Glib::RefPtr<Gdk::DragContext>& context,
                                            const Gtk::SelectionData& selectionData,
                                            guint time) {
    setDropHighlight(false);
    try {
        std::vector<std::string> uris;
        for (const Glib::ustring& uri : selectionData.get_uris()) {
            uris.emplace_back(uri.raw());
        }
        const DroppedPaths dropped = pathsFromUriList(uris);
        static_cast<void>(addFiles(dropped.paths, "drag-and-drop"));
        if (dropped.rejectedUris > 0U) {
            showFeedback("Skipped " + std::to_string(dropped.rejectedUris) +
                         " dropped item(s) that are not local files.");
        }
        context->drag_finish(!dropped.paths.empty(), false, time);
    } catch (const std::exception& exception) {
        m_logger.error(std::string("Action failed (handle dropped text files): ") +
                       exception.what());
        showFeedback("Could not read the dropped items.");
        context->drag_finish(false, false, time);
    } catch (...) {
        m_logger.error("Action failed (handle dropped text files): unknown error");
        showFeedback("Could not read the dropped items.");
        context->drag_finish(false, false, time);
    }
}

void SentenceInputPanel::setDropHighlight(bool highlighted) {
    if (highlighted) {
        addCssClass(m_dropArea, "drop-zone-active");
    } else {
        removeCssClass(m_dropArea, "drop-zone-active");
    }
}

#endif

} // namespace dupli::gui
