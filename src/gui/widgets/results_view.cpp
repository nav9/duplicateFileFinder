#include "gui/widgets/results_view.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <gdkmm/pixbuf.h>
#include <giomm/appinfo.h>
#include <glibmm/convert.h>
#include <memory>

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

void clearBox(Gtk::Box& box) {
    for (Gtk::Widget* child : box.get_children()) {
        box.remove(*child);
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

} // namespace

struct ResultsView::Impl final {
    struct FolderNode final {
        const ScanRecord* record{nullptr};
        std::filesystem::path path;
        std::string name;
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
    std::unordered_map<std::string, Gtk::CheckButton*> folderChecks;
    Gtk::Widget* highlightedRow{nullptr};
    Gtk::ScrolledWindow scroll;
    Gtk::Notebook notebook;
    std::unique_ptr<Gtk::Dialog> previewModal;
    std::size_t folderRows{0U};
    std::size_t fileItems{0U};
    std::vector<std::filesystem::path> shownFiles;
    Gtk::Box atomicSection;
    Gtk::ScrolledWindow atomicScroll;
    Gtk::Box atomicList;
    std::size_t atomicUnits{0U};
    std::vector<std::filesystem::path> atomicMoves;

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

        atomicSection.set_orientation(kOrientationVertical);
        atomicSection.set_spacing(4);
        atomicSection.set_margin_start(4);
        atomicSection.set_margin_end(4);
        atomicSection.set_margin_bottom(4);
        addCssClass(atomicSection, "atomic-section");
        gui::setInitiallyHidden(atomicSection);

        auto& atomicHeading = makeManaged<Gtk::Label>();
        atomicHeading.set_markup(
            "<b>Protected folders (Git folders, HTML with resources, application bundles, "
            "projects, build trees and package trees)</b>");
        atomicHeading.set_xalign(0.0F);
        atomicHeading.set_line_wrap(true);
        atomicHeading.set_max_width_chars(110);
        addCssClass(atomicHeading, "atomic-heading");
        appendToBox(atomicSection, atomicHeading);

        auto& atomicIntro = makeManaged<Gtk::Label>();
        atomicIntro.set_text(
            "These folders work only when they stay together. De-duplication never moves "
            "single files out of them. If you do not tick a folder below, De-duplicate now "
            "keeps the folder and its files in place. For an exact duplicate folder, tick "
            "\"Move this complete duplicate folder\" to move the whole copy as one unit to "
            "the segregation folder. You can undo that move.");
        atomicIntro.set_xalign(0.0F);
        atomicIntro.set_line_wrap(true);
        atomicIntro.set_max_width_chars(110);
        addCssClass(atomicIntro, "atomic-intro");
        appendToBox(atomicSection, atomicIntro);

        atomicScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
        atomicScroll.set_overlay_scrolling(false);
        atomicScroll.set_hexpand(true);
        atomicScroll.set_min_content_height(90);
        atomicScroll.set_max_content_height(230);
        atomicList.set_orientation(kOrientationVertical);
        atomicList.set_spacing(2);
#if DUPLI_GTKMM_MAJOR >= 4
        atomicScroll.set_child(atomicList);
#else
        atomicScroll.add(atomicList);
#endif
        appendToBox(atomicSection, atomicScroll);
        appendToBox(owner, atomicSection);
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
        std::unordered_map<std::string, FolderNode*> byKey;
        std::unordered_map<std::string, std::unique_ptr<FolderNode>> owners;

        auto rootNode = std::make_unique<FolderNode>();
        rootNode->path = root;
        rootNode->name = root.filename().string().empty() ? root.string() : displayName(root);
        byKey[pathKey(root)] = rootNode.get();
        owners[pathKey(root)] = std::move(rootNode);

        for (const ScanRecord& record : records) {
            if (!record.isDirectory || !isUnder(record.path, root)) {
                continue;
            }
            const std::string key = pathKey(record.path);
            if (key == pathKey(root)) {
                owners[key]->record = &record;
                continue;
            }
            if (owners.find(key) != owners.end()) {
                continue;
            }
            auto node = std::make_unique<FolderNode>();
            node->record = &record;
            node->path = record.path;
            node->name = displayName(record.path);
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
            if (key == pathKey(root)) {
                continue;
            }
            FolderNode* node = byKey[key];
            std::filesystem::path parentPath = node->path.parent_path();
            FolderNode* parent = byKey[pathKey(root)];
            for (;;) {
                const auto found = byKey.find(pathKey(parentPath));
                if (found != byKey.end() && found->second != node) {
                    parent = found->second;
                    break;
                }
                if (pathKey(parentPath) == pathKey(root) ||
                    parentPath.parent_path() == parentPath) {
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
            FolderNode* parent = byKey[pathKey(root)];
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
        std::unique_ptr<FolderNode> result = std::move(owners[pathKey(root)]);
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

    void highlightRow(Gtk::Widget& row) {
        if (highlightedRow == &row) {
            return;
        }
        if (highlightedRow != nullptr) {
            removeCssClass(*highlightedRow, "result-row-selected");
        }
        highlightedRow = &row;
        addCssClass(row, "result-row-selected");
    }

    void addFileCard(Gtk::Box& parentBox, const ScanRecord& record, bool duplicate) {
        auto& card = makeManaged<Gtk::Box>();
        card.set_orientation(kOrientationVertical);
        card.set_spacing(3);
        addCssClass(card, "file-preview-panel");

        auto& topRow = makeManaged<Gtk::Box>();
        topRow.set_orientation(kOrientationHorizontal);
        topRow.set_spacing(4);
        auto& check = makeManaged<Gtk::CheckButton>();
        check.set_active(uncheckedFiles.count(pathKey(record.path)) == 0U);
        check.set_tooltip_text("Include this file in de-duplication");
        addCssClass(check, "result-file-check");
        const std::string fileKey = pathKey(record.path);
        check.signal_toggled().connect([this, fileKey, &check] {
            if (check.get_active()) {
                uncheckedFiles.erase(fileKey);
            } else {
                uncheckedFiles.insert(fileKey);
            }
            recomputeExclusions();
        });
        appendToBox(topRow, check);
        auto& nameLabel = makeManaged<Gtk::Label>();
        nameLabel.set_markup("<b>" + Glib::Markup::escape_text(displayName(record.path)) + "</b>" +
                             (duplicate ? "  (duplicate)" : "  (unique)"));
        nameLabel.set_xalign(0.0F);
        nameLabel.set_ellipsize(kEllipsizeMiddle);
        nameLabel.set_tooltip_text(record.path.string());
        addCssClass(nameLabel, "file-preview-name");
        appendToBox(topRow, nameLabel, true);
        appendToBox(card, topRow);

        const FileDetails details = readFileDetails(record.path);
        auto addDetail = [&card](const std::string& text) {
            auto& label = makeManaged<Gtk::Label>();
            label.set_text(text);
            label.set_xalign(0.0F);
            label.set_line_wrap(true);
            label.set_max_width_chars(90);
            addCssClass(label, "file-detail-label");
            appendToBox(card, label);
        };
        addDetail("Path: " + details.path.string());
        addDetail("Size: " + formatBytes(details.size) + " (" +
                  std::to_string(details.size) + " bytes)  |  Modified: " + details.modified +
                  "  |  Permissions: " + details.permissions);

        const FilePreview preview = loadFilePreview(record.path, 200);
        if (preview.ok && (preview.kind == FilePreviewKind::Image ||
                           preview.kind == FilePreviewKind::Video)) {
            if (!preview.rgb.empty() && preview.width > 0 && preview.height > 0) {
                auto pixbuf = Gdk::Pixbuf::create_from_data(
                    preview.rgb.data(), Gdk::COLORSPACE_RGB, false, 8, preview.width,
                    preview.height, preview.width * 3);
                if (pixbuf) {
                    const double scale =
                        std::min(1.0, std::min(180.0 / pixbuf->get_width(),
                                               120.0 / pixbuf->get_height()));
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
                    appendToBox(card, image);
                }
            }
            if (preview.kind == FilePreviewKind::Video) {
                addDetail("Video first frame preview");
            }
        } else if (preview.ok && preview.kind == FilePreviewKind::Text) {
            std::string text = preview.text;
            if (text.size() > 400U) {
                text.resize(400U);
                text += "\n...";
            }
            addDetail("Text preview:\n" + text);
        } else {
            addDetail(preview.error.empty() ? "No preview is available for this file type."
                                            : "No preview: " + preview.error);
        }
        appendToBox(parentBox, card);
        shownFiles.push_back(record.path);
        ++fileItems;
    }

    void showFolderPreview(const FolderNode& node) {
        if (previewModal) {
            gui::hideWindow(*previewModal);
            previewModal.reset();
        }
        try {
            Gtk::Window* parent = dynamic_cast<Gtk::Window*>(owner.get_toplevel());
#if DUPLI_GTKMM_MAJOR >= 4
            previewModal = parent != nullptr
                               ? std::make_unique<Gtk::Dialog>("Folder preview: " + node.name,
                                                               *parent, true)
                               : std::make_unique<Gtk::Dialog>("Folder preview: " + node.name);
#else
            previewModal = std::make_unique<Gtk::Dialog>();
            previewModal->set_title("Folder preview: " + node.name);
            if (parent != nullptr) {
                previewModal->set_transient_for(*parent);
            }
            previewModal->set_modal(true);
#endif
            addCssClass(*previewModal, "file-preview-dialog");
            previewModal->set_default_size(900, 640);
            if (Gtk::Button* closeButton =
                    previewModal->add_button("Close", Gtk::RESPONSE_CLOSE)) {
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
            heading.set_text("Folder preview: " + displayName(node.path));
            heading.set_xalign(0.0F);
            heading.set_ellipsize(kEllipsizeMiddle);
            heading.set_tooltip_text(node.path.string());
            addCssClass(heading, "file-preview-heading");
            appendToBox(*content, heading);

            auto& previewScroll = makeManaged<Gtk::ScrolledWindow>();
            previewScroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
            previewScroll.set_overlay_scrolling(false);
            previewScroll.set_hexpand(true);
            previewScroll.set_vexpand(true);
            auto& list = makeManaged<Gtk::Box>();
            list.set_orientation(kOrientationVertical);
            list.set_spacing(8);

            // Show each set of duplicates as its own section. Unique files
            // are not shown in this preview.
            std::vector<std::string> duplicateKeys;
            std::unordered_set<std::string> seenDuplicateKeys;
            for (const ScanRecord& record : records) {
                if (record.isDirectory || !isUnder(record.path, node.path)) {
                    continue;
                }
                const std::string key = recordKey(record);
                const auto count = hashCounts.find(key);
                if (count == hashCounts.end() || count->second <= 1U) {
                    continue;
                }
                if (seenDuplicateKeys.insert(key).second) {
                    duplicateKeys.push_back(key);
                }
            }
            std::size_t setNumber = 0U;
            for (const std::string& key : duplicateKeys) {
                const auto count = hashCounts.find(key);
                const std::size_t copies = count != hashCounts.end() ? count->second : 0U;
                if (copies <= 1U) {
                    continue;
                }
                ++setNumber;
                auto& section = makeManaged<Gtk::Box>();
                section.set_orientation(kOrientationVertical);
                section.set_spacing(6);
                addCssClass(section, "duplicate-set-section");
                auto& setHeading = makeManaged<Gtk::Label>();
                setHeading.set_markup("<b>Duplicate set " + std::to_string(setNumber) +
                                      " (" + std::to_string(copies) + " copies)</b>");
                setHeading.set_xalign(0.0F);
                addCssClass(setHeading, "duplicate-set-heading");
                appendToBox(section, setHeading);
                for (const ScanRecord& candidate : records) {
                    if (candidate.isDirectory || recordKey(candidate) != key) {
                        continue;
                    }
                    addFileCard(section, candidate, true);
                }
                appendToBox(list, section);
            }
            if (duplicateKeys.empty()) {
                auto& empty = makeManaged<Gtk::Label>();
                empty.set_text("No duplicates in this folder.");
                empty.set_xalign(0.0F);
                addCssClass(empty, "empty-label");
                appendToBox(list, empty);
            }
#if DUPLI_GTKMM_MAJOR >= 4
            previewScroll.set_child(list);
#else
            previewScroll.add(list);
#endif
            appendToBox(*content, previewScroll, true);
            gui::showDialog(*previewModal);
            previewModal->fullscreen();
            gui::showWidgetTree(*previewModal);
            logger.info("Folder preview opened for " + node.path.string() + " with " +
                        std::to_string(node.files.size()) + " file(s)");
        } catch (const std::exception& exception) {
            logger.error(std::string("Could not show the folder preview: ") + exception.what());
        }
    }

    void addFolderRows(Gtk::Box& parentBox, FolderNode& node, int depth) {
        if (node.totalDuplicateFiles == 0U) {
            return;
        }
        auto& row = makeManaged<Gtk::Box>();
        row.set_orientation(kOrientationHorizontal);
        row.set_spacing(4);
        addCssClass(row, "result-folder-row");

        auto& check = makeManaged<Gtk::CheckButton>();
        const std::string folderKey = pathKey(node.path);
        check.set_active(uncheckedFolders.count(folderKey) == 0U);
        check.set_tooltip_text("Include this folder in de-duplication");
        addCssClass(check, "result-folder-check");
        folderChecks[folderKey] = &check;
        check.signal_toggled().connect([this, folderKey, &check] {
            const bool active = check.get_active();
            if (active) {
                uncheckedFolders.erase(folderKey);
            } else {
                uncheckedFolders.insert(folderKey);
            }
            // Keep every subfolder checkbox in this hierarchy in the same
            // state. Unchecking a folder unchecks all subfolders below it.
            const std::filesystem::path parentPath(folderKey);
            for (auto& entry : folderChecks) {
                if (entry.first == folderKey || entry.second == nullptr) {
                    continue;
                }
                if (!isUnder(std::filesystem::path(entry.first), parentPath)) {
                    continue;
                }
                if (entry.second->get_active() != active) {
                    entry.second->set_active(active);
                }
            }
            recomputeExclusions();
        });
        appendToBox(row, check);

        // The checkbox stays at the extreme left. The folder icon moves to the
        // right with the folder nesting depth.
        if (depth > 0) {
            auto& indent = makeManaged<Gtk::Box>();
            indent.set_size_request(depth * 18, -1);
            appendToBox(row, indent);
        }

        auto& icon = makeIcon("folder", 16);
        {
#if DUPLI_GTKMM_MAJOR >= 4
            auto& iconBox = makeManaged<Gtk::Box>();
            appendToBox(iconBox, icon);
            iconBox.set_tooltip_text("Double-click to preview the files in " + node.path.string());
            auto click = Gtk::GestureClick::create();
            click->set_button(1);
            click->signal_pressed().connect([this, &node](int pressCount, double, double) {
                if (pressCount >= 2) {
                    showFolderPreview(node);
                }
            });
            iconBox.add_controller(click);
            appendToBox(row, iconBox);
#else
            auto& eventBox = makeManaged<Gtk::EventBox>();
            eventBox.add(icon);
            eventBox.set_tooltip_text("Double-click to preview the files in " + node.path.string());
            eventBox.signal_button_press_event().connect(
                [this, &node](GdkEventButton* event) {
                    if (event != nullptr && event->type == GDK_2BUTTON_PRESS &&
                        event->button == 1) {
                        showFolderPreview(node);
                        return true;
                    }
                    return false;
                });
            appendToBox(row, eventBox);
#endif
        }

        auto& label = makeManaged<Gtk::Label>();
        const std::string escapedName = Glib::Markup::escape_text(node.name);
        label.set_markup(
            escapedName + "  (<span foreground=\"#d32f2f\" weight=\"bold\">" +
            std::to_string(node.totalDuplicateFiles) + "</span> duplicate, " +
            std::to_string(node.totalUniqueFiles) + " unique)");
        label.set_xalign(0.0F);
        label.set_ellipsize(kEllipsizeMiddle);
        label.set_hexpand(true);
        label.set_tooltip_text(node.path.string());
        addCssClass(label, "result-folder-name");
        appendToBox(row, label, true);

        auto& viewButton = makeManaged<Gtk::Button>();
        viewButton.set_label("View");
        addCssClass(viewButton, "thin-button");
        addCssClass(viewButton, "folder-view-button");
        viewButton.set_tooltip_text("Open this folder in the file manager");
        const std::filesystem::path folderPath = node.path;
        viewButton.signal_clicked().connect([this, folderPath] {
            openFolderInFileManager(folderPath, logger);
        });
        row.pack_end(viewButton, false, false, 0U);

#if DUPLI_GTKMM_MAJOR >= 4
        auto& clickable = makeManaged<Gtk::Box>();
        clickable.set_orientation(kOrientationHorizontal);
        addCssClass(clickable, "result-row-click");
        appendToBox(clickable, row, true);
        auto rowClick = Gtk::GestureClick::create();
        rowClick->set_button(1);
        rowClick->signal_pressed().connect([this, &clickable](int, double, double) {
            highlightRow(clickable);
        });
        clickable.add_controller(rowClick);
        appendToBox(parentBox, clickable);
#else
        auto& clickable = makeManaged<Gtk::EventBox>();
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
        appendToBox(parentBox, clickable);
#endif
        ++folderRows;

        for (std::unique_ptr<FolderNode>& child : node.children) {
            addFolderRows(parentBox, *child, depth + 1);
        }
    }

    void buildAtomicSection() {
        clearBox(atomicList);
        atomicMoves.clear();
        atomicUnits = 0U;

        const std::vector<AtomicFolderUnit> units = collectAtomicFolderUnits(records);
        const auto strictlyUnder = [](const std::filesystem::path& item,
                                      const std::filesystem::path& folder) {
            return pathKey(item) != pathKey(folder) &&
                   pathKey(item).compare(0U, pathKey(folder).size(), pathKey(folder)) == 0U &&
                   (pathKey(folder).empty() || pathKey(folder).back() == '/' ||
                    pathKey(item).size() == pathKey(folder).size() ||
                    pathKey(item)[pathKey(folder).size()] == '/');
        };

        const auto duplicateFolderGroup = [&](const std::filesystem::path& folder,
                                              const std::string& key) {
            std::vector<std::filesystem::path> members;
            for (const ScanRecord& record : records) {
                if (record.isDirectory && recordKey(record) == key) {
                    members.push_back(record.path.lexically_normal());
                }
            }
            std::sort(members.begin(), members.end(),
                      [](const std::filesystem::path& left,
                         const std::filesystem::path& right) {
                          if (left.string().size() != right.string().size()) {
                              return left.string().size() < right.string().size();
                          }
                          return left.string() < right.string();
                      });
            return members;
        };

        for (const AtomicFolderUnit& unit : units) {
            std::size_t duplicateFilesInside = 0U;
            for (const ScanRecord& record : records) {
                if (record.isDirectory || !strictlyUnder(record.path, unit.path)) {
                    continue;
                }
                const auto count = hashCounts.find(recordKey(record));
                if (count != hashCounts.end() && count->second > 1U) {
                    ++duplicateFilesInside;
                }
            }
            const ScanRecord* folderRecord = nullptr;
            for (const ScanRecord& record : records) {
                if (record.isDirectory && pathKey(record.path) == pathKey(unit.path)) {
                    folderRecord = &record;
                    break;
                }
            }
            std::vector<std::filesystem::path> folderCopies;
            std::filesystem::path keeper;
            bool isDuplicateFolder = false;
            if (folderRecord != nullptr) {
                const std::string key = recordKey(*folderRecord);
                const auto count = hashCounts.find(key);
                if (count != hashCounts.end() && count->second > 1U) {
                    folderCopies = duplicateFolderGroup(unit.path, key);
                    if (folderCopies.size() > 1U) {
                        keeper = folderCopies.front();
                        isDuplicateFolder = pathKey(unit.path) != pathKey(keeper);
                    }
                }
            }
            if (duplicateFilesInside == 0U && !isDuplicateFolder) {
                const std::string key =
                    folderRecord != nullptr ? recordKey(*folderRecord) : std::string{};
                if (key.empty()) {
                    continue;
                }
                // The folder itself can be the keeper of an exact duplicate
                // group. Show it only when another exact copy is present.
                if (folderCopies.size() <= 1U) {
                    continue;
                }
            }
            ++atomicUnits;

            auto& row = makeManaged<Gtk::Box>();
            row.set_orientation(kOrientationVertical);
            row.set_spacing(2);
            addCssClass(row, "atomic-row");

            auto& topRow = makeManaged<Gtk::Box>();
            topRow.set_orientation(kOrientationHorizontal);
            topRow.set_spacing(4);
            auto& icon = makeIcon("folder", 16);
            appendToBox(topRow, icon);
            auto& nameLabel = makeManaged<Gtk::Label>();
            nameLabel.set_markup("<b>" + Glib::Markup::escape_text(displayName(unit.path)) +
                                 "</b>");
            nameLabel.set_xalign(0.0F);
            nameLabel.set_ellipsize(kEllipsizeMiddle);
            nameLabel.set_hexpand(true);
            nameLabel.set_tooltip_text(unit.path.string());
            addCssClass(nameLabel, "atomic-folder-name");
            appendToBox(topRow, nameLabel, true);
            auto& viewButton = makeManaged<Gtk::Button>();
            viewButton.set_label("View");
            addCssClass(viewButton, "thin-button");
            addCssClass(viewButton, "folder-view-button");
            viewButton.set_tooltip_text("Open this folder in the file manager");
            const std::filesystem::path folderPath = unit.path;
            viewButton.signal_clicked().connect([this, folderPath] {
                openFolderInFileManager(folderPath, logger);
            });
            topRow.pack_end(viewButton, false, false, 0U);
            appendToBox(row, topRow);

            auto& tagLabel = makeManaged<Gtk::Label>();
            tagLabel.set_text(atomicTagText(unit.properties.tags) + "  |  " +
                              unit.path.string());
            tagLabel.set_xalign(0.0F);
            tagLabel.set_line_wrap(true);
            tagLabel.set_max_width_chars(110);
            tagLabel.set_tooltip_text(unit.path.string());
            addCssClass(tagLabel, "atomic-tag");
            appendToBox(row, tagLabel);

            std::string status;
            if (duplicateFilesInside > 0U) {
                status = std::to_string(duplicateFilesInside) +
                         " duplicate file(s) are inside this folder. Files in this folder are "
                         "kept in place by default.";
            }
            if (isDuplicateFolder) {
                if (!status.empty()) {
                    status += " ";
                }
                status += "This whole folder is an exact duplicate of " +
                          displayName(keeper) + " (" + keeper.string() + ").";
            } else if (!folderCopies.empty()) {
                if (!status.empty()) {
                    status += " ";
                }
                status += "An exact duplicate copy of this folder is " +
                          displayName(keeper) + ".";
            }
            if (status.empty()) {
                status = "This protected folder is kept whole.";
            }
            auto& statusLabel = makeManaged<Gtk::Label>();
            statusLabel.set_text(status);
            statusLabel.set_xalign(0.0F);
            statusLabel.set_line_wrap(true);
            statusLabel.set_max_width_chars(110);
            addCssClass(statusLabel, "atomic-status");
            appendToBox(row, statusLabel);

            if (isDuplicateFolder) {
                auto& moveCheck = makeManaged<Gtk::CheckButton>();
                moveCheck.set_label(
                    "Move this complete duplicate folder to the segregation folder (as one "
                    "unit)");
                moveCheck.set_active(false);
                moveCheck.set_tooltip_text(
                    "Move the complete folder with all its files, not single files");
                addCssClass(moveCheck, "atomic-move-check");
                const std::filesystem::path movePath = unit.path;
                moveCheck.signal_toggled().connect([this, movePath, &moveCheck] {
                    if (moveCheck.get_active()) {
                        if (std::find(atomicMoves.begin(), atomicMoves.end(), movePath) ==
                            atomicMoves.end()) {
                            atomicMoves.push_back(movePath);
                        }
                    } else {
                        atomicMoves.erase(
                            std::remove(atomicMoves.begin(), atomicMoves.end(), movePath),
                            atomicMoves.end());
                    }
                });
                appendToBox(row, moveCheck);
            }

            appendToBox(atomicList, row);
        }
        atomicSection.set_visible(atomicUnits > 0U);
        if (atomicUnits > 0U) {
            gui::showWidgetTree(atomicList);
        }
    }

    void setResults(const std::vector<std::filesystem::path>& newRoots,
                    const std::vector<ScanRecord>& newRecords) {
        clear();
        records = newRecords;
        for (const ScanRecord& record : records) {
            ++hashCounts[recordKey(record)];
        }
        for (const std::filesystem::path& root : newRoots) {
            auto data = std::make_unique<RootData>();
            data->root = root;
            data->tree = buildTree(root);
            data->content = std::make_unique<Gtk::Box>();
            data->content->set_orientation(kOrientationVertical);
            data->content->set_spacing(2);
            data->content->set_margin_start(4);
            data->content->set_margin_end(4);
            data->content->set_margin_top(4);
            data->content->set_margin_bottom(4);
            addFolderRows(*data->content, *data->tree, 0);
            const std::string name = root.filename().string().empty()
                                         ? root.string()
                                         : displayName(root);
            auto& tabLabel = makeManaged<Gtk::Label>();
            tabLabel.set_markup("<b>" + Glib::Markup::escape_text(name) + "</b>");
            tabLabel.set_tooltip_text(root.string());
            addCssClass(tabLabel, "result-tab-label");
            notebook.append_page(*data->content, tabLabel);
            roots.push_back(std::move(data));
        }
        buildAtomicSection();
        recomputeExclusions();
        gui::showWidgetTree(notebook);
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
        folderChecks.clear();
        highlightedRow = nullptr;
        shownFiles.clear();
        folderRows = 0U;
        fileItems = 0U;
        atomicMoves.clear();
        atomicUnits = 0U;
        atomicSection.set_visible(false);
        clearBox(atomicList);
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
    const std::filesystem::path folder = file.lexically_normal().parent_path();
    for (std::unique_ptr<Impl::RootData>& root : m_impl->roots) {
        std::function<void(Impl::FolderNode&)> visit = [&](Impl::FolderNode& node) {
            if (pathKey(node.path) == pathKey(folder)) {
                m_impl->showFolderPreview(node);
                return;
            }
            for (std::unique_ptr<Impl::FolderNode>& child : node.children) {
                visit(*child);
            }
        };
        if (root->tree) {
            visit(*root->tree);
        }
        if (m_impl->previewModal) {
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

std::size_t ResultsView::atomicUnitCount() const {
    return m_impl->atomicUnits;
}

bool ResultsView::isAtomicSectionVisible() const {
    return m_impl->atomicSection.get_visible();
}

std::vector<std::filesystem::path> ResultsView::selectedAtomicFolderMoves() const {
    return m_impl->atomicMoves;
}

} // namespace dupli::gui
