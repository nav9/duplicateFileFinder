#pragma once

#include <gtkmm.h>

namespace dupli::gui {

struct ScreenLimits final {
    int width{0};
    int height{0};
};

// Returns the usable area of the monitor that shows the window. Falls back
// to the screen size when no monitor is available.
[[nodiscard]] ScreenLimits screenWorkarea(Gtk::Window& window);

// Small draggable handle placed at the lower-right corner of the window.
// Dragging it resizes the window and never lets the window grow past the
// monitor workarea or shrink below the window's minimum size.
class ResizeGrip final : public Gtk::EventBox {
public:
    explicit ResizeGrip(Gtk::Window& window);
    ~ResizeGrip() override;

    ResizeGrip(const ResizeGrip&) = delete;
    ResizeGrip& operator=(const ResizeGrip&) = delete;
    ResizeGrip(ResizeGrip&&) = delete;
    ResizeGrip& operator=(ResizeGrip&&) = delete;

private:
    bool onButtonPress(GdkEventButton* event);
    bool onMotion(GdkEventMotion* event);
    bool onButtonRelease(GdkEventButton* event);

    Gtk::Window& m_window;
    sigc::connection m_motionConnection;
    sigc::connection m_releaseConnection;
    bool m_dragging{false};
    int m_startX{0};
    int m_startY{0};
    int m_startWidth{0};
    int m_startHeight{0};
};

} // namespace dupli::gui
