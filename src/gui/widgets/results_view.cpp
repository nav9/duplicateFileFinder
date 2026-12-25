#include "gui/widgets/results_view.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <gdkmm/pixbuf.h>
#include <memory>

#include <glibmm/convert.h>

#include "core/crypto/blake3_hash.hpp"
#include "core/filesystem/file_preview.hpp"
#include "gui/gtk_helpers.hpp"

namespace dupli::gui {
namespace {

std::string pathKey(const std::filesystem::path& path) {
    return path.lexically_normal().string();
}

bool isUnder(const std::filesystem::path& item, const std::filesystem::path& root) {
    const std::filesystem::path normalizedItem = item.lexically_normal();
    const std::filesystem::path normalizedRoot = root.lexically_normal();
    auto itemIt = normalizedItem.begin();
    auto itemEnd = normalizedItem.end();
    for (auto rootIt = normalizedRoot.begin(); rootIt != normalizedRoot.end(); ++rootIt, ++itemIt) {
        if (itemIt == itemEnd || *itemIt != *rootIt) {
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

std::string formatBytes(std::uint64_t bytes) {
    std::ostringstream stream;
    if (bytes < 1024U) {
        stream << bytes << " B";
    } else if (bytes < 1024U * 1024U) {
        stream << (bytes / 1024U) << " KB";
    } else if (bytes < 1024U * 1024U * 1024U) {
        stream << (bytes / (1024U * 1024U)) << " MB";
    } else {
        stream << (bytes / (1024U * 1024U * 1024U)) << " GB";
    }
    return stream.str();
}

std::string recordKey(const ScanRecord& record) {
    return std::string(record.isDirectory ? "D:" : "F:") + Blake3Hasher::toHex(record.hash);
}

std::string lowerExtension(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

std::string fileIconName(const std::filesystem::path& path) {
    const std::string ext = lowerExtension(path);
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".gif" || ext == ".bmp" ||
        ext == ".tif" || ext == ".tiff" || ext == ".webp" || ext == ".svg") {
        return "image-x-generic";
    }
    if (ext == ".mp4" || ext == ".mkv" || ext == ".avi" || ext == ".mov" || ext == ".webm" ||
        ext == ".mpg" || ext == ".mpeg") {
        return "video-x-generic";
    }
    if (ext == ".mp3" || ext == ".wav" || ext == ".flac" || ext == ".ogg" || ext == ".m4a") {
        return "audio-x-generic";
    }
    if (ext == ".txt" || ext == ".md" || ext == ".json" || ext == ".toml" || ext == ".xml" ||
        ext == ".html" || ext == ".css" || ext == ".js" || ext == ".py" || ext == ".cpp" ||
        ext == ".hpp" || ext == ".c" || ext == ".h") {
        return "text-x-generic";
    }
    return "binary";
}

Gtk::Image& makeIcon(const Glib::ustring& iconName, int size) {
    auto& image = makeManaged<Gtk::Image>();
#if DUPLI_GTKMM_MAJOR >= 4
    image.set_from_icon_name(iconName);
    image.set_pixel_size(size);
#else
    image.set_from_icon_name(iconName, Gtk::ICON_SIZE_SMALL_TOOLBAR);
    image.set_pixel_size(size);
#endif
    return image;
}

} // namespace

struct ResultsView::Impl final {
    struct FolderNode final {
        const ScanRecord* record{nullptr};
        std::filesystem::path path;
        std::string name;
        std::string hashKey;
        std::uint64_t ownDuplicateFiles{0U};
        std::uint64_t ownUniqueFiles{0U};
        std::uint64_t subfolderDuplicateFiles{0U};
        std::uint64_t subfolderUniqueFiles{0U};
        std::uint64_t totalDuplicateFiles{0U};
        std::uint64_t totalUniqueFiles{0U};
        std::vector<const ScanRecord*> files;
        std::vector<std::unique_ptr<FolderNode>> children;
    };

    struct RootData final {
        std::filesystem::path root;
        std::unique_ptr<FolderNode> tree;
        std::unique_ptr<Gtk::Box> content;
    };

    explicit Impl(ResultsView& ownerView, RotatingFileLogger& fileLogger)
        : owner(ownerView), logger(fileLogger) {}

    ResultsView& owner;
    RotatingFileLogger& logger;
    std::vector<ScanRecord> records;
    std::unordered_map<std::string, std::size_t> hashCounts;
    std::vector<std::unique_ptr<RootData>> roots;
    std::unordered_set<std::string> uncheckedFolders;
    std::unordered_set<std::string> uncheckedFiles;
    std::unordered_set<std::string> excludedHex;
    Gtk::ScrolledWindow scroll;
    Gtk::Notebook notebook;
    std::unique_ptr<Gtk::Dialog> previewModal;
    std::size_t folderRows{0U};
    std::size_t fileItems{0U};
    std::vector<std::filesystem::path> shownFiles;

    void buildLayout() {
        owner.set_orientation(kOrientationVertical);
        owner.set_hexpand(true);
        owner.set_vexpand(true);

        notebook.set_hexpand(true);
        notebook.set_vexpand(true);
        notebook.set_scrollable(true);
        addCssClass(notebook, "result-tabs");

        scroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
        scroll.set_overlay_scrolling(false);
        scroll.set_hexpand(true);
        scroll.set_vexpand(true);
        scroll.set_name("results-scroll");
#if DUPLI_GTKMM_MAJOR >= 4
        scroll.set_child(notebook);
#else
        scroll.add(notebook);
#endif
        appendToBox(owner, scroll, true);
    }

    void computeCounts(FolderNode& node) {
        for (const ScanRecord* file : node.files) {
            const auto found = hashCounts.find(recordKey(*file));
            const bool duplicate = found != hashCounts.end() && found->second > 1U;
            if (duplicate) {
                ++node.ownDuplicateFiles;
            } else {
                ++node.ownUniqueFiles;
            }
        }
        node.subfolderDuplicateFiles = 0U;
        node.subfolderUniqueFiles = 0U;
        for (std::unique_ptr<FolderNode>& child : node.children) {
            computeCounts(*child);
            node.subfolderDuplicateFiles += child->totalDuplicateFiles;
            node.subfolderUniqueFiles += child->totalUniqueFiles;
        }
        node.totalDuplicateFiles = node.ownDuplicateFiles + node.subfolderDuplicateFiles;
        node.totalUniqueFiles = node.ownUniqueFiles + node.subfolderUniqueFiles;
    }

    std::unique_ptr<FolderNode> buildTree(const std::filesystem::path& root) {
        const std::string rootKey = pathKey(root);
        std::unordered_map<std::string, FolderNode*> byKey;
        std::unordered_map<std::string, std::unique_ptr<FolderNode>> owners;

        auto rootNode = std::make_unique<FolderNode>();
        rootNode->path = root;
        rootNode->name = root.filename().string().empty() ? root.string() : displayName(root);
        rootNode->hashKey = "D:";
        byKey[rootKey] = rootNode.get();
        owners[rootKey] = std::move(rootNode);

        for (const ScanRecord& record : records) {
            if (!record.isDirectory || !isUnder(record.path, root)) {
                continue;
            }
            const std::string key = pathKey(record.path);
            if (key == rootKey) {
                owners[rootKey]->record = &record;
                owners[rootKey]->hashKey = recordKey(record);
                continue;
            }
            if (owners.find(key) != owners.end()) {
                continue;
            }
            auto node = std::make_unique<FolderNode>();
            node->record = &record;
            node->path = record.path;
            node->name = displayName(record.path);
            node->hashKey = recordKey(record);
            byKey[key] = node.get();
            owners[key] = std::move(node);
        }

        std::vector<std::string> keys;
        keys.reserve(owners.size());
        for (const auto& entry : owners) {
            keys.push_back(entry.first);
        }
        std::sort(keys.begin(), keys.end(), [&byKey](const std::string& left,
                                                     const std::string& right) {
            return byKey[left]->path.lexically_normal().string().size() <
                   byKey[right]->path.lexically_normal().string().size();
        });
        for (const std::string& key : keys) {
            if (key == rootKey) {
                continue;
            }
            FolderNode* node = byKey[key];
            std::filesystem::path parentPath = node->path.parent_path();
            FolderNode* parent = byKey[rootKey];
            for (;;) {
                const auto found = byKey.find(pathKey(parentPath));
                if (found != byKey.end() && found->second != node) {
                    parent = found->second;
                    break;
                }
                const std::string parentKey = pathKey(parentPath);
                if (parentKey == rootKey || parentPath.parent_path() == parentPath) {
                    break;
                }
                parentPath = parentPath.parent_path();
            }
            std::unique_ptr<FolderNode> owned = std::move(owners[key]);
            parent->children.push_back(std::move(owned));
        }

        for (const ScanRecord& record : records) {
            if (record.isDirectory || !isUnder(record.path, root)) {
                continue;
            }
            FolderNode* parent = byKey[rootKey];
            const auto found = byKey.find(pathKey(record.path.parent_path()));
            if (found != byKey.end()) {
                parent = found->second;
            }
            parent->files.push_back(&record);
        }

        auto sortNode = [&](auto& self, FolderNode& node) -> void {
            std::sort(node.files.begin(), node.files.end(),
                      [this](const ScanRecord* left, const ScanRecord* right) {
                          const auto leftCount = hashCounts.find(recordKey(*left));
                          const auto rightCount = hashCounts.find(recordKey(*right));
                          const bool leftDup =
                              leftCount != hashCounts.end() && leftCount->second > 1U;
                          const bool rightDup =
                              rightCount != hashCounts.end() && rightCount->second > 1U;
                          if (leftDup != rightDup) {
                              return leftDup;
                          }
                          return left->path.filename().string() <
                                 right->path.filename().string();
                      });
            std::sort(node.children.begin(), node.children.end(),
                      [](const std::unique_ptr<FolderNode>& left,
                         const std::unique_ptr<FolderNode>& right) {
                          return left->name < right->name;
                      });
            for (std::unique_ptr<FolderNode>& child : node.children) {
                self(self, *child);
            }
        };
        std::unique_ptr<FolderNode> result = std::move(owners[rootKey]);
        sortNode(sortNode, *result);
        computeCounts(*result);
        return result;
    }

    void recomputeExclusions() {
        excludedHex.clear();
        for (const ScanRecord& record : records) {
            if (record.isDirectory) {
                continue;
            }
            const std::string key = recordKey(record);
            const auto found = hashCounts.find(key);
            if (found == hashCounts.end() || found->second <= 1U) {
                continue;
            }
            bool excluded = uncheckedFiles.count(pathKey(record.path)) > 0U;
            if (!excluded) {
                std::filesystem::path folder = record.path.lexically_normal().parent_path();
                for (;;) {
                    if (uncheckedFolders.count(folder.string()) > 0U) {
                        excluded = true;
                        break;
                    }
                    const std::filesystem::path parent = folder.parent_path();
                    if (parent == folder || parent.empty()) {
                        break;
                    }
                    folder = parent;
                }
            }
            if (excluded) {
                excludedHex.insert(Blake3Hasher::toHex(record.hash));
            }
        }
    }

    void showFilePreview(const ScanRecord& record) {
        if (previewModal) {
            gui::hideWindow(*previewModal);
            previewModal.reset();
        }
        const std::string key = recordKey(record);
        std::vector<const ScanRecord*> copies;
        for (const ScanRecord& candidate : records) {
            if (!candidate.isDirectory && recordKey(candidate) == key) {
                copies.push_back(&candidate);
            }
        }
        std::vector<const ScanRecord*> ordered;
        ordered.push_back(&record);
        std::sort(copies.begin(), copies.end(), [](const ScanRecord* left, const ScanRecord* right) {
            return left->path.string() < right->path.string();
        });
        for (const ScanRecord* copy : copies) {
            if (copy->path != record.path) {
                ordered.push_back(copy);
            }
        }

        try {
            Gtk::Window* parent = dynamic_cast<Gtk::Window*>(owner.get_toplevel());
#if DUPLI_GTKMM_MAJOR >= 4
            if (parent != nullptr) {
                previewModal = std::make_unique<Gtk::Dialog>("File preview", *parent, true);
            } else {
                previewModal = std::make_unique<Gtk::Dialog>("File preview");
            }
#else
            previewModal = std::make_unique<Gtk::Dialog>();
            previewModal->set_title("File preview");
            if (parent != nullptr) {
                previewModal->set_transient_for(*parent);
            }
            previewModal->set_modal(true);
#endif
            addCssClass(*previewModal, "file-preview-dialog");
            previewModal->set_default_size(760, 520);
            if (Gtk::Button* closeButton = previewModal->add_button("Close", Gtk::RESPONSE_CLOSE)) {
                addCssClass(*closeButton, "modal-close-button");
            }
            previewModal->signal_response().connect([this](int) {
                if (previewModal) {
                    gui::hideWindow(*previewModal);
                }
            });

            Gtk::Box* content = previewModal->get_content_area();
            addCssClass(*content, "file-preview-dialog-content");
            content->set_orientation(kOrientationVertical);
            content->set_spacing(8);
            content->set_margin_start(12);
            content->set_margin_end(12);
            content->set_margin_top(12);
            content->set_margin_bottom(8);

            auto& heading = makeManaged<Gtk::Label>();
            heading.set_text("File preview: " + displayName(record.path) + " - " +
                             std::to_string(ordered.size()) +
                             (ordered.size() == 1U ? " copy" : " copies"));
            heading.set_xalign(0.0F);
            addCssClass(heading, "file-preview-heading");
            appendToBox(*content, heading);

            auto& panelsScroll = makeManaged<Gtk::ScrolledWindow>();
            panelsScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
            panelsScroll.set_overlay_scrolling(false);
            panelsScroll.set_hexpand(true);
            panelsScroll.set_vexpand(true);
            panelsScroll.set_min_content_height(260);
            auto& panelsBox = makeManaged<Gtk::Box>();
            panelsBox.set_orientation(kOrientationHorizontal);
            panelsBox.set_spacing(8);
            panelsBox.set_valign(kAlignStart);
            panelsBox.set_hexpand(true);

            for (const ScanRecord* copy : ordered) {
                auto& panel = makeManaged<Gtk::Box>();
                panel.set_orientation(kOrientationVertical);
                panel.set_spacing(3);
                panel.set_size_request(230, -1);
                addCssClass(panel, "file-preview-panel");

                auto& nameLabel = makeManaged<Gtk::Label>();
                nameLabel.set_text(displayName(copy->path));
                nameLabel.set_xalign(0.0F);
                nameLabel.set_ellipsize(kEllipsizeMiddle);
                nameLabel.set_tooltip_text(copy->path.string());
                addCssClass(nameLabel, "file-preview-name");
                appendToBox(panel, nameLabel);

                auto& sizeLabel = makeManaged<Gtk::Label>();
                sizeLabel.set_text("Size: " + formatBytes(copy->size) + " (" +
                                   std::to_string(copy->size) + " bytes)");
                sizeLabel.set_xalign(0.0F);
                addCssClass(sizeLabel, "file-preview-size");
                appendToBox(panel, sizeLabel);

                const FilePreview preview = loadFilePreview(copy->path, 240);
                if (preview.ok &&
                    (preview.kind == FilePreviewKind::Image ||
                     preview.kind == FilePreviewKind::Video)) {
                    if (!preview.rgb.empty() && preview.width > 0 && preview.height > 0) {
                        auto pixbuf = Gdk::Pixbuf::create_from_data(
                            preview.rgb.data(), Gdk::COLORSPACE_RGB, false, 8, preview.width,
                            preview.height, preview.width * 3);
                        if (pixbuf) {
                            const double scale =
                                std::min(1.0, std::min(220.0 / pixbuf->get_width(),
                                                       170.0 / pixbuf->get_height()));
                            auto shown = pixbuf->copy();
                            if (scale < 1.0) {
                                shown = shown->scale_simple(
                                    std::max(1, static_cast<int>(shown->get_width() * scale)),
                                    std::max(1, static_cast<int>(shown->get_height() * scale)),
                                    Gdk::INTERP_BILINEAR);
                            }
#if DUPLI_GTKMM_MAJOR >= 4
                            auto& image = makeManaged<Gtk::Picture>();
                            image.set_pixbuf(shown);
#else
                            auto& image = makeManaged<Gtk::Image>();
                            image.set(shown);
#endif
                            addCssClass(image, "file-preview-image");
                            appendToBox(panel, image);
                        }
                    }
                    if (preview.kind == FilePreviewKind::Video) {
                        auto& note = makeManaged<Gtk::Label>();
                        note.set_text("Video first frame");
                        note.set_xalign(0.0F);
                        addCssClass(note, "file-preview-note");
                        appendToBox(panel, note);
                    }
                } else if (preview.ok && preview.kind == FilePreviewKind::Text) {
                    auto& textScroll = makeManaged<Gtk::ScrolledWindow>();
                    textScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
                    textScroll.set_overlay_scrolling(false);
                    textScroll.set_size_request(-1, 120);
                    addCssClass(textScroll, "file-preview-text-scroll");
                    auto& textView = makeManaged<Gtk::TextView>();
                    textView.set_editable(false);
                    textView.set_cursor_visible(false);
                    textView.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
                    addCssClass(textView, "file-preview-text-view");
                    std::string text = preview.text;
                    if (text.empty()) {
                        text = "(empty file)";
                    } else if (preview.truncated) {
                        text += "\n...";
                    }
                    textView.get_buffer()->set_text(text);
#if DUPLI_GTKMM_MAJOR >= 4
                    textScroll.set_child(textView);
#else
                    textScroll.add(textView);
#endif
                    appendToBox(panel, textScroll);
                } else {
                    auto& noPreview = makeManaged<Gtk::Label>();
                    noPreview.set_text(preview.error.empty()
                                           ? "No preview is available for this file type."
                                           : "No preview: " + preview.error);
                    noPreview.set_xalign(0.0F);
                    noPreview.set_line_wrap(true);
                    noPreview.set_max_width_chars(34);
                    addCssClass(noPreview, "file-preview-empty");
                    appendToBox(panel, noPreview);
                }

                auto& expander = makeManaged<Gtk::Expander>();
                expander.set_label("More details");
                addCssClass(expander, "file-details-expander");
                auto& detailsBox = makeManaged<Gtk::Box>();
                detailsBox.set_orientation(kOrientationVertical);
                detailsBox.set_spacing(1);
                detailsBox.set_margin_start(6);
                const FileDetails details = readFileDetails(copy->path);
                const auto addDetail = [&detailsBox](const std::string& text) {
                    auto& label = makeManaged<Gtk::Label>();
                    label.set_text(text);
                    label.set_xalign(0.0F);
                    label.set_line_wrap(true);
                    label.set_max_width_chars(42);
                    addCssClass(label, "file-detail-label");
                    appendToBox(detailsBox, label);
                };
                addDetail("Full path: " + details.path.string());
                addDetail("Name: " + displayName(copy->path));
                addDetail("Size: " + formatBytes(details.size) + " (" +
                          std::to_string(details.size) + " bytes)");
                addDetail("Created: " + details.created);
                addDetail("Modified: " + details.modified);
                addDetail("Permissions: " + details.permissions);
                addDetail(std::string("Kind: ") + (details.isDirectory ? "Folder" : "File"));
#if DUPLI_GTKMM_MAJOR >= 4
                expander.set_child(detailsBox);
#else
                expander.add(detailsBox);
#endif
                expander.set_expanded(false);
                appendToBox(panel, expander);
                appendToBox(panelsBox, panel);
            }

#if DUPLI_GTKMM_MAJOR >= 4
            panelsScroll.set_child(panelsBox);
#else
            panelsScroll.add(panelsBox);
#endif
            appendToBox(*content, panelsScroll, true);
            gui::showDialog(*previewModal);
            gui::showWidgetTree(*previewModal);
            logger.info("File preview opened for " + record.path.string() + " with " +
                        std::to_string(ordered.size()) + " copy/copies");
        } catch (const std::exception& exception) {
            logger.error(std::string("Could not show the file preview: ") + exception.what());
        }
    }

    void addFolderFiles(Gtk::Box& box, FolderNode& node) {
        auto& flow = makeManaged<Gtk::FlowBox>();
        flow.set_selection_mode(kSelectionNone);
        flow.set_max_children_per_line(8);
        flow.set_min_children_per_line(2);
        flow.set_homogeneous(true);
        flow.set_column_spacing(4);
        flow.set_row_spacing(4);
        flow.set_hexpand(true);
        addCssClass(flow, "result-file-grid");
        flow.set_margin_start(6);
        flow.set_margin_bottom(4);

        if (node.files.empty()) {
            auto& empty = makeManaged<Gtk::Label>();
            empty.set_text("No files in this folder.");
            empty.set_xalign(0.0F);
            addCssClass(empty, "empty-label");
            appendToBox(box, empty);
            setInitiallyHidden(flow);
            box.pack_end(flow, false, false, 0U);
            return;
        }
        for (const ScanRecord* record : node.files) {
            const std::string key = recordKey(*record);
            const auto found = hashCounts.find(key);
            const bool duplicate = found != hashCounts.end() && found->second > 1U;
            auto& item = makeManaged<Gtk::Box>();
            item.set_orientation(kOrientationVertical);
            item.set_spacing(1);
            item.set_size_request(92, -1);
            addCssClass(item, "result-file-item");

            auto& topRow = makeManaged<Gtk::Box>();
            topRow.set_orientation(kOrientationHorizontal);
            topRow.set_spacing(2);
            topRow.set_halign(kAlignCenter);
            if (duplicate) {
                auto& check = makeManaged<Gtk::CheckButton>();
                check.set_active(true);
                check.set_tooltip_text("Include this file and its duplicates in de-duplication");
                addCssClass(check, "result-file-check");
                const std::string pathKeyText = pathKey(record->path);
                check.signal_toggled().connect([this, pathKeyText, &check] {
                    if (check.get_active()) {
                        uncheckedFiles.erase(pathKeyText);
                    } else {
                        uncheckedFiles.insert(pathKeyText);
                    }
                    recomputeExclusions();
                });
                appendToBox(topRow, check);
            }
            appendToBox(topRow, makeIcon(fileIconName(record->path), 18));
            appendToBox(item, topRow);

            auto& nameLabel = makeManaged<Gtk::Label>();
            nameLabel.set_text(displayName(record->path));
            nameLabel.set_ellipsize(kEllipsizeMiddle);
            nameLabel.set_max_width_chars(14);
            nameLabel.set_justify(kJustifyCenter);
            nameLabel.set_tooltip_text(record->path.string() + "\n" +
                                       (duplicate ? "Duplicate" : "Unique") + ", " +
                                       formatBytes(record->size));
            addCssClass(nameLabel, "result-file-name");
            if (!duplicate) {
                addCssClass(nameLabel, "unique-file-name");
            }
            appendToBox(item, nameLabel);

            auto& statusLabel = makeManaged<Gtk::Label>();
            statusLabel.set_text(duplicate ? "duplicate" : "unique");
            addCssClass(statusLabel, "result-file-status");
            appendToBox(item, statusLabel);

            const ScanRecord* recordPtr = record;
#if DUPLI_GTKMM_MAJOR >= 4
            auto click = Gtk::GestureClick::create();
            click->set_button(1);
            click->signal_pressed().connect([this, recordPtr](int pressCount, double, double) {
                if (pressCount >= 2 && recordPtr != nullptr) {
                    showFilePreview(*recordPtr);
                }
            });
            item.add_controller(click);
#else
            auto& eventBox = makeManaged<Gtk::EventBox>();
            eventBox.add(item);
            eventBox.signal_button_press_event().connect(
                [this, recordPtr](GdkEventButton* event) {
                    if (event != nullptr && event->type == GDK_2BUTTON_PRESS &&
                        event->button == 1 && recordPtr != nullptr) {
                        showFilePreview(*recordPtr);
                        return true;
                    }
                    return false;
                });
            flow.add(eventBox);
#endif
#if DUPLI_GTKMM_MAJOR >= 4
            flow.append(item);
#endif
            shownFiles.push_back(record->path);
            ++fileItems;
        }
        setInitiallyHidden(flow);
        box.pack_end(flow, false, false, 0U);
        (void)box;
    }

    void buildFolderRows(Gtk::Box& parentBox, FolderNode& node, int depth) {
        auto& expander = makeManaged<Gtk::Expander>();
        addCssClass(expander, "result-folder-expander");
        auto& row = makeManaged<Gtk::Box>();
        row.set_orientation(kOrientationHorizontal);
        row.set_spacing(3);

        auto& check = makeManaged<Gtk::CheckButton>();
        check.set_active(true);
        check.set_tooltip_text("Include this folder in de-duplication");
        addCssClass(check, "result-folder-check");
        const std::string folderKey = pathKey(node.path);
        check.signal_toggled().connect([this, folderKey, &check] {
            if (check.get_active()) {
                uncheckedFolders.erase(folderKey);
            } else {
                uncheckedFolders.insert(folderKey);
            }
            recomputeExclusions();
        });

        auto& label = makeManaged<Gtk::Label>();
        std::ostringstream text;
        text << node.name << "  (" << node.totalDuplicateFiles << " duplicate, "
             << node.totalUniqueFiles << " unique)";
        label.set_text(text.str());
        label.set_xalign(0.0F);
        label.set_ellipsize(kEllipsizeMiddle);
        label.set_tooltip_text(node.path.string() + "\nHere: " + std::to_string(node.ownDuplicateFiles) +
                               " duplicate, " + std::to_string(node.ownUniqueFiles) +
                               " unique\nSubfolders: " +
                               std::to_string(node.subfolderDuplicateFiles) + " duplicate, " +
                               std::to_string(node.subfolderUniqueFiles) + " unique");
        addCssClass(label, "result-folder-name");

        appendToBox(row, check);
        appendToBox(row, makeIcon("folder", 14));
        appendToBox(row, label, true);
        expander.set_label_widget(row);

        auto& childBox = makeManaged<Gtk::Box>();
        childBox.set_orientation(kOrientationVertical);
        childBox.set_spacing(1);
        childBox.set_margin_start(12);

        auto& viewButton = makeManaged<Gtk::Button>();
        viewButton.set_label("View");
        addCssClass(viewButton, "thin-button");
        addCssClass(viewButton, "folder-view-button");
        viewButton.set_tooltip_text("Show the files in " + node.path.string());
        appendToBox(row, viewButton);

        // Files are built when View is clicked the first time.
        auto filesBuilt = std::make_shared<bool>(false);
        viewButton.signal_clicked().connect([this, &node, &childBox, filesBuilt] {
            if (!*filesBuilt) {
                addFolderFiles(childBox, node);
                *filesBuilt = true;
            }
            // The file grid is the last child of the folder box.
            const std::vector<Gtk::Widget*> children = childBox.get_children();
            if (!children.empty()) {
                if (Gtk::Widget* last = children.back()) {
                    last->set_visible(true);
                    gui::showWidgetTree(*last);
                }
            }
        });

#if DUPLI_GTKMM_MAJOR >= 4
        expander.set_child(childBox);
#else
        expander.add(childBox);
#endif
        for (std::unique_ptr<FolderNode>& child : node.children) {
            buildFolderRows(childBox, *child, depth + 1);
        }
        expander.set_expanded(true);
        appendToBox(parentBox, expander, false);
        ++folderRows;
    }

    void setResults(const std::vector<std::filesystem::path>& newRoots,
                    const std::vector<ScanRecord>& newRecords) {
        clear();
        records = newRecords;
        for (const ScanRecord& record : records) {
            ++hashCounts[recordKey(record)];
        }
        for (std::size_t index = 0U; index < newRoots.size(); ++index) {
            auto data = std::make_unique<RootData>();
            data->root = newRoots[index];
            data->tree = buildTree(newRoots[index]);
            data->content = std::make_unique<Gtk::Box>();
            data->content->set_orientation(kOrientationVertical);
            data->content->set_spacing(2);
            data->content->set_margin_start(4);
            data->content->set_margin_end(4);
            data->content->set_margin_top(4);
            data->content->set_margin_bottom(4);
            // Add the folder rows into the root box and then put the box in
            // the file hierarchy of the root folder.
            buildFolderRowsInTab(*data->content, *data->tree, 0);
            const std::string name = newRoots[index].filename().string().empty()
                                         ? newRoots[index].string()
                                         : displayName(newRoots[index]);
            notebook.append_page(*data->content, name);
            if (Gtk::Widget* tabWidget = notebook.get_tab_label(*data->content)) {
                tabWidget->set_tooltip_text(newRoots[index].string());
                addCssClass(*tabWidget, "result-tab-label");
            }
            roots.push_back(std::move(data));
        }
        recomputeExclusions();
        gui::showWidgetTree(notebook);
    }

    // Adds the root folder row itself and its children to a tab.
    void buildFolderRowsInTab(Gtk::Box& tabBox, FolderNode& rootNode, int depth) {
        auto& expander = makeManaged<Gtk::Expander>();
        addCssClass(expander, "result-folder-expander");
        auto& row = makeManaged<Gtk::Box>();
        row.set_orientation(kOrientationHorizontal);
        row.set_spacing(3);
        auto& check = makeManaged<Gtk::CheckButton>();
        check.set_active(true);
        addCssClass(check, "result-folder-check");
        const std::string folderKey = pathKey(rootNode.path);
        check.signal_toggled().connect([this, folderKey, &check] {
            if (check.get_active()) {
                uncheckedFolders.erase(folderKey);
            } else {
                uncheckedFolders.insert(folderKey);
            }
            recomputeExclusions();
        });
        auto& label = makeManaged<Gtk::Label>();
        label.set_text(rootNode.name + "  (" + std::to_string(rootNode.totalDuplicateFiles) +
                       " duplicate, " + std::to_string(rootNode.totalUniqueFiles) + " unique)");
        label.set_xalign(0.0F);
        label.set_ellipsize(kEllipsizeMiddle);
        label.set_tooltip_text(rootNode.path.string());
        addCssClass(label, "result-folder-name");
        appendToBox(row, check);
        appendToBox(row, makeIcon("folder", 14));
        appendToBox(row, label, true);

        auto& viewButton = makeManaged<Gtk::Button>();
        viewButton.set_label("View");
        addCssClass(viewButton, "thin-button");
        addCssClass(viewButton, "folder-view-button");
        viewButton.set_tooltip_text("Show the files in " + rootNode.path.string());
        auto& childBox = makeManaged<Gtk::Box>();
        childBox.set_orientation(kOrientationVertical);
        childBox.set_spacing(1);
        childBox.set_margin_start(12);
        auto filesBuilt = std::make_shared<bool>(false);
        viewButton.signal_clicked().connect([this, &rootNode, &childBox, filesBuilt] {
            if (!*filesBuilt) {
                addFolderFiles(childBox, rootNode);
                *filesBuilt = true;
            }
            const std::vector<Gtk::Widget*> children = childBox.get_children();
            if (!children.empty()) {
                if (Gtk::Widget* last = children.back()) {
                    last->set_visible(true);
                    gui::showWidgetTree(*last);
                }
            }
        });
        appendToBox(row, viewButton);
        expander.set_label_widget(row);
        for (std::unique_ptr<FolderNode>& child : rootNode.children) {
            buildFolderRows(childBox, *child, depth + 1);
        }
#if DUPLI_GTKMM_MAJOR >= 4
        expander.set_child(childBox);
#else
        expander.add(childBox);
#endif
        expander.set_expanded(true);
        appendToBox(tabBox, expander, false);
        ++folderRows;
    }

    void clear() {
        previewModal.reset();
        while (notebook.get_n_pages() > 0) {
            notebook.remove_page(0);
        }
        roots.clear();
        records.clear();
        hashCounts.clear();
        uncheckedFolders.clear();
        uncheckedFiles.clear();
        excludedHex.clear();
        shownFiles.clear();
        folderRows = 0U;
        fileItems = 0U;
    }
};

ResultsView::ResultsView(RotatingFileLogger& logger)
    : m_impl(std::make_unique<Impl>(*this, logger)) {
    m_impl->buildLayout();
}

ResultsView::~ResultsView() = default;

void ResultsView::setResults(const std::vector<std::filesystem::path>& roots,
                             const std::vector<ScanRecord>& records) {
    m_impl->setResults(roots, records);
}

void ResultsView::clear() {
    m_impl->clear();
}

std::vector<ResultsView::ColumnCounts> ResultsView::columnCounts() const {
    std::vector<ColumnCounts> counts;
    for (const std::unique_ptr<Impl::RootData>& data : m_impl->roots) {
        ColumnCounts item;
        item.root = data->root;
        if (data->tree) {
            item.duplicateFiles = data->tree->totalDuplicateFiles;
            item.uniqueFiles = data->tree->totalUniqueFiles;
        }
        counts.push_back(item);
    }
    return counts;
}

std::vector<std::string> ResultsView::excludedHashHex() const {
    return std::vector<std::string>(m_impl->excludedHex.begin(), m_impl->excludedHex.end());
}

Gtk::Dialog* ResultsView::previewDialog() const {
    return m_impl->previewModal.get();
}

void ResultsView::openPreviewFor(const std::filesystem::path& file) {
    const std::string key = pathKey(file);
    for (const ScanRecord& record : m_impl->records) {
        if (!record.isDirectory && pathKey(record.path) == key) {
            m_impl->showFilePreview(record);
            return;
        }
    }
}

std::size_t ResultsView::tabCount() const {
    return m_impl->roots.size();
}

std::size_t ResultsView::folderRowCount() const {
    return m_impl->folderRows;
}

std::size_t ResultsView::fileItemCount() const {
    return m_impl->fileItems;
}

std::vector<std::filesystem::path> ResultsView::visibleFilePaths() const {
    return m_impl->shownFiles;
}

std::size_t ResultsView::uncheckedFolderCount() const {
    return m_impl->uncheckedFolders.size();
}

std::size_t ResultsView::uncheckedFileCount() const {
    return m_impl->uncheckedFiles.size();
}

} // namespace dupli::gui
