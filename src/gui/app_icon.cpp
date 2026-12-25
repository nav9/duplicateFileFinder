#include "gui/app_icon.hpp"

#include <cstring>
#include <exception>
#include <string>

#include "app_icon_svg.hpp"

namespace dupli::gui {
namespace {

constexpr int kBaseIconSize = 256;
constexpr int kIconSizes[] = {16, 24, 32, 48, 64, 128, 256};

Glib::RefPtr<Gdk::Pixbuf> renderBaseIcon() {
    const char* svg = appIconSvg();
    auto loader = Gdk::PixbufLoader::create();
    loader->write(reinterpret_cast<const guint8*>(svg), static_cast<gsize>(std::strlen(svg)));
    loader->close();
    auto pixbuf = loader->get_pixbuf();
    if (!pixbuf || pixbuf->get_width() == kBaseIconSize) {
        return pixbuf;
    }
    return pixbuf->scale_simple(kBaseIconSize, kBaseIconSize, Gdk::INTERP_BILINEAR);
}

} // namespace

const char* appIconSvg() {
    return appIconSvg_data;
}

Glib::RefPtr<Gdk::Pixbuf> loadAppIcon(int size) {
    if (size <= 0) {
        return {};
    }
    try {
        auto base = renderBaseIcon();
        if (!base || base->get_width() == size) {
            return base;
        }
        return base->scale_simple(size, size, Gdk::INTERP_BILINEAR);
    } catch (const std::exception&) {
        // No SVG loader or a broken asset: the window still opens without
        // an icon instead of failing at start-up.
        return {};
    }
}

std::vector<Glib::RefPtr<Gdk::Pixbuf>> loadAppIconSet() {
    std::vector<Glib::RefPtr<Gdk::Pixbuf>> icons;
    for (const int size : kIconSizes) {
        auto pixbuf = loadAppIcon(size);
        if (pixbuf) {
            icons.push_back(pixbuf);
        }
    }
    return icons;
}

bool applyWindowIcon(Gtk::Window& window) {
    const auto icons = loadAppIconSet();
    if (icons.empty()) {
        return false;
    }
#if DUPLI_GTKMM_MAJOR >= 4
    // GTK 4 has no per-window pixbuf icon. Desktop panels use the application
    // id and the installed desktop file with the same icon name.
    static_cast<void>(window);
#else
    window.set_icon_list(icons);
#endif
    return true;
}

} // namespace dupli::gui
