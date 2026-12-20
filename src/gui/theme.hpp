#pragma once

namespace dupli::gui {

// Loads the application style sheet for the current GTK display.
// Throws std::runtime_error when no display is available or the CSS is invalid.
void applyTheme();

} // namespace dupli::gui
