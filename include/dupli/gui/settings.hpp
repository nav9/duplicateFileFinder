#pragma once

#include <string>
#include <fstream>

#include "dupli/gui/platform_paths.hpp"

namespace dupli {
namespace gui {

// Versioned, atomically saved user settings. Values are validated on load so a
// hand-edited or corrupted file can never produce an unsafe configuration (for
// example a zero hash buffer or a negative retention count).
//
// Per-workflow choices (folders, destination, patterns, sentence rules) live in
// the workspace, not here. This file only holds genuinely global preferences.
class Settings {
public:
    static Settings& getInstance();

    bool load();
    bool save();
    void resetToDefaults();

    const std::string& loadError() const { return m_loadError; }
    const std::string& saveError() const { return m_saveError; }

    /// Default journal location, used only when no workspace is active.
    std::string journalPath() const;

    // General
    bool dark_theme = true;
    bool confirmations_enabled = true;

    /// Last folder the user picked in any browse dialog. Remembered here (not
    /// only in memory) so the next session reopens where they left off.
    std::string last_browse_folder;

    /// Folder that holds workspace files. Empty means the per-user application
    /// data folder (see WorkspaceStore::directory()).
    std::string workspace_folder;

    /// Workspace loaded last, restored automatically at startup.
    std::string last_workspace;

    // Scanning defaults (applied to new scans only)
    bool show_hidden_entries = true;
    bool follow_filesystem_boundaries = false;
    bool compare_whole_trees = true;
    bool multithreading_enabled = true;
    size_t hash_buffer_size = 65536;

    // Duplicate handling defaults
    std::string default_mode = "quarantine"; // quarantine | unique | merge

    // Perceptual image comparison. It is a separate hint and never replaces the
    // exact BLAKE3 duplicate check.
    bool perceptual_hash_enabled = false;
    int perceptual_hash_size = 16;
    // When visually similar images differ in size, suggest keeping the smaller
    // image instead of the larger one.
    bool perceptual_keep_smaller = false;

    /// Executable the user chose for opening files that need an external app.
    std::string external_application;

    // Unique Sentences defaults.
    bool sentences_trim_whitespace = true;
    bool sentences_collapse_whitespace = false;
    bool sentences_case_insensitive = false;
    bool sentences_line_mode = true;
    bool sentences_punctuation_mode = false;
    std::string sentences_start_marker;
    std::string sentences_end_marker;

    // Useless Files defaults.
    std::string useless_custom_patterns;

    // Logging (enabled by default so the application writes diagnostics to disk)
    bool logging_enabled = true;
    std::string log_level = "Info";
    size_t log_max_file_size = 10485760; // 10 MB
    int log_max_files = 5;

private:
    Settings();
    std::string get_settings_path();

    std::string m_loadError;
    std::string m_saveError;
};

} // namespace gui
} // namespace dupli
