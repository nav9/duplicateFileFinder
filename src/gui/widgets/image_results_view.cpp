#include "gui/widgets/image_results_view.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <utility>

#include <gdkmm/pixbuf.h>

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

} // namespace

ImageResultsView::ImageResultsView(RotatingFileLogger& logger)
    : m_logger(logger), m_columnsBox(kOrientationHorizontal) {
    set_orientation(kOrientationVertical);
    set_spacing(4);
    set_hexpand(true);
    set_vexpand(true);

    m_scroll.set_policy(kPolicyAutomatic, kPolicyAutomatic);
    m_scroll.set_overlay_scrolling(false);
    m_scroll.set_hexpand(true);
    m_scroll.set_vexpand(true);
    m_scroll.set_min_content_height(180);
    addCssClass(m_scroll, "image-results-scroll");

    m_columnsBox.set_spacing(8);
    addCssClass(m_columnsBox, "image-results-columns");
#if DUPLI_GTKMM_MAJOR >= 4
    m_scroll.set_child(m_columnsBox);
#else
    m_scroll.add(m_columnsBox);
#endif
    appendToBox(*this, m_scroll, true);
}

ImageResultsView::~ImageResultsView() = default;

void ImageResultsView::clear() {
    for (Gtk::Widget* child : m_columnsBox.get_children()) {
        m_columnsBox.remove(*child);
    }
    m_thumbnailCount = 0U;
    m_folderRowCount = 0U;
    m_thumbnailPaths.clear();
    m_folderPaths.clear();
}

void ImageResultsView::setResults(const std::vector<std::filesystem::path>& roots,
                                  const ImageScanResult& result) {
    clear();
    for (std::size_t index = 0U; index < roots.size(); ++index) {
        addColumn(roots[index], index, result);
    }
    if (m_folderRowCount == 0U) {
        auto& empty = makeManaged<Gtk::Label>();
        empty.set_text(
            "No images with a perceptual hash match and a different BLAKE3 hash were found.");
        empty.set_line_wrap(true);
        empty.set_margin_start(12);
        empty.set_margin_end(12);
        empty.set_margin_top(8);
        empty.set_margin_bottom(8);
        addCssClass(empty, "empty-label");
        appendToBox(m_columnsBox, empty);
        gui::showWidgetTree(m_columnsBox);
    }
}

void ImageResultsView::addColumn(const std::filesystem::path& root, std::size_t index,
                                 const ImageScanResult& result) {
    std::map<std::string, std::pair<std::filesystem::path, std::vector<std::filesystem::path>>>
        grouped;
    for (const ImageRecord& record : result.records) {
        if (!record.perceptualMatchOnly || !isSameOrUnder(record.path, root)) {
            continue;
        }
        const std::filesystem::path folder = record.path.parent_path().lexically_normal();
        const std::string key = folder.string();
        auto& entry = grouped[key];
        if (entry.first.empty()) {
            entry.first = folder;
        }
        entry.second.push_back(record.path);
    }

    auto& column = gui::makeManaged<Gtk::Box>();
    column.set_orientation(kOrientationVertical);
    column.set_spacing(4);
    column.set_size_request(230, -1);
    addCssClass(column, "result-column");
    addCssClass(column, "image-results-column");
    column.set_name("image-results-column-" + std::to_string(index));

    const std::string rootName =
        root.filename().empty() ? root.string() : root.filename().string();
    auto& title = gui::makeManaged<Gtk::Label>();
    title.set_text(rootName);
    title.set_xalign(0.0F);
    title.set_ellipsize(kEllipsizeMiddle);
    title.set_tooltip_text(root.string());
    addCssClass(title, "result-column-title");
    appendToBox(column, title);

    std::size_t columnImages = 0U;
    auto& meta = gui::makeManaged<Gtk::Label>();
    meta.set_xalign(0.0F);
    addCssClass(meta, "image-column-meta");
    appendToBox(column, meta);

    for (const auto& item : grouped) {
        columnImages += item.second.second.size();
        appendToBox(column, addFolderRow(item.second.first, item.second.second));
    }

    meta.set_text(std::to_string(columnImages) +
                  (columnImages == 1U ? " image with a different BLAKE3 hash"
                                      : " images with a different BLAKE3 hash"));
    appendToBox(m_columnsBox, column, false);
    gui::showWidgetTree(column);
}

Gtk::Box& ImageResultsView::addFolderRow(const std::filesystem::path& folder,
                                         const std::vector<std::filesystem::path>& images) {
    auto& row = gui::makeManaged<Gtk::Box>();
    row.set_orientation(kOrientationVertical);
    row.set_spacing(3);
    addCssClass(row, "image-folder-row");
    row.set_tooltip_text(folder.string());

    auto& label = gui::makeManaged<Gtk::Label>();
    label.set_text(folder.filename().empty() ? folder.string() : folder.filename().string());
    label.set_xalign(0.0F);
    label.set_ellipsize(kEllipsizeMiddle);
    label.set_tooltip_text(folder.string());
    addCssClass(label, "image-folder-name");
    appendToBox(row, label);

    auto& strip = gui::makeManaged<Gtk::Box>();
    strip.set_orientation(kOrientationHorizontal);
    strip.set_spacing(4);
    addCssClass(strip, "image-thumbnail-strip");
    for (const std::filesystem::path& image : images) {
        strip.pack_start(makeThumbnail(image), false, false);
        m_thumbnailPaths.push_back(image);
        ++m_thumbnailCount;
    }
    appendToBox(row, strip);
    m_folderPaths.push_back(folder);
    ++m_folderRowCount;
    gui::showWidgetTree(row);
    return row;
}

Gtk::Widget& ImageResultsView::makeThumbnail(const std::filesystem::path& image) {
    auto& cell = gui::makeManaged<Gtk::Box>();
    cell.set_orientation(kOrientationVertical);
    cell.set_size_request(64, 64);
    addCssClass(cell, "image-thumbnail");
    cell.set_tooltip_text("Perceptual hash match with a different BLAKE3 hash: " +
                          image.string());

    bool addedImage = false;
    const FilePreview preview = loadFilePreview(image, 64);
    if (preview.ok && preview.kind == FilePreviewKind::Image && !preview.rgb.empty() &&
        preview.width > 0 && preview.height > 0) {
        auto pixbuf = Gdk::Pixbuf::create_from_data(
            preview.rgb.data(), Gdk::COLORSPACE_RGB, false, 8, preview.width, preview.height,
            preview.width * 3);
        if (pixbuf) {
            const double scale =
                std::min(1.0, std::min(56.0 / pixbuf->get_width(), 56.0 / pixbuf->get_height()));
            auto shown = pixbuf->copy();
            if (scale < 1.0) {
                shown = shown->scale_simple(
                    std::max(1, static_cast<int>(shown->get_width() * scale)),
                    std::max(1, static_cast<int>(shown->get_height() * scale)),
                    Gdk::INTERP_BILINEAR);
            }
#if DUPLI_GTKMM_MAJOR >= 4
            auto& picture = gui::makeManaged<Gtk::Picture>();
            picture.set_pixbuf(shown);
            addCssClass(picture, "image-thumbnail-image");
            cell.set_center_widget(picture);
#else
            auto& picture = gui::makeManaged<Gtk::Image>();
            picture.set(shown);
            addCssClass(picture, "image-thumbnail-image");
            cell.pack_start(picture, true, true);
#endif
            addedImage = true;
        }
    }
    if (!addedImage) {
        auto& placeholder = gui::makeManaged<Gtk::Label>();
        placeholder.set_text("IMG");
        addCssClass(placeholder, "image-thumbnail-placeholder");
        appendToBox(cell, placeholder, true);
    }
    m_logger.info("Image result thumbnail: " + image.string());
    return cell;
}

} // namespace dupli::gui
