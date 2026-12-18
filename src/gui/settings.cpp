#include "dupli/gui/settings.hpp"

#include "dupli/json.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace dupli {
namespace gui {

namespace {

constexpr int kSettingsVersion = 2;

double clampNumber(double value, double minimum, double maximum, double fallback) {
    if (value < minimum || value > maximum) return fallback;
    return value;
}

std::string read_string(const json::Value& value, const std::string& fallback = {}) {
    return value.is_string() ? value.as_string() : fallback;
}

} // namespace

Settings& Settings::getInstance() {
    static Settings instance;
    return instance;
}

Settings::Settings() {
    load();
}

std::string Settings::get_settings_path() {
    return (PlatformPaths::get_config_dir() / "settings.json").string();
}

std::string Settings::journalPath() const {
    return (PlatformPaths::get_data_dir() / "operations.jsonl").string();
}

bool Settings::load() {
    m_loadError.clear();
    const std::filesystem::path path(get_settings_path());
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        // No settings yet is normal: keep the safe defaults shown above.
        return true;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();

    json::ParseError parseError;
    auto parsed = json::parse(text, &parseError);
    if (!parsed) {
        // Preserve the unusable file for inspection instead of overwriting it,
        // then continue with safe defaults. The UI surfaces loadError().
        std::error_code ignored;
        std::filesystem::rename(path, path.string() + ".corrupt", ignored);
        m_loadError = "Settings were unreadable (" + parseError.message +
                      "); defaults restored. The old file was kept as settings.json.corrupt.";
        resetToDefaults();
        return false;
    }

    const int version = static_cast<int>((*parsed)["version"].as_int());
    if (version > kSettingsVersion) {
        m_loadError = "Settings were written by a newer version; defaults are used.";
        resetToDefaults();
        return false;
    }

    // Every assignment is validated; a bad value leaves the default in place.
    dark_theme = (*parsed)["general"]["dark_theme"].as_bool(dark_theme);
    confirmations_enabled =
        (*parsed)["general"]["confirmations"].as_bool(confirmations_enabled);
    last_browse_folder = read_string((*parsed)["general"]["last_browse_folder"]);
    workspace_folder = read_string((*parsed)["general"]["workspace_folder"]);
    last_workspace = read_string((*parsed)["general"]["last_workspace"]);

    show_hidden_entries =
        (*parsed)["scanning"]["include_hidden"].as_bool(show_hidden_entries);
    follow_filesystem_boundaries =
        (*parsed)["scanning"]["cross_boundaries"].as_bool(follow_filesystem_boundaries);
    compare_whole_trees =
        (*parsed)["scanning"]["compare_trees"].as_bool(compare_whole_trees);
    multithreading_enabled =
        (*parsed)["scanning"]["multithreading_enabled"].as_bool(multithreading_enabled);

    const double bufferValue = (*parsed)["scanning"]["hash_buffer_size"].as_double(
        static_cast<double>(hash_buffer_size));
    hash_buffer_size = static_cast<size_t>(
        clampNumber(bufferValue, 4096.0, 16.0 * 1024 * 1024, 65536.0));

    const std::string mode = (*parsed)["duplicates"]["default_mode"].as_string();
    if (mode == "quarantine" || mode == "unique" || mode == "merge") {
        default_mode = mode;
    }
    perceptual_hash_enabled = (*parsed)["duplicates"]["perceptual_hash_enabled"].as_bool(
        perceptual_hash_enabled);
    const double hashSize = (*parsed)["duplicates"]["perceptual_hash_size"].as_double(
        static_cast<double>(perceptual_hash_size));
    // 0 is the "Actual image size" choice; positive values are fixed grid sizes.
    if (hashSize == 0.0 || (hashSize >= 4.0 && hashSize <= 128.0)) {
        perceptual_hash_size = static_cast<int>(hashSize);
    }
    perceptual_keep_smaller = (*parsed)["duplicates"]["perceptual_keep_smaller"].as_bool(
        perceptual_keep_smaller);
    external_application = read_string((*parsed)["general"]["external_application"]);

    sentences_trim_whitespace =
        (*parsed)["sentences"]["trim_whitespace"].as_bool(sentences_trim_whitespace);
    sentences_collapse_whitespace =
        (*parsed)["sentences"]["collapse_whitespace"].as_bool(sentences_collapse_whitespace);
    sentences_case_insensitive =
        (*parsed)["sentences"]["case_insensitive"].as_bool(sentences_case_insensitive);
    sentences_line_mode =
        (*parsed)["sentences"]["line_mode"].as_bool(sentences_line_mode);
    sentences_punctuation_mode =
        (*parsed)["sentences"]["punctuation_mode"].as_bool(sentences_punctuation_mode);
    sentences_start_marker = read_string((*parsed)["sentences"]["start_marker"]);
    sentences_end_marker = read_string((*parsed)["sentences"]["end_marker"]);

    useless_custom_patterns = (*parsed)["useless"]["custom_patterns"].as_string();

    logging_enabled = (*parsed)["logging"]["enabled"].as_bool(logging_enabled);
    const std::string level = (*parsed)["logging"]["level"].as_string();
    if (level == "Trace" || level == "Debug" || level == "Info" || level == "Warning" ||
        level == "Error" || level == "Critical") {
        log_level = level;
    }
    const double maxSize =
        (*parsed)["logging"]["max_file_size"].as_double(static_cast<double>(log_max_file_size));
    log_max_file_size = static_cast<size_t>(
        clampNumber(maxSize, 64.0 * 1024, 1024.0 * 1024 * 1024, 10.0 * 1024 * 1024));
    const double maxFiles = (*parsed)["logging"]["max_files"].as_double(log_max_files);
    log_max_files = static_cast<int>(clampNumber(maxFiles, 1.0, 50.0, 5.0));
    return true;
}

bool Settings::save() {
    m_saveError.clear();
    PlatformPaths::ensure_directories_exist();
    const std::filesystem::path path(get_settings_path());
    const std::filesystem::path temporary(path.string() + ".tmp");

    json::Value logging;
    logging.set("enabled", logging_enabled);
    logging.set("level", log_level);
    logging.set("max_file_size", log_max_file_size);
    logging.set("max_files", log_max_files);

    json::Value scanning;
    scanning.set("include_hidden", show_hidden_entries);
    scanning.set("cross_boundaries", follow_filesystem_boundaries);
    scanning.set("compare_trees", compare_whole_trees);
    scanning.set("multithreading_enabled", multithreading_enabled);
    scanning.set("hash_buffer_size", hash_buffer_size);

    json::Value duplicates;
    duplicates.set("default_mode", default_mode);
    duplicates.set("perceptual_hash_enabled", perceptual_hash_enabled);
    duplicates.set("perceptual_hash_size", perceptual_hash_size);
    duplicates.set("perceptual_keep_smaller", perceptual_keep_smaller);

    json::Value general;
    general.set("dark_theme", dark_theme);
    general.set("confirmations", confirmations_enabled);
    general.set("last_browse_folder", last_browse_folder);
    general.set("workspace_folder", workspace_folder);
    general.set("last_workspace", last_workspace);
    general.set("external_application", external_application);

    json::Value sentences;
    sentences.set("trim_whitespace", sentences_trim_whitespace);
    sentences.set("collapse_whitespace", sentences_collapse_whitespace);
    sentences.set("case_insensitive", sentences_case_insensitive);
    sentences.set("line_mode", sentences_line_mode);
    sentences.set("punctuation_mode", sentences_punctuation_mode);
    sentences.set("start_marker", sentences_start_marker);
    sentences.set("end_marker", sentences_end_marker);

    json::Value useless;
    useless.set("custom_patterns", useless_custom_patterns);

    json::Value root;
    root.set("version", kSettingsVersion);
    root.set("general", general);
    root.set("scanning", scanning);
    root.set("duplicates", duplicates);
    root.set("sentences", sentences);
    root.set("useless", useless);
    root.set("logging", logging);

    const std::string text = json::dump(root, true) + "\n";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            m_saveError = "Could not create " + temporary.string();
            return false;
        }
        file << text;
        file.flush();
        if (!file) {
            m_saveError = "Could not write " + temporary.string();
            return false;
        }
    }

    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    if (error) {
        // On platforms where rename cannot replace an existing file, remove the
        // old one only after the new one is fully written.
        std::filesystem::remove(path, error);
        error.clear();
        std::filesystem::rename(temporary, path, error);
    }
    if (error) {
        m_saveError = "Could not replace settings file: " + error.message();
        return false;
    }
    return true;
}

void Settings::resetToDefaults() {
    dark_theme = true;
    confirmations_enabled = true;
    last_browse_folder.clear();
    workspace_folder.clear();
    last_workspace.clear();
    show_hidden_entries = true;
    follow_filesystem_boundaries = false;
    compare_whole_trees = true;
    multithreading_enabled = true;
    hash_buffer_size = 65536;
    default_mode = "quarantine";
    perceptual_hash_enabled = false;
    perceptual_hash_size = 16;
    perceptual_keep_smaller = false;
    external_application.clear();
    sentences_trim_whitespace = true;
    sentences_collapse_whitespace = false;
    sentences_case_insensitive = false;
    sentences_line_mode = true;
    sentences_punctuation_mode = false;
    sentences_start_marker.clear();
    sentences_end_marker.clear();
    useless_custom_patterns.clear();
    logging_enabled = true;
    log_level = "Info";
    log_max_file_size = 10485760;
    log_max_files = 5;
}

} // namespace gui
} // namespace dupli
