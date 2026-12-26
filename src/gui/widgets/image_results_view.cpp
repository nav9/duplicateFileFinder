#include "gui/widgets/image_results_view.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>

#include <gdkmm/pixbuf.h>
#include <giomm/appinfo.h>
#include <glibmm/convert.h>

#include "core/filesystem/file_preview.hpp"
#include "gui/gtk_helpers.hpp"

namespace dupli::gui {
namespace {

bool isSameOrUnder(const std::filesystem::path& item, const std::filesystem::path& folder) {
    const std::filesystem::path normalizedItem = item.lexically_normal();
    const std::filesystem::path normalizedFolder = folder.lexically_normal();
    auto itemIt = normalizedItem.begin();
    const auto itemEnd = normalizedItem.end();
    for (auto folderIt = normalizedFolder.begin(); folderIt != normalizedFolder.end();
         ++folderIt, ++itemIt) {
        if (itemIt == itemEnd || *itemIt != *folderIt) {
            return false;
        }
    }
    return true;
}

std::string displayName(const std::filesystem::path& path) {
    try {
        return Glib::filename_display_name(path.filename().string()).raw();
    } catch (const std::exception&) {
        return path.filename().string();
    }
}

void openFolderInFileManager(const std::filesystem::path& folder, RotatingFileLogger& logger) {
    if (folder.empty()) {
        return;
    }
    try {
        const std::string uri = Glib::filename_to_uri(folder.lexically_normal().string()).raw();
        if (!Gio::AppInfo::launch_default_for_uri(uri)) {
            logger.warning("No default file manager opened folder: " + folder.string());
        }
    } catch (const std::exception& exception) {
        logger.warning("Could not open folder " + folder.string() + ": " + exception.what());
    }
}

std::string atomicTagText(const std::vector<std::string>& tags) {
    std::string text;
    const auto add = [&text](const std::string& part) {
        if (!text.empty()) {
            text += ", ";
        }
        text += part;
    };
    for (const std::string& tag : tags) {
        if (tag == "git") {
            add("Git folder");
        } else if (tag == "vcs") {
            add("Version-control folder");
        } else if (tag == "html") {
            add("HTML files");
        } else if (tag == "html-resources") {
            add("HTML with local resources and assets");
        } else if (tag == "app-bundle") {
            add("macOS application bundle or package");
        } else if (tag == "project") {
            add("Software project");
        } else if (tag == "game-project") {
            add("Game project");
        } else if (tag == "creative-project") {
            add("Creative project");
        } else if (tag == "media-project") {
            add("Media project");
        } else if (tag == "build-tree") {
            add("Build tree");
        } else if (tag == "package-tree") {
            add("Package tree");
        } else if (!tag.empty()) {
            add(tag);
        }
    }
    return text.empty() ? std::string("Protected folder") : text;
}

Gtk::Image& makeFolderIcon(const Glib::ustring& iconName, bool orange) {
    auto& image = gui::makeManaged<Gtk::Image>();
#if DUPLI_GTKMM_MAJOR >= 4
    image.set_from_icon_name(iconName);
    image.set_pixel_size(16);
#else
    image.set_from_icon_name(iconName, Gtk::ICON_SIZE_SMALL_TOOLBAR);
    image.set_pixel_size(16);
#endif
    if (orange) {
        addCssClass(image, "folder-icon-text");
    }
    return image;
}

void clearBox(Gtk::Box& box) {
    for (Gtk::Widget* child : box.get_children()) {
        box.remove(*child);
    }
}

} // namespace

ImageResultsView::ImageResultsView(RotatingFileLogger& logger) : m_logger(logger) {
    set_orientation(kOrientationVertical);
    set_spacing(4);
    set_hexpand(true);
    set_vexpand(true);

    m_textWarning.set_xalign(0.0F);
    m_textWarning.set_line_wrap(true);
    m_textWarning.set_max_width_chars(95);
    m_textWarning.set_text(
        "Folders with a yellowish orange folder icon contain images with text. "
        "Examine those folders more closely.");
    addCssClass(m_textWarning, "image-text-warning");
    gui::setInitiallyHidden(m_textWarning);
    appendToBox(*this, m_textWarning);

    m_notebook.set_hexpand(true);
    m_notebook.set_vexpand(true);
    m_notebook.set_scrollable(true);
    addCssClass(m_notebook, "result-tabs");

    m_scroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    m_scroll.set_overlay_scrolling(false);
    m_scroll.set_hexpand(true);
    m_scroll.set_vexpand(true);
    m_scroll.set_min_content_height(180);
    addCssClass(m_scroll, "image-results-scroll");
#if DUPLI_GTKMM_MAJOR >= 4
    m_scroll.set_child(m_notebook);
#else
    m_scroll.add(m_notebook);
#endif
    appendToBox(*this, m_scroll, true);

    m_atomicSection.set_orientation(kOrientationVertical);
    m_atomicSection.set_spacing(4);
    addCssClass(m_atomicSection, "atomic-section");
    gui::setInitiallyHidden(m_atomicSection);

    auto& atomicHeading = gui::makeManaged<Gtk::Label>();
    atomicHeading.set_markup("<b>Protected folders found in these search folders</b>");
    atomicHeading.set_xalign(0.0F);
    addCssClass(atomicHeading, "atomic-heading");
    gui::appendToBox(m_atomicSection, atomicHeading);

    auto& atomicIntro = gui::makeManaged<Gtk::Label>();
    atomicIntro.set_text(
        "These folders are atomic units: Git folders, HTML pages with their resources and "
        "assets, application bundles, software, game, creative and media projects, build "
        "trees and package trees. Keep them whole. Do not move single files in or out of "
        "them.");
    atomicIntro.set_xalign(0.0F);
    atomicIntro.set_line_wrap(true);
    atomicIntro.set_max_width_chars(110);
    addCssClass(atomicIntro, "atomic-intro");
    gui::appendToBox(m_atomicSection, atomicIntro);

    m_atomicScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    m_atomicScroll.set_overlay_scrolling(false);
    m_atomicScroll.set_hexpand(true);
    m_atomicScroll.set_min_content_height(80);
    m_atomicScroll.set_max_content_height(210);
    m_atomicList.set_orientation(kOrientationVertical);
    m_atomicList.set_spacing(2);
#if DUPLI_GTKMM_MAJOR >= 4
    m_atomicScroll.set_child(m_atomicList);
#else
    m_atomicScroll.add(m_atomicList);
#endif
    gui::appendToBox(m_atomicSection, m_atomicScroll);
    appendToBox(*this, m_atomicSection);
}

ImageResultsView::~ImageResultsView() = default;

void ImageResultsView::highlightRow(Gtk::Widget& row) {
    if (m_highlightedRow == &row) {
        return;
    }
    if (m_highlightedRow != nullptr) {
        gui::removeCssClass(*m_highlightedRow, "result-row-selected");
    }
    m_highlightedRow = &row;
    gui::addCssClass(row, "result-row-selected");
}

void ImageResultsView::clear() {
    m_previewDialog.reset();
    while (m_notebook.get_n_pages() > 0) {
        m_notebook.remove_page(0);
    }
    m_thumbnailCount = 0U;
    m_folderRowCount = 0U;
    m_textFolderCount = 0U;
    m_textWarningVisible = false;
    m_textWarning.set_visible(false);
    m_atomicFolderCount = 0U;
    m_atomicSectionVisible = false;
    m_atomicSection.set_visible(false);
    clearBox(m_atomicList);
    m_thumbnailPaths.clear();
    m_folderPaths.clear();
    m_records.clear();
    m_highlightedRow = nullptr;
}

void ImageResultsView::setResults(const std::vector<std::filesystem::path>& roots,
                                  const ImageScanResult& result) {
    clear();
    m_records = result.records;

    auto buildTab = [&](const std::filesystem::path& root) {
        auto& content = gui::makeManaged<Gtk::Box>();
        content.set_orientation(kOrientationVertical);
        content.set_spacing(2);
        content.set_margin_start(4);
        content.set_margin_end(4);
        content.set_margin_top(4);
        content.set_margin_bottom(4);

        std::map<std::string, FolderGroup> folders;
        std::set<std::string> known;
        for (const ImageRecord& record : m_records) {
            if (!isSameOrUnder(record.path, root)) {
                continue;
            }
            const std::filesystem::path folder = record.path.parent_path().lexically_normal();
            const std::string key = folder.string();
            auto& group = folders[key];
            if (group.folder.empty()) {
                group.folder = folder;
            }
            const bool duplicate = record.perceptualMatchOnly;
            if (duplicate) {
                group.images.push_back(&record);
                ++group.duplicateCount;
                if (record.hasText) {
                    group.hasText = true;
                }
                if (known.insert(key).second) {
                    // Counted once per folder below.
                }
            } else {
                ++group.uniqueCount;
            }
        }

        auto addRow = [&](const FolderGroup& group, int depth) {
            if (group.duplicateCount == 0U) {
                return;
            }
            auto& row = gui::makeManaged<Gtk::Box>();
            row.set_orientation(kOrientationHorizontal);
            row.set_spacing(4);
            addCssClass(row, "result-folder-row");

            auto& check = gui::makeManaged<Gtk::CheckButton>();
            check.set_active(true);
            check.set_tooltip_text("Include this folder in the image results");
            addCssClass(check, "result-folder-check");
            gui::appendToBox(row, check);

            if (depth > 0) {
                auto& indent = gui::makeManaged<Gtk::Box>();
                indent.set_size_request(depth * 18, -1);
                gui::appendToBox(row, indent);
            }

            auto& icon = makeFolderIcon("folder", group.hasText);
            auto& label = gui::makeManaged<Gtk::Label>();
            const std::string escapedName = Glib::Markup::escape_text(displayName(group.folder));
            label.set_markup(escapedName +
                             "  (<span foreground=\"#d32f2f\" weight=\"bold\">" +
                             std::to_string(group.duplicateCount) + "</span> duplicate, " +
                             std::to_string(group.uniqueCount) + " unique)");
            label.set_xalign(0.0F);
            label.set_ellipsize(kEllipsizeMiddle);
            label.set_hexpand(true);
            label.set_tooltip_text(group.folder.string());
            addCssClass(label, "result-folder-name");

            {
#if DUPLI_GTKMM_MAJOR >= 4
                auto& iconBox = gui::makeManaged<Gtk::Box>();
                gui::appendToBox(iconBox, icon);
                iconBox.set_tooltip_text("Double-click to preview these images");
                auto click = Gtk::GestureClick::create();
                click->set_button(1);
                click->signal_pressed().connect(
                    [this, groupPtr](int pressCount, double, double) {
                        if (pressCount < 2) {
                            return;
                        }
                        // Show the matched images in a fullscreen modal.
                        if (m_previewDialog) {
                            gui::hideWindow(*m_previewDialog);
                            m_previewDialog.reset();
                        }
                        Gtk::Window* parent = dynamic_cast<Gtk::Window*>(get_toplevel());
                        m_previewDialog = parent != nullptr
                                              ? std::make_unique<Gtk::Dialog>(
                                                    "Image preview", *parent, true)
                                              : std::make_unique<Gtk::Dialog>("Image preview");
                        addCssClass(*m_previewDialog, "file-preview-dialog");
                        if (Gtk::Button* closeButton =
                                m_previewDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
                            addCssClass(*closeButton, "modal-close-button");
                        }
                        m_previewDialog->signal_response().connect([this](int) {
                            if (m_previewDialog) {
                                gui::hideWindow(*m_previewDialog);
                            }
                        });
                        Gtk::Box* content = m_previewDialog->get_content_area();
                        content->set_orientation(kOrientationVertical);
                        content->set_spacing(6);
                        auto& heading = gui::makeManaged<Gtk::Label>();
                        heading.set_text("Folder preview: " + displayName(group.folder));
                        heading.set_xalign(0.0F);
                        addCssClass(heading, "file-preview-heading");
                        gui::appendToBox(*content, heading);
                        auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
                        scroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
                        scroll.set_hexpand(true);
                        scroll.set_vexpand(true);
                        auto& list = gui::makeManaged<Gtk::Box>();
                        list.set_orientation(kOrientationVertical);
                        list.set_spacing(6);
                        for (const ImageRecord* image : group.images) {
                            auto& card = gui::makeManaged<Gtk::Box>();
                            card.set_orientation(kOrientationVertical);
                            card.set_spacing(2);
                            addCssClass(card, "file-preview-panel");
                            auto& top = gui::makeManaged<Gtk::Box>();
                            top.set_orientation(kOrientationHorizontal);
                            top.set_spacing(4);
                            auto& checkBox = gui::makeManaged<Gtk::CheckButton>();
                            checkBox.set_active(true);
                            gui::appendToBox(top, checkBox);
                            auto& name = gui::makeManaged<Gtk::Label>();
                            name.set_text(displayName(image->path));
                            name.set_xalign(0.0F);
                            addCssClass(name, "file-preview-name");
                            gui::appendToBox(top, name, true);
                            gui::appendToBox(card, top);
                            const FilePreview preview = loadFilePreview(image->path, 240);
                            if (preview.ok && preview.kind == FilePreviewKind::Image &&
                                !preview.rgb.empty() && preview.width > 0 &&
                                preview.height > 0) {
                                auto pixbuf = Gdk::Pixbuf::create_from_data(
                                    preview.rgb.data(), Gdk::COLORSPACE_RGB, false, 8,
                                    preview.width, preview.height, preview.width * 3);
                                if (pixbuf) {
                                    const double scale =
                                        std::min(1.0, std::min(220.0 / pixbuf->get_width(),
                                                               160.0 / pixbuf->get_height()));
                                    auto shown = pixbuf->copy();
                                    if (scale < 1.0) {
                                        shown = shown->scale_simple(
                                            std::max(1, static_cast<int>(shown->get_width() * scale)),
                                            std::max(1,
                                                     static_cast<int>(shown->get_height() * scale)),
                                            Gdk::INTERP_BILINEAR);
                                    }
#if DUPLI_GTKMM_MAJOR >= 4
                                    auto& picture = gui::makeManaged<Gtk::Picture>();
                                    picture.set_pixbuf(shown);
#else
                                    auto& picture = gui::makeManaged<Gtk::Image>();
                                    picture.set(shown);
#endif
                                    gui::appendToBox(card, picture);
                                }
                            }
                            auto& meta = gui::makeManaged<Gtk::Label>();
                            meta.set_text(image->path.string() +
                                          (image->hasText ? "  |  Contains text: " +
                                                                image->extractedText
                                                          : ""));
                            meta.set_xalign(0.0F);
                            meta.set_line_wrap(true);
                            meta.set_max_width_chars(80);
                            addCssClass(meta, "file-detail-label");
                            gui::appendToBox(card, meta);
                            gui::appendToBox(list, card);
                        }
#if DUPLI_GTKMM_MAJOR >= 4
                        scroll.set_child(list);
#else
                        scroll.add(list);
#endif
                        gui::appendToBox(*content, scroll, true);
                        gui::showDialog(*m_previewDialog);
                        m_previewDialog->fullscreen();
                        gui::showWidgetTree(*m_previewDialog);
                    });
                iconBox.add_controller(click);
                gui::appendToBox(row, iconBox);
#else
                gui::appendToBox(row, icon);
#endif
            }
            gui::appendToBox(row, label, true);

            auto& viewButton = gui::makeManaged<Gtk::Button>();
            viewButton.set_label("View");
            addCssClass(viewButton, "thin-button");
            addCssClass(viewButton, "folder-view-button");
            viewButton.set_tooltip_text("Open this folder in the file manager");
            const std::filesystem::path folderPath = group.folder;
            viewButton.signal_clicked().connect([this, folderPath] {
                openFolderInFileManager(folderPath, m_logger);
            });
            row.pack_end(viewButton, false, false, 0U);

#if DUPLI_GTKMM_MAJOR >= 4
            auto& clickable = gui::makeManaged<Gtk::Box>();
            clickable.set_orientation(kOrientationHorizontal);
            addCssClass(clickable, "result-row-click");
            gui::appendToBox(clickable, row, true);
            auto rowClick = Gtk::GestureClick::create();
            rowClick->set_button(1);
            rowClick->signal_pressed().connect([this, &clickable](int, double, double) {
                highlightRow(clickable);
            });
            clickable.add_controller(rowClick);
            gui::appendToBox(content, clickable);
#else
            auto& clickable = gui::makeManaged<Gtk::EventBox>();
            addCssClass(clickable, "result-row-click");
            clickable.add(row);
            clickable.signal_button_press_event().connect(
                [this, &clickable](GdkEventButton* event) {
                    if (event != nullptr && event->type == GDK_BUTTON_PRESS &&
                        event->button == 1) {
                        highlightRow(clickable);
                    }
                    return false;
                });
            gui::appendToBox(content, clickable);
#endif
            m_folderPaths.push_back(group.folder);
            m_logger.info("Image result thumbnail: " + group.folder.string());
            ++m_folderRowCount;
            if (group.hasText) {
                ++m_textFolderCount;
                m_textWarningVisible = true;
            }
        };

        // Build a parent chain so the folder icon indentation matches nesting.
        std::function<void(const std::string&, int)> walk = [&](const std::string& folderKey,
                                                                int depth) {
            const auto foundParent = folders.find(folderKey);
            if (foundParent == folders.end()) {
                return;
            }
            addRow(foundParent->second, depth);
            for (const auto& entry : folders) {
                if (entry.first == folderKey) {
                    continue;
                }
                if (entry.second.folder.parent_path().lexically_normal().string() == folderKey) {
                    walk(entry.first, depth + 1);
                }
            }
        };

        // Find top folders under this root.
        for (const auto& entry : folders) {
            if (entry.second.duplicateCount == 0U) {
                continue;
            }
            const std::filesystem::path parent = entry.second.folder.parent_path();
            const bool hasShownParent =
                folders.count(parent.lexically_normal().string()) > 0U &&
                folders.at(parent.lexically_normal().string()).duplicateCount > 0U;
            if (!hasShownParent) {
                walk(entry.first, 0);
            }
        }

        const std::string name =
            root.filename().string().empty() ? root.string() : displayName(root);
        auto& tabLabel = gui::makeManaged<Gtk::Label>();
        tabLabel.set_markup("<b>" + Glib::Markup::escape_text(name) + "</b>");
        tabLabel.set_tooltip_text(root.string());
        addCssClass(tabLabel, "result-tab-label");
        m_notebook.append_page(content, tabLabel);
        gui::showWidgetTree(content);
    };

    for (const std::filesystem::path& root : roots) {
        buildTab(root);
    }
    for (const ImageRecord& record : m_records) {
        if (record.perceptualMatchOnly) {
            m_thumbnailPaths.push_back(record.path);
            ++m_thumbnailCount;
        }
    }
    m_textWarning.set_visible(m_textWarningVisible);
    if (m_textWarningVisible) {
        gui::showWidgetTree(m_textWarning);
    }

    m_atomicFolderCount = result.atomicFolders.size();
    m_atomicSectionVisible = m_atomicFolderCount > 0U;
    for (const AtomicFolderUnit& unit : result.atomicFolders) {
        auto& row = gui::makeManaged<Gtk::Box>();
        row.set_orientation(kOrientationVertical);
        row.set_spacing(2);
        addCssClass(row, "atomic-row");
        auto& topRow = gui::makeManaged<Gtk::Box>();
        topRow.set_orientation(kOrientationHorizontal);
        topRow.set_spacing(4);
        auto& icon = makeFolderIcon("folder", false);
        gui::appendToBox(topRow, icon);
        auto& name = gui::makeManaged<Gtk::Label>();
        name.set_markup("<b>" + Glib::Markup::escape_text(displayName(unit.path)) + "</b>");
        name.set_xalign(0.0F);
        name.set_ellipsize(kEllipsizeMiddle);
        name.set_hexpand(true);
        name.set_tooltip_text(unit.path.string());
        addCssClass(name, "atomic-folder-name");
        gui::appendToBox(topRow, name, true);
        auto& viewButton = gui::makeManaged<Gtk::Button>();
        viewButton.set_label("View");
        addCssClass(viewButton, "thin-button");
        addCssClass(viewButton, "folder-view-button");
        const std::filesystem::path folderPath = unit.path;
        viewButton.signal_clicked().connect([this, folderPath] {
            openFolderInFileManager(folderPath, m_logger);
        });
        topRow.pack_end(viewButton, false, false, 0U);
        gui::appendToBox(row, topRow);
        auto& tagLabel = gui::makeManaged<Gtk::Label>();
        tagLabel.set_text(atomicTagText(unit.properties.tags) + "  |  " +
                          unit.path.string());
        tagLabel.set_xalign(0.0F);
        tagLabel.set_line_wrap(true);
        tagLabel.set_max_width_chars(110);
        addCssClass(tagLabel, "atomic-tag");
        gui::appendToBox(row, tagLabel);
        auto& statusLabel = gui::makeManaged<Gtk::Label>();
        statusLabel.set_text("Kept as one unit. Files inside are not moved out.");
        statusLabel.set_xalign(0.0F);
        statusLabel.set_line_wrap(true);
        statusLabel.set_max_width_chars(110);
        addCssClass(statusLabel, "atomic-status");
        gui::appendToBox(row, statusLabel);
        gui::appendToBox(m_atomicList, row);
    }
    m_atomicSection.set_visible(m_atomicSectionVisible);
    if (m_atomicSectionVisible) {
        gui::showWidgetTree(m_atomicList);
    }
    gui::showWidgetTree(m_notebook);
}

} // namespace dupli::gui
