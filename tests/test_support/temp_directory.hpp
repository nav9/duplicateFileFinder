#pragma once

#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace dupli::test {

// RAII temporary directory. The directory is removed when the object goes out
// of scope, including when a test fails by throwing an exception.
class TempDirectory final {
public:
    explicit TempDirectory(const std::string& prefix = "dupli-test-") {
        static std::atomic<unsigned long> counter{0};
#if defined(_WIN32)
        const auto processId = static_cast<unsigned long>(_getpid());
#else
        const auto processId = static_cast<unsigned long>(::getpid());
#endif
        const auto base = std::filesystem::temp_directory_path();

        for (int attempt = 0; attempt < 100; ++attempt) {
            const unsigned long sequence = counter.fetch_add(1U);
            auto candidate = base / (prefix + std::to_string(processId) + "-" +
                                     std::to_string(sequence));
            std::error_code error;
            if (std::filesystem::create_directories(candidate, error)) {
                m_path = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("Cannot create a unique temporary directory");
    }

    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(m_path, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    TempDirectory(TempDirectory&&) = delete;
    TempDirectory& operator=(TempDirectory&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return m_path;
    }

    [[nodiscard]] std::filesystem::path operator/(const std::string& child) const {
        return m_path / child;
    }

private:
    std::filesystem::path m_path;
};

} // namespace dupli::test
