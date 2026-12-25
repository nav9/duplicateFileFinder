#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/settings/app_settings.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

std::string readFile(const std::filesystem::path& file) {
    std::ifstream input(file);
    std::ostringstream text;
    text << input.rdbuf();
    return text.str();
}

} // namespace

BOOST_AUTO_TEST_SUITE(AppSettingsTests)

BOOST_AUTO_TEST_CASE(dark_theme_is_the_default) {
    test::TempDirectory temp;
    AppSettings settings(temp.path() / "settings.conf");
    BOOST_CHECK(settings.theme() == ThemeMode::Dark);
    BOOST_CHECK(settings.includeHiddenFiles());
    BOOST_CHECK(settings.skipSymlinksAndNetworkPaths());
    BOOST_CHECK_EQUAL(std::string(themeModeId(ThemeMode::Dark)), "dark");
    BOOST_CHECK_EQUAL(std::string(themeModeId(ThemeMode::Light)), "light");
}

BOOST_AUTO_TEST_CASE(theme_choice_is_saved_and_reloaded) {
    test::TempDirectory temp;
    const auto file = temp.path() / "nested" / "settings.conf";
    {
        AppSettings settings(file);
        settings.setTheme(ThemeMode::Light);
        BOOST_CHECK(settings.theme() == ThemeMode::Light);
        BOOST_CHECK(std::filesystem::exists(file));
    }

    AppSettings reopened(file);
    BOOST_CHECK(reopened.theme() == ThemeMode::Light);

    reopened.setTheme(ThemeMode::Dark);
    AppSettings reopenedAgain(file);
    BOOST_CHECK(reopenedAgain.theme() == ThemeMode::Dark);
}

BOOST_AUTO_TEST_CASE(duplicate_search_settings_are_saved_and_reloaded) {
    test::TempDirectory temp;
    const auto file = temp.path() / "settings.conf";
    {
        AppSettings settings(file);
        settings.setIncludeHiddenFiles(false);
        BOOST_CHECK(!settings.includeHiddenFiles());
        BOOST_CHECK(settings.skipSymlinksAndNetworkPaths());
        settings.setSkipSymlinksAndNetworkPaths(false);
        BOOST_CHECK(!settings.skipSymlinksAndNetworkPaths());
    }

    const std::string saved = readFile(file);
    BOOST_CHECK(saved.find("include_hidden_files=0") != std::string::npos);
    BOOST_CHECK(saved.find("skip_symlinks_and_network_paths=0") != std::string::npos);

    AppSettings reopened(file);
    BOOST_CHECK(!reopened.includeHiddenFiles());
    BOOST_CHECK(!reopened.skipSymlinksAndNetworkPaths());

    reopened.setIncludeHiddenFiles(true);
    reopened.setSkipSymlinksAndNetworkPaths(true);
    AppSettings reopenedAgain(file);
    BOOST_CHECK(reopenedAgain.includeHiddenFiles());
    BOOST_CHECK(reopenedAgain.skipSymlinksAndNetworkPaths());
}

BOOST_AUTO_TEST_CASE(damaged_settings_fall_back_to_dark) {
    test::TempDirectory temp;
    const auto file = temp.path() / "settings.conf";
    std::ofstream(file) << "theme=purple\nother=value\n";

    AppSettings settings(file);
    BOOST_CHECK(settings.theme() == ThemeMode::Dark);
    BOOST_CHECK(parseThemeMode("light") == ThemeMode::Light);
    BOOST_CHECK(parseThemeMode("unknown") == ThemeMode::Dark);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
