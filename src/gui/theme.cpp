#include "gui/theme.hpp"

#include <gtkmm.h>

#include <stdexcept>
#include <string>

namespace dupli::gui {
namespace {

struct Palette final {
    const char* background;
    const char* header;
    const char* text;
    const char* textStrong;
    const char* muted;
    const char* border;
    const char* surface;
    const char* surfaceHover;
    const char* accent;
    const char* accentHover;
    const char* accentActive;
    const char* dropBorder;
    const char* dropActive;
    const char* rowBorder;
    const char* feedback;
};

constexpr Palette kDarkPalette{
    "#141414", // background
    "#1f1f1f", // header
    "#e0e0e0", // text
    "#fafafa", // textStrong
    "#a3a3a3", // muted
    "#3d3d3d", // border
    "#1e1e1e", // surface
    "#333333", // surfaceHover
    "#27408b", // accent (deep royal blue)
    "#1f3575", // accentHover
    "#18295c", // accentActive
    "#6b6b6b", // dropBorder
    "#3a3a3a", // dropActive
    "#2e2e2e", // rowBorder
    "#d4d4d4", // feedback
};

constexpr Palette kLightPalette{
    "#f4f6fb", // background
    "#ffffff", // header
    "#1f2937", // text
    "#172033", // textStrong
    "#5b6472", // muted
    "#dfe3ea", // border
    "#ffffff", // surface
    "#eef2ff", // surfaceHover
    "#2563eb", // accent
    "#1d4ed8", // accentHover
    "#1e40af", // accentActive
    "#9aa8bd", // dropBorder
    "#eaf1ff", // dropActive
    "#eef1f5", // rowBorder
    "#334155", // feedback
};

constexpr const char* kThemeTemplate = R"css(
window {
    background-color: @background;
    color: @text;
    font-size: 11px;
}

headerbar {
    background-image: none;
    background-color: @header;
    color: @text;
    border-bottom: 1px solid @border;
    box-shadow: none;
    min-height: 24px;
    padding: 0 6px;
}

headerbar .title {
    font-weight: 700;
    font-size: 11px;
    color: @textStrong;
}

.home-title {
    font-size: 20px;
    font-weight: 800;
    color: @textStrong;
}

.home-subtitle {
    font-size: 11px;
    color: @muted;
}

.page-title {
    font-size: 17px;
    font-weight: 700;
    color: @textStrong;
}

.page-hint {
    font-size: 11px;
    color: @muted;
}

.page-description {
    font-size: 11px;
    color: @muted;
}

button.action {
    min-height: 30px;
    border-radius: 8px;
    font-size: 12px;
    font-weight: 600;
    padding: 2px 14px;
    background-image: none;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.action-primary {
    background-color: @accent;
    color: #ffffff;
    border: 1px solid @accentHover;
}

button.action-primary:hover {
    background-color: @accentHover;
}

button.action-primary:active {
    background-color: @accentActive;
}

button.action-secondary {
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
}

button.action-secondary:hover {
    background-color: @surfaceHover;
    border-color: @dropBorder;
}

button.action-secondary:active {
    background-color: @dropActive;
}

button.header-icon-button {
    min-height: 16px;
    min-width: 16px;
    padding: 0;
    border-radius: 6px;
    background-image: none;
    background-color: transparent;
    color: @text;
    border: 1px solid transparent;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.header-icon-button:hover {
    background-color: @surfaceHover;
    border-color: @border;
}

button.header-icon-button:active {
    background-color: @dropActive;
}

.placeholder-card {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 10px;
}

.drop-zone {
    background-color: @surface;
    border: 1px dashed @dropBorder;
    border-radius: 10px;
}

.drop-zone-active {
    background-color: @dropActive;
    border-color: @accent;
}

.drop-zone-title {
    font-size: 12px;
    font-weight: 700;
    color: @textStrong;
}

.drop-zone-hint {
    font-size: 11px;
    color: @muted;
}

button.browse-button {
    min-height: 28px;
    padding: 2px 12px;
    border-radius: 6px;
    font-size: 11px;
    font-weight: 600;
    background-image: none;
    background-color: @accent;
    color: #ffffff;
    border: 1px solid @accentHover;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.browse-button:hover {
    background-color: @accentHover;
}

button.browse-button:active {
    background-color: @accentActive;
}

.section-title {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.empty-label {
    font-size: 11px;
    color: @muted;
}

.feedback-label {
    font-size: 11px;
    color: @feedback;
}

.folder-list,
.workspace-list {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 8px;
}

.folder-list row,
.workspace-list row {
    border-bottom: 1px solid @rowBorder;
}

.folder-path {
    font-size: 11px;
    color: @text;
}

.workspace-name {
    font-size: 12px;
    font-weight: 700;
    color: @textStrong;
}

.workspace-meta {
    font-size: 11px;
    color: @muted;
}

button.small-button {
    min-height: 22px;
    padding: 0 8px;
    border-radius: 6px;
    font-size: 11px;
    font-weight: 600;
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

button.small-button:hover {
    background-color: @surfaceHover;
    border-color: @dropBorder;
}

button.small-button:disabled,
button.action:disabled {
    opacity: 0.45;
}

button.danger-button {
    color: @textStrong;
    border-color: @accent;
}

.scan-panel {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 8px;
    padding: 8px;
}

.scan-status {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.scan-detail {
    font-size: 11px;
    color: @text;
}

.scan-muted {
    font-size: 11px;
    color: @muted;
}

.scan-report {
    font-size: 11px;
    color: @feedback;
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 6px;
    padding: 5px 7px;
}

.settings-section-title {
    font-size: 13px;
    font-weight: 700;
    color: @textStrong;
    margin-top: 6px;
}

.settings-check {
    color: @text;
    font-size: 11px;
}

.dedup-status {
    font-size: 11px;
    color: @text;
    background-color: @surface;
    border: 1px solid @accent;
    border-radius: 6px;
    padding: 5px 7px;
}

.dedup-dialog,
.dedup-dialog-content {
    background-color: @background;
    color: @text;
}

.dedup-hint {
    font-size: 11px;
    color: @muted;
}

.dedup-feedback {
    font-size: 11px;
    color: @feedback;
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 5px;
    padding: 4px 6px;
}

.dedup-dialog button {
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

.dedup-dialog button.suggested-action {
    background-color: @accent;
    color: #ffffff;
    border-color: @accentHover;
}

.dedup-dialog combobox button,
.dedup-dialog entry {
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
}

.dedup-dialog checkbutton,
.dedup-dialog radiobutton {
    color: @text;
    font-size: 11px;
}

.scan-page {
    background-color: @background;
}

progressbar progress {
    background-color: @accent;
    background-image: none;
}

progressbar trough {
    background-color: @rowBorder;
    border-radius: 4px;
}

entry {
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
}

.resize-grip {
    background-color: transparent;
    color: @muted;
    padding: 0;
}

.resize-grip:hover {
    color: @textStrong;
}

.resize-grip-glyph {
    font-size: 14px;
}

.result-feedback {
    font-size: 11px;
    color: @feedback;
}

.result-column {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 6px;
    padding: 4px;
}

.result-column-title {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
    padding: 1px 2px;
}

button.result-folder-button,
button.result-file-button {
    min-height: 20px;
    padding: 1px 4px;
    border-radius: 4px;
    font-size: 11px;
    font-weight: 500;
    background-image: none;
    background-color: transparent;
    color: @text;
    border: 1px solid transparent;
    box-shadow: none;
    text-shadow: none;
    -gtk-icon-shadow: none;
}

button.folder-view-button,
button.file-view-button {
    min-height: 18px;
    padding: 0 6px;
}

.file-preview-dialog,
.file-preview-dialog-content {
    background-color: @background;
    color: @text;
}

.file-preview-dialog button {
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

.file-preview-heading {
    font-size: 12px;
    font-weight: 700;
    color: @textStrong;
}

.file-preview-panel {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 6px;
    padding: 6px;
}

.file-preview-name {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.file-preview-size {
    font-size: 11px;
    color: @muted;
}

.file-preview-note,
.file-preview-empty {
    font-size: 11px;
    color: @muted;
}

.file-preview-text-scroll {
    border: 1px solid @border;
    border-radius: 4px;
}

textview.file-preview-text-view,
textview.file-preview-text-view text {
    background-color: @background;
    color: @text;
    font-size: 11px;
}

.file-details-expander {
    font-size: 11px;
    color: @text;
}

.file-detail-label {
    font-size: 11px;
    color: @text;
}

.image-ratio-spin entry {
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    min-width: 60px;
}

.image-test-dialog,
.image-test-dialog-content {
    background-color: @background;
    color: @text;
}

.image-test-dialog button {
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

.image-test-files {
    font-size: 11px;
    color: @text;
}

.image-test-results-scroll {
    border: 1px solid @border;
    border-radius: 5px;
}

textview.image-test-results-view,
textview.image-test-results-view text {
    background-color: @background;
    color: @text;
    font-size: 11px;
}

.image-results-scroll {
    border: 1px solid @border;
    border-radius: 5px;
    background-color: @background;
}

.image-column-meta {
    font-size: 11px;
    color: @muted;
}

.image-folder-row {
    background-color: @surface;
    border: 1px solid @rowBorder;
    border-radius: 4px;
    padding: 4px;
}

.image-folder-name {
    font-size: 11px;
    color: @text;
}

.image-thumbnail {
    background-color: @background;
    border: 1px solid @border;
    border-radius: 3px;
}

.image-thumbnail-placeholder {
    font-size: 11px;
    color: @muted;
}

button.result-folder-button:hover,
button.result-file-button:hover {
    background-color: @surfaceHover;
    border-color: @border;
}

button.result-folder-button.result-selected,
button.result-file-button.result-selected {
    background-color: @dropActive;
    border-color: @accent;
}

button.result-folder-button.result-highlight,
button.result-file-button.result-highlight {
    background-color: @accent;
    color: #ffffff;
    border-color: @accentActive;
}

.result-separator {
    background-color: transparent;
}

.separator-handle {
    background-color: @rowBorder;
    border-radius: 3px;
}

.separator-grip {
    font-size: 12px;
    color: @muted;
}

button.separator-copy-button,
button.separator-move-button {
    min-height: 18px;
    min-width: 18px;
    padding: 0;
}

.transfer-failure-dialog,
.transfer-failure-dialog-content {
    background-color: @background;
    color: @text;
}

.transfer-failure-dialog button {
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

.transfer-failure-title {
    font-size: 12px;
    font-weight: 700;
    color: @textStrong;
}

.transfer-failure-row {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 5px;
    padding: 5px;
}

.transfer-failure-path {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.transfer-failure-reason {
    font-size: 11px;
    color: @feedback;
}

button.open-folder-button {
    min-height: 18px;
    min-width: 18px;
    padding: 0;
}

button.proceed-button,
button.download-button {
    min-height: 22px;
    padding: 0 10px;
    border-radius: 6px;
    font-size: 11px;
    font-weight: 700;
    background-image: none;
    background-color: #2e7d32;
    color: #ffffff;
    border: 1px solid #1b5e20;
    box-shadow: none;
    text-shadow: none;
}

button.proceed-button:hover,
button.download-button:hover {
    background-color: #1b5e20;
}

button.proceed-button:active,
button.download-button:active {
    background-color: #144a18;
}

.paste-field {
    background-color: @surface;
    border: 1px solid @border;
    border-radius: 6px;
    padding: 5px;
}

.paste-field-title {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.paste-field-scroll {
    border: 1px solid @border;
    border-radius: 4px;
}

textview.paste-text-view,
textview.sentence-results-view,
textview.paste-text-view text,
textview.sentence-results-view text {
    background-color: @background;
    color: @text;
    font-size: 11px;
}

.paste-warning {
    font-size: 11px;
    color: @feedback;
}

.sentence-results-scroll {
    border: 1px solid @border;
    border-radius: 6px;
}

.sentence-file-row {
    padding: 1px 2px;
}

button.dedup-button {
    background-image: none;
    background-color: #2e7d32;
    color: #ffffff;
    border: 1px solid #1b5e20;
    box-shadow: none;
    text-shadow: none;
}

button.dedup-button:hover {
    background-color: #1b5e20;
}

button.dedup-button:active {
    background-color: #144a18;
}

button.thin-button {
    min-height: 16px;
    padding: 0 5px;
    border-radius: 4px;
    font-size: 11px;
    font-weight: 600;
    background-image: none;
    background-color: @surface;
    color: @text;
    border: 1px solid @border;
    box-shadow: none;
    text-shadow: none;
}

button.thin-button:hover {
    background-color: @surfaceHover;
    border-color: @dropBorder;
}

button.modal-close-button {
    background-image: none;
    background-color: #b3261e;
    color: #ffffff;
    border: 1px solid #8c1d18;
    box-shadow: none;
    text-shadow: none;
}

button.modal-close-button:hover {
    background-color: #8c1d18;
}

.issue-severe {
    color: #d32f2f;
    font-weight: 700;
}

.issue-warning {
    color: #ef6c00;
    font-weight: 600;
}

.workspace-expander {
    font-size: 11px;
    font-weight: 700;
    color: @textStrong;
}

.result-tabs tab {
    min-height: 20px;
    min-width: 60px;
    padding: 0 6px;
    font-size: 11px;
}

.result-folder-name {
    font-size: 11px;
    color: @text;
}

.result-folder-expander {
    font-size: 11px;
    color: @text;
}

.result-folder-check,
.result-file-check {
    min-width: 0;
    min-height: 0;
    padding: 0;
    margin: 0;
}

.result-file-grid {
    background-color: @background;
}

.result-file-item {
    background-color: @surface;
    border: 1px solid @rowBorder;
    border-radius: 4px;
    padding: 3px;
}

.result-file-name {
    font-size: 11px;
    color: @text;
}

.unique-file-name {
    color: @muted;
}

.result-file-status {
    font-size: 11px;
    color: @muted;
}

.sentence-file-path {
    font-size: 11px;
    color: @text;
}

button.sentence-file-remove,
button.paste-remove-button {
    min-height: 18px;
    min-width: 18px;
    padding: 0;
}

button.grey-button {
    background-image: none;
    background-color: #5f6368;
    color: #ffffff;
    border: 1px solid #424242;
    box-shadow: none;
    text-shadow: none;
}

button.grey-button:hover {
    background-color: #424242;
}

button.green-button,
button.start-search-button {
    background-image: none;
    background-color: #2e7d32;
    color: #ffffff;
    border: 1px solid #1b5e20;
    box-shadow: none;
    text-shadow: none;
}

button.green-button:hover,
button.start-search-button:hover {
    background-color: #1b5e20;
}

button.green-button:active,
button.start-search-button:active {
    background-color: #144a18;
}

button.green-button:disabled,
button.start-search-button:disabled {
    opacity: 0.45;
}

.result-tabs tab {
    font-weight: 700;
}

.result-folder-row {
    padding: 2px 0;
}

.result-row-click {
    border-radius: 4px;
}

.result-row-click.result-row-selected,
.result-folder-row.result-row-selected {
    background-color: @surfaceHover;
}

.duplicate-set-section {
    border-top: 1px solid @rowBorder;
    padding-top: 6px;
    margin-top: 4px;
}

.duplicate-set-heading {
    font-size: 12px;
    color: @textStrong;
}

.folder-icon-text {
    color: #ff9800;
}

.image-text-warning {
    color: #ef6c00;
    font-weight: 700;
}

.report-entry {
    font-size: 11px;
    color: @text;
}

.atomic-section {
    border-top: 2px solid @rowBorder;
    padding-top: 6px;
    margin-top: 4px;
}

.atomic-heading {
    font-weight: 700;
    font-size: 12px;
    color: @textStrong;
}

.atomic-intro {
    font-size: 11px;
    color: @muted;
}

.atomic-row {
    border-bottom: 1px solid @rowBorder;
    padding: 4px 0;
}

.atomic-folder-name {
    font-weight: 700;
    font-size: 11px;
}

.atomic-tag {
    font-size: 11px;
    color: #ef6c00;
    font-weight: 700;
}

.atomic-status {
    font-size: 11px;
    color: @text;
}
)css";

std::string replaceAll(std::string text, const std::string& token, const std::string& value) {
    std::size_t position = 0U;
    while ((position = text.find(token, position)) != std::string::npos) {
        text.replace(position, token.size(), value);
        position += value.size();
    }
    return text;
}

} // namespace

std::string themeStylesheet(ThemeMode mode) {
    const Palette& palette = mode == ThemeMode::Light ? kLightPalette : kDarkPalette;
    std::string css = kThemeTemplate;
    css = replaceAll(std::move(css), "@background", palette.background);
    css = replaceAll(std::move(css), "@header", palette.header);
    css = replaceAll(std::move(css), "@textStrong", palette.textStrong);
    css = replaceAll(std::move(css), "@text", palette.text);
    css = replaceAll(std::move(css), "@muted", palette.muted);
    css = replaceAll(std::move(css), "@border", palette.border);
    css = replaceAll(std::move(css), "@surfaceHover", palette.surfaceHover);
    css = replaceAll(std::move(css), "@surface", palette.surface);
    css = replaceAll(std::move(css), "@accentHover", palette.accentHover);
    css = replaceAll(std::move(css), "@accentActive", palette.accentActive);
    css = replaceAll(std::move(css), "@accent", palette.accent);
    css = replaceAll(std::move(css), "@dropBorder", palette.dropBorder);
    css = replaceAll(std::move(css), "@dropActive", palette.dropActive);
    css = replaceAll(std::move(css), "@rowBorder", palette.rowBorder);
    css = replaceAll(std::move(css), "@feedback", palette.feedback);
    return css;
}

void applyTheme(ThemeMode mode) {
    static Glib::RefPtr<Gtk::CssProvider> provider;
    const std::string css = themeStylesheet(mode);

    if (!provider) {
        provider = Gtk::CssProvider::create();
#if DUPLI_GTKMM_MAJOR >= 4
        const auto display = Gdk::Display::get_default();
        if (!display) {
            throw std::runtime_error(
                "Cannot load application style: no display is available");
        }
        Gtk::StyleContext::add_provider_for_display(
            display, provider, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
#else
        const auto screen = Gdk::Screen::get_default();
        if (!screen) {
            throw std::runtime_error(
                "Cannot load application style: no display is available");
        }
        Gtk::StyleContext::add_provider_for_screen(
            screen, provider, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
#endif
    }

#if DUPLI_GTKMM_MAJOR >= 4
    try {
        provider->load_from_data(css);
    } catch (const Glib::Error& error) {
        throw std::runtime_error(std::string("Cannot load application style: ") + error.what());
    }
#else
    if (!provider->load_from_data(css)) {
        throw std::runtime_error("Cannot load application style");
    }
#endif

    const auto settings = Gtk::Settings::get_default();
    if (settings) {
#if DUPLI_GTKMM_MAJOR >= 4
        settings->set_property("gtk-application-prefer-dark-theme", mode == ThemeMode::Dark);
#else
        settings->property_gtk_application_prefer_dark_theme() = (mode == ThemeMode::Dark);
#endif
    }
}

} // namespace dupli::gui
