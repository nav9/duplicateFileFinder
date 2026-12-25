#include "gui/widgets/resize_grip.hpp"

#include <algorithm>

#include "gui/gtk_helpers.hpp"

namespace dupli::gui {

ScreenLimits screenWorkarea(Gtk::Window& window) {
    try {
        const auto gdkWindow = window.get_window();
        const auto display = window.get_display();
        if (gdkWindow && display) {
            const auto monitor = display->get_monitor_at_window(gdkWindow);
            if (monitor) {
                Gdk::Rectangle area;
                monitor->get_workarea(area);
                if (area.get_width() > 0 && area.get_height() > 0) {
                    return ScreenLimits{area.get_width(), area.get_height()};
                }
            }
        }
    } catch (...) {
        // No display or monitor information; use the screen fallback below.
    }
    const auto screen = Gdk::Screen::get_default();
    if (screen) {
        return ScreenLimits{screen->get_width(), screen->get_height()};
    }
    return ScreenLimits{};
}

ResizeGrip::ResizeGrip(Gtk::Window& window) : m_window(window) {
    set_size_request(16, 16);
    set_halign(kAlignEnd);
    set_valign(kAlignEnd);
    set_visible_window(true);
    set_above_child(false);
    set_tooltip_text("Drag to resize the window");
    addCssClass(*this, "resize-grip");
    add_events(Gdk::BUTTON_PRESS_MASK | Gdk::POINTER_MOTION_MASK | Gdk::BUTTON_RELEASE_MASK);

    auto& glyph = makeManaged<Gtk::Label>();
    glyph.set_text("◢");
    addCssClass(glyph, "resize-grip-glyph");
    add(glyph);

    signal_button_press_event().connect([this](GdkEventButton* event) {
        return onButtonPress(event);
    });
}

ResizeGrip::~ResizeGrip() {
    m_motionConnection.disconnect();
    m_releaseConnection.disconnect();
}

bool ResizeGrip::onButtonPress(GdkEventButton* event) {
    if (event == nullptr || event->button != 1 || event->type != GDK_BUTTON_PRESS) {
        return false;
    }
    m_dragging = true;
    m_startX = static_cast<int>(event->x_root);
    m_startY = static_cast<int>(event->y_root);
    m_startWidth = m_window.get_width();
    m_startHeight = m_window.get_height();
    if (m_startWidth <= 0 || m_startHeight <= 0) {
        m_window.get_size(m_startWidth, m_startHeight);
    }

    m_window.add_events(Gdk::POINTER_MOTION_MASK | Gdk::BUTTON_RELEASE_MASK);
    m_motionConnection =
        m_window.signal_motion_notify_event().connect([this](GdkEventMotion* motion) {
            return onMotion(motion);
        });
    m_releaseConnection =
        m_window.signal_button_release_event().connect([this](GdkEventButton* release) {
            return onButtonRelease(release);
        });
    return true;
}

bool ResizeGrip::onMotion(GdkEventMotion* event) {
    if (!m_dragging || event == nullptr) {
        return false;
    }
    int minWidth = 0;
    int minHeight = 0;
    m_window.get_size_request(minWidth, minHeight);
    const ScreenLimits limits = screenWorkarea(m_window);

    int newWidth = m_startWidth + (static_cast<int>(event->x_root) - m_startX);
    int newHeight = m_startHeight + (static_cast<int>(event->y_root) - m_startY);
    newWidth = std::max(newWidth, minWidth);
    newHeight = std::max(newHeight, minHeight);
    if (limits.width > 0) {
        newWidth = std::min(newWidth, limits.width);
    }
    if (limits.height > 0) {
        newHeight = std::min(newHeight, limits.height);
    }
    m_window.resize(newWidth, newHeight);
    return true;
}

bool ResizeGrip::onButtonRelease(GdkEventButton* event) {
    if (event == nullptr) {
        return false;
    }
    m_dragging = false;
    m_motionConnection.disconnect();
    m_releaseConnection.disconnect();
    return true;
}

} // namespace dupli::gui
