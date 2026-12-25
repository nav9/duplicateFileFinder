#pragma once

#include <vector>

#include <gtkmm.h>

namespace dupli::gui {

// Name shared by the desktop file and the installed icon theme entry.
inline constexpr const char* kAppIconName = "org.duplifinder.DuplicateFileFinder";

// SVG source of the application icon. Generated from
// assets/icons/org.duplifinder.DuplicateFileFinder.svg at build time.
[[nodiscard]] const char* appIconSvg();

// Renders the SVG icon at one square pixel size.
// Returns an empty pointer when the SVG image loader is not available.
[[nodiscard]] Glib::RefPtr<Gdk::Pixbuf> loadAppIcon(int size);

// Returns the icon at the standard window and taskbar sizes.
[[nodiscard]] std::vector<Glib::RefPtr<Gdk::Pixbuf>> loadAppIconSet();

// Sets the window icon used by the taskbar and the window switcher.
// Returns false when the icon could not be loaded.
bool applyWindowIcon(Gtk::Window& window);

} // namespace dupli::gui
