#pragma once

#include <gtkmm.h>

#include "core/app/app_controller.hpp"
#include "core/filesystem/folder_selection.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "gui/widgets/folder_picker.hpp"

namespace dupli {

struct MainWindowTestAccess;

// Main application window. The window observes AppController and maps each
// Page value to one page in the Gtk::Stack. It never changes page state
// directly; button handlers call AppController, and the observer updates the UI.
class MainWindow final : public Gtk::ApplicationWindow {
public:
    MainWindow(AppController& controller, RotatingFileLogger& logger);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    // Shows the window. The calling code must add the window to a Gtk::Application first.
    void showWindow();

private:
    friend struct MainWindowTestAccess;

    void buildLayout();
    void applyCurrentPage(Page page);
    void onBackClicked();
    void buildPlaceholderPage(Page page, Gtk::Box& pageBox, Gtk::Label& title,
                              Gtk::Label& description);

    AppController& m_controller;
    RotatingFileLogger& m_logger;
    AppController::ObserverId m_observerId{0};

    // Duplicate-files page state and reusable folder picker. The selection
    // stays alive while the user visits other pages.
    FolderSelection m_duplicateFolders;
    gui::FolderPicker m_folderPicker;

    Gtk::HeaderBar m_header;
    Gtk::Label m_headerTitle;
    Gtk::Button m_backButton;

    Gtk::Stack m_stack;

    Gtk::Box m_homePage;
    Gtk::Label m_homeTitle;
    Gtk::Label m_homeSubtitle;
    Gtk::Button m_duplicateButton;
    Gtk::Button m_uniqueButton;
    Gtk::Button m_settingsButton;

    Gtk::Box m_uniquePage;
    Gtk::Label m_uniqueTitle;
    Gtk::Label m_uniqueDescription;

    Gtk::Box m_settingsPage;
    Gtk::Label m_settingsTitle;
    Gtk::Label m_settingsDescription;

    Gtk::Box m_root;
};

} // namespace dupli
