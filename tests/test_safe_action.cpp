#include <boost/test/unit_test.hpp>

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "core/app/safe_action.hpp"
#include "core/logging/rotating_file_logger.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

struct SafeActionFixture {
    test::TempDirectory temp;
    RotatingFileLogger logger{[this] {
        LoggerOptions options;
        options.directory = temp / "logs";
        return options;
    }()};
};

} // namespace

BOOST_AUTO_TEST_SUITE(SafeActionTests)

BOOST_AUTO_TEST_CASE(runs_a_normal_action_without_logging_an_error) {
    SafeActionFixture fixture;
    bool ran = false;

    BOOST_CHECK_NO_THROW(runSafely("normal action", fixture.logger, [&ran] { ran = true; }));

    BOOST_CHECK(ran);
    BOOST_CHECK(readFile(fixture.logger.activeFile())
                    .find("[ERROR]") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(converts_standard_exceptions_into_one_error_log_entry) {
    SafeActionFixture fixture;

    BOOST_CHECK_NO_THROW(runSafely("test action", fixture.logger, [] {
        throw std::runtime_error("something failed");
    }));

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[ERROR] Action failed (test action): something failed\n") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(converts_unknown_exceptions_into_one_error_log_entry) {
    SafeActionFixture fixture;

    BOOST_CHECK_NO_THROW(runSafely("unknown test", fixture.logger, [] { throw 42; }));

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[ERROR] Action failed (unknown test): unknown error\n") !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(handles_missing_action_names_and_empty_operations) {
    SafeActionFixture fixture;

    BOOST_CHECK_NO_THROW(runSafely(nullptr, fixture.logger, [] { throw std::runtime_error("x"); }));
    BOOST_CHECK_NO_THROW(runSafely("empty test", fixture.logger, {}));

    const std::string log = readFile(fixture.logger.activeFile());
    BOOST_CHECK(log.find("[ERROR] Action failed (unknown action): x\n") != std::string::npos);
    BOOST_CHECK(log.find("[ERROR] Action failed (empty test): no operation was provided\n") !=
                std::string::npos);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
