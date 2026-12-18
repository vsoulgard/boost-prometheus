//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/registry.hpp>
#include <boost/prometheus/serialize.hpp>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace boost::prometheus;

namespace {

// ---------------------------------------------------------------------------
// Helpers: golden bytes and protobuf framing
// ---------------------------------------------------------------------------

std::string unhex(std::string_view hex)
{
    auto nib = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
        BOOST_FAIL("invalid hex digit in golden");
        return 0;
    };
    std::string out;
    unsigned acc = 0, n = 0;
    for (char c : hex)
    {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
        acc = (acc << 4) | nib(c);
        if (++n == 2) { out.push_back(static_cast<char>(acc)); acc = 0; n = 0; }
    }
    BOOST_TEST_REQUIRE(n == 0);
    return out;
}

std::string to_hex(std::string_view bytes)
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 3);
    for (unsigned char c : bytes)
    {
        out.push_back(digits[c >> 4]);
        out.push_back(digits[c & 0x0f]);
        out.push_back(' ');
    }
    return out;
}

std::pair<std::uint64_t, std::size_t> read_varint(std::string_view s, std::size_t pos)
{
    std::uint64_t v = 0;
    unsigned shift = 0;
    for (;;)
    {
        BOOST_TEST_REQUIRE(pos < s.size());
        BOOST_TEST_REQUIRE(shift < 64);
        const auto c = static_cast<unsigned char>(s[pos++]);
        v |= static_cast<std::uint64_t>(c & 0x7f) << shift;
        if (c < 0x80) break;
        shift += 7;
    }
    return {v, pos};
}

// Splits the stream into self-delimited MetricFamily records (delimiter included).
std::vector<std::string_view> split_families(std::string_view data)
{
    std::vector<std::string_view> result;
    std::size_t pos = 0;
    while (pos < data.size())
    {
        auto [len, next] = read_varint(data, pos);
        // Prometheus: NextMetricFamily rejects varIntLength > binary.MaxVarintLen32
        BOOST_TEST_REQUIRE(next - pos <= 5);
        BOOST_TEST_REQUIRE(len <= data.size() - next);
        const std::size_t end = next + static_cast<std::size_t>(len);
        result.push_back(data.substr(pos, end - pos));
        pos = end;
    }
    return result;
}

struct family_parts
{
    std::string_view delimiter;
    std::string_view header;
    std::vector<std::string_view> metrics; // whole entries, tag + length included
};

family_parts parse_family(std::string_view family)
{
    auto [len, body_pos] = read_varint(family, 0);
    const std::string_view body = family.substr(body_pos);
    BOOST_TEST_REQUIRE(body.size() == len);

    family_parts parts;
    parts.delimiter = family.substr(0, body_pos);
    std::size_t pos = 0, header_end = 0;
    while (pos < body.size())
    {
        const std::size_t field_start = pos;
        auto [tag, next] = read_varint(body, pos);
        const auto field = static_cast<unsigned>(tag >> 3);
        const auto wt = static_cast<unsigned>(tag & 7);
        std::size_t end = next;
        if (wt == 0)      { auto [v, e] = read_varint(body, next); (void)v; end = e; }
        else if (wt == 1) { end = next + 8; }
        else if (wt == 5) { end = next + 4; }
        else if (wt == 2) { auto [l, e] = read_varint(body, next); end = e + static_cast<std::size_t>(l); }
        else BOOST_FAIL("unexpected wire type");
        BOOST_TEST_REQUIRE(end <= body.size());
        if (field == 4) parts.metrics.push_back(body.substr(field_start, end - field_start));
        else header_end = end;
        pos = end;
    }
    parts.header = body.substr(0, header_end);
    return parts;
}

// Order-independent form: metric entries sorted inside each family, families sorted.
std::string canonicalize(std::string_view data)
{
    std::vector<std::string> families;
    for (std::string_view family : split_families(data))
    {
        family_parts parts = parse_family(family);
        BOOST_TEST_REQUIRE(!parts.metrics.empty());
        std::sort(parts.metrics.begin(), parts.metrics.end());
        std::string out(parts.delimiter);
        out.append(parts.header);
        for (std::string_view m : parts.metrics) out.append(m);
        families.push_back(std::move(out));
    }
    std::sort(families.begin(), families.end());
    std::string result;
    for (const std::string& f : families) result += f;
    return result;
}

void expect_bytes(std::string_view actual, std::string_view expected_hex)
{
    const std::string expected = unhex(expected_hex);
    BOOST_TEST_INFO("actual:   " << to_hex(actual));
    BOOST_TEST_INFO("expected: " << to_hex(expected));
    BOOST_TEST(actual == expected);
}

void expect_canon(std::string_view actual, std::string_view expected_hex)
{
    const std::string a = canonicalize(actual);
    const std::string e = canonicalize(unhex(expected_hex));
    BOOST_TEST_INFO("actual:   " << to_hex(a));
    BOOST_TEST_INFO("expected: " << to_hex(e));
    BOOST_TEST(a == e);
}

// Vec families use a fixed-width 5-byte padded delimiter, back-patched after the children.
void check_vec_delimiter(std::string_view s)
{
    BOOST_TEST_REQUIRE(s.size() >= 5);
    for (std::size_t i = 0; i < 4; ++i)
        BOOST_TEST((static_cast<unsigned char>(s[i]) & 0x80u) != 0u);
    BOOST_TEST((static_cast<unsigned char>(s[4]) & 0x80u) == 0u);
}

// ---------------------------------------------------------------------------
// Golden bytes
// ---------------------------------------------------------------------------

// counter "http_requests", value 0 / 1 / 2.5 / 8 (37 bytes each)
constexpr std::string_view k_counter_0 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 00 00 ";
constexpr std::string_view k_counter_1 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 f0 3f ";
constexpr std::string_view k_counter_2_5 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 04 40 ";
constexpr std::string_view k_counter_8 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 20 40 ";
// counter "test_c_seconds", help + unit, value 1 (58 bytes)
constexpr std::string_view k_counter_help_unit =
    "39 0a 14 74 65 73 74 5f 63 5f 73 65 63 6f "
    "6e 64 73 5f 74 6f 74 61 6c 12 09 68 65 6c "
    "70 20 74 65 78 74 18 00 2a 07 73 65 63 6f "
    "6e 64 73 22 0b 1a 09 09 00 00 00 00 00 00 "
    "f0 3f ";
// int_counter "http_requests", value 4 / 9
constexpr std::string_view k_int_counter_4 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 10 40 ";
constexpr std::string_view k_int_counter_9 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 22 40 ";
// gauge "free_bytes", value 0 / -5.25 / NaN / +Inf / -Inf (28 bytes each)
constexpr std::string_view k_gauge_0 =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 00 00 ";
constexpr std::string_view k_gauge_neg =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 15 c0 ";
constexpr std::string_view k_gauge_nan =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f8 7f ";
constexpr std::string_view k_gauge_inf =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 7f ";
constexpr std::string_view k_gauge_ninf =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 ff ";
// gauge "temperature_celsius", help + unit, value -12.25 (57 bytes)
constexpr std::string_view k_gauge_help_unit =
    "38 0a 13 74 65 6d 70 65 72 61 74 75 72 65 "
    "5f 63 65 6c 73 69 75 73 12 09 68 65 6c 70 "
    "20 74 65 78 74 18 01 2a 07 63 65 6c 73 69 "
    "75 73 22 0b 12 09 09 00 00 00 00 00 80 28 "
    "c0 ";
// int_gauge "queue_size", value 7 / -3
constexpr std::string_view k_int_gauge_7 =
    "1b 0a 0a 71 75 65 75 65 5f 73 69 7a 65 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 1c 40 ";
constexpr std::string_view k_int_gauge_neg =
    "1b 0a 0a 71 75 65 75 65 5f 73 69 7a 65 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 08 c0 ";
// histogram "test_h", buckets {0.25, 1}: empty / 1 observation / 2 observations (101 bytes)
constexpr std::string_view k_hist_empty =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 80 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 00 00 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 80 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 80 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
constexpr std::string_view k_hist_1 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 81 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 e0 3f 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 81 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 81 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
constexpr std::string_view k_hist_2 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 82 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 04 40 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 81 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 82 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// histogram "test_h_seconds", help + unit, one observation 0.5 (130 bytes, 2-byte delimiter)
constexpr std::string_view k_hist_help_unit =
    "80 01 0a 0e 74 65 73 74 5f 68 5f 73 65 63 "
    "6f 6e 64 73 12 09 68 65 6c 70 20 74 65 78 "
    "74 18 04 2a 07 73 65 63 6f 6e 64 73 22 58 "
    "3a 56 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 e0 3f 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "d0 3f 1a 14 08 81 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 f0 3f 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
// histogram "test_h", observe(0.5, 1<<62): padded varints carry bit 62, size unchanged
constexpr std::string_view k_hist_huge =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 80 80 80 80 80 80 80 80 c0 00 11 00 "
    "00 00 00 00 00 c0 43 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 80 80 80 80 80 80 80 80 c0 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 80 80 "
    "80 80 80 80 80 80 c0 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// histogram "test_h", 4000 observations of 0.5 (concurrency test)
constexpr std::string_view k_hist_4000 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 a0 9f 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 40 9f 40 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 a0 9f 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 a0 9f "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// gaugehistogram "test_gh", buckets {1, 4}: empty / observe(2) / observe(8) (102 bytes)
constexpr std::string_view k_gh_empty =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 80 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 00 00 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 80 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 80 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
constexpr std::string_view k_gh_1 =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 00 40 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 81 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
constexpr std::string_view k_gh_8 =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 20 40 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 80 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
// info: no labels / labels / help (28, 63, 70 bytes)
constexpr std::string_view k_info_empty =
    "1b 0a 0a 65 6d 70 74 79 5f 69 6e 66 6f 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 3f ";
constexpr std::string_view k_info_build =
    "3e 0a 0a 62 75 69 6c 64 5f 69 6e 66 6f 18 "
    "01 22 2e 0a 11 0a 09 63 6f 6d 70 6f 6e 65 "
    "6e 74 12 04 61 75 74 68 0a 0e 0a 07 76 65 "
    "72 73 69 6f 6e 12 03 30 2e 31 12 09 09 00 "
    "00 00 00 00 00 f0 3f ";
constexpr std::string_view k_info_help =
    "45 0a 0e 6c 69 62 72 61 72 69 65 73 5f 69 "
    "6e 66 6f 12 13 49 6e 73 74 61 6c 6c 65 64 "
    "20 6c 69 62 72 61 72 69 65 73 18 01 22 1c "
    "0a 0f 0a 05 62 6f 6f 73 74 12 06 31 2e 39 "
    "30 2e 30 12 09 09 00 00 00 00 00 00 f0 3f ";
// counter_vec "http_requests", labels {first, second}
constexpr std::string_view k_cvec_1 =
    "bd 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 f0 3f ";
constexpr std::string_view k_cvec_2 =
    "bd 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 40 ";
constexpr std::string_view k_cvec_2children =
    "e3 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 40 22 24 0a 0a "
    "0a 05 66 69 72 73 74 12 01 33 0a 0b 0a 06 "
    "73 65 63 6f 6e 64 12 01 34 1a 09 09 00 00 "
    "00 00 00 00 f0 3f ";
constexpr std::string_view k_cvec_3children =
    "89 81 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 40 22 24 0a 0a "
    "0a 05 66 69 72 73 74 12 01 31 0a 0b 0a 06 "
    "73 65 63 6f 6e 64 12 01 33 1a 09 09 00 00 "
    "00 00 00 00 f0 3f 22 24 0a 0a 0a 05 66 69 "
    "72 73 74 12 01 33 0a 0b 0a 06 73 65 63 6f "
    "6e 64 12 01 34 1a 09 09 00 00 00 00 00 00 "
    "f0 3f ";
// gauge_vec "free_bytes", labels {kind}, child rss = 1024 (45 bytes)
constexpr std::string_view k_gvec_1 =
    "a8 80 80 80 00 0a 0a 66 72 65 65 5f 62 79 "
    "74 65 73 18 01 22 18 0a 0b 0a 04 6b 69 6e "
    "64 12 03 72 73 73 12 09 09 00 00 00 00 00 "
    "00 90 40 ";
// histogram_vec "test_h", labels {method}, buckets {0.25, 1}
constexpr std::string_view k_hvec_1 =
    "f3 80 80 80 00 0a 06 74 65 73 74 5f 68 18 "
    "04 22 67 0a 0d 0a 06 6d 65 74 68 6f 64 12 "
    "03 47 45 54 3a 56 08 81 80 80 80 80 80 80 "
    "80 80 00 11 00 00 00 00 00 00 e0 3f 1a 14 "
    "08 80 80 80 80 80 80 80 80 80 00 11 00 00 "
    "00 00 00 00 d0 3f 1a 14 08 81 80 80 80 80 "
    "80 80 80 80 00 11 00 00 00 00 00 00 f0 3f "
    "1a 14 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 f0 7f ";
constexpr std::string_view k_hvec_2 =
    "dd 81 80 80 00 0a 06 74 65 73 74 5f 68 18 "
    "04 22 67 0a 0d 0a 06 6d 65 74 68 6f 64 12 "
    "03 47 45 54 3a 56 08 81 80 80 80 80 80 80 "
    "80 80 00 11 00 00 00 00 00 00 e0 3f 1a 14 "
    "08 80 80 80 80 80 80 80 80 80 00 11 00 00 "
    "00 00 00 00 d0 3f 1a 14 08 81 80 80 80 80 "
    "80 80 80 80 00 11 00 00 00 00 00 00 f0 3f "
    "1a 14 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 f0 7f 22 68 0a 0e 0a 06 "
    "6d 65 74 68 6f 64 12 04 50 4f 53 54 3a 56 "
    "08 81 80 80 80 80 80 80 80 80 00 11 00 00 "
    "00 00 00 00 00 40 1a 14 08 80 80 80 80 80 "
    "80 80 80 80 00 11 00 00 00 00 00 00 d0 3f "
    "1a 14 08 80 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 f0 3f 1a 14 08 81 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 7f ";
// gaugehistogram_vec "test_gh", labels {pool}, buckets {1, 4}, child a: observe(2)
constexpr std::string_view k_ghvec_1 =
    "f0 80 80 80 00 0a 07 74 65 73 74 5f 67 68 "
    "18 05 22 63 0a 09 0a 04 70 6f 6f 6c 12 01 "
    "61 3a 56 08 81 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 00 40 1a 14 08 80 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 3f 1a 14 08 81 80 80 80 80 80 80 80 "
    "80 00 11 00 00 00 00 00 00 10 40 1a 14 08 "
    "81 80 80 80 80 80 80 80 80 00 11 00 00 00 "
    "00 00 00 f0 7f ";
// info_vec "build", labels {version, component}
constexpr std::string_view k_ivec_1 =
    "be 80 80 80 00 0a 0a 62 75 69 6c 64 5f 69 "
    "6e 66 6f 18 01 22 2e 0a 11 0a 09 63 6f 6d "
    "70 6f 6e 65 6e 74 12 04 61 75 74 68 0a 0e "
    "0a 07 76 65 72 73 69 6f 6e 12 03 30 2e 31 "
    "12 09 09 00 00 00 00 00 00 f0 3f ";
constexpr std::string_view k_ivec_2 =
    "ed 80 80 80 00 0a 0a 62 75 69 6c 64 5f 69 "
    "6e 66 6f 18 01 22 2d 0a 10 0a 09 63 6f 6d "
    "70 6f 6e 65 6e 74 12 03 61 70 69 0a 0e 0a "
    "07 76 65 72 73 69 6f 6e 12 03 30 2e 32 12 "
    "09 09 00 00 00 00 00 00 f0 3f 22 2e 0a 11 "
    "0a 09 63 6f 6d 70 6f 6e 65 6e 74 12 04 61 "
    "75 74 68 0a 0e 0a 07 76 65 72 73 69 6f 6e "
    "12 03 30 2e 31 12 09 09 00 00 00 00 00 00 "
    "f0 3f ";

// ---------------------------------------------------------------------------
// Single metrics
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_counter_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter<AtomicPolicyType> c("http_requests");
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_0);

    result.clear(); c.inc();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_1);

    result.clear(); c.inc(1.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_2_5);

    result.clear(); c.inc(5.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_8);

    // The family name keeps "_total"; unit is a separate field, not part of help
    registry<AtomicPolicyType> reg2;
    counter<AtomicPolicyType> c2("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c2.inc();
    reg2.register_metric(c2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_counter_help_unit);
}

template <typename AtomicPolicyType>
void test_int_counter_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    int_counter<AtomicPolicyType> c("http_requests");
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_0);

    result.clear(); c.inc(4u);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_counter_4);

    result.clear(); c.inc(5u);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_counter_9);
}

template <typename AtomicPolicyType>
void test_gauge_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gauge<AtomicPolicyType> g("free_bytes");
    reg.register_metric(g);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_0);

    result.clear(); g.set(-5.25);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_neg);

    // Special values are plain fixed64 bit patterns, size never changes
    result.clear(); g.set(std::numeric_limits<double>::quiet_NaN());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_nan);

    result.clear(); g.set(std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_inf);

    result.clear(); g.set(-std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_ninf);

    registry<AtomicPolicyType> reg2;
    gauge<AtomicPolicyType> g2("temperature_celsius", {.help = "help text", .unit = "celsius"});
    g2.set(-12.25);
    reg2.register_metric(g2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_gauge_help_unit);
}

template <typename AtomicPolicyType>
void test_int_gauge_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    int_gauge<AtomicPolicyType> g("queue_size");
    reg.register_metric(g);

    std::string result;
    g.set(7);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_gauge_7);

    result.clear(); g.set(-3);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_gauge_neg);
}

template <typename AtomicPolicyType>
void test_histogram_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    histogram<AtomicPolicyType> h("test_h", {.buckets = {0.25, 1.0}});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_empty);

    result.clear(); h.observe(0.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_1);

    result.clear(); h.observe(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_2);

    // Repeated serialization is stable (double-buffer reset must not lose values)
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_2);

    registry<AtomicPolicyType> reg2;
    histogram<AtomicPolicyType> h2("test_h_seconds",
        {.help = "help text", .unit = "seconds", .buckets = {0.25, 1.0}});
    h2.observe(0.5);
    reg2.register_metric(h2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_hist_help_unit);

    // Padded varints carry high bits without changing the message size
    registry<AtomicPolicyType> reg3;
    histogram<AtomicPolicyType> h3("test_h", {.buckets = {0.25, 1.0}});
    h3.observe(0.5, std::uint64_t{1} << 62);
    reg3.register_metric(h3);
    result.clear();
    serialize<format::prometheus_proto>(reg3, result);
    expect_bytes(result, k_hist_huge);
}

template <typename AtomicPolicyType>
void test_gaugehistogram_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gaugehistogram<AtomicPolicyType> h("test_gh", {.buckets = {1.0, 4.0}});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_empty);

    result.clear(); h.observe(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_1);

    result.clear(); h.sub(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_empty);

    // No _gsum/_gcount in proto: GAUGE_HISTOGRAM with the bare family name
    result.clear(); h.observe(8.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_8);
}

void test_info_prometheus_proto()
{
    registry reg;
    info empty_in("empty", {}, {}, {});
    reg.register_metric(empty_in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_info_empty);

    info in("build", {}, {"version", "component"}, {"0.1", "auth"});
    info in2("libraries", {.help = "Installed libraries"}, {"boost"}, {"1.90.0"});
    reg.register_metric(in);
    reg.register_metric(in2);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    // Order is not guaranteed
    expect_canon(result, std::string(k_info_empty) + std::string(k_info_build) + std::string(k_info_help));
    BOOST_TEST(result.size() == 28u + 63u + 70u);
}

// ---------------------------------------------------------------------------
// Vector metrics
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_counter_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter_vec<AtomicPolicyType> c("http_requests", {"first", "second"});
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    c.with_labels({"1", "2"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_cvec_1);

    c.with_labels({"1", "2"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_cvec_2);

    c.with_labels({"3", "4"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_canon(result, k_cvec_2children);
    BOOST_TEST(result.size() == 104u);

    c.with_labels({"1", "3"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_canon(result, k_cvec_3children);
    BOOST_TEST(result.size() == 142u);

    // int_counter_vec produces identical bytes for the same values
    registry<AtomicPolicyType> reg2;
    int_counter_vec<AtomicPolicyType> ic("http_requests", {"first", "second"});
    ic.with_labels({"1", "2"}).inc();
    reg2.register_metric(ic);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_cvec_1);
}

template <typename AtomicPolicyType>
void test_gauge_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gauge_vec<AtomicPolicyType> g("free_bytes", {"kind"});
    reg.register_metric(g);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    g.with_labels({"rss"}).set(1024.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_gvec_1);

    registry<AtomicPolicyType> reg2;
    int_gauge_vec<AtomicPolicyType> ig("free_bytes", {"kind"});
    ig.with_labels({"rss"}).set(1024);
    reg2.register_metric(ig);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_gvec_1);
}

template <typename AtomicPolicyType>
void test_histogram_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    histogram_vec<AtomicPolicyType> h("test_h", {.buckets = {0.25, 1.0}}, {"method"});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    h.with_labels({"GET"}).observe(0.5);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_hvec_1);

    h.with_labels({"POST"}).observe(2.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result, k_hvec_2);
    BOOST_TEST(result.size() == 226u);
}

template <typename AtomicPolicyType>
void test_gaugehistogram_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gaugehistogram_vec<AtomicPolicyType> h("test_gh", {.buckets = {1.0, 4.0}}, {"pool"});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    h.with_labels({"a"}).observe(2.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_ghvec_1);
}

template <typename AtomicPolicyType>
void test_info_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    info_vec<AtomicPolicyType> in("build", {"version", "component"});
    reg.register_metric(in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    in.with_labels({"0.1", "auth"});
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_ivec_1);

    in.with_labels({"0.2", "api"});
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result, k_ivec_2);
    BOOST_TEST(result.size() == 114u);
}

// ---------------------------------------------------------------------------
// Registry-level and invariant tests
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_registry_mixed_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter_vec<AtomicPolicyType> cv("http_requests", {"first", "second"});
    histogram<AtomicPolicyType> h("test_h", {.buckets = {0.25, 1.0}});
    gauge<AtomicPolicyType> g("free_bytes");
    info in("build", {}, {"version", "component"}, {"0.1", "auth"});
    cv.with_labels({"1", "2"}).inc();
    h.observe(0.5);
    reg.register_metric(cv);
    reg.register_metric(h);
    reg.register_metric(g);
    reg.register_metric(in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result,
        std::string(k_cvec_1) + std::string(k_hist_1) +
        std::string(k_info_build) + std::string(k_gauge_0));
    BOOST_TEST(result.size() == 66u + 101u + 63u + 28u);
    BOOST_TEST(split_families(result).size() == 4u);

    // AppendEOF is ignored by the binary format
    std::string without_eof;
    serialize<format::prometheus_proto, false>(reg, without_eof);
    BOOST_TEST(without_eof.size() == result.size());
    BOOST_TEST(canonicalize(without_eof) == canonicalize(result));
}

template <typename AtomicPolicyType>
void test_size_invariance_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter<AtomicPolicyType> c("http_requests");
    gauge<AtomicPolicyType> g("free_bytes");
    histogram<AtomicPolicyType> h("test_h", {.buckets = {0.25, 1.0}});
    counter_vec<AtomicPolicyType> cv("vec_requests", {"kind"});
    reg.register_metric(c);
    reg.register_metric(g);
    reg.register_metric(h);
    reg.register_metric(cv);
    cv.with_labels({"a"});

    std::string before, after;
    serialize<format::prometheus_proto>(reg, before);
    c.inc(std::numeric_limits<double>::max());
    g.set(std::numeric_limits<double>::quiet_NaN());
    h.observe(0.5, std::uint64_t{1} << 62);
    cv.with_labels({"a"}).inc(std::numeric_limits<double>::max());
    serialize<format::prometheus_proto>(reg, after);
    // The whole point of padded varints + fixed64: no length ever moves
    BOOST_TEST(before.size() == after.size());
    BOOST_TEST(split_families(before).size() == split_families(after).size());
}

} // namespace

BOOST_AUTO_TEST_SUITE(test_serialize_proto)

BOOST_AUTO_TEST_CASE(empty_prometheus_proto)
{
    registry reg;
    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    counter_vec cv("requests", {"kind"});
    histogram_vec hv("latency", {.buckets = {0.25, 1.0}}, {"method"});
    info_vec iv("build", {"version"});
    reg.register_metric(cv);
    reg.register_metric(hv);
    reg.register_metric(iv);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty()); // no "# EOF", no empty families
}

BOOST_AUTO_TEST_CASE(counter_prometheus_proto)                    { test_counter_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(counter_non_atomic_prometheus_proto)         { test_counter_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(int_counter_prometheus_proto)                { test_int_counter_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(int_counter_non_atomic_prometheus_proto)     { test_int_counter_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gauge_prometheus_proto)                      { test_gauge_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gauge_non_atomic_prometheus_proto)           { test_gauge_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(int_gauge_prometheus_proto)                  { test_int_gauge_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(int_gauge_non_atomic_prometheus_proto)       { test_int_gauge_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(histogram_prometheus_proto)                  { test_histogram_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(histogram_non_atomic_prometheus_proto)       { test_histogram_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_prometheus_proto)             { test_gaugehistogram_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_non_atomic_prometheus_proto)  { test_gaugehistogram_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(info_prometheus_proto)                       { test_info_prometheus_proto(); }
BOOST_AUTO_TEST_CASE(counter_vec_prometheus_proto)                { test_counter_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(counter_vec_non_atomic_prometheus_proto)     { test_counter_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gauge_vec_prometheus_proto)                  { test_gauge_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gauge_vec_non_atomic_prometheus_proto)       { test_gauge_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(histogram_vec_prometheus_proto)              { test_histogram_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(histogram_vec_non_atomic_prometheus_proto)   { test_histogram_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_vec_prometheus_proto)         { test_gaugehistogram_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_vec_non_atomic_prometheus_proto) { test_gaugehistogram_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(info_vec_prometheus_proto)                   { test_info_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(info_vec_non_atomic_prometheus_proto)        { test_info_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(registry_mixed_prometheus_proto)             { test_registry_mixed_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(registry_mixed_non_atomic_prometheus_proto)  { test_registry_mixed_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(size_invariance_prometheus_proto)            { test_size_invariance_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(size_invariance_non_atomic_prometheus_proto) { test_size_invariance_prometheus_proto<atomic_policy<false>>(); }

BOOST_AUTO_TEST_CASE(concurrent_histogram_prometheus_proto)
{
    registry reg;
    histogram h("test_h", {.buckets = {0.25, 1.0}});
    reg.register_metric(h);

    constexpr std::size_t num_threads = 4u;
    constexpr std::size_t iterations_per_thread = 1000u;

    std::atomic<std::size_t> ready_count{0u};
    std::atomic<bool> start_flag{false};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (std::size_t i = 0u; i < num_threads; i++)
    {
        threads.emplace_back([&]{
            ready_count.fetch_add(1u, std::memory_order_release);
            while (!start_flag.load(std::memory_order_acquire)) std::this_thread::yield();
            for (std::size_t j = 0u; j < iterations_per_thread; j++) h.observe(0.5);
        });
    }
    while (ready_count.load(std::memory_order_acquire) < num_threads) std::this_thread::yield();
    start_flag.store(true, std::memory_order_release);

    for (std::size_t i = 0u; i < iterations_per_thread; i++)
    {
        std::string result;
        serialize<format::prometheus_proto>(reg, result);
        // Every snapshot must be a well-formed delimited stream
        (void)canonicalize(result);
    }
    for (auto& t : threads) t.join();

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_4000);
}

BOOST_AUTO_TEST_CASE(concurrent_counter_vec_prometheus_proto)
{
    // Regression for the back-patched record delimiter: children are inserted
    // while the family is being serialized, so a precomputed size would break framing.
    registry reg;
    counter_vec cv("http_requests", {"first", "second"});
    reg.register_metric(cv);

    constexpr std::size_t num_threads = 4u;
    constexpr std::size_t children_per_thread = 250u;

    std::atomic<std::size_t> ready_count{0u};
    std::atomic<bool> start_flag{false};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (std::size_t i = 0u; i < num_threads; i++)
    {
        threads.emplace_back([&, i]{
            ready_count.fetch_add(1u, std::memory_order_release);
            while (!start_flag.load(std::memory_order_acquire)) std::this_thread::yield();
            const std::string first = "t" + std::to_string(i);
            for (std::size_t j = 0u; j < children_per_thread; j++)
                cv.with_labels({first, std::to_string(j)}).inc();
        });
    }
    while (ready_count.load(std::memory_order_acquire) < num_threads) std::this_thread::yield();
    start_flag.store(true, std::memory_order_release);

    for (std::size_t i = 0u; i < 2000u; i++)
    {
        std::string result;
        serialize<format::prometheus_proto>(reg, result);
        if (result.empty()) continue;
        check_vec_delimiter(result);
        const auto families = split_families(result);
        BOOST_TEST_REQUIRE(families.size() == 1u);
        (void)parse_family(families.front());  // lengths must match exactly
    }
    for (auto& t : threads) t.join();

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    const auto families = split_families(result);
    BOOST_TEST_REQUIRE(families.size() == 1u);
    BOOST_TEST(parse_family(families.front()).metrics.size() == num_threads * children_per_thread);
}

BOOST_AUTO_TEST_SUITE_END()
