#pragma once

#include <filesystem>

namespace dupli {

enum class ThemeMode {
    Dark,
    Light,
};

[[nodiscard]] const char* themeModeId(ThemeMode mode);
[[nodiscard]] ThemeMode parseThemeMode(const std::string& value);

// Global application settings stored in a small text file.
// Dark theme is the default. Hidden files are included by default, and
// symbolic links and network paths are not followed by default.
class AppSettings final {
public:
    explicit AppSettings(std::filesystem::path file);

    [[nodiscard]] ThemeMode theme() const noexcept;
    // Saves the theme to disk. Throws std::runtime_error when writing fails.
    void setTheme(ThemeMode mode);

    [[nodiscard]] bool includeHiddenFiles() const noexcept;
    // Saves the setting to disk. Throws std::runtime_error when writing fails.
    void setIncludeHiddenFiles(bool include);

    [[nodiscard]] bool skipSymlinksAndNetworkPaths() const noexcept;
    // Saves the setting to disk. Throws std::runtime_error when writing fails.
    void setSkipSymlinksAndNetworkPaths(bool skip);

    [[nodiscard]] const std::filesystem::path& file() const noexcept;

private:
    void save() const;

    std::filesystem::path m_file;
    ThemeMode m_theme{ThemeMode::Dark};
    bool m_includeHiddenFiles{true};
    bool m_skipSymlinksAndNetworkPaths{true};
};

} // namespace dupli
