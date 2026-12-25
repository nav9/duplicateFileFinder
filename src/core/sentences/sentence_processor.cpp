#include "core/sentences/sentence_processor.hpp"

#include <cctype>
#include <exception>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace dupli {
namespace {

bool isSentenceEnd(char value) {
    return value == '.' || value == '!' || value == '?';
}

bool isClosingCharacter(char value) {
    return value == '"' || value == '\'' || value == ')' || value == ']' || value == '}';
}

void flushSentence(std::string& current, std::vector<std::string>& sentences) {
    std::string cleaned;
    bool pendingSpace = false;
    for (const char value : current) {
        if (std::isspace(static_cast<unsigned char>(value)) != 0) {
            pendingSpace = true;
            continue;
        }
        if (pendingSpace && !cleaned.empty()) {
            cleaned.push_back(' ');
        }
        cleaned.push_back(value);
        pendingSpace = false;
    }
    current.clear();
    if (!cleaned.empty()) {
        sentences.push_back(std::move(cleaned));
    }
}

} // namespace

std::size_t countTextLines(const std::string& text) {
    if (text.empty()) {
        return 0U;
    }
    std::size_t lines = 1U;
    for (const char value : text) {
        if (value == '\n') {
            ++lines;
        }
    }
    if (text.back() == '\n' && lines > 0U) {
        --lines;
    }
    return lines;
}

PastedTextResult limitPastedText(const std::string& text) {
    PastedTextResult result;
    result.totalLines = countTextLines(text);
    if (result.totalLines <= kMaxPastedLines) {
        result.text = text;
        result.usedLines = result.totalLines;
        result.truncated = false;
        return result;
    }

    std::size_t newlines = 0U;
    std::size_t cutPosition = text.size();
    for (std::size_t index = 0U; index < text.size(); ++index) {
        if (text[index] != '\n') {
            continue;
        }
        if (newlines + 1U == kMaxPastedLines) {
            cutPosition = index;
            break;
        }
        ++newlines;
    }
    result.text = text.substr(0U, cutPosition);
    result.usedLines = countTextLines(result.text);
    result.truncated = true;
    return result;
}

std::vector<std::string> splitSentences(const std::string& text) {
    std::vector<std::string> sentences;
    std::string current;
    for (std::size_t index = 0U; index < text.size(); ++index) {
        const char value = text[index];
        if (value == '\r') {
            continue;
        }
        if (value == '\n') {
            flushSentence(current, sentences);
            continue;
        }
        current.push_back(value);
        if (!isSentenceEnd(value)) {
            continue;
        }
        while (index + 1U < text.size() &&
               (isSentenceEnd(text[index + 1U]) || isClosingCharacter(text[index + 1U]))) {
            current.push_back(text[++index]);
        }
        const bool atEnd = index + 1U >= text.size();
        const bool followedBySpace =
            !atEnd && std::isspace(static_cast<unsigned char>(text[index + 1U])) != 0;
        if (atEnd || followedBySpace) {
            flushSentence(current, sentences);
        }
    }
    flushSentence(current, sentences);
    return sentences;
}

std::vector<std::string> collectUniqueSentences(const std::vector<std::string>& sourceTexts) {
    std::set<std::string> orderedSet;
    for (const std::string& source : sourceTexts) {
        for (const std::string& sentence : splitSentences(source)) {
            orderedSet.insert(sentence);
        }
    }
    return std::vector<std::string>(orderedSet.begin(), orderedSet.end());
}

bool readTextFile(const std::filesystem::path& file, std::string& text, std::string& error) {
    try {
        std::ifstream input(file, std::ios::binary);
        if (!input) {
            error = "cannot open the file";
            return false;
        }
        std::ostringstream buffer;
        buffer << input.rdbuf();
        if (input.bad()) {
            error = "read error";
            return false;
        }
        text = buffer.str();
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    } catch (...) {
        error = "unknown read error";
        return false;
    }
}

bool saveSentencesToFile(const std::filesystem::path& file,
                         const std::vector<std::string>& sentences, std::string& error) {
    try {
        std::ofstream output(file, std::ios::binary | std::ios::trunc);
        if (!output) {
            error = "cannot open the file for writing";
            return false;
        }
        for (const std::string& sentence : sentences) {
            output << sentence << '\n';
        }
        output.flush();
        if (!output) {
            error = "write error";
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    } catch (...) {
        error = "unknown write error";
        return false;
    }
}

} // namespace dupli
