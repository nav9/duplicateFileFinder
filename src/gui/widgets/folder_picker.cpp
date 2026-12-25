#include "gui/widgets/folder_picker.hpp"

#include <exception>
#include <string>
#include <utility>

#include "core/app/safe_action.hpp"
#include "gui/folder_drop.hpp"
#include "gui/gtk_helpers.hpp"

#if DUPLI_GTKMM_MAJOR >= 4
#include <gdk/gdk.h>
#include <giomm/file.h>
#endif

namespace dupli::gui {
namespace {

std::string displayFolder(const std::filesystem::path& folder) {
    try {
        return Glib::filename_display_name(folder.string()).raw();
    } catch (const std::exception&) {
        // A path on Unix can contain bytes that are not valid UTF-8. Showing
        // the raw bytes is better than losing the row completely.
        return folder.string();
    }
}

std::string pluralCount(std::size_t count, const char* singular, const char* plural) {
    return std::to_string(count) + " " + (count == 1U ? singular : plural);
}

} // namespace

FolderPicker::FolderPicker(Gtk::Window& parent, FolderSelection& selection,
                           RotatingFileLogger& logger)
    : m_parent(parent), m_selection(selection), m_logger(logger) {
    set_orientation(kOrientationVertical);
    set_spacing(8);
    applyPageMargins(*this);
    set_hexpand(true);
    set_vexpand(false);

    buildLayout();
    configureDragAndDrop();
    refreshFolderList();
}

FolderPicker::~FolderPicker() {
    m_refreshConnection.disconnect();
}

void FolderPicker::buildLayout() {
    m_pageTitle.set_text("Find duplicate files");
    m_pageTitle.set_xalign(0.0F);
    addCssClass(m_pageTitle, "page-title");

    m_pageDescription.set_text(
        "Choose one or more folders where the app should look for duplicate files. "
        "Browse for folders or drag them here.");
    m_pageDescription.set_xalign(0.0F);
    m_pageDescription.set_line_wrap(true);
    m_pageDescription.set_max_width_chars(90);
    addCssClass(m_pageDescription, "page-description");

    appendToBox(*this, m_pageTitle);
    appendToBox(*this, m_pageDescription);

    // Drop area. Browse lives inside it so both input methods are in one place.
    addCssClass(m_dropArea, "drop-zone");
    m_dropArea.set_hexpand(true);
    m_dropArea.set_size_request(-1, 96);
#if DUPLI_GTKMM_MAJOR < 4
    m_dropArea.set_visible_window(true);
    m_dropArea.set_above_child(false);
#endif

    m_dropContent.set_orientation(kOrientationVertical);
    m_dropContent.set_spacing(4);
    m_dropContent.set_halign(kAlignCenter);
    m_dropContent.set_valign(kAlignCenter);
    m_dropContent.set_margin_start(10);
    m_dropContent.set_margin_end(10);
    m_dropContent.set_margin_top(8);
    m_dropContent.set_margin_bottom(8);

    m_dropTitle.set_text("Drop folders here");
    m_dropTitle.set_halign(kAlignCenter);
    addCssClass(m_dropTitle, "drop-zone-title");

    m_dropHint.set_text("Drag one or more folders from your file manager.");
    m_dropHint.set_halign(kAlignCenter);
    m_dropHint.set_justify(kJustifyCenter);
    m_dropHint.set_line_wrap(true);
    m_dropHint.set_max_width_chars(64);
    addCssClass(m_dropHint, "drop-zone-hint");

    m_browseButton.set_label("Browse folders...");
    m_browseButton.set_halign(kAlignCenter);
    m_browseButton.set_size_request(150, 28);
    addCssClass(m_browseButton, "browse-button");
    m_browseButton.signal_clicked().connect([this] {
        runSafely("open folder browser", m_logger, [this] { openFolderDialog(); });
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

    m_sectionTitle.set_text("Selected folders");
    m_sectionTitle.set_xalign(0.0F);
    addCssClass(m_sectionTitle, "section-title");
    appendToBox(*this, m_sectionTitle);

    m_emptyLabel.set_text("No folders selected yet.");
    m_emptyLabel.set_xalign(0.0F);
    addCssClass(m_emptyLabel, "empty-label");
    setInitiallyHidden(m_emptyLabel);
    appendToBox(*this, m_emptyLabel);

    m_folderList.set_selection_mode(kSelectionNone);
    m_folderList.set_hexpand(true);
    m_folderList.set_vexpand(false);
    addCssClass(m_folderList, "folder-list");
#if DUPLI_GTKMM_MAJOR >= 4
    m_folderScroll.set_child(m_folderList);
#else
    m_folderScroll.add(m_folderList);
#endif
    m_folderScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    m_folderScroll.set_hexpand(true);
    // The selected folders area is only as tall as the folder rows need.
    m_folderScroll.set_vexpand(false);
    m_folderScroll.set_min_content_height(0);
    m_folderScroll.set_max_content_height(180);
    setInitiallyHidden(m_folderScroll);
    appendToBox(*this, m_folderScroll, false);

    m_feedbackLabel.set_xalign(0.0F);
    m_feedbackLabel.set_line_wrap(true);
    m_feedbackLabel.set_max_width_chars(90);
    addCssClass(m_feedbackLabel, "feedback-label");
    setInitiallyHidden(m_feedbackLabel);
    appendToBox(*this, m_feedbackLabel);
}

void FolderPicker::configureDragAndDrop() {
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

FolderSelection::AddSummary FolderPicker::addFolders(
    const std::vector<std::filesystem::path>& folders, std::string_view source) {
    return handleIncomingFolders(folders, source, 0U);
}

void FolderPicker::setTexts(const std::string& title, const std::string& description) {
    m_pageTitle.set_text(title);
    m_pageDescription.set_text(description);
}

bool FolderPicker::setFolders(const std::vector<std::filesystem::path>& folders) {
    m_selection.clear();
    const FolderSelection::AddSummary summary = m_selection.addMany(folders);
    if (!m_selection.empty()) {
        m_lastFolder = m_selection.folders().back();
    }
    refreshFolderList();
    if (folders.empty()) {
        m_feedbackLabel.set_visible(false);
    } else if (summary.rejected > 0U || summary.alreadySelected > 0U) {
        showFeedback(formatSummary(summary, 0U));
    } else {
        showFeedback("Restored " + pluralCount(m_selection.size(), "folder", "folders") + ".");
    }
    notifySelectionChanged();
    return summary.rejected == 0U;
}

void FolderPicker::setOnSelectionChanged(std::function<void()> handler) {
    m_onSelectionChanged = std::move(handler);
}

void FolderPicker::notifySelectionChanged() {
    if (m_onSelectionChanged) {
        m_onSelectionChanged();
    }
}

FolderSelection::AddSummary FolderPicker::handleIncomingFolders(
    const std::vector<std::filesystem::path>& folders, std::string_view source,
    std::size_t invalidItems) {
    for (const std::filesystem::path& folder : folders) {
        std::error_code error;
        if (std::filesystem::is_directory(folder, error) && !error) {
            const std::filesystem::path canonical = std::filesystem::weakly_canonical(folder, error);
            m_lastFolder = (error || canonical.empty()) ? folder : canonical;
        }
    }
    const FolderSelection::AddSummary summary = m_selection.addMany(folders);

    if (summary.added > 0U) {
        refreshFolderList();
        notifySelectionChanged();
    }

    m_logger.info("Folder selection (" + std::string(source) + "): added " +
                  std::to_string(summary.added) + ", already selected " +
                  std::to_string(summary.alreadySelected) + ", rejected " +
                  std::to_string(summary.rejected + invalidItems));
    showFeedback(formatSummary(summary, invalidItems));
    return summary;
}

void FolderPicker::refreshFolderList() {
    for (FolderRow& existing : m_rows) {
        if (existing.row != nullptr) {
            m_folderList.remove(*existing.row);
        }
    }
    m_rows.clear();

    for (const std::filesystem::path& folder : m_selection.folders()) {
        auto& row = makeManaged<Gtk::ListBoxRow>();
        row.set_activatable(false);
        row.set_selectable(false);

        auto& content = makeManaged<Gtk::Box>();
        content.set_orientation(kOrientationHorizontal);
        content.set_spacing(8);
        content.set_margin_start(8);
        content.set_margin_end(8);
        content.set_margin_top(4);
        content.set_margin_bottom(4);

        auto& label = makeManaged<Gtk::Label>();
        const std::string display = displayFolder(folder);
        label.set_text(display);
        label.set_ellipsize(kEllipsizeMiddle);
        label.set_xalign(0.0F);
        label.set_hexpand(true);
        label.set_tooltip_text(display);
        addCssClass(label, "folder-path");

        auto& removeButton = makeManaged<Gtk::Button>();
        removeButton.set_label("Remove");
        removeButton.set_valign(kAlignCenter);
        addCssClass(removeButton, "small-button");
        const std::filesystem::path folderCopy = folder;
        removeButton.signal_clicked().connect([this, folderCopy] {
            runSafely("remove selected folder", m_logger,
                      [this, folderCopy] { onRemoveClicked(folderCopy); });
        });

        appendToBox(content, label, true);
        appendToBox(content, removeButton);
        setListBoxRowChild(row, content);
        m_folderList.append(row);
        m_rows.push_back(FolderRow{&row, &label, &removeButton, folder});
    }

    showWidgetTree(m_folderList);
    updateEmptyState();
}

void FolderPicker::updateEmptyState() {
    const bool isEmpty = m_selection.empty();
    m_emptyLabel.set_visible(isEmpty);
    m_folderScroll.set_visible(!isEmpty);
}

void FolderPicker::onRemoveClicked(const std::filesystem::path& folder) {
    if (!m_selection.remove(folder)) {
        showFeedback("That folder is no longer in the list.");
        return;
    }

    m_logger.info("Removed folder from the search list: " + folder.string());
    showFeedback("Removed 1 folder.");
    notifySelectionChanged();
    scheduleListRefresh();
}

void FolderPicker::scheduleListRefresh() {
    if (m_refreshPending) {
        return;
    }
    m_refreshPending = true;
    // Removing a folder happens inside the row's own Remove button signal.
    // Rebuilding the list destroys that button, so wait for the signal to
    // finish before touching the widgets.
    m_refreshConnection = Glib::signal_idle().connect([this] {
        m_refreshPending = false;
        refreshFolderList();
        return false;
    });
}

void FolderPicker::showFeedback(const std::string& message) {
    m_feedbackLabel.set_text(message);
    m_feedbackLabel.set_visible(true);
}

std::string FolderPicker::formatSummary(const FolderSelection::AddSummary& summary,
                                        std::size_t invalidItems) {
    std::string message;
    const auto appendPart = [&message](const std::string& part) {
        if (!message.empty()) {
            message += ' ';
        }
        message += part;
    };

    if (summary.added > 0U) {
        appendPart("Added " + pluralCount(summary.added, "folder", "folders") + ".");
    }
    if (summary.alreadySelected > 0U) {
        appendPart(pluralCount(summary.alreadySelected, "folder was", "folders were") +
                   " already in the list.");
    }

    const std::size_t skipped = summary.rejected + invalidItems;
    if (skipped > 0U) {
        appendPart("Skipped " + pluralCount(skipped, "item", "items") +
                   (skipped == 1U ? " because it is not a folder."
                                  : " because they are not folders."));
    }

    if (message.empty()) {
        return "No folders were added.";
    }
    return message;
}

void FolderPicker::openFolderDialog() {
    // Replace any previous dialog. Keeping one dialog alive until it is no
    // longer emitting signals avoids deleting a widget inside its own handler.
    m_dialog = std::make_unique<Gtk::FileChooserDialog>(
        m_parent, "Choose folders to search", kFileChooserSelectFolder);
    m_dialog->set_modal(true);
    m_dialog->set_select_multiple(true);
    m_dialog->add_button("Cancel", Gtk::RESPONSE_CANCEL);
    m_dialog->add_button("Add folders", Gtk::RESPONSE_ACCEPT);
    m_dialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_dialog->signal_response().connect(
        [this](int responseId) { onFolderDialogResponse(responseId); });
    if (!m_lastFolder.empty()) {
        const std::filesystem::path parent = m_lastFolder.parent_path();
        std::error_code error;
        if (!parent.empty() && std::filesystem::is_directory(parent, error) && !error) {
#if DUPLI_GTKMM_MAJOR >= 4
            m_dialog->set_current_folder(Gio::File::create_for_path(parent.string()));
#else
            m_dialog->set_current_folder(parent.string());
#endif
        }
    }

    m_logger.info("Folder browser opened");
    showDialog(*m_dialog);
}

void FolderPicker::onFolderDialogResponse(int responseId) {
    if (!m_dialog) {
        return;
    }
    hideWindow(*m_dialog);

    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Folder selection (browse): cancelled");
        return;
    }

    std::vector<std::filesystem::path> folders;
#if DUPLI_GTKMM_MAJOR >= 4
    for (const auto& file : m_dialog->get_files2()) {
        if (!file) {
            continue;
        }
        const std::string path = file->get_path();
        if (!path.empty()) {
            folders.emplace_back(path);
        }
    }
#else
    for (const std::string& filename : m_dialog->get_filenames()) {
        if (!filename.empty()) {
            folders.emplace_back(filename);
        }
    }
#endif

    if (folders.empty()) {
        m_logger.info("Folder selection (browse): no folders selected");
        showFeedback("No folders were selected.");
        return;
    }

    static_cast<void>(handleIncomingFolders(folders, "browse", 0U));
}

#if DUPLI_GTKMM_MAJOR >= 4

bool FolderPicker::onGtk4Drop(const Glib::ValueBase& value) {
    if (!G_VALUE_HOLDS(value.gobj(), GDK_TYPE_FILE_LIST)) {
        return false;
    }

    auto* fileList = static_cast<GdkFileList*>(g_value_get_boxed(value.gobj()));
    if (fileList == nullptr) {
        return false;
    }

    std::vector<std::filesystem::path> paths;
    std::size_t rejected = 0U;

    GSList* files = gdk_file_list_get_files(fileList);
    for (GSList* item = files; item != nullptr; item = item->next) {
        auto* file = G_FILE(item->data);
        char* localPath = file != nullptr ? g_file_get_path(file) : nullptr;
        if (localPath != nullptr) {
            paths.emplace_back(localPath);
            g_free(localPath);
        } else {
            ++rejected;
        }
    }
    g_slist_free(files);

    static_cast<void>(handleIncomingFolders(paths, "drag-and-drop", rejected));
    return true;
}

#else

bool FolderPicker::onDragMotion(const Glib::RefPtr<Gdk::DragContext>& context, guint time) {
    setDropHighlight(true);
    context->drag_status(Gdk::ACTION_COPY, time);
    return true;
}

void FolderPicker::onDragLeave() {
    setDropHighlight(false);
}

void FolderPicker::onDragDataReceived(const Glib::RefPtr<Gdk::DragContext>& context,
                                      const Gtk::SelectionData& selectionData, guint time) {
    setDropHighlight(false);

    try {
        std::vector<std::string> uris;
        for (const Glib::ustring& uri : selectionData.get_uris()) {
            uris.emplace_back(uri.raw());
        }

        const DroppedPaths dropped = pathsFromUriList(uris);
        static_cast<void>(
            handleIncomingFolders(dropped.paths, "drag-and-drop", dropped.rejectedUris));
        context->drag_finish(!dropped.paths.empty(), false, time);
    } catch (const std::exception& exception) {
        m_logger.error(std::string("Action failed (handle dropped folders): ") +
                       exception.what());
        showFeedback("Could not read the dropped items.");
        context->drag_finish(false, false, time);
    } catch (...) {
        m_logger.error("Action failed (handle dropped folders): unknown error");
        showFeedback("Could not read the dropped items.");
        context->drag_finish(false, false, time);
    }
}

void FolderPicker::setDropHighlight(bool highlighted) {
    if (highlighted) {
        addCssClass(m_dropArea, "drop-zone-active");
    } else {
        removeCssClass(m_dropArea, "drop-zone-active");
    }
}

#endif

} // namespace dupli::gui
