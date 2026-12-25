#define BOOST_TEST_MODULE DupliCoreTests
#include <boost/test/included/unit_test.hpp>

#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/app/app_controller.hpp"

namespace dupli {

// Boost.Test prints compared values when a check fails, so Page needs a
// stream operator in the test translation unit.
std::ostream& operator<<(std::ostream& output, Page page) {
    switch (page) {
    case Page::Home:
        return output << "Home";
    case Page::DuplicateFiles:
        return output << "DuplicateFiles";
    case Page::DuplicateSearch:
        return output << "DuplicateSearch";
    case Page::DuplicateResults:
        return output << "DuplicateResults";
    case Page::UniqueSentences:
        return output << "UniqueSentences";
    case Page::UniqueSentencesResults:
        return output << "UniqueSentencesResults";
    case Page::ImageDuplicates:
        return output << "ImageDuplicates";
    case Page::Settings:
        return output << "Settings";
    }
    return output << "UnknownPage";
}

namespace {

std::string text(std::string_view value) {
    return std::string(value);
}

} // namespace

BOOST_AUTO_TEST_SUITE(AppControllerTests)

BOOST_AUTO_TEST_CASE(initial_state_is_home) {
    AppController controller;

    BOOST_CHECK(controller.currentPage() == Page::Home);
    BOOST_CHECK(!controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().id), "home");
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Duplicate File Finder");
    BOOST_CHECK(!controller.currentPageInfo().description.empty());
}

BOOST_AUTO_TEST_CASE(all_pages_have_stable_ids_and_titles) {
    const auto& pages = AppController::allPages();
    BOOST_REQUIRE_EQUAL(pages.size(), 8U);

    BOOST_CHECK(pages[0].page == Page::Home);
    BOOST_CHECK_EQUAL(text(pages[0].id), "home");

    BOOST_CHECK(pages[1].page == Page::DuplicateFiles);
    BOOST_CHECK_EQUAL(text(pages[1].id), "duplicate-files");
    BOOST_CHECK_EQUAL(text(pages[1].title), "Find duplicate files");

    BOOST_CHECK(pages[2].page == Page::DuplicateSearch);
    BOOST_CHECK_EQUAL(text(pages[2].id), "duplicate-search");
    BOOST_CHECK_EQUAL(text(pages[2].title), "Duplicate search");

    BOOST_CHECK(pages[3].page == Page::DuplicateResults);
    BOOST_CHECK_EQUAL(text(pages[3].id), "duplicate-results");
    BOOST_CHECK_EQUAL(text(pages[3].title), "Duplicate search results");

    BOOST_CHECK(pages[4].page == Page::UniqueSentences);
    BOOST_CHECK_EQUAL(text(pages[4].id), "unique-sentences");
    BOOST_CHECK_EQUAL(text(pages[4].title), "Find unique sentences");

    BOOST_CHECK(pages[5].page == Page::UniqueSentencesResults);
    BOOST_CHECK_EQUAL(text(pages[5].id), "unique-sentences-results");
    BOOST_CHECK_EQUAL(text(pages[5].title), "Unique sentences");

    BOOST_CHECK(pages[6].page == Page::ImageDuplicates);
    BOOST_CHECK_EQUAL(text(pages[6].id), "image-duplicates");
    BOOST_CHECK_EQUAL(text(pages[6].title), "Image perceptual duplicate finding");

    BOOST_CHECK(pages[7].page == Page::Settings);
    BOOST_CHECK_EQUAL(text(pages[7].id), "settings");
    BOOST_CHECK_EQUAL(text(pages[7].title), "Settings");

    for (const PageInfo& info : pages) {
        BOOST_CHECK(!info.description.empty());
        BOOST_CHECK(info.id == AppController::infoFor(info.page).id);
        BOOST_CHECK(info.title == AppController::infoFor(info.page).title);
    }
}

BOOST_AUTO_TEST_CASE(open_duplicate_files_page) {
    AppController controller;
    controller.openDuplicateFiles();

    BOOST_CHECK(controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Find duplicate files");
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().description),
                      "Choose the folders to search for duplicate files.");
}

BOOST_AUTO_TEST_CASE(open_duplicate_search_page_and_go_back_between_duplicate_screens) {
    AppController controller;
    controller.openDuplicateFiles();
    controller.openDuplicateSearch();

    BOOST_CHECK(controller.currentPage() == Page::DuplicateSearch);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Duplicate search");

    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::DuplicateFiles);
    BOOST_CHECK(controller.canGoBack());

    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::Home);
    BOOST_CHECK(!controller.canGoBack());
}

BOOST_AUTO_TEST_CASE(open_duplicate_results_page_and_go_back_to_search) {
    AppController controller;
    controller.openDuplicateFiles();
    controller.openDuplicateSearch();
    controller.openDuplicateResults();

    BOOST_CHECK(controller.currentPage() == Page::DuplicateResults);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Duplicate search results");

    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::DuplicateSearch);
    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::DuplicateFiles);
    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::Home);
    BOOST_CHECK(!controller.canGoBack());
}

BOOST_AUTO_TEST_CASE(open_unique_sentences_page) {
    AppController controller;
    controller.openUniqueSentences();

    BOOST_CHECK(controller.currentPage() == Page::UniqueSentences);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Find unique sentences");
    BOOST_CHECK(controller.currentPageInfo().description.find("text files") !=
                std::string_view::npos);

    controller.openUniqueSentencesResults();
    BOOST_CHECK(controller.currentPage() == Page::UniqueSentencesResults);
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Unique sentences");
    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::UniqueSentences);
    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::Home);
    BOOST_CHECK(!controller.canGoBack());
}

BOOST_AUTO_TEST_CASE(open_image_duplicates_page) {
    AppController controller;
    controller.openImageDuplicates();

    BOOST_CHECK(controller.currentPage() == Page::ImageDuplicates);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title),
                      "Image perceptual duplicate finding");
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().description),
                      "Find images and videos that look the same.");
}

BOOST_AUTO_TEST_CASE(open_settings_page) {
    AppController controller;
    controller.openSettings();

    BOOST_CHECK(controller.currentPage() == Page::Settings);
    BOOST_CHECK(controller.canGoBack());
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().title), "Settings");
    BOOST_CHECK_EQUAL(text(controller.currentPageInfo().description),
                      "Choose the application theme.");
}

BOOST_AUTO_TEST_CASE(go_home_returns_to_home_from_every_page) {
    AppController controller;

    for (const Page page : {Page::DuplicateFiles, Page::DuplicateSearch, Page::DuplicateResults,
                            Page::UniqueSentences, Page::UniqueSentencesResults,
                            Page::ImageDuplicates, Page::Settings}) {
        controller.navigateTo(page);
        BOOST_REQUIRE(controller.currentPage() == page);
        controller.goHome();
        BOOST_CHECK(controller.currentPage() == Page::Home);
        BOOST_CHECK(!controller.canGoBack());
    }
}

BOOST_AUTO_TEST_CASE(go_back_returns_home_from_every_page) {
    AppController controller;

    for (const Page page : {Page::DuplicateFiles, Page::DuplicateSearch, Page::DuplicateResults,
                            Page::UniqueSentences, Page::UniqueSentencesResults,
                            Page::ImageDuplicates, Page::Settings}) {
        controller.navigateTo(page);
        BOOST_REQUIRE(controller.currentPage() == page);
        BOOST_REQUIRE(controller.canGoBack());

        controller.goBack();
        BOOST_CHECK(controller.currentPage() == Page::Home);
        BOOST_CHECK(!controller.canGoBack());
    }
}

BOOST_AUTO_TEST_CASE(go_back_on_home_is_a_no_op) {
    AppController controller;
    std::vector<Page> visited;
    static_cast<void>(controller.addObserver(
        [&visited](Page page) { visited.push_back(page); }));

    controller.goBack();
    BOOST_CHECK(controller.currentPage() == Page::Home);
    BOOST_CHECK(visited.empty());
}

BOOST_AUTO_TEST_CASE(observer_receives_page_changes_once) {
    AppController controller;
    std::vector<Page> visited;
    const auto firstId = controller.addObserver(
        [&visited](Page page) { visited.push_back(page); });
    std::vector<Page> secondObserver;
    static_cast<void>(controller.addObserver(
        [&secondObserver](Page page) { secondObserver.push_back(page); }));

    controller.openDuplicateFiles();
    controller.openDuplicateFiles(); // Already open: no second notification.
    controller.openUniqueSentences();
    controller.openImageDuplicates();
    controller.openSettings();
    controller.goHome();

    const std::vector<Page> expected{Page::DuplicateFiles, Page::UniqueSentences,
                                     Page::ImageDuplicates, Page::Settings, Page::Home};
    BOOST_CHECK_EQUAL_COLLECTIONS(visited.begin(), visited.end(), expected.begin(), expected.end());
    BOOST_CHECK_EQUAL_COLLECTIONS(secondObserver.begin(), secondObserver.end(), expected.begin(),
                                  expected.end());

    controller.removeObserver(firstId);
    controller.openDuplicateFiles();
    BOOST_CHECK_EQUAL(visited.size(), expected.size());
    BOOST_REQUIRE_EQUAL(secondObserver.size(), expected.size() + 1U);
    BOOST_CHECK(secondObserver.back() == Page::DuplicateFiles);
}

BOOST_AUTO_TEST_CASE(observer_removal_is_safe_for_unknown_ids_and_inside_callbacks) {
    AppController controller;
    BOOST_CHECK_NO_THROW(controller.removeObserver(123456U));

    std::vector<Page> visited;
    AppController::ObserverId id = 0;
    id = controller.addObserver([&controller, &visited, &id](Page page) {
        visited.push_back(page);
        controller.removeObserver(id);
    });

    controller.openSettings();
    controller.openDuplicateFiles();

    // The callback removes itself during the first notification. The snapshot
    // taken by AppController keeps that notification safe, and no later one fires.
    BOOST_REQUIRE_EQUAL(visited.size(), 1U);
    BOOST_CHECK(visited.front() == Page::Settings);
}

BOOST_AUTO_TEST_CASE(empty_observer_is_rejected) {
    AppController controller;
    BOOST_CHECK_THROW(static_cast<void>(controller.addObserver({})), std::invalid_argument);
    BOOST_CHECK(controller.currentPage() == Page::Home);
}

BOOST_AUTO_TEST_CASE(invalid_page_is_rejected_and_state_is_unchanged) {
    AppController controller;
    controller.openSettings();

    const auto invalid = static_cast<Page>(AppController::allPages().size());
    BOOST_CHECK_THROW(controller.navigateTo(invalid), std::invalid_argument);
    BOOST_CHECK(controller.currentPage() == Page::Settings);

    BOOST_CHECK_THROW(static_cast<void>(AppController::infoFor(invalid)), std::invalid_argument);
    BOOST_CHECK_THROW(static_cast<void>(AppController::infoFor(static_cast<Page>(-1))),
                      std::invalid_argument);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
