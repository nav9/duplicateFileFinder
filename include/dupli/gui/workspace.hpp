#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace dupli {
namespace gui {

/// One file that this workspace moved to quarantine, remembered so it can be
/// restored individually later. The journal still records the move for the
/// bulk undo; this list is what the Useless Files tab shows.
struct QuarantinedEntry {
    std::string source;
    std::string destination;
    std::string timestamp;
};

/// A saved piece of work: the folders, destination, options and per-tab policy
/// the user was last using, plus the journal that makes its completed operations
/// reversible.
///
/// The application loads the most recently used workspace at startup, so the
/// user never has to save or load a "report": the state is written as it changes.
struct WorkspaceState {
    std::string id;
    std::string name;
    std::string created_at;
    std::string updated_at;

    // Duplicate Files
    std::vector<std::string> roots;
    std::vector<std::string> excludes;
    std::string destination;
    bool include_hidden = true;
    bool cross_boundaries = false;
    bool compare_trees = true;
    std::string mode = "quarantine";
    bool perceptual_hash_enabled = false;
    int perceptual_hash_size = 16; // 0 means "Actual image size"
    bool perceptual_keep_smaller = false;
    /// Automatically move each WebP file into a webp_bkp folder and write a
    /// PNG copy where the WebP used to be (unchecked by default).
    bool convert_webp_to_png = false;
    /// Appended log of every WebP conversion made in this workspace.
    std::vector<std::string> webp_conversion_log;
    /// True when a scan was stopped by the user or the program closed mid-run.
    bool scan_interrupted = false;

    // Useless Files
    std::vector<std::string> useless_roots;
    std::vector<int> useless_presets;
    std::string useless_custom_patterns;
    bool useless_include_hidden = true;
    bool useless_cross_boundaries = false;
    std::string quarantine_folder;
    std::vector<QuarantinedEntry> quarantined;

    // Unique Sentences
    std::vector<std::string> sentence_paths;
    std::vector<std::string> sentence_pasted_labels;
    std::vector<std::string> sentence_pasted_texts;
    bool sentence_trim = true;
    bool sentence_collapse = false;
    bool sentence_case_insensitive = false;
    bool sentence_line_mode = true;
    bool sentence_punctuation_mode = false;
    std::string sentence_start_marker;
    std::string sentence_end_marker;

    /// Path of the append-only journal that belongs to this workspace.
    std::filesystem::path journal_path() const;
};

/// Creates, lists, loads and saves workspace files.
///
/// A workspace is a small JSON document. It is written atomically (temporary
/// file, then rename) every time a setting changes, so a crash can lose at most
/// the last change and never the whole workspace.
class WorkspaceStore {
public:
    /// Folder holding workspace files. The user can override it in Options; by
    /// default it is the per-user application data folder
    /// (~/.local/share/DuplicateManager/workspaces on Linux).
    static std::filesystem::path directory();

    /// Newest first.
    static std::vector<WorkspaceState> list();

    /// Load one workspace by id. On any error the returned state has an empty
    /// id; callers keep their current state.
    static WorkspaceState load(const std::string& id);

    /// Write the workspace, filling in id/timestamps when they are empty.
    static bool save(WorkspaceState& state, std::string* error = nullptr);

    /// Create (but do not save) a new empty workspace with a unique id.
    static WorkspaceState create(const std::string& name);

    /// The most recently updated workspace, or a fresh unsaved default.
    static WorkspaceState most_recent();

    static bool remove(const std::string& id, std::string* error = nullptr);

    /// Make a filesystem-safe id from a display name.
    static std::string make_id(const std::string& name);
};

} // namespace gui
} // namespace dupli
