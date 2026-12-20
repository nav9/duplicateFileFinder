#include "core/app/app_controller.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace dupli {
namespace {

constexpr std::array<PageInfo, 4> kPages{{
    {Page::Home, "home", "Duplicate File Finder", "Choose what you want to do."},
    {Page::DuplicateFiles, "duplicate-files", "Find duplicate files",
     "Choose the folders to search for duplicate files."},
    {Page::UniqueSentences, "unique-sentences", "Find unique sentences",
     "Unique sentence search will be added in a later step."},
    {Page::Settings, "settings", "Settings", "Settings will be added in a later step."},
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
    return m_currentPage != Page::Home;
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

    m_currentPage = info.page;
    notifyObservers(m_currentPage);
}

void AppController::openDuplicateFiles() {
    navigateTo(Page::DuplicateFiles);
}

void AppController::openUniqueSentences() {
    navigateTo(Page::UniqueSentences);
}

void AppController::openSettings() {
    navigateTo(Page::Settings);
}

void AppController::goBack() {
    if (canGoBack()) {
        navigateTo(Page::Home);
    }
}

const PageInfo& AppController::infoFor(Page page) {
    const auto index = static_cast<std::size_t>(page);
    if (index >= kPages.size()) {
        throw std::invalid_argument("Unknown page value");
    }
    return kPages.at(index);
}

const std::array<PageInfo, 4>& AppController::allPages() noexcept {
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
