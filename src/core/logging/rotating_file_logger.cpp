#include "core/logging/rotating_file_logger.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace dupli {
namespace {

void validateOptions(const LoggerOptions& options) {
    if (options.directory.empty()) {
        throw std::invalid_argument("Log directory must not be empty");
    }
    if (options.fileName.empty() || options.fileName == "." || options.fileName == "..") {
        throw std::invalid_argument("Log file name must be a regular file name");
    }
    if (options.fileName.find('/') != std::string::npos ||
        options.fileName.find('\\') != std::string::npos ||
        options.fileName.find('\0') != std::string::npos) {
        throw std::invalid_argument("Log file name must not contain path separators");
    }
    if (options.maxFileSize == 0U) {
        throw std::invalid_argument("Maximum log file size must be greater than zero");
    }
    if (options.maxRotatedFiles == 0U) {
        throw std::invalid_argument("At least one rotated log file must be retained");
    }
}

std::string describeError(const std::filesystem::path& path, const std::error_code& error) {
    return "'" + path.string() + "': " + error.message();
}

} // namespace

std::string_view toString(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warning:
        return "WARNING";
    case LogLevel::Error:
        return "ERROR";
    }
    return "UNKNOWN";
}

RotatingFileLogger::RotatingFileLogger(LoggerOptions options) : m_options(std::move(options)) {
    validateOptions(m_options);

    std::error_code error;
    std::filesystem::create_directories(m_options.directory, error);
    if (error) {
        throw std::runtime_error("Cannot create log directory " +
                                 describeError(m_options.directory, error));
    }
    if (!std::filesystem::is_directory(m_options.directory, error) || error) {
        throw std::runtime_error("Log directory path is not a directory: '" +
                                 m_options.directory.string() + "'");
    }

    m_activeFile = m_options.directory / m_options.fileName;
    openActiveLocked(false);
}

RotatingFileLogger::~RotatingFileLogger() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_stream.is_open()) {
        m_stream.flush();
        m_stream.close();
    }
}

void RotatingFileLogger::log(LogLevel level, std::string_view message) noexcept {
    if (static_cast<int>(level) < static_cast<int>(m_options.minimumLevel)) {
        return;
    }

    try {
        const std::string line = formatLine(level, message, std::chrono::system_clock::now());
        std::lock_guard<std::mutex> lock(m_mutex);

        // Rotate before writing when the new line would exceed the size limit.
        // An empty active file always accepts the line, even if the line alone
        // is larger than maxFileSize. This prevents an endless rotation loop.
        if (m_currentSize > 0U &&
            (m_currentSize >= m_options.maxFileSize ||
             line.size() > m_options.maxFileSize - m_currentSize)) {
            rotateLocked();
        }

        writeLineLocked(line);
        m_currentSize += line.size();
    } catch (const std::exception& exception) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError = exception.what();
        std::cerr << "[dupli] Log error: " << m_lastError << '\n';
    } catch (...) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError = "Unknown logging failure";
        std::cerr << "[dupli] Log error: " << m_lastError << '\n';
    }
}

void RotatingFileLogger::debug(std::string_view message) noexcept {
    log(LogLevel::Debug, message);
}

void RotatingFileLogger::info(std::string_view message) noexcept {
    log(LogLevel::Info, message);
}

void RotatingFileLogger::warning(std::string_view message) noexcept {
    log(LogLevel::Warning, message);
}

void RotatingFileLogger::error(std::string_view message) noexcept {
    log(LogLevel::Error, message);
}

const std::filesystem::path& RotatingFileLogger::activeFile() const noexcept {
    return m_activeFile;
}

std::string RotatingFileLogger::lastError() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

void RotatingFileLogger::writeLineLocked(std::string_view line) {
    if (!m_stream.is_open()) {
        openActiveLocked(false);
    }

    m_stream.write(line.data(), static_cast<std::streamsize>(line.size()));
    m_stream.flush();
    if (!m_stream) {
        throw std::runtime_error("Cannot write log file '" + m_activeFile.string() + "'");
    }
}

void RotatingFileLogger::rotateLocked() {
    if (m_stream.is_open()) {
        m_stream.flush();
        if (!m_stream) {
            throw std::runtime_error("Cannot flush log file '" + m_activeFile.string() + "'");
        }
        m_stream.close();
    }

    std::error_code error;

    // Drop the oldest file. Removing a missing file is not an error.
    const std::filesystem::path oldest = rotatedPath(m_options.maxRotatedFiles);
    const bool oldestExists = std::filesystem::exists(oldest, error);
    if (error) {
        throw std::runtime_error("Cannot inspect rotated log " + describeError(oldest, error));
    }
    if (oldestExists) {
        std::filesystem::remove(oldest, error);
        if (error) {
            throw std::runtime_error("Cannot remove old log " + describeError(oldest, error));
        }
    }

    // Move each rotated file to the next higher index.
    for (std::size_t index = m_options.maxRotatedFiles; index > 1U; --index) {
        const std::filesystem::path from = rotatedPath(index - 1U);
        const std::filesystem::path to = rotatedPath(index);
        error.clear();
        const bool fromExists = std::filesystem::exists(from, error);
        if (error) {
            throw std::runtime_error("Cannot inspect rotated log " + describeError(from, error));
        }
        if (!fromExists) {
            continue;
        }
        std::filesystem::rename(from, to, error);
        if (error) {
            throw std::runtime_error("Cannot rotate log " + describeError(from, error));
        }
    }

    error.clear();
    const bool activeExists = std::filesystem::exists(m_activeFile, error);
    if (error) {
        throw std::runtime_error("Cannot inspect log file " + describeError(m_activeFile, error));
    }
    if (activeExists) {
        const std::filesystem::path newest = rotatedPath(1U);
        std::filesystem::rename(m_activeFile, newest, error);
        if (error) {
            throw std::runtime_error("Cannot rotate log " + describeError(m_activeFile, error));
        }
    }

    m_currentSize = 0U;
    openActiveLocked(true);
}

void RotatingFileLogger::openActiveLocked(bool truncate) {
    if (m_stream.is_open()) {
        m_stream.close();
    }
    m_stream.clear();

    const std::ios::openmode mode =
        std::ios::out | (truncate ? std::ios::trunc : std::ios::app);
    m_stream.open(m_activeFile, mode);
    if (!m_stream.is_open()) {
        throw std::runtime_error("Cannot open log file '" + m_activeFile.string() + "'");
    }

    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(m_activeFile, error);
    if (error) {
        throw std::runtime_error("Cannot read log file size " +
                                 describeError(m_activeFile, error));
    }
    m_currentSize = size;
}

std::filesystem::path RotatingFileLogger::rotatedPath(std::size_t index) const {
    // "dupli.log" becomes "dupli.1.log". A name without an extension becomes
    // "name.1". Both forms stay in the same directory.
    const std::filesystem::path name(m_options.fileName);
    const std::string stem = name.stem().string();
    const std::string extension = name.extension().string();
    return m_options.directory / (stem + "." + std::to_string(index) + extension);
}

std::string RotatingFileLogger::formatLine(LogLevel level, std::string_view message,
                                           std::chrono::system_clock::time_point time) {
    const std::time_t rawTime = std::chrono::system_clock::to_time_t(time);
    std::tm localTime{};
#if defined(_WIN32)
    localtime_s(&localTime, &rawTime);
#else
    localtime_r(&rawTime, &localTime);
#endif

    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count() %
        1000;

    std::ostringstream output;
    output << '[' << std::put_time(&localTime, "%Y-%m-%d %H:%M:%S") << '.' << std::setfill('0')
           << std::setw(3) << milliseconds << "] [" << toString(level) << "] "
           << sanitizeMessage(message) << '\n';
    return output.str();
}

std::string RotatingFileLogger::sanitizeMessage(std::string_view message) {
    std::string sanitized;
    sanitized.reserve(message.size());
    for (const char character : message) {
        switch (character) {
        case '\n':
            sanitized += "\\n";
            break;
        case '\r':
            sanitized += "\\r";
            break;
        default:
            sanitized.push_back(character);
            break;
        }
    }
    return sanitized;
}

} // namespace dupli
