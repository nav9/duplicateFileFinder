#include "core/settings/app_settings.hpp"

#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace dupli {
namespace {

std::string trimRight(std::string value) {
    while (!value.empty() &&
           (value.back() == '\r' || value.back() == '\n' || value.back() == ' ' ||
            value.back() == '\t')) {
        value.pop_back();
    }
    return value;
}

bool parseBoolSetting(const std::string& value, bool fallback) {
    if (value == "1" || value == "true" || value == "yes" || value == "on") {
        return true;
    }
    if (value == "0" || value == "false" || value == "no" || value == "off") {
        return false;
    }
    return fallback;
}

} // namespace

const char* themeModeId(ThemeMode mode) {
    return mode == ThemeMode::Light ? "light" : "dark";
}

ThemeMode parseThemeMode(const std::string& value) {
    return value == "light" ? ThemeMode::Light : ThemeMode::Dark;
}

AppSettings::AppSettings(std::filesystem::path file) : m_file(std::move(file)) {
    std::ifstream input(m_file);
    std::string line;
    while (std::getline(input, line)) {
        const std::string themeKey = "theme=";
        const std::string hiddenKey = "include_hidden_files=";
        const std::string skipLinksKey = "skip_symlinks_and_network_paths=";
        if (line.rfind(themeKey, 0) == 0) {
            m_theme = parseThemeMode(trimRight(line.substr(themeKey.size())));
        } else if (line.rfind(hiddenKey, 0) == 0) {
            m_includeHiddenFiles =
                parseBoolSetting(trimRight(line.substr(hiddenKey.size())), m_includeHiddenFiles);
        } else if (line.rfind(skipLinksKey, 0) == 0) {
            m_skipSymlinksAndNetworkPaths = parseBoolSetting(
                trimRight(line.substr(skipLinksKey.size())), m_skipSymlinksAndNetworkPaths);
        }
    }
}

ThemeMode AppSettings::theme() const noexcept {
    return m_theme;
}

void AppSettings::setTheme(ThemeMode mode) {
    m_theme = mode;
    save();
}

bool AppSettings::includeHiddenFiles() const noexcept {
    return m_includeHiddenFiles;
}

void AppSettings::setIncludeHiddenFiles(bool include) {
    m_includeHiddenFiles = include;
    save();
}

bool AppSettings::skipSymlinksAndNetworkPaths() const noexcept {
    return m_skipSymlinksAndNetworkPaths;
}

void AppSettings::setSkipSymlinksAndNetworkPaths(bool skip) {
    m_skipSymlinksAndNetworkPaths = skip;
    save();
}

const std::filesystem::path& AppSettings::file() const noexcept {
    return m_file;
}

void AppSettings::save() const {
    std::error_code error;
    if (m_file.has_parent_path()) {
        std::filesystem::create_directories(m_file.parent_path(), error);
        if (error) {
            throw std::runtime_error("Cannot create settings folder: " + error.message());
        }
    }

    const std::filesystem::path temporary = m_file.string() + ".tmp";
    {
        std::ofstream output(temporary, std::ios::trunc);
        if (!output) {
            throw std::runtime_error("Cannot write settings file '" + m_file.string() + "'");
        }
        output << "theme=" << themeModeId(m_theme) << '\n';
        output << "include_hidden_files=" << (m_includeHiddenFiles ? "1" : "0") << '\n';
        output << "skip_symlinks_and_network_paths=" << (m_skipSymlinksAndNetworkPaths ? "1" : "0")
               << '\n';
        output.flush();
        if (!output) {
            throw std::runtime_error("Cannot write settings file '" + m_file.string() + "'");
        }
    }
    std::filesystem::rename(temporary, m_file, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("Cannot save settings file '" + m_file.string() + "': " +
                                 error.message());
    }
}

} // namespace dupli
