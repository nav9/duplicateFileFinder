#define BOOST_TEST_MODULE DupliGuiTests
#include <boost/test/included/unit_test.hpp>

#include <gtkmm.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/app/app_controller.hpp"
#include "core/dedup/deduplicator.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "core/scan/duplicate_scanner.hpp"
#include "core/sentences/sentence_processor.hpp"
#include "core/settings/app_settings.hpp"
#include "core/workspace/workspace.hpp"
#include "gui/app_icon.hpp"
#include "gui/folder_drop.hpp"
#include "gui/gtk_helpers.hpp"
#include "gui/main_window.hpp"
#include "gui/theme.hpp"
#include "gui/widgets/folder_picker.hpp"
#include "gui/widgets/scan_panel.hpp"
#include "test_support/temp_directory.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace dupli {

// Test-only access to the widgets. This keeps the production API small while
// still exercising the real buttons, the real Gtk::Stack and the real scan.
namespace {
void drainPendingEvents();
}

struct MainWindowTestAccess final {
    static Gtk::Widget* visiblePage(MainWindow& window) {
        return window.m_stack.get_visible_child();
    }

    static std::string headerTitle(MainWindow& window) {
        return window.m_headerTitle.get_text().raw();
    }

    static bool headerTitleVisible(MainWindow& window) {
        return window.m_headerTitle.get_visible();
    }

    static Gtk::Widget& homePage(MainWindow& window) {
        return window.m_homePage;
    }

    static Gtk::Widget& duplicatePage(MainWindow& window) {
        return window.m_duplicatePage;
    }

    static Gtk::Widget& duplicateSearchPage(MainWindow& window) {
        return window.m_duplicateSearchPage;
    }

    static gui::FolderPicker& folderPicker(MainWindow& window) {
        return window.m_folderPicker;
    }

    static Gtk::Widget& uniquePage(MainWindow& window) {
        return window.m_uniquePage;
    }

    static Gtk::Widget& imagePage(MainWindow& window) {
        return window.m_imagePage;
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

    static Gtk::Button& imageButton(MainWindow& window) {
        return window.m_imageButton;
    }

    static Gtk::Button& settingsButton(MainWindow& window) {
        return window.m_settingsButton;
    }

    static Gtk::Button& homeButton(MainWindow& window) {
        return window.m_homeButton;
    }

    static Gtk::Button& backButton(MainWindow& window) {
        return window.m_backButton;
    }

    static Gtk::Button& headerCloseButton(MainWindow& window) {
        return window.m_headerCloseButton;
    }

    static Gtk::Button& startButton(MainWindow& window) {
        return window.m_startButton;
    }

    static Gtk::Button& previewButton(MainWindow& window) {
        return window.m_previewButton;
    }

    static gui::FolderPicker& imageFolderPicker(MainWindow& window) {
        return window.m_imageFolderPicker;
    }

    static Gtk::ComboBoxText& imageAlgorithmCombo(MainWindow& window) {
        return window.m_imageAlgorithmCombo;
    }

    static Gtk::ComboBoxText& imageSizeCombo(MainWindow& window) {
        return window.m_imageSizeCombo;
    }

    static Gtk::SpinButton& imageCustomSizeSpin(MainWindow& window) {
        return window.m_imageCustomSizeSpin;
    }

    static Gtk::CheckButton& imageTextCheck(MainWindow& window) {
        return window.m_imageTextCheck;
    }

    static Gtk::Button& helpButton(MainWindow& window) {
        return window.m_helpButton;
    }

    static Gtk::Dialog* helpDialog(MainWindow& window) {
        return window.m_helpDialog.get();
    }

    static Gtk::Dialog* continueDialog(MainWindow& window) {
        return window.m_continueDialog.get();
    }

    static void answerContinue(MainWindow& window, int responseId) {
        window.onContinueDialogResponse(responseId);
    }

    static Gtk::Box* webpBackupRow(MainWindow& window) {
        return window.m_webpBackupRow;
    }

    static Gtk::CheckButton* imageTestTextCheck(MainWindow& window) {
        return window.m_imageTestTextCheck;
    }

    static Gtk::Button& imageTestButton(MainWindow& window) {
        return window.m_imageTestButton;
    }

    static Gtk::Dialog* imageTestDialog(MainWindow& window) {
        return window.m_imageTestDialog.get();
    }

    static Gtk::Button* imageTestChooseButton(MainWindow& window) {
        return window.m_imageTestChooseButton;
    }

    static Gtk::Button* imageTestCompareButton(MainWindow& window) {
        return window.m_imageTestCompareButton;
    }

    static Gtk::Label* imageTestFilesLabel(MainWindow& window) {
        return window.m_imageTestFilesLabel;
    }

    static Gtk::Label* imageTestFeedback(MainWindow& window) {
        return window.m_imageTestFeedback;
    }

    static Gtk::TextView* imageTestResultsView(MainWindow& window) {
        return window.m_imageTestResultsView;
    }

    static Gtk::Entry* imageTestRatiosEntry(MainWindow& window) {
        return window.m_imageTestRatiosEntry;
    }

    static std::vector<Gtk::CheckButton*>& imageTestAlgorithmChecks(MainWindow& window) {
        return window.m_imageTestAlgorithmChecks;
    }

    static std::vector<std::filesystem::path>& imageTestFiles(MainWindow& window) {
        return window.m_imageTestFiles;
    }

    static void updateImageTestFilesLabel(MainWindow& window) {
        window.updateImageTestFilesLabel();
    }

    static Gtk::FileChooserDialog* imageTestFileDialog(MainWindow& window) {
        return window.m_imageTestFileDialog.get();
    }

    static Gtk::Button& imageScanButton(MainWindow& window) {
        return window.m_imageScanButton;
    }

    static Gtk::CheckButton& convertWebpCheck(MainWindow& window) {
        return window.m_convertWebpCheck;
    }

    static Gtk::Entry& webpBackupEntry(MainWindow& window) {
        return window.m_webpBackupEntry;
    }

    static Gtk::Button& webpBackupBrowseButton(MainWindow& window) {
        return window.m_webpBackupBrowseButton;
    }

    static Gtk::Button& undoWebpButton(MainWindow& window) {
        return window.m_undoWebpButton;
    }

    static Gtk::Label& imageFeedbackLabel(MainWindow& window) {
        return window.m_imageFeedback;
    }

    static gui::ImageResultsView& imageResultsView(MainWindow& window) {
        return window.m_imageResultsView;
    }

    static Gtk::FileChooserDialog* webpBackupDialog(MainWindow& window) {
        return window.m_webpBackupDialog.get();
    }

    static Gtk::Label& uniqueDescription(MainWindow& window) {
        return window.m_sentenceInput.description();
    }

    static gui::SentenceInputPanel& sentenceInput(MainWindow& window) {
        return window.m_sentenceInput;
    }

    static Gtk::Button& proceedButton(MainWindow& window) {
        return window.m_proceedButton;
    }

    static Gtk::Widget& uniqueResultsPage(MainWindow& window) {
        return window.m_uniqueResultsPage;
    }

    static Gtk::Label& uniqueResultsSummary(MainWindow& window) {
        return window.m_uniqueResultsSummary;
    }

    static Gtk::TextView& uniqueResultView(MainWindow& window) {
        return window.m_uniqueResultView;
    }

    static Gtk::Button& downloadButton(MainWindow& window) {
        return window.m_downloadButton;
    }

    static const std::vector<std::string>& uniqueSentences(MainWindow& window) {
        return window.m_uniqueSentences;
    }

    static Gtk::Label& imageDescription(MainWindow& window) {
        return window.m_imageDescription;
    }

    static Gtk::Label& settingsDescription(MainWindow& window) {
        return window.m_settingsDescription;
    }

    static Gtk::Label& workspaceEmptyLabel(MainWindow& window) {
        return window.m_workspaceEmptyLabel;
    }

    static Gtk::ScrolledWindow& workspaceScroll(MainWindow& window) {
        return window.m_workspaceScroll;
    }

    static Gtk::RadioButton& darkThemeRadio(MainWindow& window) {
        return window.m_darkThemeRadio;
    }

    static Gtk::RadioButton& lightThemeRadio(MainWindow& window) {
        return window.m_lightThemeRadio;
    }

    static Gtk::Label& duplicateSettingsTitle(MainWindow& window) {
        return window.m_duplicateSettingsTitle;
    }

    static Gtk::CheckButton& includeHiddenCheck(MainWindow& window) {
        return window.m_includeHiddenCheck;
    }

    static Gtk::CheckButton& skipSymlinksCheck(MainWindow& window) {
        return window.m_skipSymlinksCheck;
    }

    static Gtk::Label& resultsIssues(MainWindow& window) {
        return window.m_resultsIssues;
    }

    static Gtk::Button& dedupButton(MainWindow& window) {
        return window.m_dedupButton;
    }

    static Gtk::Button& undoDedupButton(MainWindow& window) {
        return window.m_undoDedupButton;
    }

    static Gtk::Label& dedupStatus(MainWindow& window) {
        return window.m_dedupStatus;
    }

    static Gtk::Dialog* dedupDialog(MainWindow& window) {
        return window.m_dedupDialog.get();
    }

    static Gtk::ComboBoxText* dedupPrimaryCombo(MainWindow& window) {
        return window.m_dedupPrimaryCombo;
    }

    static Gtk::Entry* dedupSegregationEntry(MainWindow& window) {
        return window.m_dedupSegregationEntry;
    }

    static Gtk::RadioButton* dedupDuplicatesRadio(MainWindow& window) {
        return window.m_dedupDuplicatesRadio;
    }

    static Gtk::RadioButton* dedupUniqueSegregationRadio(MainWindow& window) {
        return window.m_dedupUniqueSegregationRadio;
    }

    static Gtk::RadioButton* dedupUniquePrimaryRadio(MainWindow& window) {
        return window.m_dedupUniquePrimaryRadio;
    }

    static Gtk::Label* dedupDialogFeedback(MainWindow& window) {
        return window.m_dedupDialogFeedback;
    }

    static Gtk::CheckButton* dedupWithinCheck(MainWindow& window) {
        return window.m_dedupWithinCheck;
    }

    static void applyDedupImmediate(MainWindow& window) {
        window.applyDedupImmediate();
    }

    static Gtk::Button& dedupNowButton(MainWindow& window) {
        return window.m_dedupNowButton;
    }

    static Gtk::Button& searchReportButton(MainWindow& window) {
        return window.m_searchReportButton;
    }

    static Gtk::Dialog* dedupHelpDialog(MainWindow& window) {
        return window.m_dedupHelpDialog.get();
    }

    static Gtk::Dialog* reportDialog(MainWindow& window) {
        return window.m_reportDialog.get();
    }

    static Gtk::Dialog* issuesDialog(MainWindow& window) {
        return window.m_issuesDialog.get();
    }

    static Gtk::Expander& workspaceExpander(MainWindow& window) {
        return window.m_workspaceExpander;
    }

    static Gtk::Button& importButton(MainWindow& window) {
        return window.m_importButton;
    }

    static FolderSelection& duplicateFolders(MainWindow& window) {
        return window.m_duplicateFolders;
    }

    static gui::ScanPanel& scanPanel(MainWindow& window) {
        return window.m_scanPanel;
    }

    static gui::ResultsView& resultsView(MainWindow& window) {
        return window.m_resultsView;
    }

    static Gtk::Widget& resultsPage(MainWindow& window) {
        return window.m_resultsPage;
    }

    static Gtk::Widget& resizeGrip(MainWindow& window) {
        return window.m_resizeGrip;
    }

    static Gtk::ScrolledWindow& pageScroll(MainWindow& window) {
        return window.m_pageScroll;
    }

    static std::size_t workspaceRowCount(MainWindow& window) {
        return window.m_workspaceRows.size();
    }

    static std::string workspaceRowName(MainWindow& window, std::size_t index) {
        return window.m_workspaceRows.at(index).nameLabel->get_text().raw();
    }

    static std::string workspaceRowMeta(MainWindow& window, std::size_t index) {
        return window.m_workspaceRows.at(index).metaLabel->get_text().raw();
    }

    static std::string workspaceRowId(MainWindow& window, std::size_t index) {
        return window.m_workspaceRows.at(index).id;
    }

    static void clickContinue(MainWindow& window, std::size_t index) {
        window.m_workspaceRows.at(index).continueButton->clicked();
        // Saved scan records load on a background thread. Wait for the
        // results before the test checks the results page.
        for (int attempt = 0; attempt < 1000 && window.m_workspaceLoadActive; ++attempt) {
            drainPendingEvents();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        drainPendingEvents();
    }

    static void flushWorkspaceSaves(MainWindow& window) {
        window.flushWorkspaceSaves();
    }

    static bool workspaceLoadActive(MainWindow& window) {
        return window.m_workspaceLoadActive;
    }

    static Gtk::Stack& stack(MainWindow& window) {
        return window.m_stack;
    }

    static void clickRename(MainWindow& window, std::size_t index) {
        window.m_workspaceRows.at(index).renameButton->clicked();
    }

    static void clickDelete(MainWindow& window, std::size_t index) {
        window.m_workspaceRows.at(index).deleteButton->clicked();
    }

    static bool hasRenameDialog(MainWindow& window) {
        return static_cast<bool>(window.m_renameDialog);
    }

    static void setRenameText(MainWindow& window, const std::string& text) {
        if (window.m_renameEntry != nullptr) {
            window.m_renameEntry->set_text(text);
        }
    }

    static void acceptRename(MainWindow& window) {
        window.onRenameDialogResponse(Gtk::RESPONSE_ACCEPT);
    }

    static void cancelRename(MainWindow& window) {
        window.onRenameDialogResponse(Gtk::RESPONSE_CANCEL);
    }

    static bool scanActive(MainWindow& window) {
        return window.m_scanActive;
    }

    static void tickScan(MainWindow& window) {
        window.tickScan();
    }

    static std::optional<Workspace> activeWorkspace(MainWindow& window) {
        return window.m_activeWorkspace;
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

struct ScanPanelTestAccess final {
    static std::string status(gui::ScanPanel& panel) {
        return panel.m_statusLabel.get_text().raw();
    }

    static double fraction(gui::ScanPanel& panel) {
        return panel.m_progressBar.get_fraction();
    }

    static std::string folders(gui::ScanPanel& panel) {
        return panel.m_foldersLabel.get_text().raw();
    }

    static std::string estimate(gui::ScanPanel& panel) {
        return panel.m_estimateLabel.get_text().raw();
    }

    static std::string duplicates(gui::ScanPanel& panel) {
        return panel.m_duplicatesLabel.get_text().raw();
    }

    static std::string threads(gui::ScanPanel& panel) {
        return panel.m_threadsLabel.get_text().raw();
    }

    static Gtk::Button& pauseButton(gui::ScanPanel& panel) {
        return panel.m_pauseButton;
    }

    static Gtk::Button& stopButton(gui::ScanPanel& panel) {
        return panel.m_stopButton;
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

void writeFile(const std::filesystem::path& path, const std::string& content = "content") {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << content;
}

void writeLargeFile(const std::filesystem::path& path, std::size_t totalBytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    const std::string block(64U * 1024U, 'x');
    std::size_t written = 0U;
    while (written < totalBytes) {
        const std::size_t part = std::min(block.size(), totalBytes - written);
        output.write(block.data(), static_cast<std::streamsize>(part));
        written += part;
    }
}

void driveScanToEnd(MainWindow& window) {
    for (int iteration = 0; iteration < 2000 && MainWindowTestAccess::scanActive(window);
         ++iteration) {
        MainWindowTestAccess::tickScan(window);
        drainPendingEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    drainPendingEvents();
}

void collectWidgets(Gtk::Widget& widget, std::vector<Gtk::Widget*>& out) {
    out.push_back(&widget);
#if DUPLI_GTKMM_MAJOR < 4
    if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
        for (Gtk::Widget* child : container->get_children()) {
            if (child != nullptr) {
                collectWidgets(*child, out);
            }
        }
    }
#endif
}

bool widgetHasClass(Gtk::Widget& widget, const std::string& name) {
#if DUPLI_GTKMM_MAJOR >= 4
    return widget.has_css_class(name);
#else
    return widget.get_style_context()->has_class(name);
#endif
}

std::vector<Gtk::Widget*> widgetsWithClass(Gtk::Widget& root, const std::string& name) {
    std::vector<Gtk::Widget*> all;
    collectWidgets(root, all);
    std::vector<Gtk::Widget*> result;
    for (Gtk::Widget* widget : all) {
        if (widgetHasClass(*widget, name)) {
            result.push_back(widget);
        }
    }
    return result;
}

Gtk::Button* findButtonWithText(Gtk::Widget& root, const std::string& cssClass,
                                const std::string& text) {
    for (Gtk::Widget* widget : widgetsWithClass(root, cssClass)) {
        auto* button = dynamic_cast<Gtk::Button*>(widget);
        if (button != nullptr && button->get_label().raw().find(text) != std::string::npos) {
            return button;
        }
    }
    return nullptr;
}

Gtk::Widget* findWidgetByName(Gtk::Widget& root, const std::string& name) {
    std::vector<Gtk::Widget*> all;
    collectWidgets(root, all);
    for (Gtk::Widget* widget : all) {
        if (widget->get_name() == name) {
            return widget;
        }
    }
    return nullptr;
}

cv::Mat makeTestPattern(int rows, int cols) {
    cv::Mat image(rows, cols, CV_8UC3);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            image.at<cv::Vec3b>(row, col) =
                cv::Vec3b(static_cast<uchar>((row * 255) / rows),
                          static_cast<uchar>((col * 255) / cols),
                          static_cast<uchar>(((row + col) * 255) / (rows + cols)));
        }
    }
    cv::rectangle(image, cv::Rect(cols / 8, rows / 8, cols / 3, rows / 3),
                  cv::Scalar(10, 240, 240), -1);
    cv::circle(image, cv::Point((cols * 3) / 4, (rows * 4) / 5), rows / 5,
               cv::Scalar(240, 40, 180), -1);
    return image;
}

cv::Mat makeTestOther(int rows, int cols) {
    cv::Mat image(rows, cols, CV_8UC3);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            image.at<cv::Vec3b>(row, col) =
                cv::Vec3b(static_cast<uchar>(255 - ((row * 3) % 255)),
                          static_cast<uchar>((col * 5) % 255),
                          static_cast<uchar>((row * col) % 255));
        }
    }
    return image;
}

struct WindowFixture {
    test::TempDirectory temp;
    RotatingFileLogger logger{[this] {
        LoggerOptions options;
        options.directory = temp / "logs";
        return options;
    }()};
    AppController controller;
    WorkspaceStore workspaces{temp / "data" / "workspaces"};
    AppSettings settings{temp / "data" / "settings.conf"};
    std::unique_ptr<MainWindow> windowPtr;

    WindowFixture() {
        open();
    }

    bool autoDeclineContinue{true};

    void open() {
        windowPtr = std::make_unique<MainWindow>(controller, logger, workspaces, settings);
        windowPtr->showWindow();
        drainPendingEvents();
        if (autoDeclineContinue && MainWindowTestAccess::continueDialog(*windowPtr) != nullptr) {
            MainWindowTestAccess::answerContinue(*windowPtr, Gtk::RESPONSE_NO);
            drainPendingEvents();
        }
    }

    // Simulates closing and reopening the program with the same data folders.
    void reopen() {
        MainWindowTestAccess::flushWorkspaceSaves(*windowPtr);
        windowPtr.reset();
        controller.goHome();
        open();
    }

    MainWindow& window() {
        return *windowPtr;
    }
};


} // namespace

BOOST_AUTO_TEST_SUITE(MainWindowTests)

BOOST_AUTO_TEST_CASE(main_page_has_required_choices_dark_theme_and_close_option) {
    WindowFixture fixture;
    auto& window = fixture.window();

    BOOST_CHECK_EQUAL(MainWindowTestAccess::headerTitle(window), "Duplicate File Finder");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::duplicateButton(window).get_label().raw(),
                      "Find duplicate files");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::uniqueButton(window).get_label().raw(),
                      "Find unique sentences");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::imageButton(window).get_label().raw(),
                      "Image perceptual duplicate finding");
    BOOST_CHECK(MainWindowTestAccess::settingsButton(window).get_label().empty());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::settingsButton(window).get_tooltip_text().raw(),
                      "Settings");
    BOOST_CHECK(MainWindowTestAccess::helpButton(window).get_label().empty());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::helpButton(window).get_tooltip_text().raw(), "Help");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::startButton(window).get_label().raw(), "Start search");

    // Top bar buttons are small icon-only buttons with a tooltip.
    BOOST_CHECK(MainWindowTestAccess::homeButton(window).get_label().empty());
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_label().empty());
    BOOST_CHECK(MainWindowTestAccess::headerCloseButton(window).get_label().empty());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::homeButton(window).get_tooltip_text().raw(), "Home");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::backButton(window).get_tooltip_text().raw(), "Back");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::headerCloseButton(window).get_tooltip_text().raw(),
                      "Close");
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find("header-icon-button") !=
                std::string::npos);

    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    // The Home button is hidden on the home screen. The Past Workspaces
    // section stays visible because the Import workspace button lives in it.
    BOOST_CHECK(!MainWindowTestAccess::homeButton(window).get_visible());
    BOOST_CHECK(!MainWindowTestAccess::headerTitleVisible(window));
    BOOST_CHECK(MainWindowTestAccess::workspaceExpander(window).get_visible());
    BOOST_CHECK(MainWindowTestAccess::workspaceEmptyLabel(window).get_visible());
    // Past Workspaces is below the image button with at least 30 px distance,
    // and the section is twice its earlier vertical size.
    BOOST_CHECK_GE(MainWindowTestAccess::workspaceExpander(window).get_margin_top(), 30);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceScroll(window).get_min_content_height(), 180);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceScroll(window).get_max_content_height(), 440);
    auto* homeBox = dynamic_cast<Gtk::Box*>(&MainWindowTestAccess::homePage(window));
    BOOST_REQUIRE(homeBox != nullptr);
    const std::vector<Gtk::Widget*> homeChildren = homeBox->get_children();
    int imageIndex = -1;
    int workspaceIndex = -1;
    for (std::size_t index = 0U; index < homeChildren.size(); ++index) {
        if (homeChildren[index] == &MainWindowTestAccess::imageButton(window)) {
            imageIndex = static_cast<int>(index);
        }
        if (homeChildren[index] == &MainWindowTestAccess::workspaceExpander(window)) {
            workspaceIndex = static_cast<int>(index);
        }
    }
    BOOST_REQUIRE(imageIndex >= 0);
    BOOST_REQUIRE(workspaceIndex >= 0);
    BOOST_CHECK_GT(workspaceIndex, imageIndex);
    // The Import workspace button is inside the Past Workspaces section.
    bool importInsideSection = false;
    for (Gtk::Widget* parent = MainWindowTestAccess::importButton(window).get_parent();
         parent != nullptr; parent = parent->get_parent()) {
        if (parent == &MainWindowTestAccess::workspaceExpander(window)) {
            importInsideSection = true;
            break;
        }
    }
    BOOST_CHECK(importInsideSection);
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK(MainWindowTestAccess::headerCloseButton(window).get_visible());

    // Dark theme is the default and the two styles are different.
    BOOST_CHECK(fixture.settings.theme() == ThemeMode::Dark);
    const std::string darkCss = gui::themeStylesheet(ThemeMode::Dark);
    const std::string lightCss = gui::themeStylesheet(ThemeMode::Light);
    BOOST_CHECK(darkCss != lightCss);
    BOOST_CHECK(darkCss.find("#141414") != std::string::npos);
    BOOST_CHECK(darkCss.find("#27408b") != std::string::npos);
    BOOST_CHECK(lightCss.find("#f4f6fb") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(duplicate_files_button_opens_workspace_and_back_returns_home) {
    WindowFixture fixture;
    auto& window = fixture.window();

    MainWindowTestAccess::duplicateButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicatePage(window));
    BOOST_CHECK(MainWindowTestAccess::homeButton(window).get_visible());
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_visible());

    auto& picker = MainWindowTestAccess::folderPicker(window);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::title(picker)), "Find duplicate files");
    BOOST_CHECK(labelText(FolderPickerTestAccess::description(picker)).find("folders") !=
                std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::headerTitleVisible(window));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::folderScroll(picker).get_min_content_height(), 400);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::dropTitle(picker)), "Drop folders here");
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::browseButton(picker).get_label().raw(),
                      "Browse folders...");
    BOOST_CHECK(FolderPickerTestAccess::emptyLabel(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::folderScroll(picker).get_visible());

    // The workspace is saved only after the user adds data to it.
    BOOST_CHECK(fixture.workspaces.list().empty());

    MainWindowTestAccess::backButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceRowCount(window), 0U);
    BOOST_CHECK(fixture.workspaces.list().empty());
    BOOST_CHECK(MainWindowTestAccess::workspaceExpander(window).get_visible());
}

BOOST_AUTO_TEST_CASE(unique_sentences_button_opens_sentence_input_screen_and_creates_workspace) {
    WindowFixture fixture;
    auto& window = fixture.window();

    MainWindowTestAccess::uniqueButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentences);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::uniquePage(window));
    BOOST_CHECK(MainWindowTestAccess::backButton(window).get_visible());
    // Proceed is hidden until a text file or pasted text is present. It sits
    // in the page title row, not in the top bar near Close.
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());
    BOOST_CHECK(labelText(MainWindowTestAccess::uniqueDescription(window)).find("Drop text files") !=
                std::string::npos);
    auto& panel = MainWindowTestAccess::sentenceInput(window);
    BOOST_CHECK_EQUAL(panel.browseButton().get_label().raw(), "Browse text files...");
    BOOST_CHECK_EQUAL(panel.addTextFieldButton().get_label().raw(), "Add text field");
    BOOST_CHECK(widgetHasClass(panel.addTextFieldButton(), "browse-button"));
#if DUPLI_GTKMM_MAJOR >= 4
    BOOST_CHECK(panel.addTextFieldButton().get_halign() == Gtk::Align::END);
#else
    BOOST_CHECK(panel.addTextFieldButton().get_halign() == Gtk::ALIGN_END);
#endif
    BOOST_CHECK_EQUAL(panel.pasteFieldCount(), 1U);
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find("button.proceed-button") !=
                std::string::npos);
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find("#2e7d32") != std::string::npos);
    // The Proceed button belongs to the sentence input title row.
    BOOST_CHECK(MainWindowTestAccess::proceedButton(window).get_parent() == &panel.titleRow());

    // No workspace is stored until the user adds a file or pasted text.
    BOOST_CHECK(fixture.workspaces.list().empty());

    MainWindowTestAccess::backButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());
}

BOOST_AUTO_TEST_CASE(unique_sentences_collects_sources_shows_ordered_set_and_allows_download) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto fileA = fixture.temp / "first.txt";
    const auto fileB = fixture.temp / "second.txt";
    writeFile(fileA, "Alpha sentence. Shared sentence!\nSecond line?");
    writeFile(fileB, "Shared sentence! Beta sentence.");

    MainWindowTestAccess::uniqueButton(window).clicked();
    auto& panel = MainWindowTestAccess::sentenceInput(window);

    // Proceed shows only when pasted text or a file exists, and hides again
    // when the text is cleared.
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());
    panel.pasteTextView(0).get_buffer()->set_text("Temporary text.");
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::proceedButton(window).get_visible());
    panel.pasteTextView(0).get_buffer()->set_text("");
    drainPendingEvents();
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());

    const auto summary = panel.addFiles({fileA, fileB, fileA}, "test");
    BOOST_CHECK_EQUAL(summary.added, 2U);
    BOOST_CHECK_EQUAL(summary.alreadySelected, 1U);
    BOOST_CHECK_EQUAL(summary.rejected, 0U);
    BOOST_CHECK_EQUAL(panel.fileCount(), 2U);
    BOOST_CHECK(MainWindowTestAccess::proceedButton(window).get_visible());
    BOOST_CHECK(panel.feedbackLabel().get_text().raw().find("Added 2 text files") !=
                std::string::npos);
    const auto folder = fixture.temp / "a-folder";
    std::filesystem::create_directories(folder);
    const auto rejected = panel.addFiles(std::vector<std::filesystem::path>{folder}, "test");
    BOOST_CHECK_EQUAL(rejected.rejected, 1U);
    BOOST_CHECK_EQUAL(panel.fileCount(), 2U);

    panel.pasteTextView(0).get_buffer()->set_text("Gamma sentence. Shared sentence!");
    panel.addTextFieldButton().clicked();
    drainPendingEvents();
    BOOST_CHECK_EQUAL(panel.pasteFieldCount(), 2U);
    panel.pasteTextView(1).get_buffer()->set_text("Delta sentence?");

    // Long pasted text is cut to the line limit and the warning tells the
    // user how many lines were kept and recommends loading a file instead.
    std::string longText;
    for (std::size_t index = 0U; index < kMaxPastedLines + 3U; ++index) {
        longText += "line " + std::to_string(index) + "\n";
    }
    panel.pasteTextView(0).get_buffer()->set_text(longText);
    auto& warning = panel.pasteWarning(0);
    BOOST_CHECK(warning.get_visible());
    const std::string warningText = warning.get_text().raw();
    BOOST_CHECK(warningText.find(std::to_string(kMaxPastedLines + 3U) + " lines") !=
                std::string::npos);
    BOOST_CHECK(warningText.find("Only " + std::to_string(kMaxPastedLines) + " lines") !=
                std::string::npos);
    BOOST_CHECK(warningText.find("file") != std::string::npos);
    const std::string keptText = panel.pasteTextView(0).get_buffer()->get_text().raw();
    BOOST_CHECK_EQUAL(countTextLines(keptText), kMaxPastedLines);
    BOOST_CHECK(keptText.find("line " + std::to_string(kMaxPastedLines)) == std::string::npos);

    panel.pasteTextView(0).get_buffer()->set_text("Gamma sentence. Shared sentence!");
    drainPendingEvents();
    BOOST_CHECK(!warning.get_visible());

    MainWindowTestAccess::proceedButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentencesResults);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::uniqueResultsPage(window));
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());

    const std::vector<std::string> expected{
        "Alpha sentence.", "Beta sentence.", "Delta sentence?", "Gamma sentence.",
        "Second line?",   "Shared sentence!",
    };
    BOOST_CHECK(MainWindowTestAccess::uniqueSentences(window) == expected);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::uniqueResultsSummary(window).get_text().raw(),
                      "6 unique sentences.");
    const std::string resultText =
        MainWindowTestAccess::uniqueResultView(window).get_buffer()->get_text().raw();
    BOOST_CHECK_EQUAL(resultText, "Alpha sentence.\nBeta sentence.\nDelta sentence?\n"
                                  "Gamma sentence.\nSecond line?\nShared sentence!\n");
    BOOST_CHECK_EQUAL(MainWindowTestAccess::downloadButton(window).get_label().raw(),
                      "Download sentences as file...");
#if DUPLI_GTKMM_MAJOR >= 4
    BOOST_CHECK(MainWindowTestAccess::downloadButton(window).get_halign() == Gtk::Align::END);
#else
    BOOST_CHECK(MainWindowTestAccess::downloadButton(window).get_halign() == Gtk::ALIGN_END);
#endif
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find("button.download-button") !=
                std::string::npos);
    BOOST_CHECK(widgetHasClass(MainWindowTestAccess::downloadButton(window),
                               "download-button"));

    std::string error;
    const auto download = fixture.temp / "downloaded.txt";
    BOOST_REQUIRE(saveSentencesToFile(download,
                                      MainWindowTestAccess::uniqueSentences(window), error));
    BOOST_CHECK_EQUAL(readFile(download), resultText);

    MainWindowTestAccess::backButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentences);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::uniquePage(window));
    BOOST_CHECK(MainWindowTestAccess::proceedButton(window).get_visible());
    BOOST_CHECK_EQUAL(panel.pasteFieldCount(), 2U);
    BOOST_CHECK_EQUAL(panel.fileCount(), 2U);

    MainWindowTestAccess::proceedButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentencesResults);
    MainWindowTestAccess::homeButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::homePage(window));
    BOOST_CHECK(!MainWindowTestAccess::proceedButton(window).get_visible());
    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("Opened page: unique-sentences-results\n") != std::string::npos);
    BOOST_CHECK(log.find("Collected 6 unique sentences") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(image_page_selects_folders_remembers_browse_parent_and_shows_hash_settings) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "images";
    const auto chosen = root / "holiday";
    std::filesystem::create_directories(chosen);

    MainWindowTestAccess::imageButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::ImageDuplicates);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::imagePage(window));

    auto& picker = MainWindowTestAccess::imageFolderPicker(window);
    BOOST_CHECK_EQUAL(labelText(FolderPickerTestAccess::title(picker)), "Find duplicate images");
    BOOST_CHECK(labelText(FolderPickerTestAccess::description(picker)).find("drag") !=
                std::string::npos);
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::browseButton(picker).get_label().raw(),
                      "Browse folders...");

    // The folder picker adds folders and saves them in the image workspace.
    static_cast<void>(picker.addFolders({chosen}, "test"));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 1U);
    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto stored = fixture.workspaces.load(workspace->id);
    BOOST_REQUIRE(stored);
    BOOST_CHECK_EQUAL(stored->folders.size(), 1U);
    BOOST_CHECK(std::filesystem::weakly_canonical(stored->folders.front()) ==
                std::filesystem::weakly_canonical(chosen));

    // The next browse dialog opens in the parent folder of the chosen folder.
    FolderPickerTestAccess::browseButton(picker).clicked();
    drainPendingEvents();
    Gtk::FileChooserDialog* dialog = FolderPickerTestAccess::dialog(picker);
    BOOST_REQUIRE(dialog != nullptr);
    BOOST_CHECK(dialog->get_visible());
    BOOST_CHECK(dialog->get_modal());
#if DUPLI_GTKMM_MAJOR >= 4
    const auto currentFolder = dialog->get_current_folder();
    BOOST_REQUIRE(currentFolder);
    BOOST_CHECK_EQUAL(std::filesystem::weakly_canonical(currentFolder->get_path()).string(),
                      std::filesystem::weakly_canonical(root).string());
#else
    BOOST_CHECK_EQUAL(std::filesystem::weakly_canonical(dialog->get_current_folder()).string(),
                      std::filesystem::weakly_canonical(root).string());
#endif
    FolderPickerTestAccess::cancelDialog(picker);

    // All six cv::img_hash algorithms are in the list and PHash is the default.
    auto& combo = MainWindowTestAccess::imageAlgorithmCombo(window);
    BOOST_CHECK_EQUAL(combo.get_active_text().raw(), "PHash");
    const std::vector<std::string> expected{"PHash",           "AverageHash",      "BlockMeanHash",
                                            "MarrHildrethHash", "RadialVarianceHash",
                                            "ColorMomentHash"};
    for (std::size_t index = 0U; index < expected.size(); ++index) {
        combo.set_active(static_cast<int>(index));
        BOOST_CHECK_EQUAL(combo.get_active_text().raw(), expected[index]);
    }
    combo.set_active(0);
    drainPendingEvents();

    auto& sizeCombo = MainWindowTestAccess::imageSizeCombo(window);
    BOOST_CHECK_EQUAL(sizeCombo.get_active_text().raw(), "24 x 24");
    sizeCombo.set_active(4);
    drainPendingEvents();
    BOOST_CHECK_EQUAL(sizeCombo.get_active_text().raw(), "64 x 64");
    sizeCombo.set_active(7);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::imageCustomSizeSpin(window).get_visible());
    MainWindowTestAccess::imageCustomSizeSpin(window).set_value(40.0);
    drainPendingEvents();
    BOOST_CHECK_CLOSE(MainWindowTestAccess::imageCustomSizeSpin(window).get_value(), 40.0, 0.001);
    BOOST_CHECK(!MainWindowTestAccess::imageTextCheck(window).get_active());

    BOOST_CHECK_EQUAL(MainWindowTestAccess::imageTestButton(window).get_label().raw(),
                      "Test images...");

    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto storedList = fixture.workspaces.list();
    BOOST_REQUIRE_EQUAL(storedList.size(), 1U);
    BOOST_CHECK(storedList.front().type == WorkspaceType::ImageDuplicates);
}

BOOST_AUTO_TEST_CASE(image_test_modal_compares_images_with_algorithms_and_sizes) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto imageDir = fixture.temp / "test-images";
    std::filesystem::create_directories(imageDir);
    const auto baseFile = imageDir / "base.png";
    const auto smallFile = imageDir / "small.png";
    const auto otherFile = imageDir / "other.png";
    cv::Mat base(120, 160, CV_8UC3);
    for (int row = 0; row < base.rows; ++row) {
        for (int col = 0; col < base.cols; ++col) {
            base.at<cv::Vec3b>(row, col) = cv::Vec3b(
                static_cast<uchar>((row * 255) / base.rows),
                static_cast<uchar>((col * 255) / base.cols),
                static_cast<uchar>(((row + col) * 255) / (base.rows + base.cols)));
        }
    }
    cv::rectangle(base, cv::Rect(20, 15, 50, 45), cv::Scalar(10, 240, 240), -1);
    cv::circle(base, cv::Point(115, 75), 28, cv::Scalar(240, 40, 180), -1);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    cv::Mat other(120, 160, CV_8UC3);
    for (int row = 0; row < other.rows; ++row) {
        for (int col = 0; col < other.cols; ++col) {
            other.at<cv::Vec3b>(row, col) =
                cv::Vec3b(static_cast<uchar>(255 - ((row * 3) % 255)),
                          static_cast<uchar>((col * 5) % 255),
                          static_cast<uchar>((row * col) % 255));
        }
    }
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), base));
    BOOST_REQUIRE(cv::imwrite(smallFile.string(), small));
    BOOST_REQUIRE(cv::imwrite(otherFile.string(), other));

    MainWindowTestAccess::imageButton(window).clicked();
    MainWindowTestAccess::imageTestButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* dialog = MainWindowTestAccess::imageTestDialog(window);
    BOOST_REQUIRE(dialog != nullptr);
    BOOST_CHECK(dialog->get_visible());
    BOOST_CHECK(dialog->get_modal());
    BOOST_CHECK_EQUAL(dialog->get_title().raw(), "Test image perceptual hash");

    auto& checks = MainWindowTestAccess::imageTestAlgorithmChecks(window);
    BOOST_REQUIRE_EQUAL(checks.size(), 6U);
    const std::vector<std::string> expectedNames{
        "PHash", "AverageHash", "BlockMeanHash", "MarrHildrethHash", "RadialVarianceHash",
        "ColorMomentHash"};
    for (std::size_t index = 0U; index < expectedNames.size(); ++index) {
        BOOST_REQUIRE(checks[index] != nullptr);
        BOOST_CHECK_EQUAL(checks[index]->get_label().raw(), expectedNames[index]);
        BOOST_CHECK_EQUAL(checks[index]->get_active(), index == 0U);
    }
    BOOST_REQUIRE(MainWindowTestAccess::imageTestRatiosEntry(window) != nullptr);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::imageTestRatiosEntry(window)->get_text().raw(),
                      "8, 16, 24, 32, 64, 128, 256");
    BOOST_REQUIRE(MainWindowTestAccess::imageTestTextCheck(window) != nullptr);
    BOOST_CHECK(!MainWindowTestAccess::imageTestTextCheck(window)->get_active());
    // Compare images is disabled while no algorithm is selected.
    for (Gtk::CheckButton* check : checks) {
        check->set_active(false);
    }
    drainPendingEvents();
    BOOST_CHECK(!MainWindowTestAccess::imageTestCompareButton(window)->get_sensitive());
    checks[0]->set_active(true);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::imageTestCompareButton(window)->get_sensitive());

    // Choose images opens a multi image file chooser.
    MainWindowTestAccess::imageTestChooseButton(window)->clicked();
    drainPendingEvents();
    Gtk::FileChooserDialog* chooser = MainWindowTestAccess::imageTestFileDialog(window);
    BOOST_REQUIRE(chooser != nullptr);
    BOOST_CHECK(chooser->get_visible());
    BOOST_CHECK(chooser->get_select_multiple());
    chooser->response(Gtk::RESPONSE_CANCEL);
    drainPendingEvents();

    // Put the test images in the selection, pick two algorithms and two sizes.
    MainWindowTestAccess::imageTestFiles(window) = {baseFile, smallFile, otherFile};
    MainWindowTestAccess::updateImageTestFilesLabel(window);
    BOOST_CHECK(MainWindowTestAccess::imageTestFilesLabel(window)->get_text().raw().find(
                    "3 images") != std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::imageTestFilesLabel(window)->get_text().raw().find(
                    "base.png") != std::string::npos);
    checks[1]->set_active(true);
    MainWindowTestAccess::imageTestRatiosEntry(window)->set_text("24, 16");
    MainWindowTestAccess::imageTestCompareButton(window)->clicked();
    drainPendingEvents();

    const std::string results =
        MainWindowTestAccess::imageTestResultsView(window)->get_buffer()->get_text().raw();
    BOOST_CHECK(results.find("PHash | size 24x24 | base.png vs small.png | Matched") !=
                std::string::npos);
    BOOST_CHECK(results.find("AverageHash | size 16x16") != std::string::npos);
    BOOST_CHECK(results.find("PHash | size 24x24 | base.png vs other.png") !=
                std::string::npos);
    BOOST_CHECK(results.find("Compared 3 image(s) with 2 algorithm(s) and 2 size(s): 12 pair(s)") !=
                std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::imageTestFeedback(window)->get_visible());
    BOOST_CHECK(MainWindowTestAccess::imageTestFeedback(window)->get_text().raw().find(
                    "match") != std::string::npos);

    // An invalid size text shows a message instead of results.
    MainWindowTestAccess::imageTestRatiosEntry(window)->set_text("5000");
    MainWindowTestAccess::imageTestCompareButton(window)->clicked();
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::imageTestFeedback(window)->get_text().raw().find(
                    "1 to 4096") != std::string::npos);

    dialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
    BOOST_CHECK(!dialog->get_visible());

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("Image perceptual hash test dialog opened") != std::string::npos);
    BOOST_CHECK(log.find("Image perceptual hash test: Compared 3 image(s)") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(image_scan_shows_thumbnails_only_for_matches_with_different_blake3) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "scanA";
    const auto rootB = fixture.temp / "scanB";
    const auto rootC = fixture.temp / "scanC";
    std::filesystem::create_directories(rootA);
    std::filesystem::create_directories(rootB);
    std::filesystem::create_directories(rootC);

    const cv::Mat base = makeTestPattern(120, 160);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    const auto baseFile = rootA / "base.png";
    const auto smallFile = rootB / "small.png";
    const auto copyFile = rootB / "copy.png";
    const auto otherFile = rootC / "other.png";
    BOOST_REQUIRE(cv::imwrite(baseFile.string(), base));
    BOOST_REQUIRE(cv::imwrite(smallFile.string(), small));
    BOOST_REQUIRE(cv::imwrite(otherFile.string(), makeTestOther(120, 160)));
    std::filesystem::copy_file(baseFile, copyFile);
    writeFile(rootB / "notes.txt", "not an image");

    MainWindowTestAccess::imageButton(window).clicked();
    auto& picker = MainWindowTestAccess::imageFolderPicker(window);
    static_cast<void>(picker.addFolders({rootA, rootB, rootC}, "test"));
    drainPendingEvents();
    BOOST_CHECK(!MainWindowTestAccess::imageScanButton(window).get_label().empty());
    MainWindowTestAccess::imageScanButton(window).clicked();
    drainPendingEvents();

    auto& results = MainWindowTestAccess::imageResultsView(window);
    BOOST_CHECK(results.get_visible());
    BOOST_CHECK_EQUAL(results.thumbnailCount(), 3U);
    BOOST_CHECK_EQUAL(results.folderRowCount(), 2U);
    BOOST_CHECK_EQUAL(results.tabCount(), 3U);
    BOOST_CHECK_EQUAL(widgetsWithClass(results, "folder-view-button").size(), 2U);
    BOOST_CHECK_EQUAL(widgetsWithClass(results, "result-folder-check").size(), 2U);
    BOOST_CHECK(!results.isTextWarningVisible());

    const auto& paths = results.thumbnailPaths();
    BOOST_CHECK(std::find(paths.begin(), paths.end(), baseFile.lexically_normal()) != paths.end());
    BOOST_CHECK(std::find(paths.begin(), paths.end(), smallFile.lexically_normal()) !=
                paths.end());
    BOOST_CHECK(std::find(paths.begin(), paths.end(), copyFile.lexically_normal()) != paths.end());
    BOOST_CHECK(std::find(paths.begin(), paths.end(), otherFile.lexically_normal()) ==
                paths.end());

    auto& feedback = MainWindowTestAccess::imageFeedbackLabel(window);
    BOOST_CHECK(feedback.get_visible());
    BOOST_CHECK(feedback.get_text().raw().find("Found 4 image(s)") != std::string::npos);
    BOOST_CHECK(feedback.get_text().raw().find(
                    "3 image(s) match by perceptual hash with a different BLAKE3 hash") !=
                std::string::npos);
    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("Image result thumbnail") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(image_page_converts_webp_with_backup_and_undo) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "webproot";
    const auto backup = fixture.temp / "webp-backup";
    std::filesystem::create_directories(root / "sub");
    const auto firstWebp = root / "a.webp";
    const auto secondWebp = root / "sub" / "b.webp";
    const cv::Mat base = makeTestPattern(120, 160);
    cv::Mat small;
    cv::resize(base, small, cv::Size(80, 60), 0, 0, cv::INTER_AREA);
    BOOST_REQUIRE(cv::imwrite(firstWebp.string(), base));
    BOOST_REQUIRE(cv::imwrite(secondWebp.string(), small));

    MainWindowTestAccess::imageButton(window).clicked();
    auto& picker = MainWindowTestAccess::imageFolderPicker(window);
    static_cast<void>(picker.addFolders({root}, "test"));
    drainPendingEvents();

    auto& convertCheck = MainWindowTestAccess::convertWebpCheck(window);
    BOOST_CHECK(!convertCheck.get_active());
    BOOST_CHECK(MainWindowTestAccess::webpBackupRow(window) != nullptr);
    BOOST_CHECK(!MainWindowTestAccess::webpBackupRow(window)->get_visible());
    BOOST_CHECK(!MainWindowTestAccess::undoWebpButton(window).get_visible());
    convertCheck.set_active(true);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::undoWebpButton(window).get_label().raw().find("Undo") !=
                std::string::npos);
    BOOST_CHECK(!MainWindowTestAccess::undoWebpButton(window).get_sensitive());
    BOOST_CHECK(!MainWindowTestAccess::undoWebpButton(window).get_visible());
    BOOST_CHECK(MainWindowTestAccess::webpBackupRow(window)->get_visible());

    // The backup folder button opens a modal folder chooser.
    MainWindowTestAccess::webpBackupBrowseButton(window).clicked();
    drainPendingEvents();
    Gtk::FileChooserDialog* chooser = MainWindowTestAccess::webpBackupDialog(window);
    BOOST_REQUIRE(chooser != nullptr);
    BOOST_CHECK(chooser->get_visible());
    BOOST_CHECK(chooser->get_modal());
    chooser->response(Gtk::RESPONSE_CANCEL);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::webpBackupDialog(window) == nullptr);

    // Without a backup folder the scan stops and no WebP file changes.
    MainWindowTestAccess::imageScanButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::imageFeedbackLabel(window).get_text().raw().find(
                    "Choose a backup folder") != std::string::npos);
    BOOST_CHECK(std::filesystem::exists(firstWebp));
    BOOST_CHECK(!std::filesystem::exists(root / "a.png"));

    // With the option on, WebP files are backed up, converted and removed.
    MainWindowTestAccess::webpBackupEntry(window).set_text(backup.string());
    MainWindowTestAccess::imageScanButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(!std::filesystem::exists(firstWebp));
    BOOST_CHECK(!std::filesystem::exists(secondWebp));
    BOOST_REQUIRE(std::filesystem::exists(root / "a.png"));
    BOOST_REQUIRE(std::filesystem::exists(root / "sub" / "b.png"));
    const auto firstBackup = backup / "webproot" / "a.webp";
    const auto secondBackup = backup / "webproot" / "sub" / "b.webp";
    BOOST_REQUIRE(std::filesystem::exists(firstBackup));
    BOOST_REQUIRE(std::filesystem::exists(secondBackup));

    auto& feedback = MainWindowTestAccess::imageFeedbackLabel(window);
    BOOST_CHECK(feedback.get_visible());
    BOOST_CHECK(feedback.get_text().raw().find("Converted 2 WebP file(s) to PNG") !=
                std::string::npos);
    BOOST_CHECK(feedback.get_text().raw().find("Found 2 image(s)") != std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::undoWebpButton(window).get_sensitive());
    BOOST_CHECK(MainWindowTestAccess::undoWebpButton(window).get_visible());
    auto& results = MainWindowTestAccess::imageResultsView(window);
    BOOST_CHECK(results.get_visible());
    BOOST_CHECK_EQUAL(results.thumbnailCount(), 2U);

    // The conversion is saved in the image workspace.
    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    WebpConversionState saved =
        loadWebpConversionState(fixture.workspaces.webpFile(workspace->id));
    BOOST_CHECK_EQUAL(saved.entries.size(), 2U);
    BOOST_CHECK(std::filesystem::weakly_canonical(saved.backupFolder) ==
                std::filesystem::weakly_canonical(backup));

    // Undo deletes the PNG files and copies the WebP files back.
    MainWindowTestAccess::undoWebpButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(firstWebp));
    BOOST_CHECK(std::filesystem::exists(secondWebp));
    BOOST_CHECK(!std::filesystem::exists(root / "a.png"));
    BOOST_CHECK(!std::filesystem::exists(root / "sub" / "b.png"));
    BOOST_CHECK(std::filesystem::exists(firstBackup));
    BOOST_CHECK(std::filesystem::exists(secondBackup));
    BOOST_CHECK(!MainWindowTestAccess::undoWebpButton(window).get_sensitive());
    BOOST_CHECK(!MainWindowTestAccess::undoWebpButton(window).get_visible());
    BOOST_CHECK(feedback.get_text().raw().find("Undo restored 2 WebP file(s)") !=
                std::string::npos);
    BOOST_CHECK(!results.get_visible());
    BOOST_CHECK_EQUAL(results.thumbnailCount(), 0U);
    saved = loadWebpConversionState(fixture.workspaces.webpFile(workspace->id));
    BOOST_CHECK(saved.entries.empty());
    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("WebP backup folder dialog opened") != std::string::npos);
    BOOST_CHECK(log.find("Undo restored 2 WebP file(s)") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(settings_toggles_between_dark_and_light_theme_and_saves) {
    WindowFixture fixture;
    auto& window = fixture.window();

    MainWindowTestAccess::settingsButton(window).clicked();

    BOOST_CHECK(fixture.controller.currentPage() == Page::Settings);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::settingsPage(window));
    BOOST_CHECK(labelText(MainWindowTestAccess::settingsDescription(window))
                    .find("theme") != std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::darkThemeRadio(window).get_active());
    BOOST_CHECK(!MainWindowTestAccess::lightThemeRadio(window).get_active());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::duplicateSettingsTitle(window).get_text().raw(),
                      "Find duplicate files");
    BOOST_CHECK(MainWindowTestAccess::includeHiddenCheck(window).get_active());
    BOOST_CHECK(MainWindowTestAccess::skipSymlinksCheck(window).get_active());

    MainWindowTestAccess::includeHiddenCheck(window).set_active(false);
    drainPendingEvents();
    BOOST_CHECK(!fixture.settings.includeHiddenFiles());
    BOOST_CHECK(readFile(fixture.settings.file()).find("include_hidden_files=0") !=
                std::string::npos);
    MainWindowTestAccess::skipSymlinksCheck(window).set_active(false);
    drainPendingEvents();
    BOOST_CHECK(!fixture.settings.skipSymlinksAndNetworkPaths());
    BOOST_CHECK(readFile(fixture.settings.file()).find("skip_symlinks_and_network_paths=0") !=
                std::string::npos);
    {
        AppSettings reloadedSettings(fixture.settings.file());
        BOOST_CHECK(!reloadedSettings.includeHiddenFiles());
        BOOST_CHECK(!reloadedSettings.skipSymlinksAndNetworkPaths());
    }
    MainWindowTestAccess::includeHiddenCheck(window).set_active(true);
    drainPendingEvents();
    BOOST_CHECK(fixture.settings.includeHiddenFiles());
    MainWindowTestAccess::skipSymlinksCheck(window).set_active(true);
    drainPendingEvents();
    BOOST_CHECK(fixture.settings.skipSymlinksAndNetworkPaths());

    MainWindowTestAccess::lightThemeRadio(window).set_active(true);
    drainPendingEvents();

    BOOST_CHECK(fixture.settings.theme() == ThemeMode::Light);
    BOOST_CHECK(readFile(fixture.settings.file()).find("theme=light") != std::string::npos);
    AppSettings reloaded(fixture.settings.file());
    BOOST_CHECK(reloaded.theme() == ThemeMode::Light);

    MainWindowTestAccess::darkThemeRadio(window).set_active(true);
    drainPendingEvents();
    BOOST_CHECK(fixture.settings.theme() == ThemeMode::Dark);
    BOOST_CHECK(readFile(fixture.settings.file()).find("theme=dark") != std::string::npos);
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Theme changed to light") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(browse_button_opens_a_multi_folder_dialog_and_cancel_keeps_the_list) {
    WindowFixture fixture;
    auto& window = fixture.window();
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);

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
    auto& window = fixture.window();
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);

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

BOOST_AUTO_TEST_CASE(folder_picker_adds_deduplicates_removes_and_saves_to_workspace) {
    WindowFixture fixture;
    auto& window = fixture.window();
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);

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

    const auto active = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(active);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto stored = fixture.workspaces.load(active->id);
    BOOST_REQUIRE(stored);
    BOOST_CHECK_EQUAL(stored->folders.size(), 2U);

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
    auto& window = fixture.window();
    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);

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

BOOST_AUTO_TEST_CASE(selected_folders_belong_to_their_workspace_and_restore_on_continue) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const std::filesystem::path alpha = fixture.temp / "alpha";
    std::filesystem::create_directories(alpha);

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);
    static_cast<void>(picker.addFolders({alpha}, "test"));
    const auto firstWorkspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(firstWorkspace);

    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::uniqueButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();

    // A new duplicate search starts with no folders. The old workspace keeps
    // its folders and restores them when the user continues it.
    MainWindowTestAccess::duplicateButton(window).clicked();
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).empty());
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 0U);
    BOOST_CHECK(FolderPickerTestAccess::emptyLabel(picker).get_visible());

    MainWindowTestAccess::backButton(window).clicked();
    drainPendingEvents();
    std::size_t rowIndex = MainWindowTestAccess::workspaceRowCount(window);
    for (std::size_t index = 0U; index < MainWindowTestAccess::workspaceRowCount(window);
         ++index) {
        if (MainWindowTestAccess::workspaceRowId(window, index) == firstWorkspace->id) {
            rowIndex = index;
            break;
        }
    }
    BOOST_REQUIRE(rowIndex < MainWindowTestAccess::workspaceRowCount(window));
    MainWindowTestAccess::clickContinue(window, rowIndex);
    drainPendingEvents();

    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(alpha));
    BOOST_CHECK_EQUAL(FolderPickerTestAccess::rowCount(picker), 1U);
    BOOST_CHECK(FolderPickerTestAccess::folderScroll(picker).get_visible());
    BOOST_CHECK(!FolderPickerTestAccess::emptyLabel(picker).get_visible());
}

BOOST_AUTO_TEST_CASE(workspaces_are_listed_with_dates_and_continue_restores_after_restart) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const std::filesystem::path alpha = fixture.temp / "alpha";
    std::filesystem::create_directories(alpha);

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({alpha}, "test"));
    MainWindowTestAccess::backButton(window).clicked();
    drainPendingEvents();

    BOOST_REQUIRE_EQUAL(MainWindowTestAccess::workspaceRowCount(window), 1U);
    const std::string name = MainWindowTestAccess::workspaceRowName(window, 0U);
    const std::string meta = MainWindowTestAccess::workspaceRowMeta(window, 0U);
    BOOST_CHECK(name.find("Duplicate file scan") != std::string::npos);
    BOOST_CHECK(meta.find("Duplicate finding workspace") != std::string::npos);
    BOOST_CHECK(meta.find("Created:") != std::string::npos);
    BOOST_CHECK(meta.find("Last used:") != std::string::npos);
    BOOST_CHECK(MainWindowTestAccess::workspaceExpander(window).get_visible());
    BOOST_CHECK(MainWindowTestAccess::workspaceExpander(window).get_expanded());
    BOOST_CHECK(MainWindowTestAccess::workspaceScroll(window).get_visible());

    // Close and reopen the program: the workspace is still on the main screen.
    fixture.reopen();
    auto& reopened = fixture.window();
    drainPendingEvents();
    BOOST_REQUIRE_EQUAL(MainWindowTestAccess::workspaceRowCount(reopened), 1U);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceRowName(reopened, 0U), name);
    BOOST_CHECK(MainWindowTestAccess::workspaceRowMeta(reopened, 0U).find("Created:") !=
                std::string::npos);

    MainWindowTestAccess::clickContinue(reopened, 0U);
    drainPendingEvents();

    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(reopened).contains(alpha));
    BOOST_CHECK_EQUAL(MainWindowTestAccess::folderPicker(reopened).addFolders({}, "test").total(),
                      0U);
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Continued workspace") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(workspace_can_be_renamed_and_deleted_from_the_main_screen) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto alpha = fixture.temp / "alpha";
    std::filesystem::create_directories(alpha);
    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(MainWindowTestAccess::folderPicker(window).addFolders({alpha}, "test"));
    MainWindowTestAccess::backButton(window).clicked();
    drainPendingEvents();
    BOOST_REQUIRE_EQUAL(MainWindowTestAccess::workspaceRowCount(window), 1U);

    MainWindowTestAccess::clickRename(window, 0U);
    BOOST_CHECK(MainWindowTestAccess::hasRenameDialog(window));
    MainWindowTestAccess::setRenameText(window, "My renamed workspace");
    MainWindowTestAccess::acceptRename(window);
    drainPendingEvents();

    BOOST_REQUIRE_EQUAL(MainWindowTestAccess::workspaceRowCount(window), 1U);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceRowName(window, 0U),
                      "My renamed workspace");
    BOOST_CHECK_EQUAL(fixture.workspaces.list().front().name, "My renamed workspace");
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Renamed workspace") !=
                std::string::npos);

    MainWindowTestAccess::clickDelete(window, 0U);
    drainPendingEvents();

    BOOST_CHECK_EQUAL(MainWindowTestAccess::workspaceRowCount(window), 0U);
    BOOST_CHECK(fixture.workspaces.list().empty());
    BOOST_CHECK(MainWindowTestAccess::workspaceExpander(window).get_visible());
    BOOST_CHECK(!MainWindowTestAccess::workspaceScroll(window).get_visible());
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Deleted workspace") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(duplicate_scan_shows_progress_results_and_saves_hashes) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "scan-root";
    writeFile(root / "a.txt", "same content");
    writeFile(root / "b.txt", "same content");
    writeFile(root / "sub" / "c.txt", "different content");

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);
    static_cast<void>(picker.addFolders({root}, "test"));

    MainWindowTestAccess::startButton(window).clicked();
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateSearch);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicateSearchPage(window));
    BOOST_CHECK(MainWindowTestAccess::scanActive(window));
    driveScanToEnd(window);

    BOOST_CHECK(!MainWindowTestAccess::scanActive(window));
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateResults);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::resultsPage(window));
    BOOST_CHECK_EQUAL(MainWindowTestAccess::startButton(window).get_label().raw(),
                      "Start search");
    auto& panel = MainWindowTestAccess::scanPanel(window);
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::status(panel), "Search finished.");
    BOOST_CHECK(ScanPanelTestAccess::fraction(panel) > 0.99);
    BOOST_CHECK(ScanPanelTestAccess::folders(panel).find("3 files, 2 folders found") !=
                std::string::npos);
    BOOST_CHECK(ScanPanelTestAccess::estimate(panel).find("Items hashed: 5 / 5") !=
                std::string::npos);
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::duplicates(panel),
                      "Duplicate files found: 1  |  Duplicate folders found: 0");
    BOOST_CHECK(ScanPanelTestAccess::threads(panel).find("Worker threads:") !=
                std::string::npos);
    BOOST_CHECK(ScanPanelTestAccess::threads(panel).find("Thread 1: ") !=
                std::string::npos);
    BOOST_CHECK(!ScanPanelTestAccess::pauseButton(panel).get_sensitive());
    BOOST_CHECK(!ScanPanelTestAccess::stopButton(panel).get_sensitive());
    BOOST_CHECK(!ScanPanelTestAccess::pauseButton(panel).get_visible());
    BOOST_CHECK(!ScanPanelTestAccess::stopButton(panel).get_visible());

    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto saved = fixture.workspaces.load(workspace->id);
    BOOST_REQUIRE(saved);
    BOOST_CHECK(saved->status == WorkspaceStatus::Completed);
    BOOST_CHECK_EQUAL(saved->scannedFiles, 3U);
    BOOST_CHECK_EQUAL(saved->scannedFolders, 2U);
    BOOST_CHECK_EQUAL(saved->duplicateFiles, 1U);
    BOOST_CHECK_EQUAL(saved->duplicateFolders, 0U);

    const auto scanFile = fixture.workspaces.scanFile(workspace->id);
    BOOST_REQUIRE(std::filesystem::exists(scanFile));
    const std::vector<ScanRecord> records = loadScanRecords(scanFile);
    BOOST_CHECK_EQUAL(records.size(), 5U);
    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("Duplicate scan finished") != std::string::npos);
    BOOST_CHECK(log.find("Saved scan results to workspace") != std::string::npos);

    // The saved counts are shown again on the home page.
    MainWindowTestAccess::homeButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::workspaceRowMeta(window, 0U).find("Duplicate files: 1") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(duplicate_scan_requires_a_folder) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "pick-root";
    writeFile(root / "a.txt", "content");

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);

    // The button is inactive until a folder is added.
    BOOST_CHECK(!MainWindowTestAccess::startButton(window).get_sensitive());

    MainWindowTestAccess::startButton(window).clicked();
    BOOST_CHECK(!MainWindowTestAccess::scanActive(window));
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::status(MainWindowTestAccess::scanPanel(window)),
                      "Add at least one folder before you start.");

    static_cast<void>(picker.addFolders({root}, "test"));
    BOOST_CHECK(MainWindowTestAccess::startButton(window).get_sensitive());

    // Removing the last folder makes the button inactive again.
    FolderPickerTestAccess::clickRemove(picker, 0U);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).empty());
    BOOST_CHECK(!MainWindowTestAccess::startButton(window).get_sensitive());
}

BOOST_AUTO_TEST_CASE(duplicate_scan_can_be_paused_resumed_and_stopped) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "large-root";
    writeLargeFile(root / "big.bin", 16U * 1024U * 1024U);

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({root}, "test"));

    MainWindowTestAccess::startButton(window).clicked();
    auto& panel = MainWindowTestAccess::scanPanel(window);
    BOOST_CHECK(MainWindowTestAccess::scanActive(window));
    BOOST_CHECK_EQUAL(MainWindowTestAccess::startButton(window).get_label().raw(), "Next");
    BOOST_CHECK(MainWindowTestAccess::startButton(window).get_sensitive());
    BOOST_CHECK(ScanPanelTestAccess::pauseButton(panel).get_sensitive());
    BOOST_CHECK(ScanPanelTestAccess::stopButton(panel).get_sensitive());

    ScanPanelTestAccess::pauseButton(panel).clicked();
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::pauseButton(panel).get_label().raw(), "Resume");
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Duplicate scan paused") !=
                std::string::npos);

    ScanPanelTestAccess::pauseButton(panel).clicked();
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::pauseButton(panel).get_label().raw(), "Pause");
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Duplicate scan resumed") !=
                std::string::npos);

    ScanPanelTestAccess::pauseButton(panel).clicked();
    ScanPanelTestAccess::stopButton(panel).clicked();
    driveScanToEnd(window);

    BOOST_CHECK(!MainWindowTestAccess::scanActive(window));
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::status(panel), "Search stopped.");
    BOOST_CHECK(!ScanPanelTestAccess::pauseButton(panel).get_sensitive());
    BOOST_CHECK(MainWindowTestAccess::startButton(window).get_sensitive());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::startButton(window).get_label().raw(),
                      "Start search");

    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto saved = fixture.workspaces.load(workspace->id);
    BOOST_REQUIRE(saved);
    BOOST_CHECK(saved->status == WorkspaceStatus::Stopped);
    BOOST_CHECK(std::filesystem::exists(fixture.workspaces.scanFile(workspace->id)));
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Duplicate scan stop requested") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(duplicate_search_screen_and_live_folder_changes_after_pause) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto removedRoot = fixture.temp / "removed-root";
    const auto keptRoot = fixture.temp / "kept-root";
    const auto addedRoot = fixture.temp / "added-root";
    writeLargeFile(removedRoot / "big.bin", 32U * 1024U * 1024U);
    writeFile(keptRoot / "kept.txt", "kept content");
    writeFile(addedRoot / "a.txt", "same added");
    writeFile(addedRoot / "b.txt", "same added");

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);
    static_cast<void>(picker.addFolders({removedRoot, keptRoot}, "test"));
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicatePage(window));

    MainWindowTestAccess::startButton(window).clicked();
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateSearch);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicateSearchPage(window));
    BOOST_CHECK(MainWindowTestAccess::scanActive(window));

    auto& panel = MainWindowTestAccess::scanPanel(window);
    ScanPanelTestAccess::pauseButton(panel).clicked();
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::pauseButton(panel).get_label().raw(), "Resume");

    // Back returns to the folder screen while the search stays paused.
    MainWindowTestAccess::backButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicatePage(window));
    BOOST_CHECK(MainWindowTestAccess::scanActive(window));
    BOOST_CHECK_EQUAL(MainWindowTestAccess::startButton(window).get_label().raw(), "Next");

    // Remove one searched folder and add another folder.
    FolderPickerTestAccess::clickRemove(picker, 0U);
    drainPendingEvents();
    static_cast<void>(picker.addFolders({addedRoot}, "test"));
    BOOST_CHECK(!MainWindowTestAccess::duplicateFolders(window).contains(removedRoot));
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(keptRoot));
    BOOST_CHECK(MainWindowTestAccess::duplicateFolders(window).contains(addedRoot));
    BOOST_CHECK(MainWindowTestAccess::startButton(window).get_sensitive());

    // Next returns to the search screen without starting a second search.
    MainWindowTestAccess::startButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateSearch);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::duplicateSearchPage(window));
    BOOST_CHECK(MainWindowTestAccess::scanActive(window));

    // Resume and let the adjusted search finish.
    ScanPanelTestAccess::pauseButton(panel).clicked();
    driveScanToEnd(window);
    BOOST_CHECK(!MainWindowTestAccess::scanActive(window));
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateResults);
    BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                &MainWindowTestAccess::resultsPage(window));
    BOOST_CHECK_EQUAL(ScanPanelTestAccess::status(panel), "Search finished.");

    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    const auto records = loadScanRecords(fixture.workspaces.scanFile(workspace->id));
    bool foundKept = false;
    bool foundAdded = false;
    for (const ScanRecord& record : records) {
        BOOST_CHECK(record.path.string().find("removed-root") == std::string::npos);
        if (record.path == keptRoot / "kept.txt") {
            foundKept = true;
        }
        if (record.path == addedRoot / "a.txt" || record.path == addedRoot / "b.txt") {
            foundAdded = true;
        }
    }
    BOOST_CHECK(foundKept);
    BOOST_CHECK(foundAdded);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto saved = fixture.workspaces.load(workspace->id);
    BOOST_REQUIRE(saved);
    BOOST_CHECK_EQUAL(saved->duplicateFiles, 1U);
    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("Updated search folders: 2 folder(s)") != std::string::npos);
}

BOOST_AUTO_TEST_CASE(window_has_resize_grip_screen_limits_and_scrollbars) {
    WindowFixture fixture;
    auto& window = fixture.window();

    auto& grip = MainWindowTestAccess::resizeGrip(window);
    BOOST_CHECK(grip.get_visible());
    BOOST_CHECK(widgetHasClass(grip, "resize-grip"));
    BOOST_CHECK_EQUAL(grip.get_tooltip_text().raw(), "Drag to resize the window");

    auto& scroll = MainWindowTestAccess::pageScroll(window);
    Gtk::PolicyType horizontal = Gtk::POLICY_NEVER;
    Gtk::PolicyType vertical = Gtk::POLICY_NEVER;
    scroll.get_policy(horizontal, vertical);
    BOOST_CHECK(horizontal == Gtk::POLICY_AUTOMATIC);
    BOOST_CHECK(vertical == Gtk::POLICY_AUTOMATIC);

    int defaultWidth = 0;
    int defaultHeight = 0;
    window.get_default_size(defaultWidth, defaultHeight);
    const auto screen = Gdk::Screen::get_default();
    BOOST_REQUIRE(screen);
    BOOST_CHECK_LE(defaultWidth, screen->get_width());
    BOOST_CHECK_LE(defaultHeight, screen->get_height());
}

BOOST_AUTO_TEST_CASE(results_screen_shows_tabs_hierarchy_and_folder_checkboxes) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "rootA";
    const auto rootB = fixture.temp / "rootB";
    writeFile(rootA / "dup.txt", "same content");
    writeFile(rootA / "unique.txt", "only in A");
    writeFile(rootA / "sub" / "inner.txt", "nested same");
    writeFile(rootB / "copy.txt", "same content");
    writeFile(rootB / "uniqueB.txt", "only in B");
    writeFile(rootB / "sub" / "inner.txt", "nested same");

    MainWindowTestAccess::duplicateButton(window).clicked();
    auto& picker = MainWindowTestAccess::folderPicker(window);
    static_cast<void>(picker.addFolders({rootA, rootB}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);
    BOOST_REQUIRE(fixture.controller.currentPage() == Page::DuplicateResults);
    auto& results = MainWindowTestAccess::resultsView(window);
    drainPendingEvents();

    // One tab for each searched folder, with the old column view removed.
    BOOST_CHECK_EQUAL(results.tabCount(), 2U);
    BOOST_CHECK(widgetsWithClass(results, "result-column").empty());
    BOOST_CHECK(widgetsWithClass(results, "result-separator").empty());
    BOOST_CHECK_GE(results.folderRowCount(), 4U);
    BOOST_CHECK_EQUAL(widgetsWithClass(results, "folder-view-button").size(), 4U);

    // Each folder row shows duplicate and unique counts.
    bool foundCounts = false;
    for (Gtk::Widget* widget : widgetsWithClass(results, "result-folder-name")) {
        auto* label = dynamic_cast<Gtk::Label*>(widget);
        if (label != nullptr && label->get_text().raw().find("duplicate,") != std::string::npos &&
            label->get_text().raw().find("unique)") != std::string::npos) {
            foundCounts = true;
        }
    }
    BOOST_CHECK(foundCounts);

    // The title has the small hint text and De-duplicate now is green.
    bool foundHint = false;
    for (Gtk::Widget* widget :
         widgetsWithClass(MainWindowTestAccess::resultsPage(window), "page-hint")) {
        auto* hintLabel = dynamic_cast<Gtk::Label*>(widget);
        if (hintLabel != nullptr &&
            hintLabel->get_text().raw() == "Double click the folder icons to view duplicates") {
            foundHint = true;
        }
    }
    BOOST_CHECK(foundHint);
    BOOST_CHECK(widgetHasClass(MainWindowTestAccess::dedupNowButton(window), "green-button"));
    BOOST_CHECK(!widgetHasClass(MainWindowTestAccess::dedupNowButton(window), "grey-button"));

    // Clicking a row gives it a subtle highlight and clears the old highlight.
    auto clickableRows = widgetsWithClass(results, "result-row-click");
    BOOST_REQUIRE_GE(clickableRows.size(), 2U);
#if DUPLI_GTKMM_MAJOR < 4
    auto* firstRowBox = dynamic_cast<Gtk::EventBox*>(clickableRows.front());
    auto* secondRowBox = dynamic_cast<Gtk::EventBox*>(clickableRows[1]);
    BOOST_REQUIRE(firstRowBox != nullptr);
    BOOST_REQUIRE(secondRowBox != nullptr);
    GdkEventButton press{};
    press.type = GDK_BUTTON_PRESS;
    press.button = 1;
    gboolean handled = FALSE;
    g_signal_emit_by_name(firstRowBox->gobj(), "button-press-event",
                          reinterpret_cast<GdkEvent*>(&press), &handled);
    drainPendingEvents();
    BOOST_CHECK(widgetHasClass(*firstRowBox, "result-row-selected"));
    g_signal_emit_by_name(secondRowBox->gobj(), "button-press-event",
                          reinterpret_cast<GdkEvent*>(&press), &handled);
    drainPendingEvents();
    BOOST_CHECK(widgetHasClass(*secondRowBox, "result-row-selected"));
    BOOST_CHECK(!widgetHasClass(*firstRowBox, "result-row-selected"));
#endif

    // The View button at the end of each row opens the folder in the file
    // manager. A double click on a folder icon opens the folder preview.
    Gtk::Button* viewA = nullptr;
    for (Gtk::Widget* widget : widgetsWithClass(results, "folder-view-button")) {
        auto* button = dynamic_cast<Gtk::Button*>(widget);
        if (button != nullptr &&
            button->get_tooltip_text().raw() == "Open this folder in the file manager") {
            viewA = button;
        }
    }
    BOOST_REQUIRE(viewA != nullptr);
    results.openPreviewFor(rootA / "dup.txt");
    drainPendingEvents();
    Gtk::Dialog* folderPreview = results.previewDialog();
    BOOST_REQUIRE(folderPreview != nullptr);
    BOOST_CHECK(folderPreview->get_visible());
    BOOST_CHECK_EQUAL(folderPreview->get_title().raw(), "Folder preview: rootA");
    // Duplicate previews are split into one section per duplicate set and
    // unique files are not shown.
    BOOST_CHECK_EQUAL(results.fileItemCount(), 4U);
    BOOST_CHECK_EQUAL(widgetsWithClass(*folderPreview, "result-file-check").size(), 4U);
    BOOST_CHECK_EQUAL(widgetsWithClass(*folderPreview, "duplicate-set-section").size(), 2U);
    for (const std::filesystem::path& path : results.visibleFilePaths()) {
        BOOST_CHECK(path.filename() != "unique.txt");
    }
    folderPreview->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();

    // Folder checkboxes are preselected. Unchecking one excludes its duplicate
    // group from de-duplication.
    auto checks = widgetsWithClass(results, "result-folder-check");
    BOOST_REQUIRE(!checks.empty());
    auto* firstCheck = dynamic_cast<Gtk::CheckButton*>(checks.front());
    BOOST_REQUIRE(firstCheck != nullptr);
    BOOST_CHECK(firstCheck->get_active());
    firstCheck->set_active(false);
    drainPendingEvents();
    // Unchecking the folder also unchecks all subfolder checkboxes below it.
    BOOST_CHECK_EQUAL(results.uncheckedFolderCount(), 2U);
    BOOST_CHECK_EQUAL(results.excludedHashHex().size(), 2U);
    auto updatedChecks = widgetsWithClass(results, "result-folder-check");
    BOOST_REQUIRE_GE(updatedChecks.size(), 2U);
    auto* subCheck = dynamic_cast<Gtk::CheckButton*>(updatedChecks[1]);
    BOOST_REQUIRE(subCheck != nullptr);
    BOOST_CHECK(!subCheck->get_active());
    firstCheck->set_active(true);
    drainPendingEvents();
    BOOST_CHECK(results.excludedHashHex().empty());
    BOOST_CHECK_EQUAL(results.uncheckedFolderCount(), 0U);

    // The Report button opens a modal with the report.
    BOOST_CHECK_EQUAL(MainWindowTestAccess::searchReportButton(window).get_label().raw(),
                      "Report");
    MainWindowTestAccess::searchReportButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* report = MainWindowTestAccess::reportDialog(window);
    BOOST_REQUIRE(report != nullptr);
    BOOST_CHECK(report->get_visible());
    BOOST_CHECK(report->get_modal());
    BOOST_CHECK_EQUAL(report->get_title().raw(), "Report");
    report->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
}

BOOST_AUTO_TEST_CASE(dedup_now_uses_auto_segregation_and_skips_excluded_files) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "rootA";
    const auto rootB = fixture.temp / "rootB";
    writeFile(rootA / "dup.txt", "same content");
    writeFile(rootA / "unique.txt", "only in A");
    writeFile(rootB / "copy.txt", "same content");

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({rootA, rootB}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);
    BOOST_REQUIRE(fixture.controller.currentPage() == Page::DuplicateResults);
    auto& results = MainWindowTestAccess::resultsView(window);
    drainPendingEvents();

    // Exclude the rootA folder. De-duplicate now must not move the copy.
    auto checks = widgetsWithClass(results, "result-folder-check");
    BOOST_REQUIRE(!checks.empty());
    auto* rootCheck = dynamic_cast<Gtk::CheckButton*>(checks.front());
    BOOST_REQUIRE(rootCheck != nullptr);
    rootCheck->set_active(false);
    drainPendingEvents();
    BOOST_CHECK_EQUAL(results.excludedHashHex().size(), 1U);
    MainWindowTestAccess::dedupNowButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));

    // Include the folder again. De-duplicate now creates the segregation
    // folder automatically in the primary folder and moves the copy there.
    checks = widgetsWithClass(results, "result-folder-check");
    BOOST_REQUIRE(!checks.empty());
    rootCheck = dynamic_cast<Gtk::CheckButton*>(checks.front());
    BOOST_REQUIRE(rootCheck != nullptr);
    rootCheck->set_active(true);
    drainPendingEvents();
    MainWindowTestAccess::dedupNowButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(!std::filesystem::exists(rootB / "copy.txt"));
    std::filesystem::path segregationDir;
    for (const auto& entry : std::filesystem::directory_iterator(rootA)) {
        if (entry.is_directory() &&
            entry.path().filename().string().find("segregated_") == 0U) {
            segregationDir = entry.path();
        }
    }
    BOOST_REQUIRE(!segregationDir.empty());
    BOOST_CHECK(std::filesystem::exists(segregationDir / "rootB" / "copy.txt"));

    // Undo puts the copy back.
    MainWindowTestAccess::undoDedupButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
}

BOOST_AUTO_TEST_CASE(header_home_button_returns_to_the_main_screen_from_every_page) {
    WindowFixture fixture;
    auto& window = fixture.window();

    const std::vector<std::function<void()>> openers{
        [&] { MainWindowTestAccess::duplicateButton(window).clicked(); },
        [&] { MainWindowTestAccess::uniqueButton(window).clicked(); },
        [&] { MainWindowTestAccess::imageButton(window).clicked(); },
        [&] {
            MainWindowTestAccess::backButton(window).clicked();
            MainWindowTestAccess::settingsButton(window).clicked();
        },
    };

    for (const auto& opener : openers) {
        opener();
        BOOST_CHECK(fixture.controller.currentPage() != Page::Home);
        BOOST_CHECK(MainWindowTestAccess::homeButton(window).get_visible());
        MainWindowTestAccess::homeButton(window).clicked();
        BOOST_CHECK(fixture.controller.currentPage() == Page::Home);
        BOOST_CHECK(MainWindowTestAccess::visiblePage(window) ==
                    &MainWindowTestAccess::homePage(window));
        BOOST_CHECK(!MainWindowTestAccess::homeButton(window).get_visible());
        BOOST_CHECK(!MainWindowTestAccess::backButton(window).get_visible());
    }
}

BOOST_AUTO_TEST_CASE(close_button_exits_the_program) {
    WindowFixture fixture;
    auto& window = fixture.window();
    BOOST_CHECK(window.get_visible());

    MainWindowTestAccess::headerCloseButton(window).clicked();
    drainPendingEvents();

    BOOST_CHECK(!window.get_visible());
    BOOST_CHECK(readFile(fixture.logger.activeFile()).find("Close requested by the user") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(logger_receives_navigation_events) {
    WindowFixture fixture;
    auto& window = fixture.window();

    // Page switches use retained widgets with no crossfade animation.
    BOOST_CHECK(MainWindowTestAccess::stack(window).get_transition_type() ==
                gui::kStackTransitionNone);
    MainWindowTestAccess::duplicateButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::uniqueButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::imageButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();
    MainWindowTestAccess::settingsButton(window).clicked();
    MainWindowTestAccess::backButton(window).clicked();

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[INFO] Opened page: duplicate-files\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: unique-sentences\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: image-duplicates\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: settings\n") != std::string::npos);
    BOOST_CHECK(log.find("[INFO] Opened page: home\n") != std::string::npos);
    BOOST_CHECK(log.find("OpenCV ") != std::string::npos);
    BOOST_CHECK(fixture.logger.lastError().empty());
}

BOOST_AUTO_TEST_CASE(application_icon_is_loaded_from_the_svg_asset) {
    BOOST_CHECK(std::string(gui::appIconSvg()).find("<svg") != std::string::npos);

    const auto icon = gui::loadAppIcon(64);
    BOOST_REQUIRE(icon);
    BOOST_CHECK_EQUAL(icon->get_width(), 64);
    BOOST_CHECK_EQUAL(icon->get_height(), 64);

    const auto icons = gui::loadAppIconSet();
    BOOST_CHECK(!icons.empty());
    for (const auto& pixbuf : icons) {
        BOOST_CHECK(pixbuf);
        BOOST_CHECK_EQUAL(pixbuf->get_width(), pixbuf->get_height());
    }

    WindowFixture fixture;
#if DUPLI_GTKMM_MAJOR < 4
    const auto windowIcons = fixture.window().get_icon_list();
    BOOST_CHECK(!windowIcons.empty());
    BOOST_CHECK_EQUAL(windowIcons.front()->get_width(), 16);
#endif
}

BOOST_AUTO_TEST_CASE(window_can_be_shown_with_both_themes_applied) {
    WindowFixture fixture;
    BOOST_CHECK(fixture.window().get_visible());
    BOOST_CHECK_NO_THROW(gui::applyTheme(ThemeMode::Light));
    BOOST_CHECK_NO_THROW(gui::applyTheme(ThemeMode::Dark));
}

BOOST_AUTO_TEST_CASE(duplicate_scan_uses_duplicate_settings_and_reports_issues) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto root = fixture.temp / "scan-settings-root";
    writeFile(root / "visible.txt", "visible content");
    writeFile(root / ".hidden.txt", "hidden content");
    const auto readOnly = root / "locked.txt";
    writeFile(readOnly, "locked content");
    std::error_code permissionError;
    std::filesystem::permissions(readOnly,
                                 std::filesystem::perms::owner_read |
                                     std::filesystem::perms::group_read |
                                     std::filesystem::perms::others_read,
                                 std::filesystem::perm_options::replace, permissionError);
    BOOST_REQUIRE(!permissionError);

    // Turn off hidden files in the Settings page.
    MainWindowTestAccess::settingsButton(window).clicked();
    MainWindowTestAccess::includeHiddenCheck(window).set_active(false);
    drainPendingEvents();
    BOOST_CHECK(!fixture.settings.includeHiddenFiles());

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({root}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);

    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateResults);
    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto saved = fixture.workspaces.load(workspace->id);
    BOOST_REQUIRE(saved);
    BOOST_CHECK_EQUAL(saved->scannedFiles, 2U);

    // The old inline report text stays hidden. The narrow Search report
    // button opens a modal with the issues, coloured by severity.
    auto& inlineReport = MainWindowTestAccess::resultsIssues(window);
    BOOST_CHECK(!inlineReport.get_visible());
    MainWindowTestAccess::searchReportButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* report = MainWindowTestAccess::reportDialog(window);
    BOOST_REQUIRE(report != nullptr);
    BOOST_CHECK(report->get_visible());
    BOOST_CHECK(report->get_modal());
    BOOST_CHECK_EQUAL(report->get_title().raw(), "Report");

    auto summaryWidgets = widgetsWithClass(*report, "settings-section-title");
    BOOST_REQUIRE(!summaryWidgets.empty());
    auto* summaryLabel = dynamic_cast<Gtk::Label*>(summaryWidgets.front());
    BOOST_REQUIRE(summaryLabel != nullptr);
    BOOST_CHECK(summaryLabel->get_text().raw().find("1 read-only") != std::string::npos);

    auto warningWidgets = widgetsWithClass(*report, "issue-warning");
    BOOST_REQUIRE_EQUAL(warningWidgets.size(), 1U);
    auto* warningLabel = dynamic_cast<Gtk::Label*>(warningWidgets.front());
    BOOST_REQUIRE(warningLabel != nullptr);
    const std::string warningText = warningLabel->get_text().raw();
    BOOST_CHECK(warningText.find("read-only") != std::string::npos);
    BOOST_CHECK(warningText.find(readOnly.string()) != std::string::npos);
    BOOST_CHECK(warningText.find(".hidden.txt") == std::string::npos);
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find(".issue-warning") != std::string::npos);
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find(".issue-severe") != std::string::npos);
    if (Gtk::Widget* closeButton = findButtonWithText(*report, "modal-close-button", "Close")) {
        BOOST_CHECK(widgetHasClass(*closeButton, "modal-close-button"));
    } else {
        BOOST_ERROR("Report modal has no red Close button");
    }
    report->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
    BOOST_CHECK(!report->get_visible());

    std::filesystem::permissions(readOnly,
                                 std::filesystem::perms::owner_read |
                                     std::filesystem::perms::owner_write |
                                     std::filesystem::perms::group_read |
                                     std::filesystem::perms::others_read,
                                 std::filesystem::perm_options::replace, permissionError);
}

BOOST_AUTO_TEST_CASE(dedup_dialog_moves_duplicates_updates_counts_undoes_and_restores) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "rootA";
    const auto rootB = fixture.temp / "rootB";
    const auto segregation = fixture.temp / "segregation";
    writeFile(rootA / "dup.txt", "same content");
    writeFile(rootA / "unique.txt", "only in A");
    writeFile(rootA / "sub" / "inner.txt", "nested same");
    writeFile(rootB / "copy.txt", "same content");
    writeFile(rootB / "uniqueB.txt", "only in B");
    writeFile(rootB / "sub" / "inner.txt", "nested same");

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({rootA, rootB}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);
    BOOST_REQUIRE(fixture.controller.currentPage() == Page::DuplicateResults);

    BOOST_CHECK(MainWindowTestAccess::dedupButton(window).get_visible());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::dedupButton(window).get_label().raw(),
                      "De-duplication settings");
    BOOST_CHECK(gui::themeStylesheet(ThemeMode::Dark).find("button.dedup-button") !=
                std::string::npos);
    BOOST_CHECK(!MainWindowTestAccess::undoDedupButton(window).get_visible());

    auto& results = MainWindowTestAccess::resultsView(window);
    auto counts = results.columnCounts();
    BOOST_REQUIRE_EQUAL(counts.size(), 2U);
    BOOST_CHECK_EQUAL(counts[0].duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(counts[0].uniqueFiles, 1U);
    BOOST_CHECK_EQUAL(counts[1].duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(counts[1].uniqueFiles, 1U);

    // Open the settings modal: radio buttons first, default duplicates mode,
    // help button, within-folder checkbox selected, no Apply or Cancel button.
    MainWindowTestAccess::dedupButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* dialog = MainWindowTestAccess::dedupDialog(window);
    BOOST_REQUIRE(dialog != nullptr);
    BOOST_CHECK(dialog->get_visible());
    BOOST_CHECK(dialog->get_modal());
    BOOST_CHECK_EQUAL(dialog->get_title().raw(), "De-duplication settings");
    BOOST_REQUIRE(MainWindowTestAccess::dedupDuplicatesRadio(window) != nullptr);
    BOOST_CHECK(MainWindowTestAccess::dedupDuplicatesRadio(window)->get_active());
    BOOST_REQUIRE(MainWindowTestAccess::dedupWithinCheck(window) != nullptr);
    BOOST_CHECK(MainWindowTestAccess::dedupWithinCheck(window)->get_active());
    BOOST_REQUIRE(MainWindowTestAccess::dedupPrimaryCombo(window) != nullptr);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::dedupPrimaryCombo(window)->get_active_text().raw(),
                      rootA.string());
    BOOST_REQUIRE(MainWindowTestAccess::dedupSegregationEntry(window) != nullptr);
    BOOST_CHECK(MainWindowTestAccess::dedupSegregationEntry(window)
                    ->get_text()
                    .raw()
                    .find("segregated_") != std::string::npos);
    BOOST_CHECK(findButtonWithText(*dialog, "small-button", "Apply de-duplication") == nullptr);
    BOOST_CHECK(findButtonWithText(*dialog, "small-button", "Cancel") == nullptr);
    BOOST_CHECK(findButtonWithText(*dialog, "small-button", "Undo last de-duplication") == nullptr);

    // The help button opens the explanation modal.
    Gtk::Button* helpButton = findButtonWithText(*dialog, "small-button", "?");
    BOOST_REQUIRE(helpButton != nullptr);
    helpButton->clicked();
    drainPendingEvents();
    Gtk::Dialog* helpDialog = MainWindowTestAccess::dedupHelpDialog(window);
    BOOST_REQUIRE(helpDialog != nullptr);
    BOOST_CHECK_EQUAL(helpDialog->get_title().raw(), "De-duplication help");
    helpDialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();

    // Setting the segregation folder and applying moves the duplicates of the
    // other selected folder into it. The action is saved in the workspace.
    MainWindowTestAccess::dedupSegregationEntry(window)->set_text(segregation.string());
    MainWindowTestAccess::applyDedupImmediate(window);
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "sub" / "inner.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "uniqueB.txt"));
    BOOST_CHECK(std::filesystem::exists(rootA / "dup.txt"));

    counts = results.columnCounts();
    BOOST_REQUIRE_EQUAL(counts.size(), 2U);
    BOOST_CHECK_EQUAL(counts[0].duplicateFiles, 0U);
    BOOST_CHECK_EQUAL(counts[0].uniqueFiles, 3U);
    BOOST_CHECK_EQUAL(counts[1].duplicateFiles, 0U);
    BOOST_CHECK_EQUAL(counts[1].uniqueFiles, 1U);
    BOOST_CHECK(MainWindowTestAccess::undoDedupButton(window).get_visible());
    BOOST_CHECK(!MainWindowTestAccess::dedupStatus(window).get_visible());
    MainWindowTestAccess::searchReportButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* reportDialog = MainWindowTestAccess::reportDialog(window);
    BOOST_REQUIRE(reportDialog != nullptr);
    auto reportEntries = widgetsWithClass(*reportDialog, "report-entry");
    BOOST_REQUIRE(!reportEntries.empty());
    auto* entryLabel = dynamic_cast<Gtk::Label*>(reportEntries.back());
    BOOST_REQUIRE(entryLabel != nullptr);
    BOOST_CHECK(entryLabel->get_text().raw().find("De-duplication now") != std::string::npos);
    reportDialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();

    const auto workspace = MainWindowTestAccess::activeWorkspace(window);
    BOOST_REQUIRE(workspace);
    const auto dedupFile = fixture.workspaces.dedupFile(workspace->id);
    BOOST_REQUIRE(std::filesystem::exists(dedupFile));
    BOOST_CHECK_EQUAL(loadDedupState(dedupFile).history.size(), 1U);

    // Undo moves the files back and restores the counts.
    MainWindowTestAccess::undoDedupButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "sub" / "inner.txt"));
    counts = results.columnCounts();
    BOOST_CHECK_EQUAL(counts[0].duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(counts[1].duplicateFiles, 2U);
    BOOST_CHECK_EQUAL(loadDedupState(dedupFile).history.size(), 0U);

    // Mode: move unique files from the other folders into the primary folder.
    MainWindowTestAccess::dedupUniquePrimaryRadio(window)->set_active(true);
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootA / "uniqueB.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "uniqueB.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
    MainWindowTestAccess::undoDedupButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootB / "uniqueB.txt"));

    // Mode: move all unique files to the segregation folder and keep structure.
    MainWindowTestAccess::dedupUniqueSegregationRadio(window)->set_active(true);
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(segregation / "rootA" / "unique.txt"));
    BOOST_CHECK(std::filesystem::exists(segregation / "rootB" / "uniqueB.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootA / "unique.txt"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "uniqueB.txt"));
    MainWindowTestAccess::undoDedupButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootA / "unique.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "uniqueB.txt"));

    // Back to duplicates mode; apply, then restore the workspace after a restart.
    MainWindowTestAccess::dedupDuplicatesRadio(window)->set_active(true);
    drainPendingEvents();
    MainWindowTestAccess::dedupSegregationEntry(window)->set_text(segregation.string());
    MainWindowTestAccess::applyDedupImmediate(window);
    drainPendingEvents();
    BOOST_CHECK(!std::filesystem::exists(rootB / "copy.txt"));

    dialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::dedupDialog(window) == nullptr);

    MainWindowTestAccess::homeButton(window).clicked();
    drainPendingEvents();
    fixture.reopen();
    auto& reopened = fixture.window();
    drainPendingEvents();
    BOOST_REQUIRE(MainWindowTestAccess::workspaceRowCount(reopened) >= 1U);
    std::size_t rowIndex = 0U;
    const std::string workspaceId = workspace->id;
    for (std::size_t index = 0U; index < MainWindowTestAccess::workspaceRowCount(reopened);
         ++index) {
        if (MainWindowTestAccess::workspaceRowId(reopened, index) == workspaceId) {
            rowIndex = index;
            break;
        }
    }
    MainWindowTestAccess::clickContinue(reopened, rowIndex);
    drainPendingEvents();
    BOOST_CHECK(fixture.controller.currentPage() == Page::DuplicateResults);
    BOOST_CHECK(MainWindowTestAccess::dedupButton(reopened).get_visible());
    BOOST_CHECK(MainWindowTestAccess::undoDedupButton(reopened).get_visible());
    auto restoredCounts = MainWindowTestAccess::resultsView(reopened).columnCounts();
    BOOST_REQUIRE_EQUAL(restoredCounts.size(), 2U);
    BOOST_CHECK_EQUAL(restoredCounts[0].duplicateFiles, 0U);
    BOOST_CHECK_EQUAL(restoredCounts[1].duplicateFiles, 0U);

    // The reopened modal shows the saved choices and can undo the action.
    MainWindowTestAccess::dedupButton(reopened).clicked();
    drainPendingEvents();
    Gtk::Dialog* restoredDialog = MainWindowTestAccess::dedupDialog(reopened);
    BOOST_REQUIRE(restoredDialog != nullptr);
    BOOST_CHECK_EQUAL(MainWindowTestAccess::dedupPrimaryCombo(reopened)->get_active_text().raw(),
                      rootA.string());
    BOOST_CHECK_EQUAL(MainWindowTestAccess::dedupSegregationEntry(reopened)->get_text().raw(),
                      segregation.string());
    restoredDialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
    MainWindowTestAccess::undoDedupButton(reopened).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootB / "copy.txt"));
    BOOST_CHECK(std::filesystem::exists(rootB / "sub" / "inner.txt"));

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("De-duplication settings dialog opened") != std::string::npos);
    BOOST_CHECK(log.find("De-duplication applied: mode move-duplicates") != std::string::npos);
    BOOST_CHECK(log.find("De-duplication undo: moved back") != std::string::npos);
    BOOST_CHECK(log.find("Restored duplicate results for workspace") != std::string::npos);
}


BOOST_AUTO_TEST_CASE(file_preview_modal_shows_copies_details_and_unique_files) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "rootA";
    const auto rootB = fixture.temp / "rootB";
    writeFile(rootA / "dup.txt", "same content");
    writeFile(rootA / "unique.txt", "unique only");
    writeFile(rootB / "copy.txt", "same content");

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({rootA, rootB}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);
    BOOST_REQUIRE(fixture.controller.currentPage() == Page::DuplicateResults);

    auto& results = MainWindowTestAccess::resultsView(window);
    BOOST_CHECK(results.previewDialog() == nullptr);

    results.openPreviewFor(rootA / "dup.txt");
    drainPendingEvents();
    Gtk::Dialog* dialog = results.previewDialog();
    BOOST_REQUIRE(dialog != nullptr);
    BOOST_CHECK(dialog->get_visible());
    BOOST_CHECK(dialog->get_modal());
    BOOST_CHECK_EQUAL(dialog->get_title().raw(), "Folder preview: rootA");

    // Only the duplicate set is shown: dup.txt and its copy copy.txt in rootB.
    // unique.txt is not shown in the preview.
    auto panels = widgetsWithClass(*dialog, "file-preview-panel");
    BOOST_CHECK_EQUAL(panels.size(), 2U);
    BOOST_CHECK_EQUAL(widgetsWithClass(*dialog, "duplicate-set-section").size(), 1U);
    auto checks = widgetsWithClass(*dialog, "result-file-check");
    BOOST_REQUIRE_EQUAL(checks.size(), 2U);
    for (Gtk::Widget* widget : checks) {
        auto* check = dynamic_cast<Gtk::CheckButton*>(widget);
        BOOST_REQUIRE(check != nullptr);
        BOOST_CHECK(check->get_active());
    }
    auto nameWidgets = widgetsWithClass(*dialog, "file-preview-name");
    BOOST_REQUIRE_EQUAL(nameWidgets.size(), 2U);
    std::string names;
    for (Gtk::Widget* widget : nameWidgets) {
        auto* label = dynamic_cast<Gtk::Label*>(widget);
        BOOST_REQUIRE(label != nullptr);
        names += label->get_text().raw() + "\n";
    }
    BOOST_CHECK(names.find("dup.txt") != std::string::npos);
    BOOST_CHECK(names.find("copy.txt") != std::string::npos);
    BOOST_CHECK(names.find("unique.txt") == std::string::npos);

    auto detailWidgets = widgetsWithClass(*dialog, "file-detail-label");
    BOOST_REQUIRE_GE(detailWidgets.size(), 2U);
    std::string allDetails;
    for (Gtk::Widget* widget : detailWidgets) {
        auto* label = dynamic_cast<Gtk::Label*>(widget);
        BOOST_REQUIRE(label != nullptr);
        allDetails += label->get_text().raw() + "\n";
    }
    BOOST_CHECK(allDetails.find("Path: " + (rootA / "dup.txt").string()) !=
                std::string::npos);
    BOOST_CHECK(allDetails.find("Path: " + (rootB / "copy.txt").string()) !=
                std::string::npos);
    BOOST_CHECK(allDetails.find("Size: 12 B") != std::string::npos);

    // Unchecking a card excludes that file from de-duplication.
    auto* firstCheck = dynamic_cast<Gtk::CheckButton*>(checks.front());
    BOOST_REQUIRE(firstCheck != nullptr);
    firstCheck->set_active(false);
    drainPendingEvents();
    BOOST_CHECK_EQUAL(results.uncheckedFileCount(), 1U);
    BOOST_CHECK_EQUAL(results.excludedHashHex().size(), 1U);
    firstCheck->set_active(true);
    drainPendingEvents();
    BOOST_CHECK(results.excludedHashHex().empty());

    dialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();
    BOOST_CHECK(!dialog->get_visible());
}

BOOST_AUTO_TEST_CASE(startup_asks_to_continue_last_workspace_and_help_opens) {
    WindowFixture fixture;
    auto& window = fixture.window();

    // Help icon opens a scrollable help modal.
    MainWindowTestAccess::helpButton(window).clicked();
    drainPendingEvents();
    Gtk::Dialog* helpDialog = MainWindowTestAccess::helpDialog(window);
    BOOST_REQUIRE(helpDialog != nullptr);
    BOOST_CHECK(helpDialog->get_visible());
    BOOST_CHECK(helpDialog->get_modal());
    BOOST_CHECK_EQUAL(helpDialog->get_title().raw(), "Help");
    helpDialog->response(Gtk::RESPONSE_CLOSE);
    drainPendingEvents();

    // Adding text creates a saved unique sentences workspace.
    MainWindowTestAccess::uniqueButton(window).clicked();
    auto& panel = MainWindowTestAccess::sentenceInput(window);
    panel.pasteTextView(0).get_buffer()->set_text("A saved sentence.");
    drainPendingEvents();
    MainWindowTestAccess::flushWorkspaceSaves(window);
    const auto workspaces = fixture.workspaces.list();
    BOOST_REQUIRE_EQUAL(workspaces.size(), 1U);
    const std::string id = workspaces.front().id;
    BOOST_CHECK(!id.empty());

    // On the next start the last workspace is shown and the user is asked.
    fixture.autoDeclineContinue = false;
    fixture.reopen();
    auto& reopened = fixture.window();
    Gtk::Dialog* prompt = MainWindowTestAccess::continueDialog(reopened);
    BOOST_REQUIRE(prompt != nullptr);
    BOOST_CHECK(prompt->get_visible());
    BOOST_CHECK(prompt->get_modal());
    MainWindowTestAccess::answerContinue(reopened, Gtk::RESPONSE_YES);
    drainPendingEvents();
    BOOST_CHECK(MainWindowTestAccess::continueDialog(reopened) == nullptr);
    BOOST_CHECK(fixture.controller.currentPage() == Page::UniqueSentences);
}

BOOST_AUTO_TEST_CASE(protected_folders_have_their_own_section_and_default_to_no_change) {
    WindowFixture fixture;
    auto& window = fixture.window();
    const auto rootA = fixture.temp / "rootA";
    const auto rootB = fixture.temp / "rootB";
    writeFile(rootA / "pkg" / "CMakeLists.txt", "project(pkg)");
    writeFile(rootA / "pkg" / "sub" / "code.cpp", "int main() { return 0; }");
    writeFile(rootB / "pkg" / "CMakeLists.txt", "project(pkg)");
    writeFile(rootB / "pkg" / "sub" / "code.cpp", "int main() { return 0; }");

    MainWindowTestAccess::duplicateButton(window).clicked();
    static_cast<void>(
        MainWindowTestAccess::folderPicker(window).addFolders({rootA, rootB}, "test"));
    MainWindowTestAccess::startButton(window).clicked();
    driveScanToEnd(window);
    BOOST_REQUIRE(fixture.controller.currentPage() == Page::DuplicateResults);
    auto& results = MainWindowTestAccess::resultsView(window);
    drainPendingEvents();

    // The protected folder section is visible below the duplicate results.
    BOOST_CHECK(results.isAtomicSectionVisible());
    BOOST_CHECK_EQUAL(results.atomicUnitCount(), 2U);
    BOOST_CHECK(results.selectedAtomicFolderMoves().empty());

    // No selection: De-duplicate now keeps both protected folders in place.
    MainWindowTestAccess::dedupNowButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootA / "pkg" / "sub" / "code.cpp"));
    BOOST_CHECK(std::filesystem::exists(rootB / "pkg" / "sub" / "code.cpp"));

    // Tick the whole-folder move for the duplicate copy and run again.
    auto moveChecks = widgetsWithClass(results, "atomic-move-check");
    BOOST_REQUIRE_EQUAL(moveChecks.size(), 1U);
    auto* moveCheck = dynamic_cast<Gtk::CheckButton*>(moveChecks.front());
    BOOST_REQUIRE(moveCheck != nullptr);
    BOOST_CHECK(!moveCheck->get_active());
    moveCheck->set_active(true);
    drainPendingEvents();
    BOOST_REQUIRE_EQUAL(results.selectedAtomicFolderMoves().size(), 1U);
    BOOST_CHECK_EQUAL(results.selectedAtomicFolderMoves().front(), rootB / "pkg");

    MainWindowTestAccess::dedupNowButton(window).clicked();
    drainPendingEvents();
    BOOST_CHECK(std::filesystem::exists(rootA / "pkg" / "sub" / "code.cpp"));
    BOOST_CHECK(!std::filesystem::exists(rootB / "pkg"));
    bool foundMovedFolder = false;
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(rootA)) {
        if (entry.is_regular_file() &&
            entry.path().filename() == "code.cpp" &&
            entry.path().string().find("segregated_") != std::string::npos) {
            foundMovedFolder = true;
        }
    }
    BOOST_CHECK(foundMovedFolder);
}

BOOST_AUTO_TEST_CASE(image_results_show_protected_folders_in_a_separate_section) {
    WindowFixture fixture;
    ImageScanResult result;
    AtomicFolderUnit unit;
    unit.path = fixture.temp / "repo";
    unit.properties.atomic = true;
    unit.properties.tags = {"git"};
    result.atomicFolders.push_back(unit);

    gui::ImageResultsView view(fixture.logger);
    const std::vector<std::filesystem::path> roots{fixture.temp.path()};
    view.setResults(roots, result);
    BOOST_CHECK(view.isAtomicSectionVisible());
    BOOST_CHECK_EQUAL(view.atomicFolderCount(), 1U);
    view.clear();
    BOOST_CHECK(!view.isAtomicSectionVisible());
    BOOST_CHECK_EQUAL(view.atomicFolderCount(), 0U);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
