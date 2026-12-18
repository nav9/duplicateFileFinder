#include "dupli/gui/workspace.hpp"

#include "dupli/gui/platform_paths.hpp"
#include "dupli/gui/settings.hpp"
#include "dupli/journal.hpp"
#include "dupli/json.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace dupli {
namespace gui {

namespace {

std::string now_iso() {
    SystemClock clock;
    return clock.now_iso8601();
}

json::Value string_array(const std::vector<std::string>& values) {
    json::Value::Array array;
    array.reserve(values.size());
    for (const auto& value : values) array.emplace_back(value);
    return json::Value(std::move(array));
}

json::Value int_array(const std::vector<int>& values) {
    json::Value::Array array;
    array.reserve(values.size());
    for (int value : values) array.emplace_back(value);
    return json::Value(std::move(array));
}

std::vector<std::string> read_string_array(const json::Value& value) {
    std::vector<std::string> result;
    if (!value.is_array()) return result;
    for (const auto& item : value.as_array()) {
        if (item.is_string()) result.push_back(item.as_string());
    }
    return result;
}

std::vector<int> read_int_array(const json::Value& value) {
    std::vector<int> result;
    if (!value.is_array()) return result;
    for (const auto& item : value.as_array()) {
        if (item.is_number()) result.push_back(static_cast<int>(item.as_int()));
    }
    return result;
}

std::string read_string(const json::Value& value) {
    return value.is_string() ? value.as_string() : std::string();
}

} // namespace

std::filesystem::path WorkspaceState::journal_path() const {
    const std::string base = id.empty() ? std::string("default") : id;
    return WorkspaceStore::directory() / (base + ".journal.jsonl");
}

std::filesystem::path WorkspaceStore::directory() {
    const std::string& configured = Settings::getInstance().workspace_folder;
    if (!configured.empty()) return dupli::path_from_utf8(configured);
    return PlatformPaths::get_data_dir() / "workspaces";
}

std::string WorkspaceStore::make_id(const std::string& name) {
    std::string slug;
    slug.reserve(name.size());
    for (char character : name) {
        const bool safe = (character >= 'a' && character <= 'z') ||
                          (character >= 'A' && character <= 'Z') ||
                          (character >= '0' && character <= '9') || character == '-' ||
                          character == '_';
        slug.push_back(safe ? character : '-');
    }
    while (!slug.empty() && slug.front() == '-') slug.erase(slug.begin());
    while (!slug.empty() && slug.back() == '-') slug.pop_back();
    if (slug.empty()) slug = "workspace";
    if (slug.size() > 48) slug.resize(48);

    const std::string stamp = std::to_string(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    return slug + "-" + stamp;
}

std::vector<WorkspaceState> WorkspaceStore::list() {
    std::vector<WorkspaceState> result;
    std::error_code error;
    const std::filesystem::path dir = directory();
    if (!std::filesystem::is_directory(dir, error)) return result;

    for (const auto& entry : std::filesystem::directory_iterator(dir, error)) {
        if (error) break;
        if (!entry.is_regular_file(error)) continue;
        if (entry.path().extension() != ".json") continue;
        const WorkspaceState state = load(entry.path().stem().string());
        if (!state.id.empty()) result.push_back(state);
    }

    std::stable_sort(result.begin(), result.end(),
                     [](const WorkspaceState& left, const WorkspaceState& right) {
                         return left.updated_at > right.updated_at;
                     });
    return result;
}

WorkspaceState WorkspaceStore::load(const std::string& id) {
    WorkspaceState state;
    if (id.empty()) return state;

    const std::filesystem::path path = directory() / (id + ".json");
    std::ifstream file(path, std::ios::binary);
    if (!file) return state;
    std::ostringstream buffer;
    buffer << file.rdbuf();

    json::ParseError error;
    auto parsed = json::parse(buffer.str(), &error);
    if (!parsed || !parsed->is_object()) return state;

    const json::Value& root = *parsed;
    state.id = read_string(root["id"]);
    if (state.id.empty()) state.id = id;
    state.name = read_string(root["name"]);
    if (state.name.empty()) state.name = state.id;
    state.created_at = read_string(root["created_at"]);
    state.updated_at = read_string(root["updated_at"]);
    state.roots = read_string_array(root["roots"]);
    state.excludes = read_string_array(root["excludes"]);
    state.destination = read_string(root["destination"]);
    state.include_hidden = root["include_hidden"].as_bool(true);
    state.cross_boundaries = root["cross_boundaries"].as_bool(false);
    state.compare_trees = root["compare_trees"].as_bool(true);
    state.mode = read_string(root["mode"]);
    if (state.mode.empty()) state.mode = "quarantine";
    state.perceptual_hash_enabled = root["perceptual_hash_enabled"].as_bool(false);
    state.perceptual_hash_size = static_cast<int>(root["perceptual_hash_size"].as_int(16));
    if (state.perceptual_hash_size != 0 &&
        (state.perceptual_hash_size < 4 || state.perceptual_hash_size > 128)) {
        state.perceptual_hash_size = 16;
    }
    state.perceptual_keep_smaller = root["perceptual_keep_smaller"].as_bool(false);
    state.convert_webp_to_png = root["convert_webp_to_png"].as_bool(false);
    state.webp_conversion_log = read_string_array(root["webp_conversion_log"]);
    state.scan_interrupted = root["scan_interrupted"].as_bool(false);

    state.useless_roots = read_string_array(root["useless_roots"]);
    state.useless_presets = read_int_array(root["useless_presets"]);
    state.useless_custom_patterns = read_string(root["useless_custom_patterns"]);
    state.useless_include_hidden = root["useless_include_hidden"].as_bool(true);
    state.useless_cross_boundaries = root["useless_cross_boundaries"].as_bool(false);
    state.quarantine_folder = read_string(root["quarantine_folder"]);
    for (const auto& item : root["quarantined"].as_array()) {
        QuarantinedEntry entry;
        entry.source = read_string(item["source"]);
        entry.destination = read_string(item["destination"]);
        entry.timestamp = read_string(item["timestamp"]);
        if (!entry.source.empty()) state.quarantined.push_back(std::move(entry));
    }

    const json::Value& sentences = root["sentences"];
    state.sentence_paths = read_string_array(sentences["paths"]);
    state.sentence_pasted_labels = read_string_array(sentences["pasted_labels"]);
    state.sentence_pasted_texts = read_string_array(sentences["pasted_texts"]);
    state.sentence_trim = sentences["trim"].as_bool(true);
    state.sentence_collapse = sentences["collapse"].as_bool(false);
    state.sentence_case_insensitive = sentences["case_insensitive"].as_bool(false);
    state.sentence_line_mode = sentences["line_mode"].as_bool(true);
    state.sentence_punctuation_mode = sentences["punctuation_mode"].as_bool(false);
    state.sentence_start_marker = read_string(sentences["start_marker"]);
    state.sentence_end_marker = read_string(sentences["end_marker"]);

    return state;
}

bool WorkspaceStore::save(WorkspaceState& state, std::string* error) {
    if (state.id.empty()) state.id = make_id(state.name.empty() ? "workspace" : state.name);
    if (state.name.empty()) state.name = state.id;
    const std::string stamp = now_iso();
    if (state.created_at.empty()) state.created_at = stamp;
    state.updated_at = stamp;

    const std::filesystem::path dir = directory();
    std::error_code filesystem_error;
    std::filesystem::create_directories(dir, filesystem_error);
    if (filesystem_error) {
        if (error) *error = "Could not create " + dir.string() + ": " + filesystem_error.message();
        return false;
    }

    json::Value root;
    root.set("version", 1);
    root.set("id", state.id);
    root.set("name", state.name);
    root.set("created_at", state.created_at);
    root.set("updated_at", state.updated_at);
    root.set("roots", string_array(state.roots));
    root.set("excludes", string_array(state.excludes));
    root.set("destination", state.destination);
    root.set("include_hidden", state.include_hidden);
    root.set("cross_boundaries", state.cross_boundaries);
    root.set("compare_trees", state.compare_trees);
    root.set("mode", state.mode);
    root.set("perceptual_hash_enabled", state.perceptual_hash_enabled);
    root.set("perceptual_hash_size", state.perceptual_hash_size);
    root.set("perceptual_keep_smaller", state.perceptual_keep_smaller);
    root.set("convert_webp_to_png", state.convert_webp_to_png);
    root.set("webp_conversion_log", string_array(state.webp_conversion_log));
    root.set("scan_interrupted", state.scan_interrupted);
    root.set("useless_roots", string_array(state.useless_roots));
    root.set("useless_presets", int_array(state.useless_presets));
    root.set("useless_custom_patterns", state.useless_custom_patterns);
    root.set("useless_include_hidden", state.useless_include_hidden);
    root.set("useless_cross_boundaries", state.useless_cross_boundaries);
    root.set("quarantine_folder", state.quarantine_folder);

    json::Value::Array quarantined;
    for (const auto& entry : state.quarantined) {
        json::Value item;
        item.set("source", entry.source);
        item.set("destination", entry.destination);
        item.set("timestamp", entry.timestamp);
        quarantined.push_back(std::move(item));
    }
    root.set("quarantined", json::Value(std::move(quarantined)));

    json::Value sentences;
    sentences.set("paths", string_array(state.sentence_paths));
    sentences.set("pasted_labels", string_array(state.sentence_pasted_labels));
    sentences.set("pasted_texts", string_array(state.sentence_pasted_texts));
    sentences.set("trim", state.sentence_trim);
    sentences.set("collapse", state.sentence_collapse);
    sentences.set("case_insensitive", state.sentence_case_insensitive);
    sentences.set("line_mode", state.sentence_line_mode);
    sentences.set("punctuation_mode", state.sentence_punctuation_mode);
    sentences.set("start_marker", state.sentence_start_marker);
    sentences.set("end_marker", state.sentence_end_marker);
    root.set("sentences", sentences);

    const std::filesystem::path path = dir / (state.id + ".json");
    const std::filesystem::path temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            if (error) *error = "Could not create " + temporary.string();
            return false;
        }
        file << json::dump(root, true) << "\n";
        file.flush();
        if (!file) {
            if (error) *error = "Could not write " + temporary.string();
            return false;
        }
    }

    std::filesystem::rename(temporary, path, filesystem_error);
    if (filesystem_error) {
        std::filesystem::remove(path, filesystem_error);
        filesystem_error.clear();
        std::filesystem::rename(temporary, path, filesystem_error);
    }
    if (filesystem_error) {
        if (error) *error = "Could not replace " + path.string() + ": " + filesystem_error.message();
        return false;
    }

    Settings::getInstance().last_workspace = state.id;
    (void)Settings::getInstance().save();
    return true;
}

WorkspaceState WorkspaceStore::create(const std::string& name) {
    WorkspaceState state;
    state.name = name.empty() ? "New workspace" : name;
    state.id = make_id(state.name);
    state.created_at = now_iso();
    state.updated_at = state.created_at;

    // Global defaults apply to a new workspace; an existing workspace keeps its
    // own saved choices.
    const Settings& settings = Settings::getInstance();
    state.include_hidden = settings.show_hidden_entries;
    state.cross_boundaries = settings.follow_filesystem_boundaries;
    state.compare_trees = settings.compare_whole_trees;
    state.mode = settings.default_mode;
    state.perceptual_hash_enabled = settings.perceptual_hash_enabled;
    state.perceptual_hash_size = settings.perceptual_hash_size;
    state.perceptual_keep_smaller = settings.perceptual_keep_smaller;
    state.convert_webp_to_png = false;
    state.useless_include_hidden = settings.show_hidden_entries;
    state.useless_cross_boundaries = settings.follow_filesystem_boundaries;
    state.useless_custom_patterns = settings.useless_custom_patterns;
    state.sentence_trim = settings.sentences_trim_whitespace;
    state.sentence_collapse = settings.sentences_collapse_whitespace;
    state.sentence_case_insensitive = settings.sentences_case_insensitive;
    state.sentence_line_mode = settings.sentences_line_mode;
    state.sentence_punctuation_mode = settings.sentences_punctuation_mode;
    state.sentence_start_marker = settings.sentences_start_marker;
    state.sentence_end_marker = settings.sentences_end_marker;
    return state;
}

WorkspaceState WorkspaceStore::most_recent() {
    const auto workspaces = list();
    if (!workspaces.empty()) {
        const std::string remembered = Settings::getInstance().last_workspace;
        if (!remembered.empty()) {
            for (const auto& workspace : workspaces) {
                if (workspace.id == remembered) return workspace;
            }
        }
        return workspaces.front();
    }

    WorkspaceState state = create("My workspace");
    state.id = "default";
    return state;
}

bool WorkspaceStore::remove(const std::string& id, std::string* error) {
    if (id.empty()) return false;
    const std::filesystem::path dir = directory();
    std::error_code filesystem_error;
    std::filesystem::remove(dir / (id + ".json"), filesystem_error);
    if (filesystem_error) {
        if (error) *error = filesystem_error.message();
        return false;
    }
    std::filesystem::remove(dir / (id + ".journal.jsonl"), filesystem_error);
    return true;
}

} // namespace gui
} // namespace dupli
