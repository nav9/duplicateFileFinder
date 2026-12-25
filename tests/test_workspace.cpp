#include <boost/test/unit_test.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/workspace/workspace.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {

BOOST_AUTO_TEST_SUITE(WorkspaceStoreTests)

BOOST_AUTO_TEST_CASE(workspace_type_and_status_names_are_stable) {
    BOOST_CHECK_EQUAL(std::string(workspaceTypeId(WorkspaceType::DuplicateFiles)),
                      "duplicate-files");
    BOOST_CHECK_EQUAL(std::string(workspaceTypeId(WorkspaceType::UniqueSentences)),
                      "unique-sentences");
    BOOST_CHECK_EQUAL(std::string(workspaceTypeId(WorkspaceType::ImageDuplicates)),
                      "image-duplicates");
    BOOST_CHECK(std::string(workspaceTypeName(WorkspaceType::DuplicateFiles)).find(
                    "Duplicate finding") != std::string::npos);
    BOOST_CHECK(std::string(workspaceTypeName(WorkspaceType::UniqueSentences)).find(
                    "Unique sentence finding") != std::string::npos);
    BOOST_CHECK(std::string(workspaceTypeName(WorkspaceType::ImageDuplicates)).find(
                    "Image perceptual duplicate") != std::string::npos);

    for (const WorkspaceType type : {WorkspaceType::DuplicateFiles,
                                     WorkspaceType::UniqueSentences,
                                     WorkspaceType::ImageDuplicates}) {
        const auto parsed = parseWorkspaceType(workspaceTypeId(type));
        BOOST_REQUIRE(parsed);
        BOOST_CHECK(*parsed == type);
    }
    BOOST_CHECK(!parseWorkspaceType("unknown"));
    BOOST_CHECK(parseWorkspaceStatus("completed") == WorkspaceStatus::Completed);
    BOOST_CHECK(!parseWorkspaceStatus("broken"));
}

BOOST_AUTO_TEST_CASE(default_root_uses_the_os_user_data_folder) {
#if defined(__linux__) && !defined(__APPLE__)
    const char* previous = std::getenv("XDG_DATA_HOME");
    const std::string saved = previous != nullptr ? previous : "";
    const bool hadPrevious = previous != nullptr;

    setenv("XDG_DATA_HOME", "/tmp/dupli-xdg-test", 1);
    const std::filesystem::path root = WorkspaceStore::defaultRoot();
    BOOST_CHECK(root == std::filesystem::path("/tmp/dupli-xdg-test/dupli-finder/workspaces"));

    if (hadPrevious) {
        setenv("XDG_DATA_HOME", saved.c_str(), 1);
    } else {
        unsetenv("XDG_DATA_HOME");
    }
#else
    BOOST_CHECK(!WorkspaceStore::defaultRoot().empty());
#endif
}

BOOST_AUTO_TEST_CASE(create_saves_metadata_and_persists_across_instances) {
    test::TempDirectory temp;
    WorkspaceStore store(temp.path() / "workspaces");

    Workspace created = store.create(WorkspaceType::DuplicateFiles);
    BOOST_CHECK(!created.id.empty());
    BOOST_CHECK(created.name.find("Duplicate file scan") != std::string::npos);
    BOOST_CHECK(created.createdAt > 0);
    BOOST_CHECK(created.lastUsedAt == created.createdAt);
    BOOST_CHECK(created.status == WorkspaceStatus::New);
    BOOST_CHECK(std::filesystem::exists(store.metaFile(created.id)));
    BOOST_CHECK(!created.name.empty());

    created.folders.emplace_back("/tmp/example");
    created.status = WorkspaceStatus::Completed;
    created.scannedFiles = 12U;
    created.scannedFolders = 4U;
    created.duplicateFiles = 3U;
    created.duplicateFolders = 1U;
    store.save(created);

    WorkspaceStore reopened(temp.path() / "workspaces");
    const auto loaded = reopened.load(created.id);
    BOOST_REQUIRE(loaded);
    BOOST_CHECK_EQUAL(loaded->name, created.name);
    BOOST_CHECK(loaded->type == WorkspaceType::DuplicateFiles);
    BOOST_CHECK(loaded->status == WorkspaceStatus::Completed);
    BOOST_CHECK_EQUAL(loaded->folders.size(), 1U);
    BOOST_CHECK_EQUAL(loaded->scannedFiles, 12U);
    BOOST_CHECK_EQUAL(loaded->duplicateFolders, 1U);
    BOOST_CHECK_EQUAL(reopened.list().size(), 1U);
}

BOOST_AUTO_TEST_CASE(list_is_sorted_by_last_used_descending_and_skips_damaged_folders) {
    test::TempDirectory temp;
    WorkspaceStore store(temp.path() / "workspaces");

    Workspace first = store.create(WorkspaceType::UniqueSentences);
    Workspace second = store.create(WorkspaceType::ImageDuplicates);
    first.lastUsedAt = 100;
    second.lastUsedAt = 200;
    store.save(first);
    store.save(second);

    const auto listed = store.list();
    BOOST_REQUIRE_EQUAL(listed.size(), 2U);
    BOOST_CHECK_EQUAL(listed[0].id, second.id);
    BOOST_CHECK_EQUAL(listed[1].id, first.id);

    std::filesystem::create_directories(store.root() / "broken-workspace");
    std::ofstream(store.root() / "broken-workspace" / "workspace.meta") << "id \"broken\"\n";
    BOOST_CHECK_EQUAL(store.list().size(), 2U);
}

BOOST_AUTO_TEST_CASE(rename_trims_the_name_and_rejects_empty_names) {
    test::TempDirectory temp;
    WorkspaceStore store(temp.path() / "workspaces");
    const Workspace workspace = store.create(WorkspaceType::DuplicateFiles);

    const Workspace renamed = store.rename(workspace.id, "  My project  ");
    BOOST_CHECK_EQUAL(renamed.name, "My project");
    BOOST_CHECK_EQUAL(store.load(workspace.id)->name, "My project");

    BOOST_CHECK_THROW(static_cast<void>(store.rename(workspace.id, "   ")),
                      std::invalid_argument);
    BOOST_CHECK_THROW(static_cast<void>(store.rename("missing", "name")), std::runtime_error);
    BOOST_CHECK_EQUAL(store.load(workspace.id)->name, "My project");
}

BOOST_AUTO_TEST_CASE(remove_deletes_the_workspace_folder_and_touch_updates_last_used) {
    test::TempDirectory temp;
    WorkspaceStore store(temp.path() / "workspaces");
    Workspace workspace = store.create(WorkspaceType::UniqueSentences);
    workspace.lastUsedAt = 1;
    store.save(workspace);

    const auto touched = store.touch(workspace.id);
    BOOST_REQUIRE(touched);
    BOOST_CHECK(touched->lastUsedAt > 1);

    BOOST_CHECK(store.remove(workspace.id));
    BOOST_CHECK(!std::filesystem::exists(store.workspaceDirectory(workspace.id)));
    BOOST_CHECK(!store.remove(workspace.id));
    BOOST_CHECK(!store.load(workspace.id));
    BOOST_CHECK(store.list().empty());
}

BOOST_AUTO_TEST_CASE(invalid_ids_and_paths_are_rejected) {
    test::TempDirectory temp;
    WorkspaceStore store(temp.path() / "workspaces");

    BOOST_CHECK_THROW(static_cast<void>(store.metaFile("../outside")), std::invalid_argument);
    BOOST_CHECK(!store.remove("../outside"));
    BOOST_CHECK(!store.load(".."));
}

BOOST_AUTO_TEST_CASE(timestamp_format_is_readable) {
    const std::string formatted = formatTimestamp(0);
    BOOST_CHECK_EQUAL(formatted.size(), 16U);
    BOOST_CHECK_EQUAL(formatted[4], '-');
    BOOST_CHECK_EQUAL(formatted[7], '-');
    BOOST_CHECK_EQUAL(formatted[10], ' ');
    BOOST_CHECK_EQUAL(formatted[13], ':');
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
