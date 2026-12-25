#include "core/app/app_controller.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace dupli {
namespace {

constexpr std::array<PageInfo, 8> kPages{{
    {Page::Home, "home", "Duplicate File Finder", "Choose what you want to do."},
    {Page::DuplicateFiles, "duplicate-files", "Find duplicate files",
     "Choose the folders to search for duplicate files."},
    {Page::DuplicateSearch, "duplicate-search", "Duplicate search",
     "Search progress for the selected folders."},
    {Page::DuplicateResults, "duplicate-results", "Duplicate search results",
     "Compare duplicate folders and files in columns."},
    {Page::UniqueSentences, "unique-sentences", "Find unique sentences",
     "Choose text files or paste text to collect unique sentences."},
    {Page::UniqueSentencesResults, "unique-sentences-results", "Unique sentences",
     "Unique sentences in order. Download them as a text file."},
    {Page::ImageDuplicates, "image-duplicates", "Image perceptual duplicate finding",
     "Find images and videos that look the same."},
    {Page::Settings, "settings", "Settings", "Choose the application theme."},
}};

} // namespace

AppController::AppController() = default;
AppController::~AppController() = default;

Page AppController::currentPage() const noexcept {
    return m_currentPage;
}

const PageInfo& AppController::currentPageInfo() const {
    return infoFor(m_currentPage);
}

bool AppController::canGoBack() const noexcept {
    return !m_history.empty();
}

AppController::ObserverId AppController::addObserver(Observer observer) {
    if (!observer) {
        throw std::invalid_argument("Observer callback must not be empty");
    }

    const ObserverId id = m_nextObserverId++;
    m_observers.push_back(ObserverEntry{id, std::move(observer)});
    return id;
}

void AppController::removeObserver(ObserverId id) {
    const auto it = std::find_if(m_observers.begin(), m_observers.end(),
                                 [id](const ObserverEntry& entry) { return entry.id == id; });
    if (it != m_observers.end()) {
        m_observers.erase(it);
    }
}

void AppController::navigateTo(Page page) {
    // Throws for values that are not part of Page, including values produced
    // by static_cast<Page>(out_of_range_value).
    const PageInfo& info = infoFor(page);
    if (page == m_currentPage) {
        return;
    }

    if (info.page == Page::Home) {
        m_history.clear();
    } else {
        m_history.push_back(m_currentPage);
    }
    m_currentPage = info.page;
    notifyObservers(m_currentPage);
}

void AppController::openDuplicateFiles() {
    navigateTo(Page::DuplicateFiles);
}

void AppController::openDuplicateSearch() {
    navigateTo(Page::DuplicateSearch);
}

void AppController::openDuplicateResults() {
    navigateTo(Page::DuplicateResults);
}

void AppController::openUniqueSentences() {
    navigateTo(Page::UniqueSentences);
}

void AppController::openUniqueSentencesResults() {
    navigateTo(Page::UniqueSentencesResults);
}

void AppController::openImageDuplicates() {
    navigateTo(Page::ImageDuplicates);
}

void AppController::openSettings() {
    navigateTo(Page::Settings);
}

void AppController::goHome() {
    navigateTo(Page::Home);
}

void AppController::goBack() {
    if (m_history.empty()) {
        return;
    }
    const Page previous = m_history.back();
    m_history.pop_back();
    if (previous == m_currentPage) {
        return;
    }
    m_currentPage = previous;
    notifyObservers(m_currentPage);
}

const PageInfo& AppController::infoFor(Page page) {
    const auto index = static_cast<std::size_t>(page);
    if (index >= kPages.size()) {
        throw std::invalid_argument("Unknown page value");
    }
    return kPages.at(index);
}

const std::array<PageInfo, 8>& AppController::allPages() noexcept {
    return kPages;
}

void AppController::notifyObservers(Page page) {
    // Work on a snapshot so an observer can add or remove observers safely.
    std::vector<Observer> snapshot;
    snapshot.reserve(m_observers.size());
    for (const ObserverEntry& entry : m_observers) {
        snapshot.push_back(entry.callback);
    }
    for (const Observer& callback : snapshot) {
        callback(page);
    }
}

} // namespace dupli
