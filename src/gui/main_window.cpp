#include "gui/main_window.hpp"

#include <string>

#include "core/app/safe_action.hpp"
#include "gui/gtk_helpers.hpp"

namespace dupli {

MainWindow::MainWindow(AppController& controller, RotatingFileLogger& logger)
    : m_controller(controller),
      m_logger(logger),
      m_folderPicker(*this, m_duplicateFolders, m_logger) {
    buildLayout();
    m_observerId = m_controller.addObserver([this](Page page) { applyCurrentPage(page); });
    applyCurrentPage(m_controller.currentPage());
}

MainWindow::~MainWindow() {
    m_controller.removeObserver(m_observerId);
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
    set_default_size(960, 640);
    // The window can grow without a limit and keeps this usable minimum size.
    set_size_request(640, 440);

    m_headerTitle.set_text("Duplicate File Finder");
    addCssClass(m_headerTitle, "title");
#if DUPLI_GTKMM_MAJOR >= 4
    m_header.set_title_widget(m_headerTitle);
#else
    m_header.set_custom_title(m_headerTitle);
#endif

    m_backButton.set_label("Back");
    addCssClass(m_backButton, "back-button");
    m_backButton.signal_clicked().connect([this] { onBackClicked(); });
    m_header.pack_start(m_backButton);
    set_titlebar(m_header);

    // Hide the Back button on the home page. In gtkmm 3, show_all_children()
    // must not make it visible again.
    gui::setInitiallyHidden(m_backButton);

    m_stack.set_hexpand(true);
    m_stack.set_vexpand(true);
    m_stack.set_transition_type(gui::kStackTransitionCrossfade);

    // Home page with the three top-level choices.
    m_homePage.set_orientation(gui::kOrientationVertical);
    m_homePage.set_spacing(14);
    gui::applyCenteredPageLayout(m_homePage);

    m_homeTitle.set_text(std::string(AppController::infoFor(Page::Home).title));
    m_homeTitle.set_halign(gui::kAlignCenter);
    addCssClass(m_homeTitle, "home-title");

    m_homeSubtitle.set_text("Find duplicate files or clean up the text in your files.");
    m_homeSubtitle.set_halign(gui::kAlignCenter);
    m_homeSubtitle.set_line_wrap(true);
    m_homeSubtitle.set_justify(gui::kJustifyCenter);
    m_homeSubtitle.set_max_width_chars(60);
    addCssClass(m_homeSubtitle, "home-subtitle");

    m_duplicateButton.set_label(std::string(AppController::infoFor(Page::DuplicateFiles).title));
    m_duplicateButton.set_halign(gui::kAlignCenter);
    m_duplicateButton.set_size_request(340, 56);
    addCssClass(m_duplicateButton, "action");
    addCssClass(m_duplicateButton, "action-primary");
    m_duplicateButton.signal_clicked().connect([this] {
        runSafely("open duplicate files page", m_logger,
                  [this] { m_controller.openDuplicateFiles(); });
    });

    m_uniqueButton.set_label(std::string(AppController::infoFor(Page::UniqueSentences).title));
    m_uniqueButton.set_halign(gui::kAlignCenter);
    m_uniqueButton.set_size_request(340, 56);
    addCssClass(m_uniqueButton, "action");
    addCssClass(m_uniqueButton, "action-secondary");
    m_uniqueButton.signal_clicked().connect([this] {
        runSafely("open unique sentences page", m_logger,
                  [this] { m_controller.openUniqueSentences(); });
    });

    m_settingsButton.set_label(std::string(AppController::infoFor(Page::Settings).title));
    m_settingsButton.set_halign(gui::kAlignCenter);
    m_settingsButton.set_size_request(340, 56);
    addCssClass(m_settingsButton, "action");
    addCssClass(m_settingsButton, "action-secondary");
    m_settingsButton.signal_clicked().connect([this] {
        runSafely("open settings page", m_logger, [this] { m_controller.openSettings(); });
    });

    appendToBox(m_homePage, m_homeTitle);
    appendToBox(m_homePage, m_homeSubtitle);
    appendToBox(m_homePage, m_duplicateButton);
    appendToBox(m_homePage, m_uniqueButton);
    appendToBox(m_homePage, m_settingsButton);

    // The duplicate-files page is the reusable FolderPicker. Unique sentences
    // and Settings are still placeholders until their features are added.
    buildPlaceholderPage(Page::UniqueSentences, m_uniquePage, m_uniqueTitle,
                         m_uniqueDescription);
    buildPlaceholderPage(Page::Settings, m_settingsPage, m_settingsTitle, m_settingsDescription);

    m_stack.add(m_homePage, std::string(AppController::infoFor(Page::Home).id));
    m_stack.add(m_folderPicker, std::string(AppController::infoFor(Page::DuplicateFiles).id));
    m_stack.add(m_uniquePage, std::string(AppController::infoFor(Page::UniqueSentences).id));
    m_stack.add(m_settingsPage, std::string(AppController::infoFor(Page::Settings).id));

    m_root.set_orientation(gui::kOrientationVertical);
    appendToBox(m_root, m_stack, true);
#if DUPLI_GTKMM_MAJOR >= 4
    set_child(m_root);
#else
    add(m_root);
#endif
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
    m_backButton.set_visible(m_controller.canGoBack());
    m_logger.info("Opened page: " + std::string(info.id));
}

void MainWindow::onBackClicked() {
    runSafely("go back to home page", m_logger, [this] { m_controller.goBack(); });
}

} // namespace dupli
