#include "gui/theme.hpp"

#include <gtkmm.h>

#include <stdexcept>
#include <string>

namespace dupli::gui {
namespace {

// Keep the colours explicit so the three main actions stay readable on both
// light and dark desktop themes. These are intentional product colours.
constexpr const char* kThemeCss = R"css(
window {
    background-color: #f4f6fb;
    color: #1f2937;
}

headerbar {
    background-image: none;
    background-color: #ffffff;
    color: #1f2937;
    border-bottom: 1px solid #dfe3ea;
    box-shadow: none;
    min-height: 46px;
}

headerbar .title {
    font-weight: 700;
    font-size: 15px;
    color: #1f2937;
}

.home-title {
    font-size: 31px;
    font-weight: 800;
    color: #172033;
}

.home-subtitle {
    font-size: 15px;
    color: #5b6472;
}

.page-title {
    font-size: 26px;
    font-weight: 700;
    color: #172033;
}

.page-description {
    font-size: 15px;
    color: #5b6472;
}

button.action {
    min-height: 52px;
    border-radius: 12px;
    font-size: 16px;
    font-weight: 600;
    padding: 6px 24px;
    background-image: none;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.action-primary {
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #1d4ed8;
}

button.action-primary:hover {
    background-color: #1d4ed8;
}

button.action-primary:active {
    background-color: #1e40af;
}

button.action-secondary {
    background-color: #ffffff;
    color: #1f2937;
    border: 1px solid #cbd5e1;
}

button.action-secondary:hover {
    background-color: #eef2ff;
    border-color: #93a4bd;
}

button.action-secondary:active {
    background-color: #e0e7ff;
}

button.back-button {
    min-height: 30px;
    padding: 2px 14px;
    border-radius: 8px;
    font-weight: 600;
    background-image: none;
    background-color: #ffffff;
    color: #1f2937;
    border: 1px solid #cbd5e1;
    box-shadow: none;
    text-shadow: none;
}

button.back-button:hover {
    background-color: #eef2ff;
}

.placeholder-card {
    background-color: #ffffff;
    border: 1px solid #dfe3ea;
    border-radius: 16px;
}

.drop-zone {
    background-color: #ffffff;
    border: 2px dashed #9aa8bd;
    border-radius: 16px;
}

.drop-zone-active {
    background-color: #eaf1ff;
    border-color: #2563eb;
}

.drop-zone-title {
    font-size: 17px;
    font-weight: 700;
    color: #172033;
}

.drop-zone-hint {
    font-size: 13px;
    color: #5b6472;
}

button.browse-button {
    min-height: 38px;
    padding: 4px 22px;
    border-radius: 10px;
    font-size: 14px;
    font-weight: 600;
    background-image: none;
    background-color: #2563eb;
    color: #ffffff;
    border: 1px solid #1d4ed8;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.browse-button:hover {
    background-color: #1d4ed8;
}

button.browse-button:active {
    background-color: #1e40af;
}

.section-title {
    font-size: 14px;
    font-weight: 700;
    color: #172033;
}

.empty-label {
    font-size: 14px;
    color: #5b6472;
}

.feedback-label {
    font-size: 13px;
    color: #334155;
}

.folder-list {
    background-color: #ffffff;
    border: 1px solid #dfe3ea;
    border-radius: 12px;
}

.folder-list row {
    border-bottom: 1px solid #eef1f5;
}

.folder-path {
    font-size: 14px;
    color: #1f2937;
}

button.small-button {
    min-height: 28px;
    padding: 2px 12px;
    border-radius: 8px;
    font-size: 13px;
    font-weight: 600;
    background-image: none;
    background-color: #ffffff;
    color: #334155;
    border: 1px solid #cbd5e1;
    box-shadow: none;
    text-shadow: none;
}

button.small-button:hover {
    background-color: #eef2ff;
    border-color: #93a4bd;
}
)css";

} // namespace

void applyTheme() {
    const auto provider = Gtk::CssProvider::create();
#if DUPLI_GTKMM_MAJOR >= 4
    try {
        provider->load_from_data(kThemeCss);
    } catch (const Glib::Error& error) {
        throw std::runtime_error(std::string("Cannot load application style: ") + error.what());
    }

    const auto display = Gdk::Display::get_default();
    if (!display) {
        throw std::runtime_error("Cannot load application style: no display is available");
    }
    Gtk::StyleContext::add_provider_for_display(display, provider,
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
#else
    if (!provider->load_from_data(kThemeCss)) {
        throw std::runtime_error("Cannot load application style");
    }

    const auto screen = Gdk::Screen::get_default();
    if (!screen) {
        throw std::runtime_error("Cannot load application style: no display is available");
    }
    Gtk::StyleContext::add_provider_for_screen(screen, provider,
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
#endif
}

} // namespace dupli::gui
