#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "blake3.h"

namespace dupli {

constexpr std::size_t kBlake3HashSize = 32U;
using HashBytes = std::array<std::uint8_t, kBlake3HashSize>;

// Incremental BLAKE3 hash. The vendored portable C implementation is linked
// into the executable, so no external BLAKE3 library is needed.
class Blake3Hasher final {
public:
    Blake3Hasher();
    ~Blake3Hasher() = default;

    Blake3Hasher(const Blake3Hasher&) = delete;
    Blake3Hasher& operator=(const Blake3Hasher&) = delete;
    Blake3Hasher(Blake3Hasher&&) = delete;
    Blake3Hasher& operator=(Blake3Hasher&&) = delete;

    void update(const void* data, std::size_t length);
    void update(std::string_view data);

    // Finishes the hash. The hasher must not be used again afterwards.
    [[nodiscard]] HashBytes finalize();
    [[nodiscard]] std::string finalizeHex();

    [[nodiscard]] static HashBytes hashBytes(std::string_view data);
    [[nodiscard]] static std::string hashBytesHex(std::string_view data);
    [[nodiscard]] static std::string toHex(const HashBytes& hash);
    [[nodiscard]] static bool fromHex(std::string_view hex, HashBytes& out);

private:
    blake3_hasher m_hasher{};
};

} // namespace dupli
