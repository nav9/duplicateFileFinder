#include "gui/main_window.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include <ctime>
#include <unordered_set>

#include <gdkmm/pixbuf.h>
#include <giomm/appinfo.h>
#include <glibmm/convert.h>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/app/safe_action.hpp"
#include "core/media/media_preview.hpp"
#include "core/sentences/sentence_processor.hpp"
#include "gui/app_icon.hpp"
#include "gui/gtk_helpers.hpp"
#include "gui/theme.hpp"

namespace dupli {
namespace {

constexpr unsigned int kScanPollIntervalMs = 100U;

Page pageForWorkspace(WorkspaceType type) {
    switch (type) {
    case WorkspaceType::DuplicateFiles:
        return Page::DuplicateFiles;
    case WorkspaceType::UniqueSentences:
        return Page::UniqueSentences;
    case WorkspaceType::ImageDuplicates:
        return Page::ImageDuplicates;
    }
    return Page::DuplicateFiles;
}

// Small icon-only button for the top bar. The tooltip and the accessible
// name carry the action text.
void configureHeaderIconButton(Gtk::Button& button, const Glib::ustring& tooltip,
                               const Glib::ustring& iconName) {
    button.set_tooltip_text(tooltip);
    button.set_valign(gui::kAlignCenter);
    gui::addCssClass(button, "header-icon-button");
    auto& image = gui::makeManaged<Gtk::Image>();
#if DUPLI_GTKMM_MAJOR >= 4
    image.set_from_icon_name(iconName);
    image.set_pixel_size(14);
    button.set_child(image);
#else
    image.set_from_icon_name(iconName, Gtk::ICON_SIZE_SMALL_TOOLBAR);
    image.set_pixel_size(14);
    button.set_image(image);
    button.set_always_show_image(true);
#endif
    if (auto accessible = button.get_accessible()) {
        accessible->set_name(tooltip);
    }
}

std::unique_ptr<Gtk::Dialog> makeModalDialog(Gtk::Window& parent, const std::string& title) {
#if DUPLI_GTKMM_MAJOR >= 4
    return std::make_unique<Gtk::Dialog>(title, parent, true);
#else
    auto dialog = std::make_unique<Gtk::Dialog>();
    dialog->set_title(title);
    dialog->set_transient_for(parent);
    dialog->set_modal(true);
    return dialog;
#endif
}

void styleModalCloseButton(Gtk::Button* button) {
    if (button != nullptr) {
        gui::addCssClass(*button, "modal-close-button");
    }
}

std::string trimmedPathText(const std::string& text) {
    std::size_t begin = 0U;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
            text[begin] == '\n')) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin &&
           (text[end - 1U] == ' ' || text[end - 1U] == '\t' || text[end - 1U] == '\r' ||
            text[end - 1U] == '\n')) {
        --end;
    }
    return text.substr(begin, end - begin);
}

std::string workspaceMetaText(const Workspace& workspace) {
    std::string text;
    text += workspaceTypeName(workspace.type);
    text += "  |  Created: " + formatTimestamp(workspace.createdAt);
    text += "  |  Last used: " + formatTimestamp(workspace.lastUsedAt);
    text += "  |  Status: " + std::string(workspaceStatusId(workspace.status));
    if (workspace.scannedFiles > 0U || workspace.scannedFolders > 0U) {
        text += "  |  Files: " + std::to_string(workspace.scannedFiles);
        text += "  |  Folders: " + std::to_string(workspace.scannedFolders);
        text += "  |  Duplicate files: " + std::to_string(workspace.duplicateFiles);
        text += "  |  Duplicate folders: " + std::to_string(workspace.duplicateFolders);
    }
    return text;
}

} // namespace

MainWindow::MainWindow(AppController& controller, RotatingFileLogger& logger,
                       WorkspaceStore& workspaces, AppSettings& settings,
                       bool showStartupPrompt)
    : m_controller(controller),
      m_logger(logger),
      m_workspaces(workspaces),
      m_settings(settings),
      m_showStartupPrompt(showStartupPrompt),
      m_folderPicker(*this, m_duplicateFolders, m_logger),
      m_resizeGrip(*this),
      m_resultsView(m_logger),
      m_sentenceInput(m_logger),
      m_imageFolderPicker(*this, m_imageFolders, m_logger),
      m_imageResultsView(m_logger) {
    gui::applyTheme(m_settings.theme());
    startWorkspaceSaveWorker();

    m_folderPicker.setOnSelectionChanged([this] {
        runSafely("save workspace folders", m_logger, [this] { saveActiveWorkspace(); });
        updateStartButton();
        applyFoldersToActiveScan();
    });
    m_imageFolderPicker.setTexts(
        "Find duplicate images",
        "Choose one or more folders with images. Browse for folders or drag them here.");
    m_imageFolderPicker.setOnSelectionChanged([this] {
        runSafely("save image workspace folders", m_logger,
                  [this] { saveActiveWorkspace(); });
    });
    m_scanPanel.setOnPause([this] {
        runSafely("pause or resume scan", m_logger, [this] { onPauseClicked(); });
    });
    m_scanPanel.setOnStop([this] {
        runSafely("stop scan", m_logger, [this] { onStopClicked(); });
    });

    buildLayout();
    m_imageAlgorithmCombo.signal_changed().connect([this] {
        const int index = m_imageAlgorithmCombo.get_active_row_number();
        const auto& algorithms = allImageHashAlgorithms();
        if (index >= 0 && static_cast<std::size_t>(index) < algorithms.size()) {
            m_imageAlgorithm = algorithms[static_cast<std::size_t>(index)];
            m_logger.info("Image perceptual hash algorithm set to " +
                          std::string(imageHashAlgorithmName(m_imageAlgorithm)));
        }
    });
    m_imageSizeCombo.signal_changed().connect([this] {
        runSafely("change image hash size", m_logger, [this] { updateImageSizeControls(); });
    });
    m_imageCustomSizeSpin.signal_value_changed().connect([this] {
        runSafely("change custom image hash size", m_logger,
                  [this] { updateImageSizeControls(); });
    });
    m_imageTextCheck.signal_toggled().connect([this] {
        m_logger.info(std::string("Check for text in image ") +
                      (m_imageTextCheck.get_active() ? "enabled" : "disabled"));
    });
    m_convertWebpCheck.signal_toggled().connect([this] {
        m_logger.info(std::string("WebP to PNG conversion option ") +
                      (m_convertWebpCheck.get_active() ? "enabled" : "disabled"));
        updateWebpControls();
    });
    m_webpBackupBrowseButton.signal_clicked().connect([this] {
        runSafely("choose WebP backup folder", m_logger,
                  [this] { openWebpBackupDialog(); });
    });
    m_undoWebpButton.signal_clicked().connect([this] {
        runSafely("undo WebP conversion", m_logger, [this] { onUndoWebpClicked(); });
    });
    if (!gui::applyWindowIcon(*this)) {
        m_logger.warning("Application icon could not be loaded (SVG loader missing)");
    }
    updateStartButton();
    updateWebpControls();
    updateImageSizeControls();
    refreshWorkspaceList();
    m_observerId = m_controller.addObserver([this](Page page) { applyCurrentPage(page); });
    applyCurrentPage(m_controller.currentPage());
    m_logger.info("Workspace folder: " + m_workspaces.root().string() + "; OpenCV " +
                  opencvVersion());
    Glib::signal_idle().connect([this] {
        maybeShowContinuePrompt();
        return false;
    });
}

MainWindow::~MainWindow() {
    m_helpDialog.reset();
    m_continueDialog.reset();
    m_scanPollConnection.disconnect();
    m_workspaceRefreshConnection.disconnect();
    stopAndJoinWorkspaceLoad();
    stopAndJoinScan();
    stopWorkspaceSaveWorker();
    m_controller.removeObserver(m_observerId);
}

void MainWindow::on_hide() {
    if (m_continueDialog) {
        gui::hideWindow(*m_continueDialog);
    }
    if (m_helpDialog) {
        gui::hideWindow(*m_helpDialog);
    }
    if (m_reportDialog) {
        gui::hideWindow(*m_reportDialog);
    }
    Gtk::ApplicationWindow::on_hide();
}

void MainWindow::showWindow() {
#if DUPLI_GTKMM_MAJOR >= 4
    present();
#else
    show_all_children();
    present();
#endif
}

void MainWindow::buildLayout() {
    using gui::addCssClass;
    using gui::appendToBox;

    set_title("Duplicate File Finder");
    // Keep the initial window within the monitor workarea. The resize grip
    // uses the same limits while the user drags it.
    const gui::ScreenLimits limits = gui::screenWorkarea(*this);
    int defaultWidth = 900;
    int defaultHeight = 640;
    int minWidth = 480;
    int minHeight = 320;
    if (limits.width > 0) {
        defaultWidth = std::min(defaultWidth, std::max(minWidth, limits.width - 80));
        minWidth = std::min(minWidth, limits.width);
    }
    if (limits.height > 0) {
        defaultHeight = std::min(defaultHeight, std::max(minHeight, limits.height - 100));
        minHeight = std::min(minHeight, limits.height);
    }
    set_default_size(defaultWidth, defaultHeight);
    set_size_request(minWidth, minHeight);

    m_headerTitle.set_text("Duplicate File Finder");
    gui::addCssClass(m_headerTitle, "title");
    gui::setInitiallyHidden(m_headerTitle);
#if DUPLI_GTKMM_MAJOR >= 4
    m_header.set_title_widget(m_headerTitle);
#else
    m_header.set_custom_title(m_headerTitle);
#endif

    // Home is always in the top bar, so the user can return to the main
    // screen from every page. The top bar uses small icon-only buttons.
    configureHeaderIconButton(m_homeButton, "Home", "go-home");
    m_homeButton.signal_clicked().connect([this] {
        runSafely("go to home page", m_logger, [this] { onHomeClicked(); });
    });
    m_header.pack_start(m_homeButton);
#if DUPLI_GTKMM_MAJOR < 4
    // The Home button is shown and hidden explicitly for each page, so
    // show_all_children must not make it visible on the home screen.
    m_homeButton.set_no_show_all(true);
#endif

    configureHeaderIconButton(m_backButton, "Back", "go-previous");
    m_backButton.signal_clicked().connect([this] {
        runSafely("go back to home page", m_logger, [this] { onBackClicked(); });
    });
    m_header.pack_start(m_backButton);
    gui::setInitiallyHidden(m_backButton);

    configureHeaderIconButton(m_headerCloseButton, "Close", "window-close");
    m_headerCloseButton.signal_clicked().connect([this] {
        runSafely("close application", m_logger, [this] { onCloseClicked(); });
    });
    m_header.pack_end(m_headerCloseButton);

    // Settings and help are icon-only buttons at the top right of the screen.
    configureHeaderIconButton(m_settingsButton, "Settings", "emblem-system");
    m_settingsButton.signal_clicked().connect([this] {
        runSafely("open settings page", m_logger, [this] { m_controller.openSettings(); });
    });
    m_header.pack_end(m_settingsButton);

    configureHeaderIconButton(m_helpButton, "Help", "help-about");
    m_helpButton.signal_clicked().connect([this] {
        runSafely("open help", m_logger, [this] { openHelpDialog(); });
    });
    m_header.pack_end(m_helpButton);

    m_proceedButton.set_label("Proceed");
    m_proceedButton.set_tooltip_text("Collect unique sentences from all sources");
    m_proceedButton.set_valign(gui::kAlignCenter);
    gui::addCssClass(m_proceedButton, "small-button");
    gui::addCssClass(m_proceedButton, "proceed-button");
    m_proceedButton.signal_clicked().connect([this] {
        runSafely("proceed with unique sentences", m_logger, [this] { onProceedClicked(); });
    });
    gui::setInitiallyHidden(m_proceedButton);

    m_dedupButton.set_label("De-duplication settings");
    m_dedupButton.set_tooltip_text("Change how duplicates and unique files move");
    m_dedupButton.set_valign(gui::kAlignCenter);
    gui::addCssClass(m_dedupButton, "small-button");
    gui::addCssClass(m_dedupButton, "dedup-button");
    gui::addCssClass(m_dedupButton, "grey-button");
    m_dedupButton.signal_clicked().connect([this] {
        runSafely("open de-duplication dialog", m_logger, [this] { openDedupDialog(); });
    });
    gui::setInitiallyHidden(m_dedupButton);

    m_undoDedupButton.set_label("Undo de-duplication");
    m_undoDedupButton.set_tooltip_text("Move the items of the last de-duplication back");
    m_undoDedupButton.set_valign(gui::kAlignCenter);
    gui::addCssClass(m_undoDedupButton, "small-button");
    gui::addCssClass(m_undoDedupButton, "undo-dedup-button");
    gui::addCssClass(m_undoDedupButton, "grey-button");
    m_undoDedupButton.signal_clicked().connect([this] {
        runSafely("undo de-duplication", m_logger, [this] { onUndoDedupClicked(); });
    });
    gui::setInitiallyHidden(m_undoDedupButton);
    set_titlebar(m_header);

    m_stack.set_hexpand(true);
    m_stack.set_vexpand(true);
    // Pages are retained widgets. Switch them immediately: an animation makes
    // GTK render both pages for every switch and makes switching slow.
    m_stack.set_transition_type(gui::kStackTransitionNone);

    buildHomePage();
    buildDuplicatePage();
    buildDuplicateSearchPage();
    buildResultsPage();
    buildUniquePage();
    buildUniqueResultsPage();
    buildImagePage();
    buildSettingsPage();

    m_stack.add(m_homePage, std::string(AppController::infoFor(Page::Home).id));
    m_stack.add(m_duplicatePage, std::string(AppController::infoFor(Page::DuplicateFiles).id));
    m_stack.add(m_duplicateSearchPage,
                std::string(AppController::infoFor(Page::DuplicateSearch).id));
    m_stack.add(m_resultsPage, std::string(AppController::infoFor(Page::DuplicateResults).id));
    m_stack.add(m_uniquePage, std::string(AppController::infoFor(Page::UniqueSentences).id));
    m_stack.add(m_uniqueResultsPage,
                std::string(AppController::infoFor(Page::UniqueSentencesResults).id));
    m_stack.add(m_imagePage, std::string(AppController::infoFor(Page::ImageDuplicates).id));
    m_stack.add(m_settingsPage, std::string(AppController::infoFor(Page::Settings).id));

    // Every page sits in a scroll area, so no content is cut off when the
    // window is small. Scrollbars appear only when the content needs them.
    m_pageScroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    m_pageScroll.set_overlay_scrolling(false);
    m_pageScroll.set_name("page-scroll");
    m_pageScroll.set_hexpand(true);
    m_pageScroll.set_vexpand(true);
#if DUPLI_GTKMM_MAJOR >= 4
    m_pageScroll.set_child(m_stack);
#else
    m_pageScroll.add(m_stack);
#endif

    m_root.set_orientation(gui::kOrientationVertical);
    appendToBox(m_root, m_pageScroll, true);

    m_overlay.set_hexpand(true);
    m_overlay.set_vexpand(true);
#if DUPLI_GTKMM_MAJOR >= 4
    m_overlay.set_child(m_root);
#else
    m_overlay.add(m_root);
#endif
    m_overlay.add_overlay(m_resizeGrip);
    m_overlay.set_overlay_pass_through(m_resizeGrip, false);
#if DUPLI_GTKMM_MAJOR >= 4
    set_child(m_overlay);
#else
    add(m_overlay);
#endif
}

void MainWindow::buildHomePage() {
    using gui::addCssClass;
    using gui::appendToBox;

    m_homePage.set_orientation(gui::kOrientationVertical);
    m_homePage.set_spacing(8);
    gui::applyPageMargins(m_homePage);
    m_homePage.set_hexpand(true);
    m_homePage.set_vexpand(true);

    // Past workspaces include the import button and stay visible.
    m_workspaceExpander.set_label("Past Workspaces");
    m_workspaceExpander.set_margin_top(32);
    gui::addCssClass(m_workspaceExpander, "workspace-expander");
    m_workspaceBox.set_orientation(gui::kOrientationVertical);
    m_workspaceBox.set_spacing(4);
    m_workspaceBox.set_margin_start(4);
    m_workspaceBox.set_margin_end(4);
    m_workspaceBox.set_margin_top(4);
    m_workspaceBox.set_margin_bottom(4);

    m_workspaceListBox.set_selection_mode(gui::kSelectionNone);
    m_workspaceListBox.set_hexpand(true);
    gui::addCssClass(m_workspaceListBox, "workspace-list");
#if DUPLI_GTKMM_MAJOR >= 4
    m_workspaceScroll.set_child(m_workspaceListBox);
    m_workspaceExpander.set_child(m_workspaceBox);
#else
    m_workspaceScroll.add(m_workspaceListBox);
    m_workspaceExpander.add(m_workspaceBox);
#endif
    m_workspaceScroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    m_workspaceScroll.set_hexpand(true);
    m_workspaceScroll.set_vexpand(false);
    m_workspaceScroll.set_min_content_height(180);
    m_workspaceScroll.set_max_content_height(440);
    gui::setInitiallyHidden(m_workspaceScroll);
    appendToBox(m_workspaceBox, m_workspaceScroll, false);

    m_importButton.set_label("Import workspace...");
    m_importButton.set_halign(gui::kAlignCenter);
    m_importButton.set_size_request(300, 30);
    gui::addCssClass(m_importButton, "action");
    gui::addCssClass(m_importButton, "action-secondary");
    m_importButton.signal_clicked().connect([this] {
        runSafely("open import workspace dialog", m_logger,
                  [this] { openImportWorkspaceDialog(); });
    });
    appendToBox(m_workspaceBox, m_importButton, false);
    m_workspaceEmptyLabel.set_text("No past workspaces yet.");
    m_workspaceEmptyLabel.set_xalign(0.0F);
    gui::setInitiallyHidden(m_workspaceEmptyLabel);
    gui::addCssClass(m_workspaceEmptyLabel, "empty-label");
    appendToBox(m_workspaceBox, m_workspaceEmptyLabel, false);
    m_workspaceExpander.set_expanded(true);

    m_duplicateButton.set_label(std::string(AppController::infoFor(Page::DuplicateFiles).title));
    m_duplicateButton.set_halign(gui::kAlignCenter);
    m_duplicateButton.set_size_request(300, 34);
    gui::addCssClass(m_duplicateButton, "action");
    gui::addCssClass(m_duplicateButton, "action-primary");
    m_duplicateButton.signal_clicked().connect([this] {
        runSafely("open duplicate files page", m_logger, [this] {
            openNewWorkspace(WorkspaceType::DuplicateFiles, Page::DuplicateFiles);
        });
    });

    m_uniqueButton.set_label(std::string(AppController::infoFor(Page::UniqueSentences).title));
    m_uniqueButton.set_halign(gui::kAlignCenter);
    m_uniqueButton.set_size_request(300, 34);
    gui::addCssClass(m_uniqueButton, "action");
    gui::addCssClass(m_uniqueButton, "action-secondary");
    m_uniqueButton.signal_clicked().connect([this] {
        runSafely("open unique sentences page", m_logger, [this] {
            openNewWorkspace(WorkspaceType::UniqueSentences, Page::UniqueSentences);
        });
    });

    m_imageButton.set_label(
        std::string(AppController::infoFor(Page::ImageDuplicates).title));
    m_imageButton.set_halign(gui::kAlignCenter);
    m_imageButton.set_size_request(300, 34);
    gui::addCssClass(m_imageButton, "action");
    gui::addCssClass(m_imageButton, "action-secondary");
    m_imageButton.signal_clicked().connect([this] {
        runSafely("open image duplicate page", m_logger, [this] {
            openNewWorkspace(WorkspaceType::ImageDuplicates, Page::ImageDuplicates);
        });
    });

    appendToBox(m_homePage, m_duplicateButton);
    appendToBox(m_homePage, m_uniqueButton);
    appendToBox(m_homePage, m_imageButton);
    appendToBox(m_homePage, m_workspaceExpander, false);
}

void MainWindow::buildDuplicatePage() {
    using gui::addCssClass;
    using gui::appendToBox;

    m_duplicatePage.set_orientation(gui::kOrientationVertical);
    m_duplicatePage.set_hexpand(true);
    m_duplicatePage.set_vexpand(true);

    appendToBox(m_duplicatePage, m_folderPicker, true);

    auto& controls = gui::makeManaged<Gtk::Box>();
    controls.set_orientation(gui::kOrientationVertical);
    controls.set_spacing(6);
    controls.set_margin_start(16);
    controls.set_margin_end(16);
    controls.set_margin_bottom(12);

    m_startButton.set_label("Start search");
    m_startButton.set_halign(gui::kAlignCenter);
    m_startButton.set_size_request(160, 32);
    gui::addCssClass(m_startButton, "action");
    gui::addCssClass(m_startButton, "action-primary");
    gui::addCssClass(m_startButton, "green-button");
    gui::addCssClass(m_startButton, "start-search-button");
    m_startButton.signal_clicked().connect([this] {
        runSafely("start duplicate scan", m_logger, [this] { onStartScan(); });
    });

    appendToBox(controls, m_startButton);
    appendToBox(m_duplicatePage, controls);
}

void MainWindow::buildResultsPage() {
    using gui::addCssClass;
    using gui::appendToBox;

    const PageInfo& info = AppController::infoFor(Page::DuplicateResults);
    m_resultsPage.set_orientation(gui::kOrientationVertical);
    m_resultsPage.set_spacing(4);
    gui::applyPageMargins(m_resultsPage);
    m_resultsPage.set_hexpand(true);
    m_resultsPage.set_vexpand(true);

    m_resultsTitle.set_text(std::string(info.title));
    m_resultsTitle.set_xalign(0.0F);
    gui::addCssClass(m_resultsTitle, "page-title");

    m_resultsHint.set_text("Double click the folder icons to view duplicates");
    m_resultsHint.set_xalign(0.0F);
    gui::addCssClass(m_resultsHint, "page-hint");

    auto& titleBox = gui::makeManaged<Gtk::Box>();
    titleBox.set_orientation(gui::kOrientationHorizontal);
    titleBox.set_spacing(8);
    appendToBox(titleBox, m_resultsTitle);
    appendToBox(titleBox, m_resultsHint);

    auto& headerRow = gui::makeManaged<Gtk::Box>();
    headerRow.set_orientation(gui::kOrientationHorizontal);
    headerRow.set_spacing(6);
    appendToBox(headerRow, titleBox, true);

    m_searchReportButton.set_label("Report");
    m_searchReportButton.set_tooltip_text("Show the report of the last duplicate search");
    gui::addCssClass(m_searchReportButton, "thin-button");
    gui::addCssClass(m_searchReportButton, "search-report-button");
    gui::addCssClass(m_searchReportButton, "grey-button");
    m_searchReportButton.signal_clicked().connect([this] {
        runSafely("show search report", m_logger, [this] { onSearchReportClicked(); });
    });

    m_dedupNowButton.set_label("De-duplicate now");
    m_dedupNowButton.set_tooltip_text(
        "Apply the de-duplication settings now, including the automatic segregation folder");
    gui::addCssClass(m_dedupNowButton, "small-button");
    gui::addCssClass(m_dedupNowButton, "dedup-button");
    gui::addCssClass(m_dedupNowButton, "green-button");
    m_dedupNowButton.signal_clicked().connect([this] {
        runSafely("run de-duplication now", m_logger, [this] { onRunDedupNowClicked(); });
    });
    appendToBox(headerRow, m_searchReportButton);
    appendToBox(headerRow, m_dedupNowButton);
    appendToBox(headerRow, m_undoDedupButton);
    appendToBox(headerRow, m_dedupButton);

    m_resultsIssues.set_xalign(0.0F);
    m_resultsIssues.set_line_wrap(true);
    m_resultsIssues.set_max_width_chars(110);
    gui::addCssClass(m_resultsIssues, "scan-report");
    gui::setInitiallyHidden(m_resultsIssues);

    m_workspaceLoadLabel.set_xalign(0.0F);
    gui::addCssClass(m_workspaceLoadLabel, "scan-report");
    gui::setInitiallyHidden(m_workspaceLoadLabel);

    m_dedupStatus.set_xalign(0.0F);
    m_dedupStatus.set_line_wrap(true);
    m_dedupStatus.set_max_width_chars(110);
    gui::addCssClass(m_dedupStatus, "dedup-status");
    gui::setInitiallyHidden(m_dedupStatus);

    appendToBox(m_resultsPage, headerRow);
    appendToBox(m_resultsPage, m_resultsIssues);
    appendToBox(m_resultsPage, m_workspaceLoadLabel);
    appendToBox(m_resultsPage, m_dedupStatus);
    appendToBox(m_resultsPage, m_resultsView, true);
}

void MainWindow::buildUniquePage() {
    m_uniquePage.set_orientation(gui::kOrientationVertical);
    m_uniquePage.set_hexpand(true);
    m_uniquePage.set_vexpand(true);
    m_sentenceInput.setOnContentChanged([this] {
        updateProceedButton();
        runSafely("save sentence workspace", m_logger, [this] { saveActiveWorkspace(); });
    });
    // Proceed is in the title row, at the right side of the page.
    gui::appendToBox(m_sentenceInput.titleRow(), m_proceedButton);
    gui::appendToBox(m_uniquePage, m_sentenceInput, true);
}

void MainWindow::buildUniqueResultsPage() {
    using gui::addCssClass;
    using gui::appendToBox;

    m_uniqueResultsPage.set_orientation(gui::kOrientationVertical);
    m_uniqueResultsPage.set_spacing(4);
    gui::applyPageMargins(m_uniqueResultsPage);
    m_uniqueResultsPage.set_hexpand(true);
    m_uniqueResultsPage.set_vexpand(true);

    m_uniqueResultsTitle.set_text("Unique sentences");
    m_uniqueResultsTitle.set_xalign(0.0F);
    gui::addCssClass(m_uniqueResultsTitle, "page-title");

    auto& titleRow = gui::makeManaged<Gtk::Box>();
    titleRow.set_orientation(gui::kOrientationHorizontal);
    titleRow.set_spacing(6);

    m_uniqueResultsSummary.set_text("No unique sentences yet.");
    m_uniqueResultsSummary.set_xalign(0.0F);
    gui::addCssClass(m_uniqueResultsSummary, "page-description");

    m_uniqueResultsErrors.set_xalign(0.0F);
    m_uniqueResultsErrors.set_line_wrap(true);
    m_uniqueResultsErrors.set_max_width_chars(95);
    gui::addCssClass(m_uniqueResultsErrors, "feedback-label");
    gui::setInitiallyHidden(m_uniqueResultsErrors);

    m_uniqueResultView.set_editable(false);
    m_uniqueResultView.set_cursor_visible(false);
    m_uniqueResultView.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
    m_uniqueResultView.set_left_margin(6);
    m_uniqueResultView.set_right_margin(6);
    m_uniqueResultView.set_top_margin(4);
    m_uniqueResultView.set_bottom_margin(4);
    gui::addCssClass(m_uniqueResultView, "sentence-results-view");

    m_uniqueResultsScroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    m_uniqueResultsScroll.set_overlay_scrolling(false);
    m_uniqueResultsScroll.set_hexpand(true);
    m_uniqueResultsScroll.set_vexpand(true);
    m_uniqueResultsScroll.set_min_content_height(160);
    gui::addCssClass(m_uniqueResultsScroll, "sentence-results-scroll");
#if DUPLI_GTKMM_MAJOR >= 4
    m_uniqueResultsScroll.set_child(m_uniqueResultView);
#else
    m_uniqueResultsScroll.add(m_uniqueResultView);
#endif

    m_downloadButton.set_label("Download sentences as file...");
    m_downloadButton.set_halign(gui::kAlignEnd);
    m_downloadButton.set_valign(gui::kAlignCenter);
    m_downloadButton.set_tooltip_text("Save the unique sentences as a text file");
    gui::addCssClass(m_downloadButton, "small-button");
    gui::addCssClass(m_downloadButton, "download-button");
    m_downloadButton.signal_clicked().connect([this] {
        runSafely("open download sentences dialog", m_logger,
                  [this] { openDownloadDialog(); });
    });

    m_downloadFeedback.set_xalign(0.0F);
    m_downloadFeedback.set_line_wrap(true);
    m_downloadFeedback.set_max_width_chars(95);
    gui::addCssClass(m_downloadFeedback, "feedback-label");
    gui::setInitiallyHidden(m_downloadFeedback);

    appendToBox(titleRow, m_uniqueResultsTitle, true);
    appendToBox(titleRow, m_downloadButton);
    appendToBox(m_uniqueResultsPage, titleRow);
    appendToBox(m_uniqueResultsPage, m_uniqueResultsSummary);
    appendToBox(m_uniqueResultsPage, m_uniqueResultsErrors);
    appendToBox(m_uniqueResultsPage, m_uniqueResultsScroll, true);
    appendToBox(m_uniqueResultsPage, m_downloadFeedback);
}

void MainWindow::buildDuplicateSearchPage() {
    using gui::addCssClass;
    using gui::appendToBox;

    const PageInfo& info = AppController::infoFor(Page::DuplicateSearch);
    m_duplicateSearchPage.set_orientation(gui::kOrientationVertical);
    m_duplicateSearchPage.set_spacing(8);
    gui::addCssClass(m_duplicateSearchPage, "scan-page");
    gui::applyPageMargins(m_duplicateSearchPage);
    m_duplicateSearchPage.set_hexpand(true);
    m_duplicateSearchPage.set_vexpand(true);

    m_searchTitle.set_text(std::string(info.title));
    m_searchTitle.set_xalign(0.0F);
    gui::addCssClass(m_searchTitle, "page-title");

    m_searchDescription.set_text(
        "The search runs in the background. Use Back to change the folders; "
        "the search adjusts to the new folder list.");
    m_searchDescription.set_xalign(0.0F);
    m_searchDescription.set_line_wrap(true);
    m_searchDescription.set_max_width_chars(90);
    gui::addCssClass(m_searchDescription, "page-description");

    appendToBox(m_duplicateSearchPage, m_searchTitle);
    appendToBox(m_duplicateSearchPage, m_searchDescription);
    appendToBox(m_duplicateSearchPage, m_scanPanel);
    appendToBox(m_duplicateSearchPage, gui::makeManaged<Gtk::Box>(), true);
}

void MainWindow::buildImagePage() {
    using gui::addCssClass;
    using gui::appendToBox;

    m_imagePage.set_orientation(gui::kOrientationVertical);
    m_imagePage.set_hexpand(true);
    m_imagePage.set_vexpand(true);
    m_imagePage.set_spacing(6);

    appendToBox(m_imagePage, m_imageFolderPicker, false);

    auto& controls = gui::makeManaged<Gtk::Box>();
    controls.set_orientation(gui::kOrientationVertical);
    controls.set_spacing(6);
    controls.set_margin_start(16);
    controls.set_margin_end(16);
    controls.set_margin_bottom(12);

    auto& settingsTitle = gui::makeManaged<Gtk::Label>();
    settingsTitle.set_text("Perceptual hash settings");
    settingsTitle.set_xalign(0.0F);
    gui::addCssClass(settingsTitle, "settings-section-title");
    appendToBox(controls, settingsTitle);

    auto& algorithmRow = gui::makeManaged<Gtk::Box>();
    algorithmRow.set_orientation(gui::kOrientationHorizontal);
    algorithmRow.set_spacing(6);
    algorithmRow.set_halign(gui::kAlignStart);
    auto& algorithmLabel = gui::makeManaged<Gtk::Label>();
    algorithmLabel.set_text("Perceptual hash algorithm");
    algorithmLabel.set_xalign(0.0F);
    gui::addCssClass(algorithmLabel, "page-description");
    m_imageAlgorithmCombo.remove_all();
    for (const ImageHashAlgorithm algorithm : allImageHashAlgorithms()) {
        m_imageAlgorithmCombo.append(std::string(imageHashAlgorithmName(algorithm)));
    }
    m_imageAlgorithmCombo.set_active(0);
    m_imageAlgorithm = ImageHashAlgorithm::PHash;
    m_imageAlgorithmCombo.set_size_request(210, -1);
    auto& algorithmHelp = gui::makeManaged<Gtk::Button>();
    algorithmHelp.set_label("?");
    algorithmHelp.set_tooltip_text("Show the advantage and disadvantage of each hash algorithm");
    gui::addCssClass(algorithmHelp, "small-button");
    algorithmHelp.signal_clicked().connect([this] {
        runSafely("show hash algorithm help", m_logger,
                  [this] { openImageAlgorithmHelpDialog(); });
    });
    appendToBox(algorithmRow, m_imageAlgorithmCombo);
    appendToBox(algorithmRow, algorithmHelp);
    appendToBox(controls, algorithmLabel);
    appendToBox(controls, algorithmRow);

    m_imageTextCheck.set_label("Check for text in image");
    m_imageTextCheck.set_halign(gui::kAlignStart);
    m_imageTextCheck.set_active(false);
    m_imageTextCheck.set_tooltip_text(
        "Use the OpenCV EAST/DB text detector to read text in images and use it for matching");
    gui::addCssClass(m_imageTextCheck, "settings-check");
    appendToBox(controls, m_imageTextCheck);

    m_imageTestButton.set_label("Test images...");
    m_imageTestButton.set_tooltip_text(
        "Choose images and compare them with perceptual hash algorithms");
    m_imageTestButton.set_halign(gui::kAlignStart);
    gui::addCssClass(m_imageTestButton, "browse-button");
    m_imageTestButton.signal_clicked().connect([this] {
        runSafely("open image perceptual hash test", m_logger,
                  [this] { openImageTestDialog(); });
    });
    appendToBox(controls, m_imageTestButton);

    auto& sizeRow = gui::makeManaged<Gtk::Box>();
    sizeRow.set_orientation(gui::kOrientationHorizontal);
    sizeRow.set_spacing(6);
    auto& sizeLabel = gui::makeManaged<Gtk::Label>();
    sizeLabel.set_text("Image size for the perceptual hash");
    sizeLabel.set_xalign(0.0F);
    gui::addCssClass(sizeLabel, "page-description");
    m_imageSizeCombo.remove_all();
    for (const int size : {8, 16, 24, 32, 64, 128, 256}) {
        m_imageSizeCombo.append(std::to_string(size) + " x " + std::to_string(size));
    }
    m_imageSizeCombo.append("Custom...");
    m_imageSizeCombo.set_active(2);
    m_imageHashSize = 24;
    m_imageSizeCombo.set_size_request(160, -1);
    m_imageCustomSizeSpin.set_range(1.0, 4096.0);
    m_imageCustomSizeSpin.set_increments(1.0, 8.0);
    m_imageCustomSizeSpin.set_digits(0);
    m_imageCustomSizeSpin.set_numeric(true);
    m_imageCustomSizeSpin.set_value(24.0);
    m_imageCustomSizeSpin.set_tooltip_text("Custom square size in pixels");
    gui::setInitiallyHidden(m_imageCustomSizeSpin);
    appendToBox(sizeRow, sizeLabel);
    appendToBox(sizeRow, m_imageSizeCombo);
    appendToBox(sizeRow, m_imageCustomSizeSpin);
    appendToBox(controls, sizeRow);

    auto& sizeHint = gui::makeManaged<Gtk::Label>();
    sizeHint.set_text(
        "Each image is resized in memory to this square size before it is hashed. "
        "Choose 8, 16, 24, 32, 64, 128, 256 or a custom size.");
    sizeHint.set_xalign(0.0F);
    sizeHint.set_line_wrap(true);
    gui::addCssClass(sizeHint, "page-description");
    appendToBox(controls, sizeHint);

    auto& webpTitle = gui::makeManaged<Gtk::Label>();
    webpTitle.set_text("WebP files");
    webpTitle.set_xalign(0.0F);
    gui::addCssClass(webpTitle, "settings-section-title");
    appendToBox(controls, webpTitle);

    m_convertWebpCheck.set_label("Convert WebP files to PNG before the search");
    m_convertWebpCheck.set_halign(gui::kAlignStart);
    m_convertWebpCheck.set_active(false);
    m_convertWebpCheck.set_tooltip_text(
        "Copies each WebP file to the backup folder, converts it to PNG, then deletes the WebP file.");
    gui::addCssClass(m_convertWebpCheck, "settings-check");
    appendToBox(controls, m_convertWebpCheck);

    auto& backupRow = gui::makeManaged<Gtk::Box>();
    backupRow.set_orientation(gui::kOrientationHorizontal);
    backupRow.set_spacing(6);
    m_webpBackupRow = &backupRow;
    gui::setInitiallyHidden(backupRow);
    m_webpBackupEntry.set_hexpand(true);
    m_webpBackupEntry.set_placeholder_text("Backup folder for the WebP files");
    gui::addCssClass(m_webpBackupEntry, "path-entry");
    appendToBox(backupRow, m_webpBackupEntry, true);
    m_webpBackupBrowseButton.set_label("Backup folder...");
    m_webpBackupBrowseButton.set_tooltip_text("Choose the folder that keeps the WebP backup copies");
    gui::addCssClass(m_webpBackupBrowseButton, "browse-button");
    appendToBox(backupRow, m_webpBackupBrowseButton);
    appendToBox(controls, backupRow);

    auto& webpHint = gui::makeManaged<Gtk::Label>();
    webpHint.set_text(
        "The backup folder is outside the searched folders. Undo deletes the PNG files and copies the WebP files back to their original places.");
    webpHint.set_xalign(0.0F);
    webpHint.set_line_wrap(true);
    gui::addCssClass(webpHint, "page-description");
    m_webpBackupHint = &webpHint;
    gui::setInitiallyHidden(webpHint);
    appendToBox(controls, webpHint);

    m_undoWebpButton.set_label("Undo WebP conversion");
    m_undoWebpButton.set_halign(gui::kAlignStart);
    m_undoWebpButton.set_tooltip_text("Delete the converted PNG files and restore the WebP files");
    m_undoWebpButton.set_sensitive(false);
    gui::addCssClass(m_undoWebpButton, "browse-button");
    gui::setInitiallyHidden(m_undoWebpButton);
    appendToBox(controls, m_undoWebpButton);

    auto& actionsRow = gui::makeManaged<Gtk::Box>();
    actionsRow.set_orientation(gui::kOrientationHorizontal);
    actionsRow.set_spacing(6);

    m_imageScanButton.set_label("Find perceptual duplicates");
    m_imageScanButton.set_tooltip_text(
        "Search the selected folders for image files and find perceptual matches");
    gui::addCssClass(m_imageScanButton, "browse-button");
    gui::addCssClass(m_imageScanButton, "green-button");
    m_imageScanButton.signal_clicked().connect([this] {
        runSafely("find perceptual duplicate images", m_logger,
                  [this] { onImageScanClicked(); });
    });
    actionsRow.set_halign(gui::kAlignEnd);
    appendToBox(actionsRow, m_imageScanButton);
    appendToBox(controls, actionsRow);

    m_imageFeedback.set_xalign(0.0F);
    m_imageFeedback.set_line_wrap(true);
    m_imageFeedback.set_max_width_chars(95);
    gui::addCssClass(m_imageFeedback, "feedback-label");
    gui::setInitiallyHidden(m_imageFeedback);
    appendToBox(controls, m_imageFeedback);

    appendToBox(m_imagePage, controls);

    gui::setInitiallyHidden(m_imageResultsView);
    appendToBox(m_imagePage, m_imageResultsView, true);
}

void MainWindow::buildSettingsPage() {
    using gui::addCssClass;
    using gui::appendToBox;

    const PageInfo& info = AppController::infoFor(Page::Settings);
    m_settingsPage.set_orientation(gui::kOrientationVertical);
    m_settingsPage.set_spacing(8);
    gui::applyPageMargins(m_settingsPage);
    m_settingsPage.set_hexpand(true);
    m_settingsPage.set_vexpand(true);
    m_settingsPage.set_halign(gui::kAlignFill);
    m_settingsPage.set_valign(gui::kAlignStart);

    m_settingsTitle.set_text(std::string(info.title));
    m_settingsTitle.set_halign(gui::kAlignStart);
    gui::addCssClass(m_settingsTitle, "page-title");

    m_settingsDescription.set_text(
        "Choose the application theme and the options for finding duplicate files. "
        "Dark theme is the default.");
    m_settingsDescription.set_halign(gui::kAlignStart);
    m_settingsDescription.set_justify(Gtk::JUSTIFY_LEFT);
    m_settingsDescription.set_line_wrap(true);
    m_settingsDescription.set_max_width_chars(80);
    gui::addCssClass(m_settingsDescription, "page-description");

    m_updatingThemeControls = true;
    m_darkThemeRadio.set_label("Dark theme");
    m_lightThemeRadio.set_label("Light theme");
    m_darkThemeRadio.set_halign(gui::kAlignStart);
    m_lightThemeRadio.set_halign(gui::kAlignStart);
    auto themeGroup = m_darkThemeRadio.get_group();
    m_lightThemeRadio.set_group(themeGroup);
    if (m_settings.theme() == ThemeMode::Light) {
        m_lightThemeRadio.set_active(true);
    } else {
        m_darkThemeRadio.set_active(true);
    }
    m_updatingThemeControls = false;

    m_darkThemeRadio.signal_toggled().connect([this] {
        if (!m_updatingThemeControls && m_darkThemeRadio.get_active()) {
            runSafely("apply dark theme", m_logger,
                      [this] { onThemeSelected(ThemeMode::Dark); });
        }
    });
    m_lightThemeRadio.signal_toggled().connect([this] {
        if (!m_updatingThemeControls && m_lightThemeRadio.get_active()) {
            runSafely("apply light theme", m_logger,
                      [this] { onThemeSelected(ThemeMode::Light); });
        }
    });

    m_settingsHint.set_text("The choice is saved and used the next time the program starts.");
    m_settingsHint.set_halign(gui::kAlignStart);
    gui::addCssClass(m_settingsHint, "page-description");

    // Settings for the duplicate file search.
    m_duplicateSettingsTitle.set_text("Find duplicate files");
    m_duplicateSettingsTitle.set_halign(gui::kAlignStart);
    gui::addCssClass(m_duplicateSettingsTitle, "settings-section-title");

    m_updatingDuplicateSettingsControls = true;
    m_includeHiddenCheck.set_label("Include hidden files in the search");
    m_includeHiddenCheck.set_active(m_settings.includeHiddenFiles());
    m_includeHiddenCheck.set_halign(gui::kAlignStart);
    gui::addCssClass(m_includeHiddenCheck, "settings-check");

    m_skipSymlinksCheck.set_label("Do not follow symbolic links and network paths");
    m_skipSymlinksCheck.set_active(m_settings.skipSymlinksAndNetworkPaths());
    m_skipSymlinksCheck.set_halign(gui::kAlignStart);
    gui::addCssClass(m_skipSymlinksCheck, "settings-check");
    m_updatingDuplicateSettingsControls = false;

    m_includeHiddenCheck.signal_toggled().connect([this] {
        if (m_updatingDuplicateSettingsControls) {
            return;
        }
        runSafely("save include hidden files setting", m_logger, [this] {
            const bool include = m_includeHiddenCheck.get_active();
            m_settings.setIncludeHiddenFiles(include);
            m_logger.info(std::string("Include hidden files set to ") +
                          (include ? "on" : "off"));
        });
    });
    m_skipSymlinksCheck.signal_toggled().connect([this] {
        if (m_updatingDuplicateSettingsControls) {
            return;
        }
        runSafely("save skip symlinks and network paths setting", m_logger, [this] {
            const bool skip = m_skipSymlinksCheck.get_active();
            m_settings.setSkipSymlinksAndNetworkPaths(skip);
            m_logger.info(std::string("Do not follow symbolic links and network paths set to ") +
                          (skip ? "on" : "off"));
        });
    });

    m_duplicateSettingsHint.set_text(
        "Hidden files are included by default. Symbolic links and network paths are not "
        "followed by default.");
    m_duplicateSettingsHint.set_halign(gui::kAlignStart);
    m_duplicateSettingsHint.set_justify(Gtk::JUSTIFY_LEFT);
    m_duplicateSettingsHint.set_line_wrap(true);
    m_duplicateSettingsHint.set_max_width_chars(80);
    gui::addCssClass(m_duplicateSettingsHint, "page-description");

    appendToBox(m_settingsPage, m_settingsTitle);
    appendToBox(m_settingsPage, m_settingsDescription);
    appendToBox(m_settingsPage, m_darkThemeRadio);
    appendToBox(m_settingsPage, m_lightThemeRadio);
    appendToBox(m_settingsPage, m_settingsHint);
    appendToBox(m_settingsPage, m_duplicateSettingsTitle);
    appendToBox(m_settingsPage, m_includeHiddenCheck);
    appendToBox(m_settingsPage, m_skipSymlinksCheck);
    appendToBox(m_settingsPage, m_duplicateSettingsHint);
}

void MainWindow::buildPlaceholderPage(Page page, Gtk::Box& pageBox, Gtk::Label& title,
                                      Gtk::Label& description) {
    const PageInfo& info = AppController::infoFor(page);

    pageBox.set_orientation(gui::kOrientationVertical);
    pageBox.set_spacing(10);
    gui::applyCenteredPageLayout(pageBox);

    title.set_text(std::string(info.title));
    title.set_halign(gui::kAlignCenter);
    gui::addCssClass(title, "page-title");

    description.set_text(std::string(info.description));
    description.set_halign(gui::kAlignCenter);
    description.set_justify(gui::kJustifyCenter);
    description.set_line_wrap(true);
    description.set_max_width_chars(56);
    gui::addCssClass(description, "page-description");

    gui::appendToBox(pageBox, title);
    gui::appendToBox(pageBox, description);
}

void MainWindow::applyCurrentPage(Page page) {
    const PageInfo& info = AppController::infoFor(page);
    m_stack.set_visible_child(std::string(info.id));
    m_headerTitle.set_visible(page != Page::Home);
    m_homeButton.set_visible(page != Page::Home);
    m_backButton.set_visible(m_controller.canGoBack());
    updateProceedButton();
    m_logger.info("Opened page: " + std::string(info.id));
    if (page == Page::Home) {
        runSafely("refresh workspace list", m_logger, [this] { refreshWorkspaceList(); });
    } else if (page == Page::DuplicateSearch) {
        updateStartButton();
        updateScanPanel();
    } else if (page == Page::DuplicateFiles) {
        updateStartButton();
        runSafely("save workspace folders", m_logger, [this] { saveActiveWorkspace(); });
    }
    updateDedupUi();
}

void MainWindow::updateProceedButton() {
    const bool show = m_controller.currentPage() == Page::UniqueSentences &&
                      m_sentenceInput.hasContent();
    m_proceedButton.set_visible(show);
    m_proceedButton.set_sensitive(show);
}

void MainWindow::onBackClicked() {
    runSafely("go back to home page", m_logger, [this] { m_controller.goBack(); });
}

void MainWindow::onHomeClicked() {
    runSafely("go to home page", m_logger, [this] {
        saveActiveWorkspace();
        if (m_activeWorkspace && m_activeWorkspace->id.empty()) {
            m_activeWorkspace.reset();
        }
        m_controller.goHome();
    });
}

void MainWindow::onCloseClicked() {
    m_logger.info("Close requested by the user");
    runSafely("save workspace before closing", m_logger, [this] { saveActiveWorkspace(); });
    stopAndJoinScan();
    stopAndJoinWorkspaceLoad();
    flushWorkspaceSaves();
    close();
}

void MainWindow::onThemeSelected(ThemeMode mode) {
    if (m_settings.theme() == mode) {
        return;
    }
    gui::applyTheme(mode);
    m_settings.setTheme(mode);
    m_logger.info(std::string("Theme changed to ") + themeModeId(mode));
}

void MainWindow::openNewWorkspace(WorkspaceType type, Page page) {
    stopAndJoinWorkspaceLoad();
    stopAndJoinScan();
    if (m_activeWorkspace) {
        saveActiveWorkspace();
    }

    // The workspace is stored on disk only after the user adds data to it.
    Workspace workspace = m_workspaces.makeUnsaved(type);
    m_activeWorkspace = workspace;
    if (type == WorkspaceType::DuplicateFiles) {
        m_folderPicker.setFolders({});
        m_scanPanel.reset();
        m_resultRoots.clear();
        m_resultRecords.clear();
        m_dedupState = DedupState{};
        m_dedupMessage.clear();
        m_resultsView.clear();
        updateDedupUi();
    } else if (type == WorkspaceType::ImageDuplicates) {
        m_imageFolderPicker.setFolders({});
        m_imageTestFiles.clear();
        m_webpState = WebpConversionState{};
        m_webpBackupEntry.set_text("");
        m_imageResultsView.clear();
        m_imageResultsView.set_visible(false);
        m_imageFeedback.set_visible(false);
        updateWebpControls();
    }
    m_logger.info("Created workspace '" + workspace.name + "' (" + workspace.id + ")");
    m_controller.navigateTo(page);
    refreshWorkspaceList();
}

void MainWindow::continueWorkspace(const std::string& id) {
    stopAndJoinWorkspaceLoad();
    stopAndJoinScan();
    flushWorkspaceSaves();
    const auto touched = m_workspaces.touch(id);
    if (!touched) {
        m_logger.warning("Cannot continue missing workspace: " + id);
        scheduleWorkspaceRefresh();
        return;
    }

    m_activeWorkspace = *touched;
    m_logger.info("Continued workspace '" + touched->name + "' (" + touched->id + ")");
    if (touched->type == WorkspaceType::DuplicateFiles) {
        m_folderPicker.setFolders(touched->folders);
        m_scanPanel.reset();
        m_resultRoots = touched->folders;
        m_resultRecords.clear();
        m_dedupState = loadDedupState(m_workspaces.dedupFile(touched->id));
        m_dedupMessage.clear();
        m_resultsView.clear();
        updateDedupUi();
        const std::filesystem::path scanFile = m_workspaces.scanFile(touched->id);
        std::error_code scanError;
        if (std::filesystem::exists(scanFile, scanError) && !scanError) {
            // Load scan records off the main thread so the results page opens
            // at once. The polling timer puts the results into the view.
            m_workspaceLoadWorkspaceId = touched->id;
            m_workspaceLoadLabel.set_text("Loading saved results...");
            m_workspaceLoadLabel.set_visible(true);
            startWorkspaceLoad(scanFile, m_dedupState);
            m_controller.navigateTo(Page::DuplicateResults);
            scheduleWorkspaceRefresh();
            return;
        }
        if (touched->scannedFiles > 0U || touched->scannedFolders > 0U) {
            m_scanPanel.showMessage("Saved results loaded: " +
                                    std::to_string(touched->duplicateFiles) +
                                    " duplicate files, " +
                                    std::to_string(touched->duplicateFolders) +
                                    " duplicate folders.");
        }
    } else if (touched->type == WorkspaceType::ImageDuplicates) {
        m_imageFolderPicker.setFolders(touched->folders);
        m_imageTestFiles.clear();
        m_webpState = loadWebpConversionState(m_workspaces.webpFile(touched->id));
        if (!m_webpState.backupFolder.empty()) {
            m_webpBackupEntry.set_text(m_webpState.backupFolder.string());
        }
        updateWebpControls();
        m_imageResultsView.clear();
        m_imageResultsView.set_visible(false);
        m_imageFeedback.set_visible(false);
    }
    m_controller.navigateTo(pageForWorkspace(touched->type));
    scheduleWorkspaceRefresh();
}

void MainWindow::renameWorkspace(const std::string& id) {
    const auto workspace = m_workspaces.load(id);
    if (!workspace) {
        scheduleWorkspaceRefresh();
        return;
    }

    m_renameWorkspaceId = id;
    m_renameEntry = nullptr;
#if DUPLI_GTKMM_MAJOR >= 4
    m_renameDialog = std::make_unique<Gtk::Dialog>("Rename workspace", *this, true);
#else
    m_renameDialog = std::make_unique<Gtk::Dialog>();
    m_renameDialog->set_title("Rename workspace");
    m_renameDialog->set_transient_for(*this);
    m_renameDialog->set_modal(true);
#endif
    m_renameDialog->set_default_size(380, -1);
    styleModalCloseButton(m_renameDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_renameDialog->add_button("Rename", Gtk::RESPONSE_ACCEPT);
    m_renameDialog->set_default_response(Gtk::RESPONSE_ACCEPT);

    auto& entry = gui::makeManaged<Gtk::Entry>();
    entry.set_text(workspace->name);
    entry.set_activates_default(true);
    entry.set_margin_start(12);
    entry.set_margin_end(12);
    entry.set_margin_top(12);
    entry.set_margin_bottom(12);
    m_renameEntry = &entry;
    m_renameDialog->get_content_area()->pack_start(entry, true, true, 0U);

    m_renameDialog->signal_response().connect(
        [this](int responseId) { onRenameDialogResponse(responseId); });
    m_logger.info("Rename workspace dialog opened: " + id);
    gui::showDialog(*m_renameDialog);
    gui::showWidgetTree(*m_renameDialog);
}

void MainWindow::onRenameDialogResponse(int responseId) {
    if (!m_renameDialog) {
        return;
    }
    std::string newName;
    if (responseId == Gtk::RESPONSE_ACCEPT && m_renameEntry != nullptr) {
        newName = m_renameEntry->get_text().raw();
    }
    gui::hideWindow(*m_renameDialog);
    m_renameEntry = nullptr;
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Rename workspace cancelled");
        return;
    }

    runSafely("rename workspace", m_logger, [this, newName] {
        flushWorkspaceSaves();
        const Workspace renamed = m_workspaces.rename(m_renameWorkspaceId, newName);
        if (m_activeWorkspace && m_activeWorkspace->id == renamed.id) {
            m_activeWorkspace = renamed;
        }
        m_logger.info("Renamed workspace " + renamed.id + " to '" + renamed.name + "'");
        scheduleWorkspaceRefresh();
    });
}

void MainWindow::deleteWorkspace(const std::string& id) {
    runSafely("delete workspace", m_logger, [this, id] {
        flushWorkspaceSaves();
        if (m_activeWorkspace && m_activeWorkspace->id == id) {
            stopAndJoinWorkspaceLoad();
            stopAndJoinScan();
            m_activeWorkspace.reset();
            m_folderPicker.setFolders({});
            m_scanPanel.reset();
            m_resultRoots.clear();
            m_resultRecords.clear();
            m_dedupState = DedupState{};
            m_dedupMessage.clear();
            m_resultsView.clear();
            updateDedupUi();
        }
        if (m_activeWorkspace && m_activeWorkspace->type == WorkspaceType::ImageDuplicates) {
            m_webpState = WebpConversionState{};
            m_imageResultsView.clear();
            m_imageResultsView.set_visible(false);
            updateWebpControls();
        }
        if (m_workspaces.remove(id)) {
            m_logger.info("Deleted workspace: " + id);
        }
        scheduleWorkspaceRefresh();
    });
}

bool MainWindow::activeWorkspaceHasData() const {
    if (!m_activeWorkspace) {
        return false;
    }
    switch (m_activeWorkspace->type) {
    case WorkspaceType::DuplicateFiles:
        return !m_duplicateFolders.empty();
    case WorkspaceType::UniqueSentences:
        return m_sentenceInput.hasContent();
    case WorkspaceType::ImageDuplicates:
        return !m_imageFolders.empty();
    }
    return false;
}

bool MainWindow::ensureActiveWorkspace(WorkspaceType type) {
    if (!m_activeWorkspace || m_activeWorkspace->type != type) {
        m_activeWorkspace = m_workspaces.makeUnsaved(type);
    }
    if (m_activeWorkspace->id.empty()) {
        if (!activeWorkspaceHasData()) {
            return false;
        }
        Workspace created = m_workspaces.create(type);
        created.createdAt = m_activeWorkspace->createdAt;
        created.name = m_activeWorkspace->name;
        if (type == WorkspaceType::DuplicateFiles) {
            created.folders = m_duplicateFolders.folders();
        } else if (type == WorkspaceType::ImageDuplicates) {
            created.folders = m_imageFolders.folders();
        }
        created.lastUsedAt = currentEpochSeconds();
        m_workspaces.save(created);
        m_activeWorkspace = created;
    }
    return true;
}

void MainWindow::saveActiveWorkspace() {
    if (!m_activeWorkspace) {
        return;
    }
    // A new workspace is saved only when the user added data to it.
    if (m_activeWorkspace->id.empty()) {
        if (!activeWorkspaceHasData()) {
            return;
        }
        const Workspace saved = m_workspaces.create(m_activeWorkspace->type);
        m_activeWorkspace->id = saved.id;
        m_activeWorkspace->name = saved.name;
        m_activeWorkspace->createdAt = saved.createdAt;
        m_activeWorkspace->status = saved.status;
    }
    Workspace snapshot = *m_activeWorkspace;
    if (snapshot.type == WorkspaceType::DuplicateFiles) {
        snapshot.folders = m_duplicateFolders.folders();
    } else if (snapshot.type == WorkspaceType::ImageDuplicates) {
        snapshot.folders = m_imageFolders.folders();
    }
    snapshot.lastUsedAt = currentEpochSeconds();
    m_activeWorkspace = snapshot;
    queueWorkspaceSave(snapshot);
}

void MainWindow::startWorkspaceSaveWorker() {
    m_workspaceSaveThread = std::thread([this] { workspaceSaveLoop(); });
}

void MainWindow::stopWorkspaceSaveWorker() {
    {
        std::lock_guard<std::mutex> lock(m_workspaceSaveMutex);
        m_workspaceSaveStop = true;
    }
    m_workspaceSaveCv.notify_all();
    if (m_workspaceSaveThread.joinable()) {
        m_workspaceSaveThread.join();
    }
}

void MainWindow::workspaceSaveLoop() {
    for (;;) {
        Workspace workspace;
        {
            std::unique_lock<std::mutex> lock(m_workspaceSaveMutex);
            m_workspaceSaveCv.wait(lock, [this] {
                return m_workspaceSaveStop || !m_workspaceSavePending.empty();
            });
            if (m_workspaceSavePending.empty() && m_workspaceSaveStop) {
                break;
            }
            auto it = m_workspaceSavePending.begin();
            workspace = it->second;
            m_workspaceSavePending.erase(it);
            m_workspaceSaveInFlight[workspace.id] = workspace;
        }
        runSafely("save workspace metadata", m_logger,
                  [this, &workspace] { m_workspaces.save(workspace); });
        {
            std::lock_guard<std::mutex> lock(m_workspaceSaveMutex);
            m_workspaceSaveInFlight.erase(workspace.id);
        }
        m_workspaceSaveCv.notify_all();
    }
}

void MainWindow::queueWorkspaceSave(const Workspace& workspace) {
    {
        std::lock_guard<std::mutex> lock(m_workspaceSaveMutex);
        m_workspaceSavePending[workspace.id] = workspace;
    }
    m_workspaceSaveCv.notify_all();
}

void MainWindow::flushWorkspaceSaves() {
    std::unique_lock<std::mutex> lock(m_workspaceSaveMutex);
    m_workspaceSaveCv.notify_all();
    m_workspaceSaveCv.wait(lock, [this] {
        return m_workspaceSavePending.empty() && m_workspaceSaveInFlight.empty();
    });
}

void MainWindow::startWorkspaceLoad(const std::filesystem::path& scanFile,
                                    const DedupState& state) {
    if (m_workspaceLoadThread.joinable()) {
        m_workspaceLoadThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_workspaceLoadMutex);
        m_workspaceLoadDone = false;
        m_workspaceLoadActive = true;
        m_workspaceLoadRecords.clear();
        m_workspaceLoadError.clear();
    }
    m_workspaceLoadThread =
        std::thread([this, scanFile, state] {
            std::vector<ScanRecord> records;
            std::string error;
            try {
                records = filterMovedRecords(loadScanRecords(scanFile), state);
            } catch (const std::exception& exception) {
                error = exception.what();
            } catch (...) {
                error = "unknown error";
            }
            {
                std::lock_guard<std::mutex> lock(m_workspaceLoadMutex);
                m_workspaceLoadRecords = std::move(records);
                m_workspaceLoadError = std::move(error);
                m_workspaceLoadDone = true;
            }
        });
    m_workspaceLoadPollConnection.disconnect();
    m_workspaceLoadPollConnection =
        Glib::signal_timeout().connect([this] { return tickWorkspaceLoad(); }, 20);
}

bool MainWindow::tickWorkspaceLoad() {
    {
        std::lock_guard<std::mutex> lock(m_workspaceLoadMutex);
        if (!m_workspaceLoadDone) {
            return true;
        }
    }
    if (m_workspaceLoadThread.joinable()) {
        m_workspaceLoadThread.join();
    }
    std::vector<ScanRecord> records;
    std::string error;
    {
        std::lock_guard<std::mutex> lock(m_workspaceLoadMutex);
        records = std::move(m_workspaceLoadRecords);
        error = m_workspaceLoadError;
        m_workspaceLoadDone = false;
        m_workspaceLoadActive = false;
    }
    m_workspaceLoadLabel.set_visible(false);
    const std::string loadedId = m_workspaceLoadWorkspaceId;
    if (m_activeWorkspace && m_activeWorkspace->id == loadedId) {
        if (!error.empty()) {
            m_logger.warning("Cannot load saved scan results: " + error);
            m_scanPanel.showMessage("Cannot load saved results: " + error);
        } else if (!records.empty()) {
            m_resultRecords = std::move(records);
            m_resultsView.setResults(m_resultRoots,
                                     filterMovedRecords(m_resultRecords, m_dedupState));
            m_logger.info("Restored duplicate results for workspace '" +
                          m_activeWorkspace->name + "'");
            updateDedupUi();
        } else if (m_activeWorkspace->scannedFiles > 0U ||
                   m_activeWorkspace->scannedFolders > 0U) {
            m_scanPanel.showMessage(
                "Saved results loaded: " + std::to_string(m_activeWorkspace->duplicateFiles) +
                " duplicate files, " + std::to_string(m_activeWorkspace->duplicateFolders) +
                " duplicate folders.");
        }
    }
    scheduleWorkspaceRefresh();
    return false;
}

void MainWindow::stopAndJoinWorkspaceLoad() {
    m_workspaceLoadPollConnection.disconnect();
    if (m_workspaceLoadThread.joinable()) {
        m_workspaceLoadThread.join();
    }
    {
        std::lock_guard<std::mutex> lock(m_workspaceLoadMutex);
        m_workspaceLoadDone = false;
        m_workspaceLoadActive = false;
        m_workspaceLoadRecords.clear();
        m_workspaceLoadError.clear();
    }
    m_workspaceLoadLabel.set_visible(false);
}

void MainWindow::refreshWorkspaceList() {
    m_workspaceList = m_workspaces.list();
    {
        std::lock_guard<std::mutex> lock(m_workspaceSaveMutex);
        const auto mergeSnapshots = [this](const std::map<std::string, Workspace>& snapshots) {
            for (const auto& item : snapshots) {
                bool replaced = false;
                for (Workspace& workspace : m_workspaceList) {
                    if (workspace.id == item.first) {
                        workspace = item.second;
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) {
                    m_workspaceList.push_back(item.second);
                }
            }
        };
        mergeSnapshots(m_workspaceSaveInFlight);
        mergeSnapshots(m_workspaceSavePending);
    }
    std::sort(m_workspaceList.begin(), m_workspaceList.end(),
              [](const Workspace& left, const Workspace& right) {
                  if (left.lastUsedAt != right.lastUsedAt) {
                      return left.lastUsedAt > right.lastUsedAt;
                  }
                  if (left.createdAt != right.createdAt) {
                      return left.createdAt > right.createdAt;
                  }
                  return left.id > right.id;
              });

    std::string signature;
    for (const Workspace& workspace : m_workspaceList) {
        signature += workspace.id + '|' + workspace.name + '|' +
                     std::to_string(static_cast<int>(workspace.type)) + '|' +
                     std::to_string(workspace.lastUsedAt) + '|' +
                     std::to_string(workspace.folders.size()) + '|' +
                     workspaceMetaText(workspace) + '\n';
    }
    if (signature == m_workspaceListSignature &&
        m_workspaceRows.size() == m_workspaceList.size()) {
        const bool empty = m_workspaceList.empty();
        m_workspaceScroll.set_visible(!empty);
        m_workspaceEmptyLabel.set_visible(empty);
        m_workspaceExpander.set_visible(true);
        return;
    }
    m_workspaceListSignature = signature;

    for (WorkspaceRow& existing : m_workspaceRows) {
        if (existing.row != nullptr) {
            m_workspaceListBox.remove(*existing.row);
        }
    }
    m_workspaceRows.clear();

    using gui::addCssClass;

    for (const Workspace& workspace : m_workspaceList) {
        auto& row = gui::makeManaged<Gtk::ListBoxRow>();
        row.set_activatable(false);
        row.set_selectable(false);

        auto& content = gui::makeManaged<Gtk::Box>();
        content.set_orientation(gui::kOrientationHorizontal);
        content.set_spacing(6);
        content.set_margin_start(8);
        content.set_margin_end(8);
        content.set_margin_top(4);
        content.set_margin_bottom(4);

        auto& text = gui::makeManaged<Gtk::Box>();
        text.set_orientation(gui::kOrientationVertical);
        text.set_spacing(1);
        text.set_hexpand(true);

        auto& nameLabel = gui::makeManaged<Gtk::Label>();
        nameLabel.set_text(workspace.name);
        nameLabel.set_xalign(0.0F);
        nameLabel.set_ellipsize(gui::kEllipsizeMiddle);
        gui::addCssClass(nameLabel, "workspace-name");

        auto& metaLabel = gui::makeManaged<Gtk::Label>();
        metaLabel.set_text(workspaceMetaText(workspace));
        metaLabel.set_xalign(0.0F);
        metaLabel.set_line_wrap(true);
        metaLabel.set_max_width_chars(110);
        gui::addCssClass(metaLabel, "workspace-meta");

        gui::appendToBox(text, nameLabel);
        gui::appendToBox(text, metaLabel);

        const std::string idCopy = workspace.id;

        auto& exportButton = gui::makeManaged<Gtk::Button>();
        exportButton.set_label("Export");
        exportButton.set_valign(gui::kAlignCenter);
        gui::addCssClass(exportButton, "small-button");
        exportButton.signal_clicked().connect([this, idCopy] {
            runSafely("open export workspace dialog", m_logger,
                      [this, idCopy] { openExportWorkspaceDialog(idCopy); });
        });

        auto& continueButton = gui::makeManaged<Gtk::Button>();
        continueButton.set_label("Continue");
        continueButton.set_valign(gui::kAlignCenter);
        gui::addCssClass(continueButton, "small-button");
        continueButton.signal_clicked().connect([this, idCopy] {
            runSafely("continue workspace", m_logger,
                      [this, idCopy] { continueWorkspace(idCopy); });
        });

        auto& renameButton = gui::makeManaged<Gtk::Button>();
        renameButton.set_label("Rename");
        renameButton.set_valign(gui::kAlignCenter);
        gui::addCssClass(renameButton, "small-button");
        renameButton.signal_clicked().connect([this, idCopy] {
            runSafely("open rename workspace dialog", m_logger,
                      [this, idCopy] { renameWorkspace(idCopy); });
        });

        auto& deleteButton = gui::makeManaged<Gtk::Button>();
        deleteButton.set_label("Delete");
        deleteButton.set_valign(gui::kAlignCenter);
        gui::addCssClass(deleteButton, "small-button");
        gui::addCssClass(deleteButton, "danger-button");
        deleteButton.signal_clicked().connect([this, idCopy] {
            runSafely("delete workspace", m_logger,
                      [this, idCopy] { deleteWorkspace(idCopy); });
        });

        gui::appendToBox(content, text, true);
        gui::appendToBox(content, exportButton);
        gui::appendToBox(content, continueButton);
        gui::appendToBox(content, renameButton);
        gui::appendToBox(content, deleteButton);
        gui::setListBoxRowChild(row, content);
        m_workspaceListBox.append(row);
        m_workspaceRows.push_back(WorkspaceRow{&row, &nameLabel, &metaLabel, &continueButton,
                                               &renameButton, &deleteButton, workspace.id});
    }

    gui::showWidgetTree(m_workspaceListBox);
    gui::showWidgetTree(m_workspaceExpander);
    const bool isEmpty = m_workspaceList.empty();
    m_workspaceScroll.set_visible(!isEmpty);
    m_workspaceEmptyLabel.set_visible(isEmpty);
    m_workspaceExpander.set_visible(true);
}

void MainWindow::scheduleWorkspaceRefresh() {
    if (m_workspaceRefreshPending) {
        return;
    }
    m_workspaceRefreshPending = true;
    // Renaming or deleting a workspace happens inside a row button signal.
    // Rebuilding the list destroys that button, so wait for the signal to end.
    m_workspaceRefreshConnection = Glib::signal_idle().connect([this] {
        m_workspaceRefreshPending = false;
        runSafely("refresh workspace list", m_logger, [this] { refreshWorkspaceList(); });
        return false;
    });
}

void MainWindow::updateStartButton() {
    // Without a running search, Start search needs at least one folder. While
    // a search runs, the same button becomes Next and returns to the search
    // screen, even when all folders were removed.
    m_startButton.set_label(m_scanActive ? "Next" : "Start search");
    m_startButton.set_tooltip_text(m_scanActive ? "Go to the search screen"
                                                : "Start the duplicate search");
    m_startButton.set_sensitive(m_scanActive || !m_duplicateFolders.empty());
}

void MainWindow::applyFoldersToActiveScan() {
    if (!m_scanActive || !m_scanControl) {
        return;
    }
    m_scanControl->updateRoots(m_duplicateFolders.folders());
    m_logger.info("Updated search folders: " + std::to_string(m_duplicateFolders.size()) +
                  " folder(s)");
}

void MainWindow::onStartScan() {
    if (m_scanActive) {
        m_controller.openDuplicateSearch();
        return;
    }
    if (m_duplicateFolders.empty()) {
        m_scanPanel.showMessage("Add at least one folder before you start.");
        m_logger.info("Duplicate scan not started: no folders selected");
        return;
    }

    saveActiveWorkspace();
    if (!m_activeWorkspace || m_activeWorkspace->id.empty()) {
        static_cast<void>(ensureActiveWorkspace(WorkspaceType::DuplicateFiles));
    }
    if (m_activeWorkspace) {
        m_activeWorkspace->status = WorkspaceStatus::Running;
        queueWorkspaceSave(*m_activeWorkspace);
    }

    m_scanWorkspaceId = m_activeWorkspace ? m_activeWorkspace->id : std::string{};
    m_scanControl = std::make_unique<ScanControl>();
    m_scanControl->updateRoots(m_duplicateFolders.folders());
    {
        std::lock_guard<std::mutex> lock(m_scanMutex);
        m_scanProgress = ScanProgress{};
        m_scanProgress.phase = ScanPhase::Idle;
        for (const std::filesystem::path& folder : m_duplicateFolders.folders()) {
            m_scanProgress.rootCounts.push_back(RootCount{folder, 0U, 0U});
        }
        m_scanProgress.rootCount = m_scanProgress.rootCounts.size();
        m_scanResult.reset();
        m_scanError.clear();
        m_scanFinished = false;
    }
    m_scanActive = true;
    m_resultsIssues.set_text("");
    m_resultsIssues.set_visible(false);
    m_resultRoots.clear();
    m_resultRecords.clear();
    m_dedupState = DedupState{};
    m_dedupMessage.clear();
    m_resultsView.clear();
    updateDedupUi();
    updateStartButton();
    updateScanPanel();

    const std::vector<std::filesystem::path> folders = m_duplicateFolders.folders();
    ScanControl* control = m_scanControl.get();
    m_logger.info("Duplicate scan started in workspace '" + m_scanWorkspaceId + "' with " +
                  std::to_string(folders.size()) + " folder(s)");

    ScanOptions options;
    options.includeHiddenFiles = m_settings.includeHiddenFiles();
    options.skipSymlinksAndNetworkPaths = m_settings.skipSymlinksAndNetworkPaths();
    m_logger.info(std::string("Duplicate scan options: include hidden files ") +
                  (options.includeHiddenFiles ? "on" : "off") +
                  ", do not follow symbolic links and network paths " +
                  (options.skipSymlinksAndNetworkPaths ? "on" : "off"));

    m_scanThread = std::thread([this, folders, control, options] {
        try {
            DuplicateScanner scanner;
            ScanResult result = scanner.scan(
                folders, *control,
                [this](const ScanProgress& progress) {
                    std::lock_guard<std::mutex> lock(m_scanMutex);
                    m_scanProgress = progress;
                },
                options);
            std::lock_guard<std::mutex> lock(m_scanMutex);
            m_scanResult = std::make_unique<ScanResult>(std::move(result));
            m_scanFinished = true;
        } catch (const std::exception& exception) {
            std::lock_guard<std::mutex> lock(m_scanMutex);
            m_scanResult = std::make_unique<ScanResult>();
            m_scanResult->stopped = true;
            m_scanError = exception.what();
            m_scanFinished = true;
        } catch (...) {
            std::lock_guard<std::mutex> lock(m_scanMutex);
            m_scanResult = std::make_unique<ScanResult>();
            m_scanResult->stopped = true;
            m_scanError = "unknown scan error";
            m_scanFinished = true;
        }
    });

    m_scanPollConnection.disconnect();
    m_scanPollConnection = Glib::signal_timeout().connect(
        [this] {
            runSafely("update scan progress", m_logger, [this] { tickScan(); });
            return true;
        },
        kScanPollIntervalMs);

    // Starting a search is the step from the folder screen to the search
    // screen. Back returns to the folder screen while the search continues.
    m_controller.openDuplicateSearch();
}

void MainWindow::onPauseClicked() {
    if (!m_scanActive || !m_scanControl) {
        return;
    }
    if (m_scanControl->paused()) {
        m_scanControl->requestResume();
        m_logger.info("Duplicate scan resumed");
    } else {
        m_scanControl->requestPause();
        m_logger.info("Duplicate scan paused");
    }
    updateScanPanel();
}

void MainWindow::onStopClicked() {
    if (!m_scanActive || !m_scanControl) {
        return;
    }
    m_scanControl->requestStop();
    m_logger.info("Duplicate scan stop requested");
}

void MainWindow::updateScanPanel() {
    ScanProgress snapshot;
    {
        std::lock_guard<std::mutex> lock(m_scanMutex);
        snapshot = m_scanProgress;
    }
    if (m_scanControl) {
        snapshot.paused = m_scanControl->paused();
    }
    m_scanPanel.updateProgress(snapshot, m_scanActive);
}

void MainWindow::updateScanReport(const std::vector<ScanIssue>& issues) {
    if (issues.empty()) {
        m_scanReportText = "The search finished without issues.";
        m_resultIssues.clear();
        m_resultsIssues.set_text("");
        m_resultsIssues.set_visible(false);
        return;
    }
    std::size_t readOnly = 0U;
    std::size_t unreadable = 0U;
    std::size_t corrupt = 0U;
    for (const ScanIssue& issue : issues) {
        switch (issue.kind) {
        case ScanIssueKind::ReadOnly:
            ++readOnly;
            break;
        case ScanIssueKind::Unreadable:
            ++unreadable;
            break;
        case ScanIssueKind::Corrupt:
            ++corrupt;
            break;
        }
    }
    std::ostringstream message;
    message << "Search report: " << readOnly << " read-only, " << unreadable << " unreadable, "
            << corrupt << " corrupt item(s) found.";
    constexpr std::size_t kMaxListedIssues = 40U;
    const std::size_t listed = std::min(issues.size(), kMaxListedIssues);
    for (std::size_t index = 0U; index < listed; ++index) {
        const ScanIssue& issue = issues[index];
        const char* kindName = issue.kind == ScanIssueKind::ReadOnly
                                   ? "Read-only"
                                   : (issue.kind == ScanIssueKind::Unreadable ? "Unreadable"
                                                                              : "Corrupt");
        message << '\n' << kindName << ' ' << (issue.isDirectory ? "folder" : "file") << ": "
                << issue.path.string();
        if (!issue.detail.empty()) {
            message << " (" << issue.detail << ')';
        }
    }
    if (issues.size() > listed) {
        message << '\n' << "... and " << (issues.size() - listed)
                << " more item(s). See the log file.";
    }
    m_scanReportText = message.str();
    m_resultIssues = issues;
    m_resultsIssues.set_text("");
    m_resultsIssues.set_visible(false);

    const std::string summary = "Duplicate scan report: " + std::to_string(readOnly) +
                                " read-only, " + std::to_string(unreadable) + " unreadable, " +
                                std::to_string(corrupt) + " corrupt item(s)";
    m_logger.warning(summary);
    constexpr std::size_t kMaxLoggedIssues = 100U;
    const std::size_t logged = std::min(issues.size(), kMaxLoggedIssues);
    for (std::size_t index = 0U; index < logged; ++index) {
        const ScanIssue& issue = issues[index];
        m_logger.warning(std::string(scanIssueKindName(issue.kind)) + ' ' +
                         (issue.isDirectory ? "folder: " : "file: ") + issue.path.string() +
                         (issue.detail.empty() ? std::string() : " (" + issue.detail + ")"));
    }
}

void MainWindow::tickScan() {
    bool finished = false;
    ScanProgress snapshot;
    std::string error;
    {
        std::lock_guard<std::mutex> lock(m_scanMutex);
        finished = m_scanFinished;
        snapshot = m_scanProgress;
        error = m_scanError;
    }
    if (!finished) {
        if (m_scanControl) {
            snapshot.paused = m_scanControl->paused();
        }
        m_scanPanel.updateProgress(snapshot, m_scanActive);
        return;
    }
    finishScan();
}

void MainWindow::finishScan() {
    if (!m_scanActive && !m_scanThread.joinable()) {
        return;
    }
    m_scanPollConnection.disconnect();
    if (m_scanThread.joinable()) {
        m_scanThread.join();
    }

    std::unique_ptr<ScanResult> result;
    ScanProgress finalProgress;
    std::string error;
    {
        std::lock_guard<std::mutex> lock(m_scanMutex);
        if (m_scanResult) {
            result = std::make_unique<ScanResult>(*m_scanResult);
        }
        finalProgress = m_scanProgress;
        error = m_scanError;
    }

    m_scanActive = false;
    m_scanControl.reset();
    updateStartButton();
    if (result) {
        finalProgress.phase = result->stopped ? ScanPhase::Stopped : ScanPhase::Completed;
        finalProgress.itemsDone = finalProgress.itemsTotal;
        finalProgress.duplicateFiles = result->duplicateFiles;
        finalProgress.duplicateFolders = result->duplicateFolders;
    }
    m_scanPanel.updateProgress(finalProgress, false);
    if (result) {
        updateScanReport(result->issues);
    } else {
        updateScanReport({});
    }

    if (!error.empty()) {
        m_scanPanel.showMessage("Search failed: " + error);
        m_logger.error("Duplicate scan failed: " + error);
        scheduleWorkspaceRefresh();
        return;
    }
    if (!result) {
        return;
    }

    m_logger.info(std::string("Duplicate scan ") + (result->stopped ? "stopped" : "finished") +
                  ": files " + std::to_string(result->fileCount) + ", folders " +
                  std::to_string(result->folderCount) + ", duplicate files " +
                  std::to_string(result->duplicateFiles) + ", duplicate folders " +
                  std::to_string(result->duplicateFolders));

    runSafely("save scan results", m_logger, [this, &result] {
        Workspace updated;
        bool haveWorkspace = false;
        if (m_activeWorkspace && m_activeWorkspace->id == m_scanWorkspaceId) {
            updated = *m_activeWorkspace;
            haveWorkspace = true;
        } else {
            const auto workspace = m_workspaces.load(m_scanWorkspaceId);
            if (workspace) {
                updated = *workspace;
                haveWorkspace = true;
            }
        }
        if (!haveWorkspace) {
            return;
        }
        updated.status = result->stopped ? WorkspaceStatus::Stopped : WorkspaceStatus::Completed;
        updated.scannedFiles = result->fileCount;
        updated.scannedFolders = result->folderCount;
        updated.duplicateFiles = result->duplicateFiles;
        updated.duplicateFolders = result->duplicateFolders;
        updated.lastUsedAt = currentEpochSeconds();
        queueWorkspaceSave(updated);
        saveScanRecords(m_workspaces.scanFile(updated.id), result->records);
        m_dedupState = DedupState{};
        m_dedupMessage.clear();
        std::error_code dedupError;
        std::filesystem::remove(m_workspaces.dedupFile(updated.id), dedupError);
        if (m_activeWorkspace && m_activeWorkspace->id == updated.id) {
            m_activeWorkspace = updated;
        }
        m_logger.info("Saved scan results to workspace: " + m_workspaces.scanFile(updated.id).string());
    });

    // A completed search opens the results screen. A stopped search stays on
    // the search screen so the user can change folders and run again.
    if (!result->stopped) {
        std::vector<std::filesystem::path> resultRoots;
        for (const RootCount& count : finalProgress.rootCounts) {
            resultRoots.push_back(count.root);
        }
        if (resultRoots.empty()) {
            resultRoots = m_duplicateFolders.folders();
        }
        m_resultRoots = resultRoots;
        m_resultRecords = result->records;
        m_dedupState = DedupState{};
        m_dedupMessage.clear();
        runSafely("show duplicate results", m_logger, [this] {
            m_resultsView.setResults(m_resultRoots,
                                     filterMovedRecords(m_resultRecords, m_dedupState));
            updateDedupUi();
            m_controller.openDuplicateResults();
        });
    }
    scheduleWorkspaceRefresh();
}

void MainWindow::stopAndJoinScan() {
    if (!m_scanThread.joinable() && !m_scanActive) {
        return;
    }
    m_scanPollConnection.disconnect();
    if (m_scanControl) {
        m_scanControl->requestStop();
    }
    if (m_scanThread.joinable()) {
        m_scanThread.join();
    }
    if (m_scanActive) {
        finishScan();
    }
}

void MainWindow::onProceedClicked() {
    std::vector<std::string> errors;
    const std::vector<std::string> texts = m_sentenceInput.collectSourceTexts(&errors);
    if (texts.empty() && errors.empty()) {
        m_sentenceInput.showFeedback("Add a text file or paste text before you click Proceed.");
        m_logger.warning("Proceed clicked without unique sentence sources");
        return;
    }

    saveActiveWorkspace();
    if (m_activeWorkspace && m_activeWorkspace->id.empty()) {
        static_cast<void>(ensureActiveWorkspace(WorkspaceType::UniqueSentences));
    }
    m_uniqueSentences = collectUniqueSentences(texts);
    std::ostringstream display;
    for (const std::string& sentence : m_uniqueSentences) {
        display << sentence << '\n';
    }
    m_uniqueResultView.get_buffer()->set_text(display.str());
    m_uniqueResultsSummary.set_text(
        std::to_string(m_uniqueSentences.size()) +
        (m_uniqueSentences.size() == 1U ? " unique sentence." : " unique sentences."));

    if (!errors.empty()) {
        std::ostringstream message;
        message << "Some text files could not be read:";
        for (const std::string& error : errors) {
            message << '\n' << error;
        }
        m_uniqueResultsErrors.set_text(message.str());
        m_uniqueResultsErrors.set_visible(true);
    } else {
        m_uniqueResultsErrors.set_text("");
        m_uniqueResultsErrors.set_visible(false);
    }
    m_downloadFeedback.set_text("");
    m_downloadFeedback.set_visible(false);

    m_logger.info("Collected " + std::to_string(m_uniqueSentences.size()) +
                  " unique sentences from " + std::to_string(texts.size()) + " source(s)");
    m_controller.openUniqueSentencesResults();
}

void MainWindow::openDownloadDialog() {
    m_downloadDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Download unique sentences", gui::kFileChooserSave);
    m_downloadDialog->set_modal(true);
    m_downloadDialog->set_do_overwrite_confirmation(true);
    m_downloadDialog->set_current_name("unique-sentences.txt");
    styleModalCloseButton(m_downloadDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_downloadDialog->add_button("Download", Gtk::RESPONSE_ACCEPT);
    m_downloadDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_downloadDialog->signal_response().connect(
        [this](int responseId) { onDownloadDialogResponse(responseId); });
    m_logger.info("Download sentences dialog opened");
    gui::showDialog(*m_downloadDialog);
}

void MainWindow::onDownloadDialogResponse(int responseId) {
    if (!m_downloadDialog) {
        return;
    }
    gui::hideWindow(*m_downloadDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Download sentences cancelled");
        return;
    }

    std::filesystem::path file;
#if DUPLI_GTKMM_MAJOR >= 4
    const auto chosen = m_downloadDialog->get_file();
    if (chosen) {
        file = std::filesystem::path(chosen->get_path());
    }
#else
    const std::string filename = m_downloadDialog->get_filename();
    if (!filename.empty()) {
        file = std::filesystem::path(filename);
    }
#endif
    if (file.empty()) {
        m_downloadFeedback.set_text("No file was selected.");
        m_downloadFeedback.set_visible(true);
        return;
    }

    std::string error;
    if (!saveSentencesToFile(file, m_uniqueSentences, error)) {
        m_downloadFeedback.set_text("Could not save sentences: " + error);
        m_downloadFeedback.set_visible(true);
        m_logger.warning("Could not save unique sentences to " + file.string() + ": " + error);
        return;
    }
    m_downloadFeedback.set_text("Downloaded " + std::to_string(m_uniqueSentences.size()) +
                                " sentences to " + file.string());
    m_downloadFeedback.set_visible(true);
    m_logger.info("Downloaded " + std::to_string(m_uniqueSentences.size()) +
                  " unique sentences to " + file.string());
}

void MainWindow::openPreviewDialog() {
    m_previewDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Choose an image or video", Gtk::FILE_CHOOSER_ACTION_OPEN);
    m_previewDialog->set_modal(true);
    styleModalCloseButton(m_previewDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_previewDialog->add_button("Preview", Gtk::RESPONSE_ACCEPT);
    m_previewDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_previewDialog->signal_response().connect(
        [this](int responseId) { onPreviewDialogResponse(responseId); });
    m_logger.info("Media preview browser opened");
    gui::showDialog(*m_previewDialog);
}

void MainWindow::onPreviewDialogResponse(int responseId) {
    if (!m_previewDialog) {
        return;
    }
    gui::hideWindow(*m_previewDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        return;
    }
    std::filesystem::path file;
#if DUPLI_GTKMM_MAJOR >= 4
    const auto selected = m_previewDialog->get_file();
    if (selected) {
        const std::string path = selected->get_path();
        if (!path.empty()) {
            file = path;
        }
    }
#else
    const std::string filename = m_previewDialog->get_filename();
    if (!filename.empty()) {
        file = filename;
    }
#endif
    if (file.empty()) {
        m_previewInfo.set_text("No file was selected.");
        return;
    }
    runSafely("load media preview", m_logger, [this, file] { showPreview(file); });
}

void MainWindow::showPreview(const std::filesystem::path& file) {
    const MediaPreview preview = loadMediaPreview(file, 560);
    if (!preview.ok) {
        m_previewInfo.set_text("Preview failed: " + preview.error);
        m_logger.warning("Preview failed for " + file.string() + ": " + preview.error);
        return;
    }

    auto pixbuf = Gdk::Pixbuf::create_from_data(
        preview.rgb.data(), Gdk::COLORSPACE_RGB, false, 8, preview.width, preview.height,
        preview.width * 3);
    if (!pixbuf) {
        m_previewInfo.set_text("Preview failed: cannot create the image buffer.");
        return;
    }
    const auto owned = pixbuf->copy();
#if DUPLI_GTKMM_MAJOR >= 4
    m_previewImage.set_pixbuf(owned);
#else
    m_previewImage.set(owned);
#endif
    m_previewInfo.set_text(
        std::string(preview.isVideo ? "Video first frame" : "Image") + ": " +
        std::to_string(preview.sourceWidth) + " x " + std::to_string(preview.sourceHeight) +
        " (preview " + std::to_string(preview.width) + " x " +
        std::to_string(preview.height) + ")");
    gui::showWidgetTree(m_previewImage);
    m_logger.info("Preview shown for " + file.string());
}

void MainWindow::clearDedupDialogPointers() {
    m_dedupPrimaryCombo = nullptr;
    m_dedupSegregationEntry = nullptr;
    m_dedupDuplicatesRadio = nullptr;
    m_dedupUniqueSegregationRadio = nullptr;
    m_dedupUniquePrimaryRadio = nullptr;
    m_dedupWithinCheck = nullptr;
    m_dedupDialogFeedback = nullptr;
}

std::vector<std::filesystem::path> MainWindow::dedupRoots() const {
    if (!m_resultRoots.empty()) {
        return m_resultRoots;
    }
    return m_duplicateFolders.folders();
}

std::string MainWindow::autoSegregationPath(const std::filesystem::path& primary) const {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32]{};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &local);
    const std::filesystem::path base =
        (primary.empty() ? std::filesystem::path(".") : primary) /
        ("segregated_" + std::string(stamp));
    std::filesystem::path candidate = base;
    std::error_code error;
    for (int attempt = 1; attempt < 10000; ++attempt) {
        if (!std::filesystem::exists(candidate, error) && !error) {
            break;
        }
        candidate = base.string() + "_" + std::to_string(attempt);
        error.clear();
    }
    return candidate.lexically_normal().string();
}

void MainWindow::updateDedupUi() {
    const bool onResults =
        m_controller.currentPage() == Page::DuplicateResults && !m_resultRoots.empty();
    m_dedupButton.set_visible(onResults);
    m_undoDedupButton.set_visible(onResults && m_dedupState.hasHistory());
    m_undoDedupButton.set_sensitive(m_dedupState.hasHistory());
    m_dedupNowButton.set_visible(onResults);
    // De-duplication messages go to the Report, not to an inline status line.
    m_dedupStatus.set_text("");
    m_dedupStatus.set_visible(false);
}

void MainWindow::appendReportEntry(const std::string& entry) {
    if (entry.empty()) {
        return;
    }
    m_reportEntries.push_back(entry);
    m_logger.info("Report entry: " + entry);
}

void MainWindow::setDedupDialogFeedback(const std::string& message) {
    if (m_dedupDialogFeedback == nullptr) {
        return;
    }
    m_dedupDialogFeedback->set_text(message);
    m_dedupDialogFeedback->set_visible(true);
    if (m_dedupDialog) {
        gui::showWidgetTree(*m_dedupDialogFeedback);
    }
}

void MainWindow::updateDedupDialogMode() {
    // Every de-duplication type uses the primary folder, the segregation folder
    // and the within-folder checkbox.
}

void MainWindow::updateDedupDefaultSegregation() {
    if (!m_dedupSegregationAuto || m_dedupSegregationEntry == nullptr ||
        m_dedupPrimaryCombo == nullptr) {
        return;
    }
    const std::string primaryText =
        trimmedPathText(m_dedupPrimaryCombo->get_active_text().raw());
    m_dedupUpdating = true;
    m_dedupSegregationEntry->set_text(autoSegregationPath(primaryText));
    m_dedupUpdating = false;
}

void MainWindow::onDedupModeChanged() {
    if (m_dedupUpdating) {
        return;
    }
    updateDedupDialogMode();
    applyDedupImmediate();
}

void MainWindow::onDedupWithinToggled() {
    if (m_dedupUpdating) {
        return;
    }
    applyDedupImmediate();
}

void MainWindow::onDedupSegregationActivated() {
    if (m_dedupUpdating) {
        return;
    }
    m_dedupSegregationAuto = false;
    applyDedupImmediate();
}

void MainWindow::onDedupPrimaryChanged() {
    if (m_dedupUpdating || m_dedupPrimaryCombo == nullptr) {
        return;
    }
    const std::string primaryText =
        trimmedPathText(m_dedupPrimaryCombo->get_active_text().raw());
    if (!primaryText.empty()) {
        m_dedupLastPrimary = primaryText;
    }
    updateDedupDefaultSegregation();
    applyDedupImmediate();
}

void MainWindow::showDedupHelpDialog() {
    if (m_dedupHelpDialog) {
        gui::hideWindow(*m_dedupHelpDialog);
        m_dedupHelpDialog.reset();
    }
    m_dedupHelpDialog = makeModalDialog(*this, "De-duplication help");
    m_dedupHelpDialog->set_default_size(640, 520);
    if (Gtk::Button* closeButton = m_dedupHelpDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_dedupHelpDialog->signal_response().connect([this](int) {
        if (m_dedupHelpDialog) {
            gui::hideWindow(*m_dedupHelpDialog);
        }
    });
    Gtk::Box* content = m_dedupHelpDialog->get_content_area();
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    scroll.set_overlay_scrolling(false);
    scroll.set_hexpand(true);
    scroll.set_vexpand(true);
    auto& text = gui::makeManaged<Gtk::Label>();
    text.set_text(
        "De-duplication type: choose how the app moves files. Assume you selected folder A, "
        "folder B and folder C.\n\n"
        "The checkbox \"Perform de-duplication within each selected folder too\" is selected "
        "by default. When it is selected, a file in one subfolder of folder A and copies of "
        "it in another subfolder of folder A count as duplicates: the first file stays and "
        "the other copies are duplicates. When it is not selected, duplicates inside the "
        "same selected folder are not used; only exact matches in other selected folders "
        "count as duplicates.\n\n"
        "1. Move duplicate files and folders to the segregation folder: the primary folder "
        "keeps the originals. Copies in folder B and folder C move to the segregation "
        "folder. The subfolder hierarchy is copied into the segregation folder first, for "
        "example folder B/subfolder2/subfolder1/ before the file moves into it. If the "
        "within-folder checkbox is selected, extra copies inside folder A also move to the "
        "segregation folder.\n\n"
        "2. Move all unique files to the segregation folder and keep the folder structure: "
        "unique files in folder A move to the segregation folder, then the files that are "
        "not duplicates in folder B and folder C also move there. The original folder "
        "hierarchy is kept. With the within-folder checkbox selected, duplicates inside "
        "folder A are ignored for the unique test.\n\n"
        "3. Move unique files from a folder to a folder in the primary folder: unique files "
        "from folder B and folder C merge into the matching folders in folder A. If folder "
        "B has subfolder1/file4 and folder A has subfolder1 with duplicate copies of the "
        "other files, file4 moves into folder A/subfolder1. If the within-folder checkbox "
        "is selected, duplicates inside folder A move to the segregation folder.\n\n"
        "Before moving, the app checks write access, free space (including the space for "
        "new folders) and move permissions. If a move is needed across file systems, the "
        "file is copied, the BLAKE3 hash is checked, and only then is the original deleted. "
        "At the end, a modal lists items that could not move, with a View button to open "
        "the folder.");
    text.set_xalign(0.0F);
    text.set_line_wrap(true);
    text.set_max_width_chars(86);
    text.set_valign(gui::kAlignStart);
    gui::addCssClass(text, "dedup-hint");
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(text);
#else
    scroll.add(text);
#endif
    gui::appendToBox(*content, scroll, true);
    gui::showDialog(*m_dedupHelpDialog);
    gui::showWidgetTree(*m_dedupHelpDialog);
}

void MainWindow::showIssuesDialog(
    const std::string& title,
    const std::vector<std::pair<std::filesystem::path, std::string>>& issues, bool severe) {
    if (m_issuesDialog) {
        gui::hideWindow(*m_issuesDialog);
        m_issuesDialog.reset();
    }
    m_issuesDialog = makeModalDialog(*this, title);
    m_issuesDialog->set_default_size(680, -1);
    if (Gtk::Button* closeButton = m_issuesDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_issuesDialog->signal_response().connect([this](int) {
        if (m_issuesDialog) {
            gui::hideWindow(*m_issuesDialog);
        }
    });
    Gtk::Box* content = m_issuesDialog->get_content_area();
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& heading = gui::makeManaged<Gtk::Label>();
    heading.set_text(std::to_string(issues.size()) +
                     (issues.size() == 1U ? " issue needs your attention." : " issues need your attention."));
    heading.set_xalign(0.0F);
    gui::addCssClass(heading, severe ? "issue-severe" : "issue-warning");
    gui::appendToBox(*content, heading);

    auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    scroll.set_overlay_scrolling(false);
    scroll.set_hexpand(true);
    scroll.set_vexpand(true);
    scroll.set_min_content_height(120);
    auto& list = gui::makeManaged<Gtk::Box>();
    list.set_orientation(gui::kOrientationVertical);
    list.set_spacing(4);
    for (const auto& issue : issues) {
        auto& row = gui::makeManaged<Gtk::Box>();
        row.set_orientation(gui::kOrientationHorizontal);
        row.set_spacing(4);
        auto& texts = gui::makeManaged<Gtk::Box>();
        texts.set_orientation(gui::kOrientationVertical);
        texts.set_spacing(1);
        texts.set_hexpand(true);
        auto& pathLabel = gui::makeManaged<Gtk::Label>();
        pathLabel.set_text(issue.first.string());
        pathLabel.set_xalign(0.0F);
        pathLabel.set_line_wrap(true);
        pathLabel.set_max_width_chars(70);
        gui::addCssClass(pathLabel, severe ? "issue-severe" : "issue-warning");
        auto& reasonLabel = gui::makeManaged<Gtk::Label>();
        reasonLabel.set_text(issue.second);
        reasonLabel.set_xalign(0.0F);
        reasonLabel.set_line_wrap(true);
        reasonLabel.set_max_width_chars(70);
        gui::addCssClass(reasonLabel, "dedup-hint");
        gui::appendToBox(texts, pathLabel);
        gui::appendToBox(texts, reasonLabel);
        gui::appendToBox(row, texts, true);
        auto& viewButton = gui::makeManaged<Gtk::Button>();
        viewButton.set_label("View");
        gui::addCssClass(viewButton, "thin-button");
        viewButton.set_tooltip_text("Open this folder in the file manager");
        const std::filesystem::path folder =
            std::filesystem::is_directory(issue.first)
                ? issue.first
                : issue.first.parent_path();
        viewButton.signal_clicked().connect([this, folder] {
            runSafely("open issue folder", m_logger, [this, folder] {
                if (folder.empty()) {
                    return;
                }
                const std::string uri = Glib::filename_to_uri(folder.string()).raw();
                if (!Gio::AppInfo::launch_default_for_uri(uri)) {
                    m_logger.warning("No default file manager opened folder: " +
                                     folder.string());
                }
            });
        });
        gui::appendToBox(row, viewButton);
        gui::appendToBox(list, row);
    }
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(list);
#else
    scroll.add(list);
#endif
    gui::appendToBox(*content, scroll, true);
    gui::showDialog(*m_issuesDialog);
    gui::showWidgetTree(*m_issuesDialog);
}

void MainWindow::openDedupDialog() {
    const std::vector<std::filesystem::path> roots = dedupRoots();
    if (roots.empty()) {
        m_logger.warning("De-duplication settings not opened: there are no result folders");
        return;
    }
    if (m_dedupDialog) {
        gui::hideWindow(*m_dedupDialog);
        m_dedupDialog.reset();
        clearDedupDialogPointers();
    }

    using gui::addCssClass;
    using gui::appendToBox;

    m_dedupUpdating = true;
    m_dedupDialog = makeModalDialog(*this, "De-duplication settings");
    gui::addCssClass(*m_dedupDialog, "dedup-dialog");
    m_dedupDialog->set_default_size(620, -1);
    if (Gtk::Button* closeButton = m_dedupDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_dedupDialog->signal_response().connect(
        [this](int responseId) { onDedupDialogResponse(responseId); });

    Gtk::Box* content = m_dedupDialog->get_content_area();
    gui::addCssClass(*content, "dedup-dialog-content");
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& heading = gui::makeManaged<Gtk::Label>();
    heading.set_text(
        "Changes are applied at once. The workspace keeps each action and you can undo it.");
    heading.set_xalign(0.0F);
    heading.set_line_wrap(true);
    heading.set_max_width_chars(80);
    gui::addCssClass(heading, "dedup-hint");
    appendToBox(*content, heading);

    // De-duplication type with a help icon button.
    auto& modeRow = gui::makeManaged<Gtk::Box>();
    modeRow.set_orientation(gui::kOrientationHorizontal);
    modeRow.set_spacing(4);
    auto& modeLabel = gui::makeManaged<Gtk::Label>();
    modeLabel.set_text("De-duplication type");
    modeLabel.set_xalign(0.0F);
    gui::addCssClass(modeLabel, "settings-section-title");
    auto& helpButton = gui::makeManaged<Gtk::Button>();
    helpButton.set_label("?");
    helpButton.set_tooltip_text("Explain how each de-duplication type works");
    gui::addCssClass(helpButton, "small-button");
    helpButton.signal_clicked().connect([this] {
        runSafely("show de-duplication help", m_logger, [this] { showDedupHelpDialog(); });
    });
    appendToBox(modeRow, modeLabel, true);
    appendToBox(modeRow, helpButton);
    appendToBox(*content, modeRow);

    auto& duplicatesRadio = gui::makeManaged<Gtk::RadioButton>();
    duplicatesRadio.set_label("Move duplicate files and folders to the segregation folder");
    auto& uniqueSegregationRadio = gui::makeManaged<Gtk::RadioButton>();
    uniqueSegregationRadio.set_label(
        "Move all unique files to the segregation folder and keep the folder structure");
    auto& uniquePrimaryRadio = gui::makeManaged<Gtk::RadioButton>();
    uniquePrimaryRadio.set_label(
        "Move unique files from a folder to a folder in the primary folder");
    auto modeGroup = duplicatesRadio.get_group();
    uniqueSegregationRadio.set_group(modeGroup);
    uniquePrimaryRadio.set_group(modeGroup);
    if (m_dedupState.mode == DedupMode::MoveUniqueToSegregation) {
        uniqueSegregationRadio.set_active(true);
    } else if (m_dedupState.mode == DedupMode::MoveUniqueToPrimary) {
        uniquePrimaryRadio.set_active(true);
    } else {
        duplicatesRadio.set_active(true);
    }
    m_dedupDuplicatesRadio = &duplicatesRadio;
    m_dedupUniqueSegregationRadio = &uniqueSegregationRadio;
    m_dedupUniquePrimaryRadio = &uniquePrimaryRadio;
    appendToBox(*content, duplicatesRadio);
    appendToBox(*content, uniqueSegregationRadio);
    appendToBox(*content, uniquePrimaryRadio);

    auto& primaryLabel = gui::makeManaged<Gtk::Label>();
    primaryLabel.set_text("Primary folder (keeps the original copies)");
    primaryLabel.set_xalign(0.0F);
    gui::addCssClass(primaryLabel, "settings-section-title");
    appendToBox(*content, primaryLabel);

    auto& primaryCombo = gui::makeManaged<Gtk::ComboBoxText>();
    std::size_t primaryIndex = 0U;
    const std::string statePrimary = m_dedupState.primaryFolder.lexically_normal().string();
    for (std::size_t index = 0U; index < roots.size(); ++index) {
        primaryCombo.append(roots[index].string());
        if (!statePrimary.empty() && roots[index].lexically_normal().string() == statePrimary) {
            primaryIndex = index;
        }
    }
    primaryCombo.set_active(primaryIndex);
    appendToBox(*content, primaryCombo);
    m_dedupPrimaryCombo = &primaryCombo;
    m_dedupLastPrimary = roots[primaryIndex];

    auto& segregationLabel = gui::makeManaged<Gtk::Label>();
    segregationLabel.set_text(
        "Segregation folder (duplicate files or unique files move here)");
    segregationLabel.set_xalign(0.0F);
    gui::addCssClass(segregationLabel, "settings-section-title");
    appendToBox(*content, segregationLabel);

    auto& segregationRow = gui::makeManaged<Gtk::Box>();
    segregationRow.set_orientation(gui::kOrientationHorizontal);
    segregationRow.set_spacing(4);
    auto& segregationEntry = gui::makeManaged<Gtk::Entry>();
    segregationEntry.set_hexpand(true);
    segregationEntry.set_placeholder_text("Type a folder path, or use Browse or Create folder");
    if (m_dedupState.segregationFolder.empty()) {
        m_dedupSegregationAuto = true;
        segregationEntry.set_text(autoSegregationPath(roots[primaryIndex]));
    } else {
        m_dedupSegregationAuto = false;
        segregationEntry.set_text(m_dedupState.segregationFolder.string());
    }
    m_dedupSegregationEntry = &segregationEntry;
    auto& segregationBrowse = gui::makeManaged<Gtk::Button>();
    segregationBrowse.set_label("Browse...");
    gui::addCssClass(segregationBrowse, "small-button");
    segregationBrowse.signal_clicked().connect([this] {
        runSafely("browse for the segregation folder", m_logger,
                  [this] { onDedupBrowseClicked(true); });
    });
    auto& segregationCreate = gui::makeManaged<Gtk::Button>();
    segregationCreate.set_label("Create folder");
    gui::addCssClass(segregationCreate, "small-button");
    segregationCreate.signal_clicked().connect([this] {
        runSafely("create the segregation folder", m_logger,
                  [this] { onDedupCreateFolderClicked(); });
    });
    appendToBox(segregationRow, segregationEntry, true);
    appendToBox(segregationRow, segregationBrowse);
    appendToBox(segregationRow, segregationCreate);
    appendToBox(*content, segregationRow);

    auto& withinCheck = gui::makeManaged<Gtk::CheckButton>();
    withinCheck.set_label("Perform de-duplication within each selected folder too");
    withinCheck.set_active(m_dedupState.withinEachSelectedFolder);
    gui::addCssClass(withinCheck, "settings-check");
    appendToBox(*content, withinCheck);
    m_dedupWithinCheck = &withinCheck;

    auto& feedback = gui::makeManaged<Gtk::Label>();
    feedback.set_xalign(0.0F);
    feedback.set_line_wrap(true);
    feedback.set_max_width_chars(80);
    gui::addCssClass(feedback, "dedup-feedback");
    appendToBox(*content, feedback);
    m_dedupDialogFeedback = &feedback;
    gui::setInitiallyHidden(feedback);

    m_dedupUpdating = false;

    primaryCombo.signal_changed().connect([this] {
        runSafely("change primary folder", m_logger, [this] { onDedupPrimaryChanged(); });
    });
    segregationEntry.signal_changed().connect([this] {
        if (!m_dedupUpdating) {
            m_dedupSegregationAuto = false;
        }
    });
    segregationEntry.signal_activate().connect([this] {
        runSafely("apply segregation folder", m_logger, [this] { onDedupSegregationActivated(); });
    });
    duplicatesRadio.signal_toggled().connect([this] {
        if (m_dedupDuplicatesRadio != nullptr && m_dedupDuplicatesRadio->get_active()) {
            runSafely("change de-duplication type", m_logger, [this] { onDedupModeChanged(); });
        }
    });
    uniqueSegregationRadio.signal_toggled().connect([this] {
        if (m_dedupUniqueSegregationRadio != nullptr &&
            m_dedupUniqueSegregationRadio->get_active()) {
            runSafely("change de-duplication type", m_logger, [this] { onDedupModeChanged(); });
        }
    });
    uniquePrimaryRadio.signal_toggled().connect([this] {
        if (m_dedupUniquePrimaryRadio != nullptr && m_dedupUniquePrimaryRadio->get_active()) {
            runSafely("change de-duplication type", m_logger, [this] { onDedupModeChanged(); });
        }
    });
    withinCheck.signal_toggled().connect([this] {
        runSafely("change within-folder option", m_logger, [this] { onDedupWithinToggled(); });
    });

    gui::showDialog(*m_dedupDialog);
    gui::showWidgetTree(*m_dedupDialog);
    m_logger.info("De-duplication settings dialog opened");
}

void MainWindow::onDedupDialogResponse(int responseId) {
    if (!m_dedupDialog) {
        return;
    }
    static_cast<void>(responseId);
    gui::hideWindow(*m_dedupDialog);
    clearDedupDialogPointers();
    m_dedupDialog.reset();
    m_logger.info("De-duplication settings dialog closed");
}

void MainWindow::onDedupBrowseClicked(bool forSegregation) {
    m_dedupFolderTargetIsSegregation = forSegregation;
    const char* title = forSegregation ? "Choose segregation folder"
                                       : "Choose destination folder in the primary folder";
    m_dedupFolderDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, title, gui::kFileChooserSelectFolder);
    m_dedupFolderDialog->set_modal(true);
    if (Gtk::Button* cancelButton =
            m_dedupFolderDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL)) {
        styleModalCloseButton(cancelButton);
    }
    m_dedupFolderDialog->add_button("Choose", Gtk::RESPONSE_ACCEPT);
    m_dedupFolderDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_dedupFolderDialog->signal_response().connect(
        [this](int responseId) { onDedupFolderDialogResponse(responseId); });
    gui::showDialog(*m_dedupFolderDialog);
}

void MainWindow::onDedupFolderDialogResponse(int responseId) {
    if (!m_dedupFolderDialog) {
        return;
    }
    gui::hideWindow(*m_dedupFolderDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        return;
    }
    std::filesystem::path folder;
#if DUPLI_GTKMM_MAJOR >= 4
    const auto chosen = m_dedupFolderDialog->get_file();
    if (chosen) {
        const std::string path = chosen->get_path();
        if (!path.empty()) {
            folder = path;
        }
    }
#else
    const std::string filename = m_dedupFolderDialog->get_filename();
    if (!filename.empty()) {
        folder = filename;
    }
#endif
    if (folder.empty()) {
        return;
    }
    if (m_dedupFolderTargetIsSegregation && m_dedupSegregationEntry != nullptr) {
        m_dedupUpdating = true;
        m_dedupSegregationEntry->set_text(folder.lexically_normal().string());
        m_dedupUpdating = false;
        m_dedupSegregationAuto = false;
        runSafely("apply segregation folder", m_logger, [this] { applyDedupImmediate(); });
    }
}

void MainWindow::onDedupCreateFolderClicked() {
    if (m_dedupSegregationEntry == nullptr) {
        return;
    }
    const std::string text = trimmedPathText(m_dedupSegregationEntry->get_text().raw());
    if (text.empty()) {
        setDedupDialogFeedback("Type the path of the segregation folder first.");
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(text, error);
    if (error) {
        setDedupDialogFeedback("Cannot create folder " + text + ": " + error.message());
        m_logger.warning("Cannot create segregation folder " + text + ": " + error.message());
        return;
    }
    const std::string clean = std::filesystem::path(text).lexically_normal().string();
    m_dedupUpdating = true;
    m_dedupSegregationEntry->set_text(clean);
    m_dedupUpdating = false;
    m_dedupSegregationAuto = false;
    setDedupDialogFeedback("Segregation folder is ready: " + clean);
    m_logger.info("Created segregation folder: " + clean);
    runSafely("apply segregation folder", m_logger, [this] { applyDedupImmediate(); });
}

void MainWindow::applyDedupRequest(const DedupRequest& request) {
    std::vector<ScanRecord> visible = filterMovedRecords(m_resultRecords, m_dedupState);
    const std::vector<std::string> excludedList = m_resultsView.excludedHashHex();
    if (!excludedList.empty()) {
        const std::unordered_set<std::string> excluded(excludedList.begin(), excludedList.end());
        visible.erase(std::remove_if(visible.begin(), visible.end(),
                                     [&excluded](const ScanRecord& record) {
                                         return !record.isDirectory &&
                                                excluded.count(
                                                    Blake3Hasher::toHex(record.hash)) > 0U;
                                     }),
                      visible.end());
    }

    DedupRequest effectiveRequest = request;
    effectiveRequest.atomicFolderMoves = m_resultsView.selectedAtomicFolderMoves();
    DedupResult result = applyDeduplication(effectiveRequest, visible, m_dedupState);
    if (!result.ok) {
        m_dedupMessage = result.error;
        appendReportEntry("De-duplication stopped: " + result.error);
        setDedupDialogFeedback(result.error);
        m_logger.warning("De-duplication not applied: " + result.error);
        updateDedupUi();
        showIssuesDialog("De-duplication stopped",
                         {{request.primaryFolder.empty() ? request.segregationFolder
                                                        : request.primaryFolder,
                           result.error}},
                         true);
        return;
    }
    for (const std::string& failure : result.failures) {
        m_logger.warning("De-duplication item failed: " + failure);
    }
    std::ostringstream message;
    if (result.movedItems() == 0U) {
        message << "No matching items were found for this de-duplication.";
    } else {
        message << "Moved " << result.movedFiles << " file(s) and " << result.movedFolders
                << " folder(s) for: " << dedupModeName(request.mode) << ".";
    }
    if (result.protectedAtomicFiles > 0U) {
        message << " Kept " << result.protectedAtomicFiles
                << " duplicate file(s) in protected folders. No file moved out of a "
                   "protected folder.";
    }
    if (m_resultsView.atomicUnitCount() > 0U) {
        if (effectiveRequest.atomicFolderMoves.empty()) {
            message << " Protected folders were left in place because no whole-folder move "
                       "was ticked.";
        } else {
            message << " Moved " << effectiveRequest.atomicFolderMoves.size()
                    << " protected folder(s) as complete units.";
        }
    }
    if (!result.failures.empty()) {
        message << " " << result.failures.size() << " item(s) could not be moved. See the log.";
    }
    m_dedupMessage = message.str();
    appendReportEntry("De-duplication now: " + m_dedupMessage);
    if (m_activeWorkspace && !m_activeWorkspace->id.empty()) {
        saveDedupState(m_workspaces.dedupFile(m_activeWorkspace->id), m_dedupState);
    }
    m_logger.info("De-duplication applied: mode " +
                  std::string(dedupModeId(request.mode)) + ", moved " +
                  std::to_string(result.movedFiles) + " file(s) and " +
                  std::to_string(result.movedFolders) + " folder(s), failures " +
                  std::to_string(result.failures.size()));
    setDedupDialogFeedback(m_dedupMessage);
    if (!result.failures.empty()) {
        std::vector<std::pair<std::filesystem::path, std::string>> issues;
        for (const std::string& failure : result.failures) {
            const std::size_t separator = failure.find(": ");
            if (separator == std::string::npos) {
                issues.emplace_back(std::filesystem::path(failure), "could not be moved");
            } else {
                issues.emplace_back(std::filesystem::path(failure.substr(0U, separator)),
                                    failure.substr(separator + 2U));
            }
        }
        showIssuesDialog("Items that could not be moved", issues, false);
    }
    refreshDedupResults();
}

void MainWindow::applyDedupImmediate() {
    if (m_dedupUpdating || m_dedupPrimaryCombo == nullptr || m_dedupSegregationEntry == nullptr) {
        return;
    }
    DedupRequest request;
    if (m_dedupUniquePrimaryRadio != nullptr && m_dedupUniquePrimaryRadio->get_active()) {
        request.mode = DedupMode::MoveUniqueToPrimary;
    } else if (m_dedupUniqueSegregationRadio != nullptr &&
               m_dedupUniqueSegregationRadio->get_active()) {
        request.mode = DedupMode::MoveUniqueToSegregation;
    } else {
        request.mode = DedupMode::MoveDuplicates;
    }
    request.primaryFolder = trimmedPathText(m_dedupPrimaryCombo->get_active_text().raw());
    request.segregationFolder = trimmedPathText(m_dedupSegregationEntry->get_text().raw());
    request.withinEachSelectedFolder = m_dedupWithinCheck == nullptr ||
                                       m_dedupWithinCheck->get_active();
    const bool needsSegregation =
        request.mode == DedupMode::MoveDuplicates ||
        request.mode == DedupMode::MoveUniqueToSegregation ||
        (request.mode == DedupMode::MoveUniqueToPrimary && request.withinEachSelectedFolder);
    if (needsSegregation && request.segregationFolder.empty()) {
        if (request.primaryFolder.empty()) {
            setDedupDialogFeedback("Choose a primary folder first.");
            return;
        }
        request.segregationFolder = autoSegregationPath(request.primaryFolder);
        m_dedupUpdating = true;
        m_dedupSegregationEntry->set_text(request.segregationFolder.string());
        m_dedupUpdating = false;
        m_dedupSegregationAuto = true;
    }
    applyDedupRequest(request);
}

void MainWindow::onRunDedupNowClicked() {
    const std::vector<std::filesystem::path> roots = dedupRoots();
    if (roots.empty()) {
        return;
    }
    DedupRequest request;
    request.mode = m_dedupState.mode;
    request.primaryFolder = m_dedupState.primaryFolder.empty()
                                ? roots.front()
                                : m_dedupState.primaryFolder;
    request.segregationFolder = m_dedupState.segregationFolder.empty()
                                    ? std::filesystem::path(
                                          autoSegregationPath(request.primaryFolder))
                                    : m_dedupState.segregationFolder;
    request.withinEachSelectedFolder = m_dedupState.withinEachSelectedFolder;
    runSafely("run de-duplication now", m_logger, [this, request] {
        applyDedupRequest(request);
    });
}

void MainWindow::onUndoDedupClicked() {
    runSafely("undo de-duplication", m_logger, [this] {
        DedupResult result = undoLastDeduplication(m_dedupState);
        if (!result.ok) {
            m_dedupMessage = result.error;
            appendReportEntry("Undo de-duplication failed: " + result.error);
            m_logger.warning("De-duplication undo failed: " + result.error);
        } else {
            for (const std::string& failure : result.failures) {
                m_logger.warning("De-duplication undo item failed: " + failure);
            }
            std::ostringstream message;
            message << "Undo moved " << result.movedFiles << " file(s) and "
                    << result.movedFolders << " folder(s) back to their original folders.";
            if (!result.failures.empty()) {
                message << " " << result.failures.size()
                        << " item(s) could not move back. See the log.";
            }
            m_dedupMessage = message.str();
            appendReportEntry("Undo de-duplication: " + m_dedupMessage);
            m_logger.info("De-duplication undo: moved back " +
                          std::to_string(result.movedFiles) + " file(s) and " +
                          std::to_string(result.movedFolders) + " folder(s), failures " +
                          std::to_string(result.failures.size()));
            if (!result.failures.empty()) {
                std::vector<std::pair<std::filesystem::path, std::string>> issues;
                for (const std::string& failure : result.failures) {
                    issues.emplace_back(std::filesystem::path(failure),
                                        "could not move back");
                }
                showIssuesDialog("Items that could not move back", issues, false);
            }
        }
        if (m_activeWorkspace && !m_activeWorkspace->id.empty()) {
            saveDedupState(m_workspaces.dedupFile(m_activeWorkspace->id), m_dedupState);
        }
        refreshDedupResults();
        setDedupDialogFeedback(m_dedupMessage);
    });
}

void MainWindow::refreshDedupResults() {
    if (!m_resultRoots.empty()) {
        m_resultsView.setResults(m_resultRoots,
                                 filterMovedRecords(m_resultRecords, m_dedupState));
    }
    updateDedupUi();
}

void MainWindow::clearImageTestDialogPointers() {
    m_imageTestChooseButton = nullptr;
    m_imageTestCompareButton = nullptr;
    m_imageTestFilesLabel = nullptr;
    m_imageTestFeedback = nullptr;
    m_imageTestResultsView = nullptr;
    m_imageTestThumbnails = nullptr;
    m_imageTestRatiosEntry = nullptr;
    m_imageTestTextCheck = nullptr;
    m_imageTestAlgorithmChecks.clear();
}

void MainWindow::setImageTestFeedback(const std::string& message) {
    if (m_imageTestFeedback == nullptr) {
        return;
    }
    m_imageTestFeedback->set_text(message);
    m_imageTestFeedback->set_visible(true);
    if (m_imageTestDialog) {
        gui::showWidgetTree(*m_imageTestFeedback);
    }
}

void MainWindow::updateImageTestFilesLabel() {
    if (m_imageTestFilesLabel == nullptr) {
        return;
    }
    if (m_imageTestFiles.empty()) {
        m_imageTestFilesLabel->set_text("No images selected.");
        m_imageTestFilesLabel->set_tooltip_text("");
        return;
    }
    std::ostringstream text;
    text << m_imageTestFiles.size()
         << (m_imageTestFiles.size() == 1U ? " image: " : " images: ");
    for (std::size_t index = 0U; index < m_imageTestFiles.size(); ++index) {
        if (index > 0U) {
            text << ", ";
        }
        text << m_imageTestFiles[index].filename().string();
    }
    m_imageTestFilesLabel->set_text(text.str());
    std::ostringstream tooltip;
    for (const std::filesystem::path& file : m_imageTestFiles) {
        if (tooltip.tellp() > 0) {
            tooltip << '\n';
        }
        tooltip << file.string();
    }
    m_imageTestFilesLabel->set_tooltip_text(tooltip.str());
}

void MainWindow::openWebpBackupDialog() {
    m_webpBackupDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Choose a backup folder for the WebP files", gui::kFileChooserSelectFolder);
    m_webpBackupDialog->set_modal(true);
    styleModalCloseButton(m_webpBackupDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_webpBackupDialog->add_button("Choose", Gtk::RESPONSE_ACCEPT);
    m_webpBackupDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    const std::string current = trimmedPathText(m_webpBackupEntry.get_text().raw());
    if (!current.empty()) {
        std::error_code error;
        if (std::filesystem::is_directory(current, error) && !error) {
            m_webpBackupDialog->set_current_folder(current);
        }
    }
    m_webpBackupDialog->signal_response().connect(
        [this](int responseId) { onWebpBackupDialogResponse(responseId); });
    gui::showDialog(*m_webpBackupDialog);
    gui::showWidgetTree(*m_webpBackupDialog);
    m_logger.info("WebP backup folder dialog opened");
}

void MainWindow::onWebpBackupDialogResponse(int responseId) {
    if (!m_webpBackupDialog) {
        return;
    }
    gui::hideWindow(*m_webpBackupDialog);
    std::string folder;
    if (responseId == Gtk::RESPONSE_ACCEPT) {
#if DUPLI_GTKMM_MAJOR >= 4
        const auto file = m_webpBackupDialog->get_file();
        if (file) {
            folder = file->get_path();
        }
#else
        folder = m_webpBackupDialog->get_filename();
#endif
    }
    m_webpBackupDialog.reset();
    if (responseId != Gtk::RESPONSE_ACCEPT || folder.empty()) {
        m_logger.info("WebP backup folder chooser cancelled");
        return;
    }
    m_webpBackupEntry.set_text(folder);
    m_logger.info("WebP backup folder set to " + folder);
}

void MainWindow::showImageFeedback(const std::string& message) {
    m_imageFeedback.set_text(message);
    if (message.empty()) {
        m_imageFeedback.set_visible(false);
    } else {
        m_imageFeedback.set_visible(true);
        gui::showWidgetTree(m_imageFeedback);
    }
}

void MainWindow::updateWebpControls() {
    const bool hasEntries = m_webpState.hasEntries();
    m_undoWebpButton.set_sensitive(hasEntries);
    m_undoWebpButton.set_visible(hasEntries);
    const bool convert = m_convertWebpCheck.get_active();
    if (m_webpBackupRow != nullptr) {
        m_webpBackupRow->set_visible(convert);
    }
    if (m_webpBackupHint != nullptr) {
        m_webpBackupHint->set_visible(convert);
    }
}

void MainWindow::updateImageSizeControls() {
    const int index = m_imageSizeCombo.get_active_row_number();
    const int sizes[] = {8, 16, 24, 32, 64, 128, 256};
    if (index >= 0 && index < 7) {
        m_imageHashSize = sizes[index];
        if (m_imageCustomSizeSpin.get_visible()) {
            m_imageCustomSizeSpin.set_visible(false);
        }
    } else if (index == 7) {
        if (!m_imageCustomSizeSpin.get_visible()) {
            m_imageCustomSizeSpin.set_visible(true);
            gui::showWidgetTree(m_imageCustomSizeSpin);
        }
        m_imageHashSize = static_cast<int>(m_imageCustomSizeSpin.get_value() + 0.5);
    }
    m_logger.info("Image hash size set to " + std::to_string(m_imageHashSize) + "x" +
                  std::to_string(m_imageHashSize) + " px");
}

void MainWindow::updateImageTestCompareButton() {
    if (m_imageTestCompareButton == nullptr) {
        return;
    }
    bool any = false;
    for (Gtk::CheckButton* check : m_imageTestAlgorithmChecks) {
        if (check != nullptr && check->get_active()) {
            any = true;
            break;
        }
    }
    m_imageTestCompareButton->set_sensitive(any);
}

void MainWindow::onImageScanClicked() {
    const std::vector<std::filesystem::path> folders = m_imageFolders.folders();
    if (folders.empty()) {
        showImageFeedback("Add at least one image folder before the search.");
        return;
    }
    saveActiveWorkspace();
    if (m_activeWorkspace && m_activeWorkspace->id.empty()) {
        static_cast<void>(ensureActiveWorkspace(WorkspaceType::ImageDuplicates));
    }

    const bool conversionRequested = m_convertWebpCheck.get_active();
    std::size_t convertedCount = 0U;
    std::size_t failedCount = 0U;
    if (conversionRequested) {
        const std::string backupText = trimmedPathText(m_webpBackupEntry.get_text().raw());
        if (backupText.empty()) {
            showImageFeedback("Choose a backup folder for the WebP files.");
            return;
        }
        WebpConversionResult conversion = convertWebpFiles(folders, backupText, m_webpState);
        if (!conversion.ok) {
            m_logger.warning("WebP conversion failed: " + conversion.error);
            showImageFeedback(conversion.error);
            return;
        }
        convertedCount = conversion.converted;
        failedCount = conversion.failed;
        for (const std::string& error : conversion.errors) {
            m_logger.warning("WebP conversion: " + error);
        }
        if (m_activeWorkspace && m_activeWorkspace->type == WorkspaceType::ImageDuplicates) {
            saveWebpConversionState(m_workspaces.webpFile(m_activeWorkspace->id), m_webpState);
        }
        updateWebpControls();
    }

    const ImageScanResult result = scanImageFolders(folders, m_imageAlgorithm, m_imageHashSize,
                                                    m_imageTextCheck.get_active());
    for (const std::string& error : result.errors) {
        m_logger.warning("Image scan: " + error);
    }
    m_imageResultsView.setResults(folders, result);
    m_imageResultsView.set_visible(true);
    gui::showWidgetTree(m_imageResultsView);

    std::ostringstream message;
    if (conversionRequested) {
        message << "Converted " << convertedCount << " WebP file(s) to PNG";
        if (failedCount > 0U) {
            message << " (" << failedCount << " failed)";
        }
        message << ". ";
    }
    message << "Found " << result.imageCount << " image(s). " << result.pairs.size()
            << " perceptual match pair(s). " << result.perceptualOnlyImages
            << " image(s) match by perceptual hash with a different BLAKE3 hash.";
    if (!result.atomicFolders.empty()) {
        message << " " << result.atomicFolders.size()
                << " protected folder(s) are listed in the section below.";
    }
    showImageFeedback(message.str());
    m_logger.info(message.str());
}

void MainWindow::onUndoWebpClicked() {
    WebpConversionResult result = undoWebpConversions(m_webpState);
    if (!result.ok) {
        m_logger.warning("WebP conversion undo failed: " + result.error);
        showImageFeedback(result.error);
        updateWebpControls();
        return;
    }
    for (const std::string& error : result.errors) {
        m_logger.warning("WebP conversion undo: " + error);
    }
    if (m_activeWorkspace && m_activeWorkspace->type == WorkspaceType::ImageDuplicates) {
        saveWebpConversionState(m_workspaces.webpFile(m_activeWorkspace->id), m_webpState);
    }
    updateWebpControls();
    m_imageResultsView.clear();
    m_imageResultsView.set_visible(false);

    std::ostringstream message;
    message << "Undo restored " << result.converted
            << " WebP file(s) and deleted their PNG files.";
    if (result.failed > 0U) {
        message << " " << result.failed << " conversion(s) could not be undone.";
    }
    showImageFeedback(message.str());
    m_logger.info(message.str());
}

void MainWindow::openImageTestDialog() {
    if (m_imageTestDialog) {
        gui::hideWindow(*m_imageTestDialog);
        m_imageTestDialog.reset();
        clearImageTestDialogPointers();
    }
    m_imageTestFiles.clear();

    using gui::addCssClass;
    using gui::appendToBox;

#if DUPLI_GTKMM_MAJOR >= 4
    m_imageTestDialog =
        std::make_unique<Gtk::Dialog>("Test image perceptual hash", *this, true);
#else
    m_imageTestDialog = std::make_unique<Gtk::Dialog>();
    m_imageTestDialog->set_title("Test image perceptual hash");
    m_imageTestDialog->set_transient_for(*this);
    m_imageTestDialog->set_modal(true);
#endif
    gui::addCssClass(*m_imageTestDialog, "image-test-dialog");
    m_imageTestDialog->set_default_size(1000, 720);
    styleModalCloseButton(m_imageTestDialog->add_button("Close", Gtk::RESPONSE_CLOSE));
    m_imageTestDialog->signal_response().connect(
        [this](int responseId) { onImageTestDialogResponse(responseId); });

    Gtk::Box* content = m_imageTestDialog->get_content_area();
    gui::addCssClass(*content, "image-test-dialog-content");
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& heading = gui::makeManaged<Gtk::Label>();
    heading.set_text(
        "Choose one or more images from disk, select perceptual hash algorithms and image "
        "sizes, then click Compare images to see if the images match.");
    heading.set_xalign(0.0F);
    heading.set_line_wrap(true);
    heading.set_max_width_chars(88);
    gui::addCssClass(heading, "dedup-hint");
    appendToBox(*content, heading);

    auto& imagesTitle = gui::makeManaged<Gtk::Label>();
    imagesTitle.set_text("Images");
    imagesTitle.set_xalign(0.0F);
    gui::addCssClass(imagesTitle, "settings-section-title");
    appendToBox(*content, imagesTitle);

    auto& imagesRow = gui::makeManaged<Gtk::Box>();
    imagesRow.set_orientation(gui::kOrientationHorizontal);
    imagesRow.set_spacing(6);
    auto& chooseButton = gui::makeManaged<Gtk::Button>();
    chooseButton.set_label("Choose images...");
    gui::addCssClass(chooseButton, "small-button");
    gui::addCssClass(chooseButton, "image-test-choose-button");
    chooseButton.signal_clicked().connect([this] {
        runSafely("open image test file chooser", m_logger,
                  [this] { onImageTestChooseClicked(); });
    });
    auto& filesLabel = gui::makeManaged<Gtk::Label>();
    filesLabel.set_text("No images selected.");
    filesLabel.set_xalign(0.0F);
    filesLabel.set_hexpand(true);
    filesLabel.set_line_wrap(true);
    filesLabel.set_max_width_chars(70);
    gui::addCssClass(filesLabel, "image-test-files");
    appendToBox(imagesRow, chooseButton);
    appendToBox(imagesRow, filesLabel, true);
    appendToBox(*content, imagesRow);
    m_imageTestChooseButton = &chooseButton;
    m_imageTestFilesLabel = &filesLabel;

    auto& algorithmsRow = gui::makeManaged<Gtk::Box>();
    algorithmsRow.set_orientation(gui::kOrientationHorizontal);
    algorithmsRow.set_spacing(6);
    auto& algorithmsTitle = gui::makeManaged<Gtk::Label>();
    algorithmsTitle.set_text("Perceptual hash algorithms");
    algorithmsTitle.set_xalign(0.0F);
    gui::addCssClass(algorithmsTitle, "settings-section-title");
    auto& algorithmsMenu = gui::makeManaged<Gtk::MenuButton>();
    algorithmsMenu.set_label("Choose algorithms");
    auto& algorithmsPopover = gui::makeManaged<Gtk::Popover>();
    auto& algorithmsBox = gui::makeManaged<Gtk::Box>();
    algorithmsBox.set_orientation(gui::kOrientationVertical);
    algorithmsBox.set_spacing(2);
    algorithmsBox.set_margin_start(8);
    algorithmsBox.set_margin_end(8);
    algorithmsBox.set_margin_top(8);
    algorithmsBox.set_margin_bottom(8);
    for (const ImageHashAlgorithm algorithm : allImageHashAlgorithms()) {
        auto& check = gui::makeManaged<Gtk::CheckButton>();
        check.set_label(std::string(imageHashAlgorithmName(algorithm)));
        check.set_active(algorithm == ImageHashAlgorithm::PHash);
        gui::addCssClass(check, "settings-check");
        gui::addCssClass(check, "image-test-algorithm-check");
        check.signal_toggled().connect([this] { updateImageTestCompareButton(); });
        appendToBox(algorithmsBox, check);
        m_imageTestAlgorithmChecks.push_back(&check);
    }
#if DUPLI_GTKMM_MAJOR >= 4
    algorithmsPopover.set_child(algorithmsBox);
#else
    algorithmsPopover.add(algorithmsBox);
#endif
    algorithmsMenu.set_popover(algorithmsPopover);
    auto& algorithmHelpButton = gui::makeManaged<Gtk::Button>();
    algorithmHelpButton.set_label("?");
    algorithmHelpButton.set_tooltip_text(
        "Show the advantage and disadvantage of each hash algorithm");
    gui::addCssClass(algorithmHelpButton, "small-button");
    algorithmHelpButton.signal_clicked().connect([this] {
        runSafely("show hash algorithm help", m_logger,
                  [this] { openImageAlgorithmHelpDialog(); });
    });
    appendToBox(algorithmsRow, algorithmsTitle, true);
    appendToBox(algorithmsRow, algorithmsMenu);
    appendToBox(algorithmsRow, algorithmHelpButton);
    appendToBox(*content, algorithmsRow);

    auto& textCheck = gui::makeManaged<Gtk::CheckButton>();
    textCheck.set_label("Check for text in image");
    textCheck.set_active(false);
    textCheck.set_tooltip_text(
        "Use the OpenCV EAST/DB text detector to read text in images and use it for matching");
    gui::addCssClass(textCheck, "settings-check");
    m_imageTestTextCheck = &textCheck;
    appendToBox(*content, textCheck);

    auto& sizesTitle = gui::makeManaged<Gtk::Label>();
    sizesTitle.set_text("Image sizes in pixels (square sizes separated by commas)");
    sizesTitle.set_xalign(0.0F);
    gui::addCssClass(sizesTitle, "settings-section-title");
    appendToBox(*content, sizesTitle);

    auto& ratiosEntry = gui::makeManaged<Gtk::Entry>();
    ratiosEntry.set_text("8, 16, 24, 32, 64, 128, 256");
    ratiosEntry.set_placeholder_text("For example: 8, 16, 24, 32, 64, 128, 256");
    gui::addCssClass(ratiosEntry, "image-test-ratios-entry");
    appendToBox(*content, ratiosEntry);
    m_imageTestRatiosEntry = &ratiosEntry;

    auto& sizesHint = gui::makeManaged<Gtk::Label>();
    sizesHint.set_text(
        "Each image is resized to each square size before hashing. Use sizes from 1 to 4096 "
        "pixels, for example 8, 16, 24, 32, 64, 128 or 256.");
    sizesHint.set_xalign(0.0F);
    sizesHint.set_line_wrap(true);
    gui::addCssClass(sizesHint, "dedup-hint");
    appendToBox(*content, sizesHint);

    auto& actionRow = gui::makeManaged<Gtk::Box>();
    actionRow.set_orientation(gui::kOrientationHorizontal);
    actionRow.set_spacing(6);
    auto& compareButton = gui::makeManaged<Gtk::Button>();
    compareButton.set_label("Compare images");
    gui::addCssClass(compareButton, "small-button");
    gui::addCssClass(compareButton, "image-test-compare-button");
    gui::addCssClass(compareButton, "green-button");
    compareButton.signal_clicked().connect([this] {
        runSafely("compare test images", m_logger,
                  [this] { onImageTestCompareClicked(); });
    });
    auto& feedback = gui::makeManaged<Gtk::Label>();
    feedback.set_xalign(0.0F);
    feedback.set_hexpand(true);
    feedback.set_line_wrap(true);
    feedback.set_max_width_chars(70);
    gui::addCssClass(feedback, "feedback-label");
    appendToBox(actionRow, compareButton);
    appendToBox(actionRow, feedback, true);
    appendToBox(*content, actionRow);
    m_imageTestCompareButton = &compareButton;
    m_imageTestFeedback = &feedback;

    auto& resultsTitle = gui::makeManaged<Gtk::Label>();
    resultsTitle.set_text("Results");
    resultsTitle.set_xalign(0.0F);
    gui::addCssClass(resultsTitle, "settings-section-title");
    appendToBox(*content, resultsTitle);

    auto& resultsScroll = gui::makeManaged<Gtk::ScrolledWindow>();
    resultsScroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    resultsScroll.set_overlay_scrolling(false);
    resultsScroll.set_hexpand(true);
    resultsScroll.set_vexpand(true);
    resultsScroll.set_min_content_height(150);
    gui::addCssClass(resultsScroll, "image-test-results-scroll");
    auto& resultsArea = gui::makeManaged<Gtk::Box>();
    resultsArea.set_orientation(gui::kOrientationVertical);
    resultsArea.set_spacing(4);
    auto& thumbnails = gui::makeManaged<Gtk::Box>();
    thumbnails.set_orientation(gui::kOrientationVertical);
    thumbnails.set_spacing(4);
    m_imageTestThumbnails = &thumbnails;
    appendToBox(resultsArea, thumbnails);
    auto& resultsView = gui::makeManaged<Gtk::TextView>();
    resultsView.set_editable(false);
    resultsView.set_cursor_visible(false);
    resultsView.set_wrap_mode(Gtk::WRAP_WORD_CHAR);
    gui::addCssClass(resultsView, "image-test-results-view");
    appendToBox(resultsArea, resultsView);
#if DUPLI_GTKMM_MAJOR >= 4
    resultsScroll.set_child(resultsArea);
#else
    resultsScroll.add(resultsArea);
#endif
    appendToBox(*content, resultsScroll, true);
    m_imageTestResultsView = &resultsView;

    gui::setInitiallyHidden(feedback);
    gui::showDialog(*m_imageTestDialog);
    m_imageTestDialog->fullscreen();
    updateImageTestFilesLabel();
    updateImageTestCompareButton();
    gui::showWidgetTree(*m_imageTestDialog);
    m_logger.info("Image perceptual hash test dialog opened");
}

void MainWindow::onImageTestDialogResponse(int responseId) {
    if (!m_imageTestDialog) {
        return;
    }
    gui::hideWindow(*m_imageTestDialog);
    clearImageTestDialogPointers();
    if (responseId == Gtk::RESPONSE_CLOSE) {
        m_logger.info("Image perceptual hash test dialog closed");
    }
}

void MainWindow::onImageTestChooseClicked() {
    m_imageTestFileDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Choose images to compare", gui::kFileChooserOpen);
    m_imageTestFileDialog->set_modal(true);
    m_imageTestFileDialog->set_select_multiple(true);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("Images");
    for (const char* pattern : {"*.png", "*.jpg", "*.jpeg", "*.bmp", "*.gif", "*.tif",
                               "*.tiff", "*.webp", "*.ppm"}) {
        filter->add_pattern(pattern);
    }
    m_imageTestFileDialog->add_filter(filter);
    styleModalCloseButton(m_imageTestFileDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_imageTestFileDialog->add_button("Choose", Gtk::RESPONSE_ACCEPT);
    m_imageTestFileDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_imageTestFileDialog->signal_response().connect(
        [this](int responseId) { onImageTestChooseResponse(responseId); });
    gui::showDialog(*m_imageTestFileDialog);
}

void MainWindow::onImageTestChooseResponse(int responseId) {
    if (!m_imageTestFileDialog) {
        return;
    }
    gui::hideWindow(*m_imageTestFileDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Image test file chooser cancelled");
        return;
    }
    std::vector<std::filesystem::path> chosen;
#if DUPLI_GTKMM_MAJOR >= 4
    for (const auto& file : m_imageTestFileDialog->get_files2()) {
        if (file) {
            const std::string path = file->get_path();
            if (!path.empty()) {
                chosen.emplace_back(path);
            }
        }
    }
#else
    for (const std::string& filename : m_imageTestFileDialog->get_filenames()) {
        if (!filename.empty()) {
            chosen.emplace_back(filename);
        }
    }
#endif
    if (chosen.empty()) {
        setImageTestFeedback("No images were selected.");
        return;
    }
    std::set<std::string> known;
    for (const std::filesystem::path& file : m_imageTestFiles) {
        known.insert(file.lexically_normal().string());
    }
    std::size_t added = 0U;
    for (const std::filesystem::path& file : chosen) {
        const std::filesystem::path clean = file.lexically_normal();
        if (known.insert(clean.string()).second) {
            m_imageTestFiles.push_back(clean);
            ++added;
        }
    }
    updateImageTestFilesLabel();
    setImageTestFeedback("Added " + std::to_string(added) + " image(s). " +
                         std::to_string(m_imageTestFiles.size()) + " image(s) selected.");
    m_logger.info("Image test selection: added " + std::to_string(added) + " image(s), " +
                  std::to_string(m_imageTestFiles.size()) + " selected");
}

void MainWindow::onImageTestCompareClicked() {
    if (m_imageTestRatiosEntry == nullptr || m_imageTestFeedback == nullptr) {
        return;
    }
    if (m_imageTestFiles.size() < 2U) {
        setImageTestFeedback("Choose at least two images to compare.");
        return;
    }
    std::vector<ImageHashAlgorithm> algorithms;
    const auto& allAlgorithms = allImageHashAlgorithms();
    for (std::size_t index = 0U; index < allAlgorithms.size(); ++index) {
        if (index < m_imageTestAlgorithmChecks.size() &&
            m_imageTestAlgorithmChecks[index] != nullptr &&
            m_imageTestAlgorithmChecks[index]->get_active()) {
            algorithms.push_back(allAlgorithms[index]);
        }
    }
    if (algorithms.empty()) {
        setImageTestFeedback("Select at least one perceptual hash algorithm.");
        return;
    }

    std::vector<int> sizes;
    std::istringstream sizeStream(m_imageTestRatiosEntry->get_text().raw());
    std::string token;
    bool validSizes = true;
    while (std::getline(sizeStream, token, ',')) {
        const std::string clean = trimmedPathText(token);
        if (clean.empty()) {
            continue;
        }
        char* end = nullptr;
        const long value = std::strtol(clean.c_str(), &end, 10);
        if (end == clean.c_str() || *end != '\0' || value < 1 || value > 4096) {
            validSizes = false;
            break;
        }
        sizes.push_back(static_cast<int>(value));
    }
    if (!validSizes || sizes.empty()) {
        setImageTestFeedback(
            "Enter image sizes as square pixel sizes from 1 to 4096, separated by commas.");
        return;
    }

    ImageComparisonReport report = compareImageFiles(m_imageTestFiles, algorithms, sizes);

    const bool checkText = m_imageTestTextCheck != nullptr && m_imageTestTextCheck->get_active();
    std::vector<ImageTextResult> textResults;
    if (checkText) {
        for (const std::filesystem::path& file : m_imageTestFiles) {
            textResults.push_back(detectImageText(file));
        }
        for (ImagePairComparison& pair : report.pairs) {
            if (pair.first >= textResults.size() || pair.second >= textResults.size()) {
                continue;
            }
            const ImageTextResult& first = textResults[pair.first];
            const ImageTextResult& second = textResults[pair.second];
            const auto cleanText = [](std::string text) {
                std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                return trimmedPathText(text);
            };
            if (first.ok && second.ok && first.hasText && second.hasText &&
                !cleanText(first.text).empty() && cleanText(first.text) == cleanText(second.text)) {
                pair.match = true;
            }
        }
    }

    std::size_t matches = 0U;
    for (const ImagePairComparison& pair : report.pairs) {
        if (pair.match) {
            ++matches;
        }
    }
    std::ostringstream summary;
    summary << "Compared " << report.imageCount << " image(s) with " << algorithms.size()
            << " algorithm(s) and " << sizes.size() << " size(s): " << report.pairs.size()
            << " pair(s), " << matches << " match(es).";

    if (m_imageTestResultsView != nullptr) {
        const auto buffer = m_imageTestResultsView->get_buffer();
        buffer->set_text("");
        const std::string escape = "<span foreground=\"#2e7d32\" font_weight=\"bold\">Matched</span>";
        buffer->insert_markup(buffer->end(), Glib::Markup::escape_text(summary.str() + "\n"));
        for (const std::string& error : report.errors) {
            buffer->insert_markup(buffer->end(),
                                  Glib::Markup::escape_text("Error: " + error + "\n"));
        }
        if (checkText) {
            for (std::size_t index = 0U; index < textResults.size() &&
                                       index < m_imageTestFiles.size();
                 ++index) {
                const ImageTextResult& text = textResults[index];
                std::string line = "Text in " + m_imageTestFiles[index].filename().string() +
                                   ": ";
                if (!text.ok) {
                    line += "not checked (" + text.error + ")";
                } else if (!text.hasText) {
                    line += "no text found";
                } else {
                    line += text.text.empty() ? "text regions found" : text.text;
                }
                buffer->insert_markup(buffer->end(),
                                      Glib::Markup::escape_text(line + "\n"));
            }
        }
        for (const ImagePairComparison& pair : report.pairs) {
            std::string prefix = std::string(imageHashAlgorithmName(pair.algorithm)) +
                                 " | size " + std::to_string(pair.hashSize) + "x" +
                                 std::to_string(pair.hashSize) + " | " +
                                 m_imageTestFiles[pair.first].filename().string() + " vs " +
                                 m_imageTestFiles[pair.second].filename().string() + " | ";
            buffer->insert_markup(buffer->end(), Glib::Markup::escape_text(prefix));
            if (pair.match) {
                buffer->insert_markup(buffer->end(), escape);
            } else {
                buffer->insert_markup(buffer->end(), "no match");
            }
            std::ostringstream tail;
            tail << " (similarity " << std::fixed << std::setprecision(2) << pair.similarity
                 << ")\n";
            buffer->insert_markup(buffer->end(), Glib::Markup::escape_text(tail.str()));
        }
    }

    // Thumbnails of every selected image at every selected square size.
    if (m_imageTestThumbnails != nullptr) {
        for (Gtk::Widget* child : m_imageTestThumbnails->get_children()) {
            m_imageTestThumbnails->remove(*child);
        }
        for (const std::filesystem::path& file : m_imageTestFiles) {
            cv::Mat image = cv::imread(file.string(), cv::IMREAD_COLOR);
            if (image.empty()) {
                continue;
            }
            auto& row = gui::makeManaged<Gtk::Box>();
            row.set_orientation(gui::kOrientationHorizontal);
            row.set_spacing(6);
            auto& name = gui::makeManaged<Gtk::Label>();
            name.set_text(file.filename().string());
            gui::addCssClass(name, "image-test-files");
            gui::appendToBox(row, name);
            for (const int size : sizes) {
                cv::Mat resized;
                cv::resize(image, resized, cv::Size(size, size), 0.0, 0.0, cv::INTER_AREA);
                cv::Mat rgb;
                cv::cvtColor(resized, rgb, cv::COLOR_BGR2RGB);
                auto pixbuf = Gdk::Pixbuf::create_from_data(
                    rgb.data, Gdk::COLORSPACE_RGB, false, 8, rgb.cols, rgb.rows,
                    static_cast<int>(rgb.step));
                if (!pixbuf) {
                    continue;
                }
                auto& cell = gui::makeManaged<Gtk::Box>();
                cell.set_orientation(gui::kOrientationVertical);
                auto& caption = gui::makeManaged<Gtk::Label>();
                caption.set_text(std::to_string(size) + "x" + std::to_string(size));
                gui::addCssClass(caption, "image-test-files");
#if DUPLI_GTKMM_MAJOR >= 4
                auto& picture = gui::makeManaged<Gtk::Picture>();
                picture.set_pixbuf(pixbuf->copy());
#else
                auto& picture = gui::makeManaged<Gtk::Image>();
                picture.set(pixbuf->copy());
#endif
                gui::appendToBox(cell, picture);
                gui::appendToBox(cell, caption);
                gui::appendToBox(row, cell);
            }
            gui::appendToBox(*m_imageTestThumbnails, row);
        }
        gui::showWidgetTree(*m_imageTestThumbnails);
    }

    setImageTestFeedback(summary.str());
    m_logger.info("Image perceptual hash test: " + summary.str());
}


void MainWindow::maybeShowContinuePrompt() {
    if (m_continueDialog || !m_showStartupPrompt) {
        return;
    }
    const std::vector<Workspace> workspaces = m_workspaces.list();
    if (workspaces.empty() || workspaces.front().id.empty()) {
        return;
    }
    m_continueWorkspaceId = workspaces.front().id;
    const std::string name = workspaces.front().name;
    m_continueDialog = makeModalDialog(*this, "Continue last workspace");
    m_continueDialog->set_default_size(440, -1);
    if (Gtk::Button* noButton = m_continueDialog->add_button("No", Gtk::RESPONSE_NO)) {
        styleModalCloseButton(noButton);
    }
    m_continueDialog->add_button("Continue", Gtk::RESPONSE_YES);
    m_continueDialog->set_default_response(Gtk::RESPONSE_YES);
    m_continueDialog->signal_response().connect(
        [this](int responseId) { onContinueDialogResponse(responseId); });
    auto& label = gui::makeManaged<Gtk::Label>();
    label.set_text("The last saved workspace is \"" + name +
                   "\". Do you want to continue it?");
    label.set_line_wrap(true);
    label.set_max_width_chars(52);
    label.set_xalign(0.0F);
    label.set_margin_start(12);
    label.set_margin_end(12);
    label.set_margin_top(12);
    label.set_margin_bottom(12);
    m_continueDialog->get_content_area()->pack_start(label, true, true, 0U);
    gui::showDialog(*m_continueDialog);
    gui::showWidgetTree(*m_continueDialog);
}

void MainWindow::onContinueDialogResponse(int responseId) {
    if (!m_continueDialog) {
        return;
    }
    gui::hideWindow(*m_continueDialog);
    const std::string id = m_continueWorkspaceId;
    m_continueDialog.reset();
    if (responseId == Gtk::RESPONSE_YES && !id.empty()) {
        runSafely("continue last workspace", m_logger, [this, id] { continueWorkspace(id); });
    } else {
        m_logger.info("Continue last workspace declined");
    }
}

void MainWindow::openHelpDialog() {
    if (m_helpDialog) {
        gui::hideWindow(*m_helpDialog);
        m_helpDialog.reset();
    }
    m_helpDialog = makeModalDialog(*this, "Help");
    m_helpDialog->set_default_size(720, 560);
    if (Gtk::Button* closeButton = m_helpDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_helpDialog->signal_response().connect([this](int) {
        if (m_helpDialog) {
            gui::hideWindow(*m_helpDialog);
        }
    });
    Gtk::Box* content = m_helpDialog->get_content_area();
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    scroll.set_overlay_scrolling(false);
    scroll.set_hexpand(true);
    scroll.set_vexpand(true);
    auto& text = gui::makeManaged<Gtk::Label>();
    text.set_text(
        "Duplicate File Finder helps you find and handle duplicate files and images and "
        "unique sentences.\n\n"
        "Past Workspaces\n"
        "Every time you add folders or text, or run a search, the workspace is saved. "
        "Past Workspaces lists them. Continue opens a saved workspace, Rename changes its "
        "name, Delete removes it, Export saves it to a file and Import workspace... adds a "
        "workspace from a file. When the program starts, it shows the last saved workspace "
        "and asks if you want to continue it.\n\n"
        "Find duplicate files\n"
        "Choose one or more folders and click Start search. The search uses BLAKE3 hashes "
        "and runs in the background. The search screen shows progress, the time estimate "
        "and Pause, Resume and Stop buttons. The settings page controls hidden files and "
        "symbolic links.\n\n"
        "Duplicate search results\n"
        "Each tab is one searched folder. Each row is a folder with duplicates, with a "
        "checkbox, a folder icon, duplicate and unique counts and a View button. Clear a "
        "checkbox to keep that folder out of de-duplication. View opens the folder in your "
        "file manager. Double-click a folder icon to preview its files and their copies in "
        "a fullscreen modal. Report shows the search report and the de-duplication actions. "
        "De-duplication settings, De-duplicate now and Undo de-duplication are in the same "
        "row as the title.\n\n"
        "Find unique sentences\n"
        "Drop or browse text files, or paste text into text fields. Proceed appears when "
        "there is a text file or pasted text. The results show the unique sentences in "
        "order and Download sentences as file... saves them as a text file.\n\n"
        "Image perceptual duplicate finding\n"
        "Choose folders, an image hash algorithm and a square hash size (8, 16, 24, 32, "
        "64, 128, 256 or a custom size). Find perceptual duplicates is at the right. You can "
        "also convert WebP files to PNG with a backup folder and undo that conversion. "
        "Check for text in image uses the OpenCV EAST/DB text detector and reads text from "
        "images. Results use the same tab and row layout as duplicate results; folders with "
        "images that contain text have a yellowish orange folder icon.\n\n"
        "Test images\n"
        "The Test image perceptual hash modal compares images with selected algorithms and "
        "sizes. Matched pairs are shown in green. It can also check images for text.\n\n"
        "Settings and Help\n"
        "Use the gear icon at the top right for settings and the help icon next to it for "
        "this text.");
    text.set_xalign(0.0F);
    text.set_line_wrap(true);
    text.set_max_width_chars(84);
    gui::addCssClass(text, "dedup-hint");
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(text);
#else
    scroll.add(text);
#endif
    gui::appendToBox(*content, scroll, true);
    gui::showDialog(*m_helpDialog);
    gui::showWidgetTree(*m_helpDialog);
    m_logger.info("Help dialog opened");
}

void MainWindow::openImageAlgorithmHelpDialog() {
    if (m_helpDialog) {
        gui::hideWindow(*m_helpDialog);
        m_helpDialog.reset();
    }
    m_helpDialog = makeModalDialog(*this, "Perceptual hash algorithm help");
    m_helpDialog->set_default_size(640, 460);
    if (Gtk::Button* closeButton = m_helpDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_helpDialog->signal_response().connect([this](int) {
        if (m_helpDialog) {
            gui::hideWindow(*m_helpDialog);
        }
    });
    Gtk::Box* content = m_helpDialog->get_content_area();
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);
    auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    scroll.set_hexpand(true);
    scroll.set_vexpand(true);
    auto& text = gui::makeManaged<Gtk::Label>();
    text.set_text(
        "PHash\nAdvantage: accurate for most images and tolerant to scale and small edits. "
        "Disadvantage: slower than AverageHash and can miss very small details.\n\n"
        "AverageHash\nAdvantage: very fast and simple. Disadvantage: sensitive to brightness, "
        "contrast and small changes.\n\n"
        "BlockMeanHash\nAdvantage: uses block brightness and keeps more detail than AverageHash. "
        "Disadvantage: less tolerant to rotation and cropping.\n\n"
        "MarrHildrethHash\nAdvantage: uses edges and works well for shapes. Disadvantage: "
        "sensitive to noise and blur.\n\n"
        "RadialVarianceHash\nAdvantage: good for rotations and colour changes. Disadvantage: "
        "can give false matches for images with simple radial patterns.\n\n"
        "ColorMomentHash\nAdvantage: uses colour distribution and works for recoloured copies. "
        "Disadvantage: ignores shape, so different images with the same colours can match.");
    text.set_xalign(0.0F);
    text.set_line_wrap(true);
    text.set_max_width_chars(80);
    gui::addCssClass(text, "dedup-hint");
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(text);
#else
    scroll.add(text);
#endif
    gui::appendToBox(*content, scroll, true);
    gui::showDialog(*m_helpDialog);
    gui::showWidgetTree(*m_helpDialog);
}

void MainWindow::onSearchReportClicked() {
    if (m_reportDialog) {
        gui::hideWindow(*m_reportDialog);
        m_reportDialog.reset();
    }
    m_reportDialog = makeModalDialog(*this, "Report");
    m_reportDialog->set_default_size(640, 420);
    if (Gtk::Button* closeButton = m_reportDialog->add_button("Close", Gtk::RESPONSE_CLOSE)) {
        styleModalCloseButton(closeButton);
    }
    m_reportDialog->signal_response().connect([this](int) {
        if (m_reportDialog) {
            gui::hideWindow(*m_reportDialog);
        }
    });
    Gtk::Box* content = m_reportDialog->get_content_area();
    content->set_orientation(gui::kOrientationVertical);
    content->set_spacing(6);
    content->set_margin_start(12);
    content->set_margin_end(12);
    content->set_margin_top(12);
    content->set_margin_bottom(8);

    auto& summary = gui::makeManaged<Gtk::Label>();
        summary.set_text(m_scanReportText.empty() ? "No report entries yet."
                                              : m_scanReportText.substr(0U, m_scanReportText.find('\n')));
    summary.set_xalign(0.0F);
    summary.set_line_wrap(true);
    summary.set_max_width_chars(80);
    gui::addCssClass(summary, "settings-section-title");
    gui::appendToBox(*content, summary);

    auto& scroll = gui::makeManaged<Gtk::ScrolledWindow>();
    scroll.set_policy(gui::kPolicyAutomatic, gui::kPolicyAutomatic);
    scroll.set_overlay_scrolling(false);
    scroll.set_hexpand(true);
    scroll.set_vexpand(true);
    scroll.set_min_content_height(180);
    auto& list = gui::makeManaged<Gtk::Box>();
    list.set_orientation(gui::kOrientationVertical);
    list.set_spacing(3);
    if (m_resultIssues.empty()) {
        auto& label = gui::makeManaged<Gtk::Label>();
        label.set_text(m_scanReportText.empty() ? "Run a duplicate search to get a report."
                                                : m_scanReportText);
        label.set_xalign(0.0F);
        label.set_line_wrap(true);
        label.set_max_width_chars(86);
        gui::addCssClass(label, "dedup-hint");
        gui::appendToBox(list, label);
    } else {
        for (const ScanIssue& issue : m_resultIssues) {
            auto& row = gui::makeManaged<Gtk::Label>();
            std::ostringstream text;
            text << (issue.kind == ScanIssueKind::ReadOnly
                         ? "Warning: read-only "
                         : (issue.kind == ScanIssueKind::Unreadable ? "Error: unreadable "
                                                                    : "Error: corrupt "))
                 << (issue.isDirectory ? "folder: " : "file: ") << issue.path.string();
            if (!issue.detail.empty()) {
                text << " (" << issue.detail << ")";
            }
            row.set_text(text.str());
            row.set_xalign(0.0F);
            row.set_line_wrap(true);
            row.set_max_width_chars(86);
            gui::addCssClass(row, issue.kind == ScanIssueKind::ReadOnly ? "issue-warning"
                                                                       : "issue-severe");
            gui::appendToBox(list, row);
        }
    }
    for (const std::string& entry : m_reportEntries) {
        auto& row = gui::makeManaged<Gtk::Label>();
        row.set_text(entry);
        row.set_xalign(0.0F);
        row.set_line_wrap(true);
        row.set_max_width_chars(86);
        gui::addCssClass(row, "report-entry");
        gui::appendToBox(list, row);
    }
#if DUPLI_GTKMM_MAJOR >= 4
    scroll.set_child(list);
#else
    scroll.add(list);
#endif
    gui::appendToBox(*content, scroll, true);
    gui::showDialog(*m_reportDialog);
    gui::showWidgetTree(*m_reportDialog);
    m_logger.info("Report dialog opened");
}

void MainWindow::openExportWorkspaceDialog(const std::string& id) {
    m_exportWorkspaceId = id;
    m_exportDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Export workspace", gui::kFileChooserSave);
    m_exportDialog->set_modal(true);
    m_exportDialog->set_do_overwrite_confirmation(true);
    m_exportDialog->set_current_name("workspace-" + id + ".dffws");
    styleModalCloseButton(m_exportDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_exportDialog->add_button("Export", Gtk::RESPONSE_ACCEPT);
    m_exportDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_exportDialog->signal_response().connect(
        [this](int responseId) { onExportWorkspaceResponse(responseId); });
    gui::showDialog(*m_exportDialog);
}

void MainWindow::onExportWorkspaceResponse(int responseId) {
    if (!m_exportDialog) {
        return;
    }
    gui::hideWindow(*m_exportDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Export workspace cancelled");
        return;
    }
    std::filesystem::path file;
#if DUPLI_GTKMM_MAJOR >= 4
    const auto chosen = m_exportDialog->get_file();
    if (chosen) {
        file = std::filesystem::path(chosen->get_path());
    }
#else
    const std::string filename = m_exportDialog->get_filename();
    if (!filename.empty()) {
        file = std::filesystem::path(filename);
    }
#endif
    if (file.empty()) {
        return;
    }
    runSafely("export workspace", m_logger, [this, file] {
        try {
            flushWorkspaceSaves();
            m_workspaces.exportWorkspace(m_exportWorkspaceId, file);
            m_logger.info("Exported workspace " + m_exportWorkspaceId + " to " + file.string());
        } catch (const std::exception& exception) {
            m_logger.warning(std::string("Export workspace failed: ") + exception.what());
            showIssuesDialog("Export failed", {{file, exception.what()}}, true);
        }
    });
}

void MainWindow::openImportWorkspaceDialog() {
    m_importDialog = std::make_unique<Gtk::FileChooserDialog>(
        *this, "Import workspace", gui::kFileChooserOpen);
    m_importDialog->set_modal(true);
    styleModalCloseButton(m_importDialog->add_button("Cancel", Gtk::RESPONSE_CANCEL));
    m_importDialog->add_button("Import", Gtk::RESPONSE_ACCEPT);
    m_importDialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    m_importDialog->signal_response().connect(
        [this](int responseId) { onImportWorkspaceResponse(responseId); });
    gui::showDialog(*m_importDialog);
}

void MainWindow::onImportWorkspaceResponse(int responseId) {
    if (!m_importDialog) {
        return;
    }
    gui::hideWindow(*m_importDialog);
    if (responseId != Gtk::RESPONSE_ACCEPT) {
        m_logger.info("Import workspace cancelled");
        return;
    }
    std::filesystem::path file;
#if DUPLI_GTKMM_MAJOR >= 4
    const auto chosen = m_importDialog->get_file();
    if (chosen) {
        file = std::filesystem::path(chosen->get_path());
    }
#else
    const std::string filename = m_importDialog->get_filename();
    if (!filename.empty()) {
        file = std::filesystem::path(filename);
    }
#endif
    if (file.empty()) {
        return;
    }
    runSafely("import workspace", m_logger, [this, file] {
        try {
            const Workspace imported = m_workspaces.importWorkspace(file);
            m_logger.info("Imported workspace '" + imported.name + "' (" + imported.id +
                          ") from " + file.string());
            refreshWorkspaceList();
        } catch (const std::exception& exception) {
            m_logger.warning(std::string("Import workspace failed: ") + exception.what());
            showIssuesDialog("Import failed", {{file, exception.what()}}, true);
        }
    });
}

} // namespace dupli
