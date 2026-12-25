#include <boost/test/unit_test.hpp>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "core/sentences/sentence_processor.hpp"
#include "test_support/temp_directory.hpp"

namespace dupli {
namespace {

std::string linesText(std::size_t lineCount) {
    std::string text;
    for (std::size_t index = 0U; index < lineCount; ++index) {
        if (index > 0U) {
            text.push_back('\n');
        }
        text += "line " + std::to_string(index);
    }
    return text;
}

} // namespace

BOOST_AUTO_TEST_SUITE(SentenceProcessorTests)

BOOST_AUTO_TEST_CASE(count_text_lines_handles_empty_and_final_newline) {
    BOOST_CHECK_EQUAL(countTextLines(""), 0U);
    BOOST_CHECK_EQUAL(countTextLines("one"), 1U);
    BOOST_CHECK_EQUAL(countTextLines("one\n"), 1U);
    BOOST_CHECK_EQUAL(countTextLines("one\ntwo"), 2U);
    BOOST_CHECK_EQUAL(countTextLines("one\ntwo\n"), 2U);
}

BOOST_AUTO_TEST_CASE(limit_pasted_text_keeps_short_text) {
    const PastedTextResult result = limitPastedText("First line\nSecond line");
    BOOST_CHECK(!result.truncated);
    BOOST_CHECK_EQUAL(result.totalLines, 2U);
    BOOST_CHECK_EQUAL(result.usedLines, 2U);
    BOOST_CHECK_EQUAL(result.text, "First line\nSecond line");
}

BOOST_AUTO_TEST_CASE(limit_pasted_text_truncates_to_max_lines_and_reports_counts) {
    const std::size_t extraLines = 5U;
    const std::string text = linesText(kMaxPastedLines + extraLines);

    const PastedTextResult result = limitPastedText(text);
    BOOST_CHECK(result.truncated);
    BOOST_CHECK_EQUAL(result.totalLines, kMaxPastedLines + extraLines);
    BOOST_CHECK_EQUAL(result.usedLines, kMaxPastedLines);
    BOOST_CHECK_EQUAL(countTextLines(result.text), kMaxPastedLines);
    BOOST_CHECK(result.text.find("line 0") == 0U);
    BOOST_CHECK(result.text.find("line " + std::to_string(kMaxPastedLines)) ==
                std::string::npos);
    BOOST_CHECK(result.text.find("line " + std::to_string(kMaxPastedLines - 1U)) !=
                std::string::npos);
}

BOOST_AUTO_TEST_CASE(limit_pasted_text_truncates_text_ending_with_newline) {
    const std::string text = linesText(kMaxPastedLines + 2U) + "\n";
    const PastedTextResult result = limitPastedText(text);
    BOOST_CHECK(result.truncated);
    BOOST_CHECK_EQUAL(result.usedLines, kMaxPastedLines);
    BOOST_CHECK_EQUAL(countTextLines(result.text), kMaxPastedLines);
}

BOOST_AUTO_TEST_CASE(split_sentences_splits_at_punctuation_and_lines) {
    const auto sentences =
        splitSentences("Hello world. How are you? Great!\nA line without a stop\r\n"
                       "  Spaced   words. \"Quote.\"  ");
    BOOST_REQUIRE_EQUAL(sentences.size(), 6U);
    BOOST_CHECK_EQUAL(sentences[0], "Hello world.");
    BOOST_CHECK_EQUAL(sentences[1], "How are you?");
    BOOST_CHECK_EQUAL(sentences[2], "Great!");
    BOOST_CHECK_EQUAL(sentences[3], "A line without a stop");
    BOOST_CHECK_EQUAL(sentences[4], "Spaced words.");
    BOOST_CHECK_EQUAL(sentences[5], "\"Quote.\"");
}

BOOST_AUTO_TEST_CASE(collect_unique_sentences_returns_sorted_set_without_duplicates) {
    const std::vector<std::string> sources{
        "Beta sentence. Alpha sentence.",
        "Gamma sentence!\nAlpha sentence. Beta sentence?",
    };
    const std::vector<std::string> sentences = collectUniqueSentences(sources);
    const std::vector<std::string> expected{
        "Alpha sentence.", "Beta sentence.", "Beta sentence?", "Gamma sentence!",
    };
    BOOST_CHECK(sentences == expected);
}

BOOST_AUTO_TEST_CASE(save_and_read_sentences_file_round_trip) {
    test::TempDirectory temp;
    const std::filesystem::path file = temp.path() / "sentences.txt";
    const std::vector<std::string> sentences{"First sentence.", "Second sentence?",
                                             "Third sentence!"};
    std::string error;
    BOOST_CHECK(saveSentencesToFile(file, sentences, error));
    BOOST_CHECK(error.empty());

    std::string text;
    BOOST_CHECK(readTextFile(file, text, error));
    BOOST_CHECK_EQUAL(text, "First sentence.\nSecond sentence?\nThird sentence!\n");

    std::string missingText;
    BOOST_CHECK(!readTextFile(temp.path() / "missing.txt", missingText, error));
    BOOST_CHECK(!error.empty());
}

BOOST_AUTO_TEST_CASE(save_sentences_reports_missing_folder) {
    test::TempDirectory temp;
    const std::filesystem::path file = temp.path() / "missing-folder" / "sentences.txt";
    std::string error;
    BOOST_CHECK(!saveSentencesToFile(file, {"One sentence."}, error));
    BOOST_CHECK(!error.empty());
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
