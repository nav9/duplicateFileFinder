#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace dupli {

// Maximum number of lines a pasted text field uses. Longer pasted text is
// shortened to this number of lines.
inline constexpr std::size_t kMaxPastedLines = 2000U;

struct PastedTextResult final {
    std::string text;
    std::size_t totalLines{0U};
    std::size_t usedLines{0U};
    bool truncated{false};
};

// Counts text lines. A final newline does not add an empty line.
[[nodiscard]] std::size_t countTextLines(const std::string& text);

// Limits pasted text to kMaxPastedLines lines and reports the original line
// count and the number of lines that were kept.
[[nodiscard]] PastedTextResult limitPastedText(const std::string& text);

// Splits text into sentences at line ends and at '.', '!' and '?'. Whitespace
// inside a sentence is collapsed to single spaces.
[[nodiscard]] std::vector<std::string> splitSentences(const std::string& text);

// Takes sentences from each source text one by one and adds them to an
// ordered set. The result has no duplicates and is in ascending order.
[[nodiscard]] std::vector<std::string> collectUniqueSentences(
    const std::vector<std::string>& sourceTexts);

// Reads a whole text file into memory. Errors are returned as text.
[[nodiscard]] bool readTextFile(const std::filesystem::path& file, std::string& text,
                                std::string& error);

// Writes one sentence per line. Errors are returned as text.
[[nodiscard]] bool saveSentencesToFile(const std::filesystem::path& file,
                                       const std::vector<std::string>& sentences,
                                       std::string& error);

} // namespace dupli
