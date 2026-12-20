#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>

namespace dupli {

enum class LogLevel {
    Debug,
    Info,
    Warning,
    Error,
};

[[nodiscard]] std::string_view toString(LogLevel level) noexcept;

struct LoggerOptions final {
    std::filesystem::path directory;
    std::string fileName{"dupli.log"};
    std::uintmax_t maxFileSize{1024U * 1024U};
    std::size_t maxRotatedFiles{5U};
    LogLevel minimumLevel{LogLevel::Info};
};

// Thread-safe, append-only log writer with size-based rotation.
//
// File layout:
//   dupli.log      active file
//   dupli.1.log    newest rotated file
//   dupli.2.log    next older file
//   ...
//   dupli.N.log    oldest retained file (N = maxRotatedFiles)
//
// The constructor throws std::invalid_argument for invalid options and
// std::runtime_error when the log directory or file cannot be created.
// log() never throws: an I/O failure is stored in lastError() and reported
// on std::cerr, so logging cannot crash the GUI.
class RotatingFileLogger final {
public:
    explicit RotatingFileLogger(LoggerOptions options);
    ~RotatingFileLogger();

    RotatingFileLogger(const RotatingFileLogger&) = delete;
    RotatingFileLogger& operator=(const RotatingFileLogger&) = delete;
    RotatingFileLogger(RotatingFileLogger&&) = delete;
    RotatingFileLogger& operator=(RotatingFileLogger&&) = delete;

    void log(LogLevel level, std::string_view message) noexcept;
    void debug(std::string_view message) noexcept;
    void info(std::string_view message) noexcept;
    void warning(std::string_view message) noexcept;
    void error(std::string_view message) noexcept;

    [[nodiscard]] const std::filesystem::path& activeFile() const noexcept;
    [[nodiscard]] std::string lastError() const;

private:
    void writeLineLocked(std::string_view line);
    void rotateLocked();
    void openActiveLocked(bool truncate);

    [[nodiscard]] std::filesystem::path rotatedPath(std::size_t index) const;
    [[nodiscard]] static std::string formatLine(LogLevel level, std::string_view message,
                                                std::chrono::system_clock::time_point time);
    [[nodiscard]] static std::string sanitizeMessage(std::string_view message);

    LoggerOptions m_options;
    std::filesystem::path m_activeFile;
    mutable std::mutex m_mutex;
    std::ofstream m_stream;
    std::uintmax_t m_currentSize{0};
    std::string m_lastError;
};

} // namespace dupli
