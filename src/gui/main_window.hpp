#pragma once

#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <gtkmm.h>

#include "core/app/app_controller.hpp"
#include "core/dedup/deduplicator.hpp"
#include "core/image_hash/image_hash.hpp"
#include "core/image_hash/webp_conversion.hpp"
#include "core/filesystem/folder_selection.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "core/scan/duplicate_scanner.hpp"
#include "core/settings/app_settings.hpp"
#include "core/workspace/workspace.hpp"
#include "gui/widgets/folder_picker.hpp"
#include "gui/widgets/image_results_view.hpp"
#include "gui/widgets/resize_grip.hpp"
#include "gui/widgets/results_view.hpp"
#include "gui/widgets/scan_panel.hpp"
#include "gui/widgets/sentence_input.hpp"

namespace dupli {

struct MainWindowTestAccess;

// Main application window. The window observes AppController and maps each
// Page value to one page in the Gtk::Stack. Workspaces are stored on disk by
// WorkspaceStore. A duplicate scan runs in a background thread and reports
// progress to the ScanPanel through a mutex-protected snapshot.
class MainWindow final : public Gtk::ApplicationWindow {
public:
    MainWindow(AppController& controller, RotatingFileLogger& logger,
               WorkspaceStore& workspaces, AppSettings& settings,
               bool showStartupPrompt = true);
    ~MainWindow() override;

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;
    MainWindow(MainWindow&&) = delete;
    MainWindow& operator=(MainWindow&&) = delete;

    // Shows the window. The calling code must add the window to a Gtk::Application first.
    void showWindow();

protected:
    void on_hide() override;

private:
    friend struct MainWindowTestAccess;

    struct WorkspaceRow final {
        Gtk::ListBoxRow* row{nullptr};
        Gtk::Label* nameLabel{nullptr};
        Gtk::Label* metaLabel{nullptr};
        Gtk::Button* continueButton{nullptr};
        Gtk::Button* renameButton{nullptr};
        Gtk::Button* deleteButton{nullptr};
        std::string id;
    };

    void buildLayout();
    void buildHomePage();
    void buildDuplicatePage();
    void buildDuplicateSearchPage();
    void buildResultsPage();
    void buildUniquePage();
    void buildUniqueResultsPage();
    void buildImagePage();
    void buildSettingsPage();
    void buildPlaceholderPage(Page page, Gtk::Box& pageBox, Gtk::Label& title,
                              Gtk::Label& description);
    void applyCurrentPage(Page page);
    void onBackClicked();
    void onHomeClicked();
    void onCloseClicked();
    void onThemeSelected(ThemeMode mode);

    void openNewWorkspace(WorkspaceType type, Page page);
    void continueWorkspace(const std::string& id);
    void renameWorkspace(const std::string& id);
    void deleteWorkspace(const std::string& id);
    void refreshWorkspaceList();
    void scheduleWorkspaceRefresh();
    void saveActiveWorkspace();
    void startWorkspaceSaveWorker();
    void stopWorkspaceSaveWorker();
    void workspaceSaveLoop();
    void queueWorkspaceSave(const Workspace& workspace);
    void flushWorkspaceSaves();
    void startWorkspaceLoad(const std::filesystem::path& scanFile, const DedupState& state);
    bool tickWorkspaceLoad();
    void stopAndJoinWorkspaceLoad();
    [[nodiscard]] bool activeWorkspaceHasData() const;
    void onRenameDialogResponse(int responseId);

    void updateProceedButton();
    void updateStartButton();
    void applyFoldersToActiveScan();
    void onStartScan();
    void onPauseClicked();
    void onStopClicked();
    void tickScan();
    void stopAndJoinScan();
    void finishScan();
    void updateScanPanel();
    void updateScanReport(const std::vector<ScanIssue>& issues);

    void openDedupDialog();
    void onDedupDialogResponse(int responseId);
    void onDedupPrimaryChanged();
    void onDedupModeChanged();
    void onDedupWithinToggled();
    void onDedupSegregationActivated();
    void updateDedupDialogMode();
    void updateDedupDefaultSegregation();
    void onDedupBrowseClicked(bool forSegregation);
    void onDedupCreateFolderClicked();
    void onDedupFolderDialogResponse(int responseId);
    void applyDedupImmediate();
    void applyDedupRequest(const DedupRequest& request);
    void onRunDedupNowClicked();
    void onUndoDedupClicked();
    void showDedupHelpDialog();
    void showIssuesDialog(const std::string& title,
                          const std::vector<std::pair<std::filesystem::path, std::string>>& issues,
                          bool severe);
    void refreshDedupResults();
    void updateDedupUi();
    void setDedupDialogFeedback(const std::string& message);
    void clearDedupDialogPointers();
    [[nodiscard]] std::vector<std::filesystem::path> dedupRoots() const;
    [[nodiscard]] std::string autoSegregationPath(const std::filesystem::path& primary) const;
    [[nodiscard]] bool ensureActiveWorkspace(WorkspaceType type);

    void onSearchReportClicked();
    void openHelpDialog();
    void maybeShowContinuePrompt();
    void onContinueDialogResponse(int responseId);
    void appendReportEntry(const std::string& entry);
    void updateImageTestCompareButton();
    void updateImageSizeControls();
    void openImageAlgorithmHelpDialog();
    void openImportWorkspaceDialog();
    void onImportWorkspaceResponse(int responseId);
    void openExportWorkspaceDialog(const std::string& id);
    void onExportWorkspaceResponse(int responseId);

    void openPreviewDialog();
    void onPreviewDialogResponse(int responseId);
    void showPreview(const std::filesystem::path& file);

    void openImageTestDialog();
    void openWebpBackupDialog();
    void onWebpBackupDialogResponse(int responseId);
    void onImageScanClicked();
    void onUndoWebpClicked();
    void showImageFeedback(const std::string& message);
    void updateWebpControls();
    void onImageTestDialogResponse(int responseId);
    void onImageTestChooseClicked();
    void onImageTestChooseResponse(int responseId);
    void onImageTestCompareClicked();
    void updateImageTestFilesLabel();
    void setImageTestFeedback(const std::string& message);
    void clearImageTestDialogPointers();

    void onProceedClicked();
    void openDownloadDialog();
    void onDownloadDialogResponse(int responseId);

    AppController& m_controller;
    RotatingFileLogger& m_logger;
    WorkspaceStore& m_workspaces;
    AppSettings& m_settings;
    AppController::ObserverId m_observerId{0};

    std::optional<Workspace> m_activeWorkspace;
    std::vector<Workspace> m_workspaceList;
    std::vector<WorkspaceRow> m_workspaceRows;
    sigc::connection m_workspaceRefreshConnection;
    bool m_workspaceRefreshPending{false};

    // Duplicate-files page state and reusable folder picker. The selection
    // stays alive while the user visits other pages.
    FolderSelection m_duplicateFolders;
    FolderSelection m_imageFolders;
    gui::FolderPicker m_folderPicker;
    gui::ResizeGrip m_resizeGrip;
    gui::ScanPanel m_scanPanel;
    gui::ResultsView m_resultsView;
    gui::SentenceInputPanel m_sentenceInput;
    gui::FolderPicker m_imageFolderPicker;
    gui::ImageResultsView m_imageResultsView;
    Gtk::Box m_duplicatePage;
    Gtk::Box m_duplicateSearchPage;
    Gtk::Label m_searchTitle;
    Gtk::Label m_searchDescription;
    Gtk::Button m_startButton;
    Gtk::Box m_resultsPage;
    Gtk::Label m_resultsTitle;
    Gtk::Label m_resultsHint;
    Gtk::Button m_searchReportButton;
    Gtk::Button m_dedupNowButton;
    Gtk::Label m_resultsIssues;
    Gtk::Label m_workspaceLoadLabel;
    Gtk::Label m_dedupStatus;
    std::vector<ScanIssue> m_resultIssues;
    std::string m_scanReportText;
    std::vector<std::string> m_reportEntries;

    // Results snapshot of the active workspace and its de-duplication state.
    std::vector<std::filesystem::path> m_resultRoots;
    std::vector<ScanRecord> m_resultRecords;
    DedupState m_dedupState;
    std::string m_dedupMessage;

    // Background workspace metadata save worker. Saves are coalesced per
    // workspace and never block a page switch.
    std::thread m_workspaceSaveThread;
    std::mutex m_workspaceSaveMutex;
    std::condition_variable m_workspaceSaveCv;
    std::map<std::string, Workspace> m_workspaceSavePending;
    std::map<std::string, Workspace> m_workspaceSaveInFlight;
    bool m_workspaceSaveStop{false};
    std::string m_workspaceListSignature;

    // Background workspace load state for saved duplicate scan records.
    std::thread m_workspaceLoadThread;
    std::mutex m_workspaceLoadMutex;
    bool m_workspaceLoadDone{false};
    bool m_workspaceLoadActive{false};
    std::string m_workspaceLoadWorkspaceId;
    std::vector<ScanRecord> m_workspaceLoadRecords;
    std::string m_workspaceLoadError;
    sigc::connection m_workspaceLoadPollConnection;

    // Background scan state.
    std::thread m_scanThread;
    std::mutex m_scanMutex;
    ScanProgress m_scanProgress;
    std::unique_ptr<ScanResult> m_scanResult;
    std::unique_ptr<ScanControl> m_scanControl;
    std::string m_scanError;
    std::string m_scanWorkspaceId;
    bool m_scanFinished{false};
    bool m_scanActive{false};
    sigc::connection m_scanPollConnection;

    // Settings controls.
    bool m_updatingThemeControls{false};
    bool m_updatingDuplicateSettingsControls{false};

    // Header and pages.
    Gtk::HeaderBar m_header;
    Gtk::Label m_headerTitle;
    Gtk::Button m_homeButton;
    Gtk::Button m_backButton;
    Gtk::Button m_headerCloseButton;
    Gtk::Button m_settingsButton;
    Gtk::Button m_helpButton;
    Gtk::Button m_proceedButton;
    Gtk::Button m_dedupButton;
    Gtk::Button m_undoDedupButton;

    Gtk::ScrolledWindow m_pageScroll;
    Gtk::Stack m_stack;
    Gtk::Overlay m_overlay;

    Gtk::Box m_homePage;
    Gtk::Expander m_workspaceExpander;
    Gtk::Box m_workspaceBox;
    Gtk::Label m_workspaceEmptyLabel;
    Gtk::ListBox m_workspaceListBox;
    Gtk::ScrolledWindow m_workspaceScroll;
    Gtk::Button m_importButton;
    Gtk::Button m_duplicateButton;
    Gtk::Button m_uniqueButton;
    Gtk::Button m_imageButton;

    Gtk::Box m_uniquePage;
    Gtk::Box m_uniqueResultsPage;
    Gtk::Label m_uniqueResultsTitle;
    Gtk::Label m_uniqueResultsSummary;
    Gtk::Label m_uniqueResultsErrors;
    Gtk::ScrolledWindow m_uniqueResultsScroll;
    Gtk::TextView m_uniqueResultView;
    Gtk::Button m_downloadButton;
    Gtk::Label m_downloadFeedback;
    std::vector<std::string> m_uniqueSentences;

    Gtk::Box m_imagePage;
    Gtk::Label m_imageTitle;
    Gtk::Label m_imageDescription;
    Gtk::Button m_previewButton;
    Gtk::Label m_previewInfo;
    Gtk::ComboBoxText m_imageAlgorithmCombo;
    Gtk::ComboBoxText m_imageSizeCombo;
    Gtk::SpinButton m_imageCustomSizeSpin;
    Gtk::CheckButton m_imageTextCheck;
    Gtk::Button m_imageTestButton;
    Gtk::Button m_imageScanButton;
    Gtk::CheckButton m_convertWebpCheck;
    Gtk::Entry m_webpBackupEntry;
    Gtk::Button m_webpBackupBrowseButton;
    Gtk::Button m_undoWebpButton;
    Gtk::Box* m_webpBackupRow{nullptr};
    Gtk::Label* m_webpBackupHint{nullptr};
    Gtk::Label m_imageFeedback;
    WebpConversionState m_webpState;
    ImageHashAlgorithm m_imageAlgorithm{ImageHashAlgorithm::PHash};
    int m_imageHashSize{kDefaultImageHashSize};
#if DUPLI_GTKMM_MAJOR >= 4
    Gtk::Picture m_previewImage;
#else
    Gtk::Image m_previewImage;
#endif

    Gtk::Box m_settingsPage;
    Gtk::Label m_settingsTitle;
    Gtk::Label m_settingsDescription;
    Gtk::RadioButton m_darkThemeRadio;
    Gtk::RadioButton m_lightThemeRadio;
    Gtk::Label m_settingsHint;
    Gtk::Label m_duplicateSettingsTitle;
    Gtk::CheckButton m_includeHiddenCheck;
    Gtk::CheckButton m_skipSymlinksCheck;
    Gtk::Label m_duplicateSettingsHint;

    Gtk::Box m_root;

    // Dialogs, declared last so they are destroyed before the widgets that
    // their response handlers can touch.
    std::unique_ptr<Gtk::Dialog> m_renameDialog;
    Gtk::Entry* m_renameEntry{nullptr};
    std::string m_renameWorkspaceId;
    std::unique_ptr<Gtk::FileChooserDialog> m_previewDialog;
    std::unique_ptr<Gtk::FileChooserDialog> m_downloadDialog;

    // Image perceptual hash test dialog widgets. They live in m_imageTestDialog.
    std::unique_ptr<Gtk::Dialog> m_imageTestDialog;
    Gtk::Button* m_imageTestChooseButton{nullptr};
    Gtk::Button* m_imageTestCompareButton{nullptr};
    Gtk::Label* m_imageTestFilesLabel{nullptr};
    Gtk::Label* m_imageTestFeedback{nullptr};
    Gtk::TextView* m_imageTestResultsView{nullptr};
    Gtk::Box* m_imageTestThumbnails{nullptr};
    Gtk::Entry* m_imageTestRatiosEntry{nullptr};
    Gtk::CheckButton* m_imageTestTextCheck{nullptr};
    std::vector<Gtk::CheckButton*> m_imageTestAlgorithmChecks;
    std::vector<std::filesystem::path> m_imageTestFiles;
    std::unique_ptr<Gtk::FileChooserDialog> m_imageTestFileDialog;
    std::unique_ptr<Gtk::FileChooserDialog> m_webpBackupDialog;

    // De-duplication dialog widgets. They live in m_dedupDialog.
    std::unique_ptr<Gtk::Dialog> m_dedupDialog;
    Gtk::ComboBoxText* m_dedupPrimaryCombo{nullptr};
    Gtk::Entry* m_dedupSegregationEntry{nullptr};
    Gtk::RadioButton* m_dedupDuplicatesRadio{nullptr};
    Gtk::RadioButton* m_dedupUniqueSegregationRadio{nullptr};
    Gtk::RadioButton* m_dedupUniquePrimaryRadio{nullptr};
    Gtk::CheckButton* m_dedupWithinCheck{nullptr};
    Gtk::Label* m_dedupDialogFeedback{nullptr};
    bool m_dedupUpdating{false};
    bool m_dedupSegregationAuto{true};
    std::filesystem::path m_dedupLastPrimary;
    std::unique_ptr<Gtk::FileChooserDialog> m_dedupFolderDialog;
    bool m_dedupFolderTargetIsSegregation{true};
    std::unique_ptr<Gtk::Dialog> m_dedupHelpDialog;
    std::unique_ptr<Gtk::Dialog> m_helpDialog;
    std::unique_ptr<Gtk::Dialog> m_continueDialog;
    std::string m_continueWorkspaceId;
    bool m_showStartupPrompt{true};
    std::unique_ptr<Gtk::Dialog> m_reportDialog;
    std::unique_ptr<Gtk::Dialog> m_issuesDialog;
    std::unique_ptr<Gtk::FileChooserDialog> m_exportDialog;
    std::unique_ptr<Gtk::FileChooserDialog> m_importDialog;
    std::string m_exportWorkspaceId;
};

} // namespace dupli
