#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "core/logging/rotating_file_logger.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

namespace fs = std::filesystem;

std::string readFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
}

std::size_t lineCount(const std::string& content) {
    return static_cast<std::size_t>(std::count(content.begin(), content.end(), '\n'));
}

std::vector<fs::path> logFiles(const fs::path& directory) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// Returns the numeric value of the last marker "msg-NNN" in the content.
int lastMarker(const std::string& content) {
    const std::string marker = "msg-";
    const auto position = content.rfind(marker);
    if (position == std::string::npos) {
        return -1;
    }
    return std::stoi(content.substr(position + marker.size(), 3U));
}

struct LoggerFixture {
    test::TempDirectory temp;
    fs::path logDirectory{temp / "logs"};
    fs::path activeFile{logDirectory / "dupli.log"};

    LoggerOptions options(std::uintmax_t maxSize = 1024U * 1024U,
                          std::size_t maxFiles = 5U,
                          LogLevel minimumLevel = LogLevel::Info) const {
        LoggerOptions result;
        result.directory = logDirectory;
        result.fileName = "dupli.log";
        result.maxFileSize = maxSize;
        result.maxRotatedFiles = maxFiles;
        result.minimumLevel = minimumLevel;
        return result;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(RotatingFileLoggerTests)

BOOST_AUTO_TEST_CASE(level_names_are_stable) {
    BOOST_CHECK_EQUAL(toString(LogLevel::Debug), "DEBUG");
    BOOST_CHECK_EQUAL(toString(LogLevel::Info), "INFO");
    BOOST_CHECK_EQUAL(toString(LogLevel::Warning), "WARNING");
    BOOST_CHECK_EQUAL(toString(LogLevel::Error), "ERROR");
}

BOOST_AUTO_TEST_CASE(rejects_invalid_options) {
    const test::TempDirectory temp;
    LoggerOptions base;
    base.directory = temp / "logs";

    LoggerOptions options = base;
    options.directory.clear();
    BOOST_CHECK_THROW((RotatingFileLogger{options}), std::invalid_argument);

    for (const std::string& fileName :
         {std::string(), std::string("."), std::string(".."), std::string("sub/file.log"),
          std::string(R"(sub\file.log)"), std::string("bad\0name.log", 12)}) {
        options = base;
        options.fileName = fileName;
        BOOST_CHECK_THROW((RotatingFileLogger{options}), std::invalid_argument);
    }

    options = base;
    options.maxFileSize = 0U;
    BOOST_CHECK_THROW((RotatingFileLogger{options}), std::invalid_argument);

    options = base;
    options.maxRotatedFiles = 0U;
    BOOST_CHECK_THROW((RotatingFileLogger{options}), std::invalid_argument);

    BOOST_CHECK(!fs::exists(base.directory));
}

BOOST_AUTO_TEST_CASE(rejects_paths_that_are_not_usable_files) {
    const test::TempDirectory temp;

    const fs::path filePath = temp / "not-a-directory";
    writeFile(filePath, "content");
    LoggerOptions options;
    options.directory = filePath;
    BOOST_CHECK_THROW((RotatingFileLogger{options}), std::runtime_error);

    const fs::path directory = temp / "dir";
    fs::create_directories(directory / "dupli.log");
    options = LoggerOptions{};
    options.directory = directory;
    BOOST_CHECK_THROW((RotatingFileLogger{options}), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(creates_nested_directories_and_flushes_each_line) {
    const test::TempDirectory temp;
    LoggerOptions options;
    options.directory = temp / "nested" / "state" / "logs";

    RotatingFileLogger logger(options);
    BOOST_CHECK(logger.activeFile() == options.directory / "dupli.log");
    BOOST_CHECK(logger.lastError().empty());

    logger.info("hello world");

    // No destructor has run yet: the line must already be visible to a reader.
    const std::string content = readFile(logger.activeFile());
    BOOST_CHECK(content.find("[INFO] hello world\n") != std::string::npos);
    BOOST_REQUIRE(!content.empty());
    BOOST_CHECK_EQUAL(content.front(), '[');
    BOOST_CHECK_EQUAL(lineCount(content), 1U);
    BOOST_CHECK(logger.lastError().empty());
}

BOOST_AUTO_TEST_CASE(writes_every_level_when_debug_is_allowed) {
    LoggerFixture fixture;
    RotatingFileLogger logger(fixture.options(1024U * 1024U, 5U, LogLevel::Debug));

    logger.debug("debug entry");
    logger.info("info entry");
    logger.warning("warning entry");
    logger.error("error entry");

    const std::string content = readFile(fixture.activeFile);
    BOOST_CHECK(content.find("[DEBUG] debug entry\n") != std::string::npos);
    BOOST_CHECK(content.find("[INFO] info entry\n") != std::string::npos);
    BOOST_CHECK(content.find("[WARNING] warning entry\n") != std::string::npos);
    BOOST_CHECK(content.find("[ERROR] error entry\n") != std::string::npos);
    BOOST_CHECK_EQUAL(lineCount(content), 4U);
}

BOOST_AUTO_TEST_CASE(filters_levels_below_minimum) {
    LoggerFixture fixture;
    RotatingFileLogger logger(fixture.options(1024U * 1024U, 5U, LogLevel::Warning));

    logger.debug("hidden debug");
    logger.info("hidden info");
    logger.warning("visible warning");
    logger.error("visible error");

    const std::string content = readFile(fixture.activeFile);
    BOOST_CHECK(content.find("hidden debug") == std::string::npos);
    BOOST_CHECK(content.find("hidden info") == std::string::npos);
    BOOST_CHECK(content.find("[DEBUG]") == std::string::npos);
    BOOST_CHECK(content.find("[INFO]") == std::string::npos);
    BOOST_CHECK(content.find("[WARNING] visible warning\n") != std::string::npos);
    BOOST_CHECK(content.find("[ERROR] visible error\n") != std::string::npos);
    BOOST_CHECK_EQUAL(lineCount(content), 2U);
}

BOOST_AUTO_TEST_CASE(sanitizes_newlines_and_preserves_utf8) {
    LoggerFixture fixture;
    RotatingFileLogger logger(fixture.options());

    logger.info("first\nsecond\r\nthird caf\xC3\xA9");

    const std::string content = readFile(fixture.activeFile);
    // One log event stays on one physical line, so log text cannot forge a
    // second timestamped entry. CR and LF are written as visible escapes.
    BOOST_CHECK(content.find("first\\nsecond\\r\\nthird caf\xC3\xA9\n") != std::string::npos);
    BOOST_CHECK_EQUAL(lineCount(content), 1U);
}

BOOST_AUTO_TEST_CASE(rotates_files_and_drops_oldest_entries) {
    LoggerFixture fixture;
    {
        RotatingFileLogger logger(fixture.options(90U, 2U, LogLevel::Debug));
        for (int number = 100; number <= 111; ++number) {
            logger.info("msg-" + std::to_string(number));
        }
    }

    const std::vector<fs::path> files = logFiles(fixture.logDirectory);
    BOOST_REQUIRE_EQUAL(files.size(), 3U); // active + two rotated files
    BOOST_CHECK(fs::exists(fixture.activeFile));
    BOOST_CHECK(fs::exists(fixture.logDirectory / "dupli.1.log"));
    BOOST_CHECK(fs::exists(fixture.logDirectory / "dupli.2.log"));
    BOOST_CHECK(!fs::exists(fixture.logDirectory / "dupli.3.log"));

    const std::string active = readFile(fixture.activeFile);
    const std::string newest = readFile(fixture.logDirectory / "dupli.1.log");
    const std::string older = readFile(fixture.logDirectory / "dupli.2.log");

    // Each file holds two messages. With three retained files (active + two
    // rotated), messages 100-105 are gone and 106-111 remain.
    // .1 is newer than .2, and the active file holds the latest entry.
    BOOST_CHECK(lastMarker(newest) > lastMarker(older));
    BOOST_CHECK_EQUAL(lastMarker(active), 111);
    BOOST_CHECK(newest.find("msg-108") != std::string::npos);
    BOOST_CHECK(newest.find("msg-109") != std::string::npos);
    BOOST_CHECK(older.find("msg-106") != std::string::npos);
    BOOST_CHECK(older.find("msg-107") != std::string::npos);

    const std::string all = older + newest + active;
    for (int number = 100; number <= 105; ++number) {
        BOOST_CHECK(all.find("msg-" + std::to_string(number)) == std::string::npos);
    }
    for (int number = 106; number <= 111; ++number) {
        BOOST_CHECK(all.find("msg-" + std::to_string(number)) != std::string::npos);
    }
}

BOOST_AUTO_TEST_CASE(keeps_only_one_rotated_file_when_limit_is_one) {
    LoggerFixture fixture;
    {
        RotatingFileLogger logger(fixture.options(90U, 1U));
        for (int number = 200; number <= 207; ++number) {
            logger.info("msg-" + std::to_string(number));
        }
    }

    const std::vector<fs::path> files = logFiles(fixture.logDirectory);
    BOOST_REQUIRE_EQUAL(files.size(), 2U);
    BOOST_CHECK(fs::exists(fixture.activeFile));
    BOOST_CHECK(fs::exists(fixture.logDirectory / "dupli.1.log"));
    BOOST_CHECK(!fs::exists(fixture.logDirectory / "dupli.2.log"));

    const std::string rotated = readFile(fixture.logDirectory / "dupli.1.log");
    const std::string active = readFile(fixture.activeFile);
    BOOST_CHECK(lastMarker(active) > lastMarker(rotated));
    BOOST_CHECK(rotated.find("msg-200") == std::string::npos);
}

BOOST_AUTO_TEST_CASE(appends_to_an_existing_log) {
    LoggerFixture fixture;
    fs::create_directories(fixture.logDirectory);
    writeFile(fixture.activeFile, "old-entry\n");

    {
        RotatingFileLogger logger(fixture.options());
        logger.info("new-entry");
    }

    const std::string content = readFile(fixture.activeFile);
    BOOST_CHECK(content.rfind("old-entry\n", 0U) == 0U);
    BOOST_CHECK(content.find("[INFO] new-entry\n") != std::string::npos);
    BOOST_CHECK_EQUAL(logFiles(fixture.logDirectory).size(), 1U);
}

BOOST_AUTO_TEST_CASE(accounts_for_existing_size_before_rotating) {
    LoggerFixture fixture;
    fs::create_directories(fixture.logDirectory);
    writeFile(fixture.activeFile, std::string(80U, 'x'));

    {
        RotatingFileLogger logger(fixture.options(100U, 2U));
        logger.info("after");
    }

    const fs::path rotated = fixture.logDirectory / "dupli.1.log";
    BOOST_REQUIRE(fs::exists(rotated));
    BOOST_CHECK_EQUAL(readFile(rotated), std::string(80U, 'x'));
    const std::string active = readFile(fixture.activeFile);
    BOOST_CHECK(active.find("[INFO] after\n") != std::string::npos);
    BOOST_CHECK_EQUAL(logFiles(fixture.logDirectory).size(), 2U);
}

BOOST_AUTO_TEST_CASE(writes_an_oversized_line_without_rotating_forever) {
    LoggerFixture fixture;
    {
        RotatingFileLogger logger(fixture.options(32U, 2U));
        logger.info(std::string(200U, 'A'));
        logger.info("small");
        BOOST_REQUIRE(logger.lastError().empty());

        const std::vector<fs::path> files = logFiles(fixture.logDirectory);
        BOOST_REQUIRE_EQUAL(files.size(), 2U);
        const std::string rotated = readFile(fixture.logDirectory / "dupli.1.log");
        const std::string active = readFile(fixture.activeFile);
        BOOST_CHECK(rotated.find(std::string(200U, 'A')) != std::string::npos);
        BOOST_CHECK(active.find("[INFO] small\n") != std::string::npos);
    }

    BOOST_CHECK(!fs::exists(fixture.logDirectory / "dupli.2.log"));
}

BOOST_AUTO_TEST_CASE(rotates_names_without_an_extension) {
    LoggerFixture fixture;
    LoggerOptions options = fixture.options(40U, 1U);
    options.fileName = "application";

    {
        RotatingFileLogger logger(options);
        logger.info("message one that is long enough");
        logger.info("message two");
    }

    BOOST_CHECK(fs::exists(fixture.logDirectory / "application"));
    BOOST_CHECK(fs::exists(fixture.logDirectory / "application.1"));
    BOOST_CHECK_EQUAL(logFiles(fixture.logDirectory).size(), 2U);
}

BOOST_AUTO_TEST_CASE(concurrent_writes_produce_complete_non_interleaved_lines) {
    LoggerFixture fixture;
    RotatingFileLogger logger(fixture.options(1024U * 1024U, 3U, LogLevel::Debug));

    constexpr int kThreadCount = 4;
    constexpr int kMessagesPerThread = 40;
    std::vector<std::thread> threads;
    threads.reserve(kThreadCount);

    for (int threadIndex = 0; threadIndex < kThreadCount; ++threadIndex) {
        threads.emplace_back([&logger, threadIndex] {
            for (int messageIndex = 0; messageIndex < kMessagesPerThread; ++messageIndex) {
                logger.info("thread-" + std::to_string(threadIndex) + "-msg-" +
                            std::to_string(messageIndex));
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }

    const std::string content = readFile(fixture.activeFile);
    BOOST_REQUIRE_EQUAL(lineCount(content),
                        static_cast<std::size_t>(kThreadCount * kMessagesPerThread));

    for (int threadIndex = 0; threadIndex < kThreadCount; ++threadIndex) {
        for (int messageIndex = 0; messageIndex < kMessagesPerThread; ++messageIndex) {
            const std::string marker = "thread-" + std::to_string(threadIndex) + "-msg-" +
                                       std::to_string(messageIndex);
            BOOST_CHECK_MESSAGE(content.find(marker) != std::string::npos,
                                "Missing log entry: " << marker);
        }
    }

    std::size_t lineStart = 0U;
    while (lineStart < content.size()) {
        const auto lineEnd = content.find('\n', lineStart);
        BOOST_REQUIRE(lineEnd != std::string::npos);
        const std::string_view line(content.data() + lineStart, lineEnd - lineStart);
        BOOST_CHECK_MESSAGE(line.rfind("[20", 0U) == 0U && line.find("[INFO] thread-") !=
                                                          std::string_view::npos,
                            "Interleaved or incomplete log line: " << line);
        lineStart = lineEnd + 1U;
    }
    BOOST_CHECK(logger.lastError().empty());
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
