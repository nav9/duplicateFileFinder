#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <string_view>
#include <vector>

namespace dupli {

enum class Page {
    Home,
    DuplicateFiles,
    DuplicateSearch,
    DuplicateResults,
    UniqueSentences,
    UniqueSentencesResults,
    ImageDuplicates,
    Settings,
};

struct PageInfo final {
    Page page;
    std::string_view id;
    std::string_view title;
    std::string_view description;
};

// Owns the navigation state of the main window. It has no GUI dependency, so
// the navigation rules can be tested without a display server.
class AppController final {
public:
    using Observer = std::function<void(Page)>;
    using ObserverId = std::size_t;

    AppController();
    ~AppController();

    AppController(const AppController&) = delete;
    AppController& operator=(const AppController&) = delete;
    AppController(AppController&&) = delete;
    AppController& operator=(AppController&&) = delete;

    [[nodiscard]] Page currentPage() const noexcept;
    [[nodiscard]] const PageInfo& currentPageInfo() const;
    [[nodiscard]] bool canGoBack() const noexcept;

    // Returns an ID that can be passed to removeObserver().
    // Throws std::invalid_argument when the observer is empty.
    ObserverId addObserver(Observer observer);
    void removeObserver(ObserverId id);

    // Throws std::invalid_argument when the page is not a valid Page value.
    void navigateTo(Page page);
    void openDuplicateFiles();
    void openDuplicateSearch();
    void openDuplicateResults();
    void openUniqueSentences();
    void openUniqueSentencesResults();
    void openImageDuplicates();
    void openSettings();
    void goHome();
    void goBack();

    // Throws std::invalid_argument when the page is not a valid Page value.
    [[nodiscard]] static const PageInfo& infoFor(Page page);
    [[nodiscard]] static const std::array<PageInfo, 8>& allPages() noexcept;

private:
    struct ObserverEntry final {
        ObserverId id;
        Observer callback;
    };

    void notifyObservers(Page page);

    Page m_currentPage{Page::Home};
    std::vector<Page> m_history;
    ObserverId m_nextObserverId{1};
    std::vector<ObserverEntry> m_observers;
};

} // namespace dupli
