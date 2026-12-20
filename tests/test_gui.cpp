#define BOOST_TEST_MODULE DupliGuiTests
#include <boost/test/included/unit_test.hpp>

#include <gtkmm.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/app/app_controller.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "gui/folder_drop.hpp"
#include "gui/main_window.hpp"
#include "gui/theme.hpp"
#include "gui/widgets/folder_picker.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {

// Test-only access to the widgets. This keeps the production API small while
// still exercising the real buttons and the real Gtk::Stack.
struct MainWindowTestAccess final {
    static Gtk::Widget* visiblePage(MainWindow& window) {
        return window.m_stack.get_visible_child();
    }

    static std::string headerTitle(MainWindow& window) {
        return window.m_headerTitle.get_text().raw();
    }

    static Gtk::Widget& homePage(MainWindow& window) {
        return window.m_homePage;
    }

    static Gtk::Widget& duplicatePage(MainWindow& window) {
        return window.m_folderPicker;
    }

    static Gtk::Widget& uniquePage(MainWindow& window) {
        return window.m_uniquePage;
    }

    static Gtk::Widget& settingsPage(MainWindow& window) {
        return window.m_settingsPage;
    }

    static Gtk::Button& duplicateButton(MainWindow& window) {
        return window.m_duplicateButton;
    }

    static Gtk::Button& uniqueButton(MainWindow& window) {
        return window.m_uniqueButton;
    }

    static Gtk::Button& settingsButton(MainWindow& window) {
        return window.m_settingsButton;
    }

    static Gtk::Button& backButton(MainWindow& window) {
        return window.m_backButton;
    }

    static Gtk::Label& uniqueDescription(MainWindow& window) {
        return window.m_uniqueDescription;
    }

    static Gtk::Label& settingsDescription(MainWindow& window) {
        return window.m_settingsDescription;
    }

    static FolderSelection& duplicateFolders(MainWindow& window) {
        return window.m_duplicateFolders;
    }
};

struct FolderPickerTestAccess final {
    static Gtk::Label& title(gui::FolderPicker& picker) {
        return picker.m_pageTitle;
    }

    static Gtk::Label& description(gui::FolderPicker& picker) {
        return picker.m_pageDescription;
    }

    static Gtk::Label& dropTitle(gui::FolderPicker& picker) {
        return picker.m_dropTitle;
    }

    static Gtk::Button& browseButton(gui::FolderPicker& picker) {
        return picker.m_browseButton;
    }

    static Gtk::Label& emptyLabel(gui::FolderPicker& picker) {
        return picker.m_emptyLabel;
    }

    static Gtk::ScrolledWindow& folderScroll(gui::FolderPicker& picker) {
        return picker.m_folderScroll;
    }

    static Gtk::Label& feedbackLabel(gui::FolderPicker& picker) {
        return picker.m_feedbackLabel;
    }

    static bool hasDialog(gui::FolderPicker& picker) {
        return static_cast<bool>(picker.m_dialog);
    }

    static Gtk::FileChooserDialog* dialog(gui::FolderPicker& picker) {
        return picker.m_dialog.get();
    }

    static void cancelDialog(gui::FolderPicker& picker) {
        picker.onFolderDialogResponse(Gtk::RESPONSE_CANCEL);
    }

    static void acceptDialog(gui::FolderPicker& picker) {
        picker.onFolderDialogResponse(Gtk::RESPONSE_ACCEPT);
    }

    static std::size_t rowCount(gui::FolderPicker& picker) {
        return picker.m_rows.size();
    }

    static std::string rowText(gui::FolderPicker& picker, std::size_t index) {
        return picker.m_rows.at(index).pathLabel->get_text().raw();
    }

    static void clickRemove(gui::FolderPicker& picker, std::size_t index) {
        picker.m_rows.at(index).removeButton->clicked();
    }
};

namespace {

std::string labelText(const Gtk::Label& label) {
    return label.get_text().raw();
}

void drainPendingEvents() {
    auto context = Glib::MainContext::get_default();
    for (int iteration = 0; iteration < 100; ++iteration) {
        if (!context->iteration(false)) {
            break;
        }
    }
}

// Initializes GTK once for the whole test executable.
struct GtkEnvironment final {
    GtkEnvironment() {
#if DUPLI_GTKMM_MAJOR >= 4
        if (!Gtk::init()) {
            throw std::runtime_error("Gtk::init() failed");
        }
#else
        auto& master = boost::unit_test::framework::master_test_suite();
        m_gtk = std::make_unique<Gtk::Main>(master.argc, master.argv);
#endif
    }

#if DUPLI_GTKMM_MAJOR < 4
    std::unique_ptr<Gtk::Main> m_gtk;
#endif
};

BOOST_GLOBAL_FIXTURE(GtkEnvironment);

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

void writeFile(const std::filesystem::path& path) {
    std::ofstream output(path, std::ios::binary);
    output << "content";
}

struct WindowFixture {
    test::TempDirectory temp;
    RotatingFileLogger logger{[this] {
        LoggerOptions options;
        options.directory = temp / "logs";
        return options;
    }()};
    AppController controller;
    MainWindow window{controller, logger};

    WindowFixture() {
        gui::applyTheme();
        window.showWindow();
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(MainWindowTests)

BOOST_AUTO_TEST_CASE(main_page_has_the_required_choices_and_starts_home) {
    WindowFixture fixture;
    auto& window = fixture.window;

    // With a custom title bar, GTK displays the header title label as the
    // window title. The empty window property is not used for that.
    BOOST_CHECK_EQUAL(MainWindowTestAccess::headerTitle(window), "Duplicate File Finder");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::duplicateButton(window).get_label().raw(),
                      "Find duplicate files");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::uniqueButton(window).get_label().raw(),
                      "Find unique sentences");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::settingsButton(window).get_label().raw(), "Settings");

    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
}

BOOST_AUTO_TEST_CASE(duplicate_files_button_opens_folder_picker_and_back_returns_home) {
    WindowFixture fixture;
    auto& window = fixture.window;

    MainWindowTestAccess::duplicateButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicatePage(window));
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_visible());

    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::title(picker)), "Find duplicate files");
    BOOST_CHECK(labelText(FolderPickerTestAccess::description(picker)).find("folders") !=
                std::string::npos);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::dropTitle(picker)), "Drop folders here");
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::browseButton(picker).get_label().raw(),
                      "Browse folders...");
    BOOST_CHECK(FolderPickerTestAccess::emptyLabel(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::folderScroll(picker).get_visible());

    MainWindowTestAccess::backButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
}

BOOST_AUTO_TEST_CASE(unique_sentences_button_opens_placeholder_and_back_returns_home) {
    WindowFixture fixture;
    auto& window = fixture.window;

    MainWindowTestAccess::uniqueButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentences);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::uniquePage(window));
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK(labelText(MainWindowTestAccess::uniqueDescription(window)).find("later step") !=
                std::string::npos);

    MainWindowTestAccess::backButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
}

BOOST_AUTO_TEST_CASE(settings_button_opens_placeholder_and_back_returns_home) {
    WindowFixture fixture;
    auto& window = fixture.window;

    MainWindowTestAccess::settingsButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Settings);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::settingsPage(window));
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK(labelText(MainWindowTestAccess::settingsDescription(window)).find("later step") !=
                std::string::npos);

    MainWindowTestAccess::backButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
}

BOOST_AUTO_TEST_CASE(browse_button_opens_a_multi_folder_dialog_and_cancel_keeps_the_list) {
    WindowFixture fixture;
    auto& window = fixture.window;
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));

    BOOST_CHECK(!FolderPickerTestAccess::hasDialog(picker));

    FolderPickerTestAccess::browseButton(picker).clicked();

    BOOST_REQUIRE(FolderPickerTestAccess::hasDialog(picker));
    Gtk::FileChooserDialog* dialog = FolderPickerTestAccess::dialog(picker);
    BOOST_REQUIRE(dialog != nullptr);
    BOOST_CHECK(dialog->get_select_multiple());
    BOOST_CHECK(dialog->get_visible());
    BOOST_CHECK(dialog->get_modal());

    FolderPickerTestAccess::cancelDialog(picker);

    BOOST_CHECK(!dialog->get_visible());
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).empty());
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 0U);
    BOOST_CHECK(FolderPickerTestAccess::emptyLabel(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::feedbackLabel(picker).get_visible());

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[INFO] Folder browser opened\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Folder selection (browse): cancelled\n") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(browse_accept_without_selection_reports_that_nothing_was_selected) {
    WindowFixture fixture;
    auto& window = fixture.window;
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));

    FolderPickerTestAccess::browseButton(picker).clicked();
    FolderPickerTestAccess::acceptDialog(picker);

    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).empty());
    BOOST_CHECK(!FolderPickerTestAccess::dialog(picker)->get_visible());
    BOOST_CHECK(FolderPickerTestAccess::feedbackLabel(picker).get_visible());
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::feedbackLabel(picker)),
                      "No folders were selected.");
    BOOST_CHECK(readFile(fixture.logger.activeFile())
                    .find("[INFO] Folder selection (browse): no folders selected\n") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(folder_picker_adds_deduplicates_removes_and_updates_empty_state) {
    WindowFixture fixture;
    auto& window = fixture.window;
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));

    const std::filesystem::path alpha = fixture.temp / "alpha";
    const std::filesystem::path beta = fixture.temp / "beta";
    const std::filesystem::path noteFile = fixture.temp / "note.txt";
    std::filesystem::create_directories(alpha);
    std::filesystem::create_directories(beta);
    writeFile(noteFile);

    const FolderSelection::AddSummary summary =
        picker.addFolders({alpha, beta, noteFile, alpha / "."}, "test");

    BOOST_CHECK_EQUAL(summary.added, 2U);
    BOOST_CHECK_EQUAL(summary.alreadySelected, 1U);
    BOOST_CHECK_EQUAL(summary.rejected, 1U);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::duplicateFolders(window).size(), 2U);
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 2U);
    BOOST_CHECK(!FolderPickerTestAccess::emptyLabel(picker).get_visible());
    BOOST_CHECK(FolderPickerTestAccess::folderScroll(picker).get_visible());
    BOOST_CHECK(FolderPickerTestAccess::feedbackLabel(picker).get_visible());
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::feedbackLabel(picker)),
                      "Added 2 folders. 1 folder was already in the list. "
                      "Skipped 1 item because it is not a folder.");
    BOOST_CHECK(FolderPickerTestAccess::rowText(picker, 0).find("alpha") != std::string::npos);
    BOOST_CHECK(FolderPickerTestAccess::rowText(picker, 1).find("beta") != std::string::npos);

    // Removing a row goes through the real Remove button and deferred refresh.
    FolderPickerTestAccess::clickRemove(picker, 0U);
    drainPendingEvents();

    BOOST_CHECK_EQUAL(MainWindowTestAccess::duplicateFolders(window).size(), 1U);
    BOOST_CHECK(!MainWindowTestAccess::duplicateFolders(window).contains(alpha));
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(beta));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 1U);
    BOOST_CHECK(FolderPickerTestAccess::rowText(picker, 0).find("beta") != std::string::npos);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::feedbackLabel(picker)), "Removed 1 folder.");

    const FolderSelection::AddSummary secondSummary = picker.addFolders({alpha}, "test");
    BOOST_CHECK_EQUAL(secondSummary.added, 1U);
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 2U);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::feedbackLabel(picker)),
                      "Added 1 folder.");

    FolderPickerTestAccess::clickRemove(picker, 0U);
    drainPendingEvents();
    FolderPickerTestAccess::clickRemove(picker, 0U);
    drainPendingEvents();

    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).empty());
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 0U);
    BOOST_CHECK(FolderPickerTestAccess::emptyLabel(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::folderScroll(picker).get_visible());

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[INFO] Folder selection (test): added 2, already selected 1, "
                         "rejected 1\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Removed folder from the search list: ") != std::string::npos);
    BOOST_CHECK(fixture.logger.lastError().empty());
}

BOOST_AUTO_TEST_CASE(drag_and_drop_uri_list_converts_local_folders_and_rejects_other_items) {
    WindowFixture fixture;
    auto& window = fixture.window;
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));

    const std::filesystem::path folder = fixture.temp / "folder with spaces";
    std::filesystem::create_directories(folder);
    const std::string localUri = Glib::filename_to_uri(folder.string()).raw();

    const gui::DroppedPaths dropped = gui::pathsFromUriList(
        {localUri, "https://example.com/file", "file://remote-host/tmp/x", "not a uri", ""});

    BOOST_REQUIRE_EQUAL(dropped.paths.size(), 1U);
    BOOST_CHECK(dropped.paths.front() == folder);
    BOOST_CHECK_EQUAL(dropped.rejectedUris, 4U);

    const FolderSelection::AddSummary summary =
        picker.addFolders(dropped.paths, "drag-and-drop");

    BOOST_CHECK_EQUAL(summary.added, 1U);
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(folder));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 1U);
    BOOST_CHECK(FolderPickerTestAccess::rowText(picker, 0).find("folder with spaces") !=
                std::string::npos);
    BOOST_CHECK(readFile(fixture.logger.activeFile())
                    .find("Folder selection (drag-and-drop): added 1, already selected 0, "
                          "rejected 0\n") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(selected_folders_are_kept_when_navigating_to_other_pages) {
    WindowFixture fixture;
    auto& window = fixture.window;
    const std::filesystem::path alpha = fixture.temp / "alpha";
    std::filesystem::create_directories(alpha);

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = dynamic_cast<gui::FolderPicker&>(MainWindowTestAccess::duplicatePage(window));
    static_cast<void>(picker.addFolders({alpha}, "test"));

    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::uniqueButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::duplicateButton(window).clicked();

    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(alpha));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 1U);
    BOOST_CHECK(FolderPickerTestAccess::folderScroll(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::emptyLabel(picker).get_visible());
}

BOOST_AUTO_TEST_CASE(logger_receives_navigation_events) {
    WindowFixture fixture;
    auto& window = fixture.window;

    MainWindowTestAccess::duplicateButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::uniqueButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::settingsButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[INFO] Opened page: duplicate-files\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: unique-sentences\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: settings\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: home\n") != std::string::npos);
    BOOST_CHECK(fixture.logger.lastError().empty());
}

BOOST_AUTO_TEST_CASE(window_can_be_shown_with_the_theme_applied) {
    WindowFixture fixture;
    BOOST_CHECK(fixture.window.get_visible());
    BOOST_CHECK_NO_THROW(gui::applyTheme());
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
