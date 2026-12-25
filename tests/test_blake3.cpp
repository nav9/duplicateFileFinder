#include <boost/test/unit_test.hpp>

#include <string>

#include "core/crypto/blake3_hash.hpp"

namespace dupli {
namespace {

constexpr const char* kEmptyHash =
    "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262";
constexpr const char* kAbcHash =
    "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85";

} // namespace

BOOST_AUTO_TEST_SUITE(Blake3Tests)

BOOST_AUTO_TEST_CASE(known_vectors_match_the_official_blake3_values) {
    BOOST_CHECK_EQUAL(Blake3Hasher::hashBytesHex(""), kEmptyHash);
    BOOST_CHECK_EQUAL(Blake3Hasher::hashBytesHex("abc"), kAbcHash);
    BOOST_CHECK_EQUAL(Blake3Hasher::toHex(Blake3Hasher::hashBytes("abc")), kAbcHash);
}

BOOST_AUTO_TEST_CASE(incremental_updates_match_one_shot_hash) {
    const std::string data = "The quick brown fox jumps over the lazy dog. 0123456789";
    Blake3Hasher hasher;
    hasher.update(data.substr(0, 10));
    hasher.update(data.substr(10, 20));
    hasher.update(data.substr(30));
    BOOST_CHECK_EQUAL(hasher.finalizeHex(), Blake3Hasher::hashBytesHex(data));
}

BOOST_AUTO_TEST_CASE(hex_conversion_round_trips_and_rejects_bad_input) {
    const HashBytes hash = Blake3Hasher::hashBytes("round trip");
    const std::string hex = Blake3Hasher::toHex(hash);
    BOOST_CHECK_EQUAL(hex.size(), 64U);

    HashBytes parsed{};
    BOOST_CHECK(Blake3Hasher::fromHex(hex, parsed));
    BOOST_CHECK(parsed == hash);
    BOOST_CHECK(Blake3Hasher::fromHex("ABCDEF", parsed) == false);
    BOOST_CHECK(Blake3Hasher::fromHex(std::string(64U, 'z'), parsed) == false);
}

BOOST_AUTO_TEST_SUITE_END()

} // namespace dupli
