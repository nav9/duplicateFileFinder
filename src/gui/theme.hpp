#pragma once

#include <string>

#include "core/settings/app_settings.hpp"

namespace dupli::gui {

// Loads the application style sheet for the chosen theme. Dark is the default.
// Throws std::runtime_error when no display is available or the CSS is invalid.
void applyTheme(ThemeMode mode = ThemeMode::Dark);

// Returns the stylesheet text for a theme. Exposed for tests.
[[nodiscard]] std::string themeStylesheet(ThemeMode mode);

} // namespace dupli::gui
