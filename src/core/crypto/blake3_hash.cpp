#include "core/crypto/blake3_hash.hpp"

#include <algorithm>
#include <cctype>

namespace dupli {
namespace {

constexpr char kHexDigits[] = "0123456789abcdef";

int hexValue(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

} // namespace

Blake3Hasher::Blake3Hasher() {
    blake3_hasher_init(&m_hasher);
}

void Blake3Hasher::update(const void* data, std::size_t length) {
    if (data != nullptr && length > 0U) {
        blake3_hasher_update(&m_hasher, data, length);
    }
}

void Blake3Hasher::update(std::string_view data) {
    update(data.data(), data.size());
}

HashBytes Blake3Hasher::finalize() {
    HashBytes result{};
    blake3_hasher_finalize(&m_hasher, result.data(), result.size());
    return result;
}

std::string Blake3Hasher::finalizeHex() {
    return toHex(finalize());
}

HashBytes Blake3Hasher::hashBytes(std::string_view data) {
    Blake3Hasher hasher;
    hasher.update(data);
    return hasher.finalize();
}

std::string Blake3Hasher::hashBytesHex(std::string_view data) {
    return toHex(hashBytes(data));
}

std::string Blake3Hasher::toHex(const HashBytes& hash) {
    std::string text;
    text.resize(hash.size() * 2U);
    for (std::size_t index = 0; index < hash.size(); ++index) {
        text[index * 2U] = kHexDigits[hash[index] >> 4U];
        text[index * 2U + 1U] = kHexDigits[hash[index] & 0x0FU];
    }
    return text;
}

bool Blake3Hasher::fromHex(std::string_view hex, HashBytes& out) {
    if (hex.size() != kBlake3HashSize * 2U) {
        return false;
    }
    HashBytes result{};
    for (std::size_t index = 0; index < kBlake3HashSize; ++index) {
        const int high = hexValue(hex[index * 2U]);
        const int low = hexValue(hex[index * 2U + 1U]);
        if (high < 0 || low < 0) {
            return false;
        }
        result[index] = static_cast<std::uint8_t>((high << 4) | low);
    }
    out = result;
    return true;
}

} // namespace dupli
