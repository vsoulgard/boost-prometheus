//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_TEST_PROTO_UTILS_HPP
#define BOOST_PROMETHEUS_TEST_PROTO_UTILS_HPP

#include <boost/prometheus/detail/format.hpp>
#include <boost/prometheus/detail/string_buffer.hpp>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace boost::prometheus::test {

// ---------------------------------------------------------------------------
// Helpers: golden bytes and protobuf framing
// ---------------------------------------------------------------------------

inline std::string unhex(std::string_view hex)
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
    BOOST_TEST_REQUIRE(n == 0u);
    return out;
}

inline std::string to_hex(std::string_view bytes)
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

inline std::pair<std::uint64_t, std::size_t> read_varint(std::string_view s, std::size_t pos)
{
    std::uint64_t v = 0;
    unsigned shift = 0;
    for (;;)
    {
        BOOST_TEST_REQUIRE(pos < s.size());
        BOOST_TEST_REQUIRE(shift < 64u);
        const auto c = static_cast<unsigned char>(s[pos++]);
        v |= static_cast<std::uint64_t>(c & 0x7f) << shift;
        if (c < 0x80) break;
        shift += 7;
    }
    return {v, pos};
}

// Splits the stream into self-delimited MetricFamily records (delimiter included).
inline std::vector<std::string_view> split_families(std::string_view data)
{
    std::vector<std::string_view> result;
    std::size_t pos = 0;
    while (pos < data.size())
    {
        auto [len, next] = read_varint(data, pos);
        // Prometheus: NextMetricFamily rejects varIntLength > binary.MaxVarintLen32
        BOOST_TEST_REQUIRE(next - pos <= 5u);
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

inline family_parts parse_family(std::string_view family)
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
inline std::string canonicalize(std::string_view data)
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

constexpr bool read_uvarint(
    std::string_view s, std::size_t& pos, std::uint64_t& v, unsigned max_bytes = 10)
{
    v = 0;
    unsigned shift = 0, bytes = 0;
    for (;;)
    {
        if (pos == s.size() || bytes == max_bytes) return false;
        const auto c = static_cast<unsigned char>(s[pos++]);
        ++bytes;
        v |= static_cast<std::uint64_t>(c & 0x7f) << shift;
        if (c < 0x80) return true;
        shift += 7;
        if (shift >= 64) return false;
    }
}

// Static families always use a 5-byte padded delimiter (like vec families):
// the number of entries is only known after static initialization, so the
// record length cannot be baked into a compile-time constant. Single dynamic
// metrics cache a minimal varint delimiter instead, because they always have
// exactly one child. Both forms are wire-legal — Prometheus only rejects
// varints longer than binary.MaxVarintLen32 — so we normalize delimiters on
// both sides and reuse the same golden bytes for static and dynamic metrics.
inline std::string minimal_delimiters(std::string_view data)
{
    std::string out;
    out.reserve(data.size());
    std::size_t pos = 0;
    while (pos < data.size())
    {
        std::uint64_t len = 0;
        BOOST_TEST_REQUIRE(read_uvarint(data, pos, len, 5));
        BOOST_TEST_REQUIRE(len <= data.size() - pos);
        char buf[10];
        std::size_t n = 0;
        std::uint64_t v = len;
        while (v >= 0x80) { buf[n++] = static_cast<char>((v & 0x7f) | 0x80); v >>= 7; }
        buf[n++] = static_cast<char>(v);
        out.append(buf, n);
        out.append(data.substr(pos, static_cast<std::size_t>(len)));
        pos += static_cast<std::size_t>(len);
    }
    return out;
}

inline void expect_bytes(std::string_view actual, std::string_view expected_hex)
{
    const std::string a = minimal_delimiters(actual);
    const std::string e = minimal_delimiters(unhex(expected_hex));
    BOOST_TEST_INFO("actual:   " << to_hex(a));
    BOOST_TEST_INFO("expected: " << to_hex(e));
    BOOST_TEST(a == e);
}

inline void expect_canon(std::string_view actual, std::string_view expected_hex)
{
    const std::string a = canonicalize(minimal_delimiters(actual));
    const std::string e = canonicalize(minimal_delimiters(unhex(expected_hex)));
    BOOST_TEST_INFO("actual:   " << to_hex(a));
    BOOST_TEST_INFO("expected: " << to_hex(e));
    BOOST_TEST(a == e);
}

// Exact comparison, delimiter included.
inline void expect_exact(std::string_view actual, std::string_view expected_hex)
{
    const std::string expected = unhex(expected_hex);
    BOOST_TEST_INFO("actual:   " << to_hex(actual));
    BOOST_TEST_INFO("expected: " << to_hex(expected));
    BOOST_TEST(actual == expected);
}

inline std::uint64_t read_fixed64(std::string_view s, std::size_t pos)
{
    BOOST_TEST_REQUIRE(pos + 8 <= s.size());
    std::uint64_t u = 0;
    for (unsigned i = 0; i < 8; i++)
        u |= static_cast<std::uint64_t>(static_cast<unsigned char>(s[pos + i])) << (8 * i);
    return u;
}

inline double read_double(std::string_view s, std::size_t pos)
{
    return std::bit_cast<double>(read_fixed64(s, pos));
}

template <typename BufferType>
inline std::string_view as_bytes(const BufferType& buf) noexcept
{
    static_assert(sizeof(typename BufferType::value_type) == 1);
    return std::string_view(reinterpret_cast<const char*>(buf.data()), buf.size());
}

// Compile-time hex decoding, so binary goldens can be used in static_assert —
// the direct counterpart of the text-format static tests.
template <boost::prometheus::detail::string_buffer Hex>
consteval bool bytes_equal(std::string_view actual)
{
    constexpr std::string_view s = std::string_view(Hex);
    constexpr std::size_t nibbles = [&]{
        std::size_t n = 0;
        for (char c : s)
            if (c != ' ' && c != '\n' && c != '\t' && c != '\r') n++;
        return n;
    }();
    static_assert(nibbles % 2 == 0, "odd number of hex digits in golden");

    constexpr auto expected = [&]{
        std::array<char, nibbles / 2> out{};
        std::size_t pos = 0, acc = 0, have = 0;
        for (char c : s)
        {
            if (c == ' ' || c == '\n' || c == '\t' || c == '\r') continue;
            const unsigned v =
                (c >= '0' && c <= '9') ? static_cast<unsigned>(c - '0') :
                (c >= 'a' && c <= 'f') ? static_cast<unsigned>(c - 'a' + 10) :
                (c >= 'A' && c <= 'F') ? static_cast<unsigned>(c - 'A' + 10) :
                throw "invalid hex digit in golden";
            acc = (acc << 4) | v;
            if (++have == 2) { out[pos++] = static_cast<char>(acc); acc = 0; have = 0; }
        }
        return out;
    }();

    return actual == std::string_view(expected.data(), expected.size());
}

// Vec families use a fixed-width 5-byte padded delimiter, back-patched after the children.
inline void check_vec_delimiter(std::string_view s)
{
    BOOST_TEST_REQUIRE(s.size() >= 5u);
    for (std::size_t i = 0; i < 4; i++)
        BOOST_TEST((static_cast<unsigned char>(s[i]) & 0x80u) != 0u);
    BOOST_TEST((static_cast<unsigned char>(s[4]) & 0x80u) == 0u);
}

// Validates the whole stream: record delimiters (<= 5 bytes), exact record
// boundaries, every field length, at least one Metric per family.
// Allocation-free and assertion-free: the caller asserts once per snapshot.
inline bool framing_valid(std::string_view data) noexcept
{
    std::size_t pos = 0;
    while (pos < data.size())
    {
        std::uint64_t len = 0;
        if (!read_uvarint(data, pos, len, 5)) return false; // binary.MaxVarintLen32
        if (len > data.size() - pos) return false;
        const std::string_view body = data.substr(pos, static_cast<std::size_t>(len));
        pos += static_cast<std::size_t>(len);

        std::size_t q = 0;
        bool has_metric = false;
        while (q < body.size())
        {
            std::uint64_t tag = 0;
            if (!read_uvarint(body, q, tag)) return false;
            const auto field = static_cast<unsigned>(tag >> 3);
            if (field == 0) return false;
            has_metric = has_metric || field == 4;
            switch (tag & 7)
            {
            case 0: { std::uint64_t v; if (!read_uvarint(body, q, v)) return false; break; }
            case 1: if (body.size() - q < 8) return false; q += 8; break;
            case 5: if (body.size() - q < 4) return false; q += 4; break;
            case 2: {
                std::uint64_t l = 0;
                if (!read_uvarint(body, q, l)) return false;
                if (l > body.size() - q) return false;
                q += static_cast<std::size_t>(l);
                break;
            }
            default: return false;
            }
        }
        if (q != body.size() || !has_metric) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Golden bytes
// ---------------------------------------------------------------------------

// counter "http_requests", value 0 / 1 / 2.5 / 8 (37 bytes each)
inline constexpr std::string_view k_counter_0 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 00 00 ";
inline constexpr std::string_view k_counter_1 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 f0 3f ";
inline constexpr std::string_view k_counter_2_5 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 04 40 ";
inline constexpr std::string_view k_counter_8 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 20 40 ";
// counter "test_c_seconds", help + unit, value 1 (58 bytes)
inline constexpr std::string_view k_counter_help_unit =
    "39 0a 14 74 65 73 74 5f 63 5f 73 65 63 6f "
    "6e 64 73 5f 74 6f 74 61 6c 12 09 68 65 6c "
    "70 20 74 65 78 74 18 00 2a 07 73 65 63 6f "
    "6e 64 73 22 0b 1a 09 09 00 00 00 00 00 00 "
    "f0 3f ";
// int_counter "http_requests", value 4 / 9
inline constexpr std::string_view k_int_counter_4 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 10 40 ";
inline constexpr std::string_view k_int_counter_9 =
    "24 0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
    "74 73 5f 74 6f 74 61 6c 18 00 22 0b 1a 09 "
    "09 00 00 00 00 00 00 22 40 ";
// gauge "free_bytes", value 0 / -5.25 / NaN / +Inf / -Inf (28 bytes each)
inline constexpr std::string_view k_gauge_0 =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 00 00 ";
inline constexpr std::string_view k_gauge_neg =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 15 c0 ";
inline constexpr std::string_view k_gauge_nan =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f8 7f ";
inline constexpr std::string_view k_gauge_inf =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 7f ";
inline constexpr std::string_view k_gauge_ninf =
    "1b 0a 0a 66 72 65 65 5f 62 79 74 65 73 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 ff ";
// gauge "temperature_celsius", help + unit, value -12.25 (57 bytes)
inline constexpr std::string_view k_gauge_help_unit =
    "38 0a 13 74 65 6d 70 65 72 61 74 75 72 65 "
    "5f 63 65 6c 73 69 75 73 12 09 68 65 6c 70 "
    "20 74 65 78 74 18 01 2a 07 63 65 6c 73 69 "
    "75 73 22 0b 12 09 09 00 00 00 00 00 80 28 "
    "c0 ";
// int_gauge "queue_size", value 7 / -3
inline constexpr std::string_view k_int_gauge_7 =
    "1b 0a 0a 71 75 65 75 65 5f 73 69 7a 65 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 1c 40 ";
inline constexpr std::string_view k_int_gauge_neg =
    "1b 0a 0a 71 75 65 75 65 5f 73 69 7a 65 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 08 c0 ";
// histogram "test_h", buckets {0.25, 1}: empty / 1 observation / 2 observations (101 bytes)
inline constexpr std::string_view k_hist_empty =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 80 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 00 00 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 80 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 80 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
inline constexpr std::string_view k_hist_1 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 81 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 e0 3f 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 81 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 81 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
inline constexpr std::string_view k_hist_2 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 82 80 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 00 04 40 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 81 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 82 80 "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// histogram "test_h_seconds", help + unit, one observation 0.5 (130 bytes, 2-byte delimiter)
inline constexpr std::string_view k_hist_help_unit =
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
inline constexpr std::string_view k_hist_huge =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 80 80 80 80 80 80 80 80 c0 00 11 00 "
    "00 00 00 00 00 c0 43 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 80 80 80 80 80 80 80 80 c0 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 80 80 "
    "80 80 80 80 80 80 c0 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// histogram "test_h", 4000 observations of 0.5 (concurrency test)
inline constexpr std::string_view k_hist_4000 =
    "64 0a 06 74 65 73 74 5f 68 18 04 22 58 3a "
    "56 08 a0 9f 80 80 80 80 80 80 80 00 11 00 "
    "00 00 00 00 40 9f 40 1a 14 08 80 80 80 80 "
    "80 80 80 80 80 00 11 00 00 00 00 00 00 d0 "
    "3f 1a 14 08 a0 9f 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 f0 3f 1a 14 08 a0 9f "
    "80 80 80 80 80 80 80 00 11 00 00 00 00 00 "
    "00 f0 7f ";
// gaugehistogram "test_gh", buckets {1, 4}: empty / observe(2) / observe(8) (102 bytes)
inline constexpr std::string_view k_gh_empty =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 80 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 00 00 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 80 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 80 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
inline constexpr std::string_view k_gh_1 =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 00 40 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 81 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
inline constexpr std::string_view k_gh_8 =
    "65 0a 07 74 65 73 74 5f 67 68 18 05 22 58 "
    "3a 56 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 20 40 1a 14 08 80 80 80 "
    "80 80 80 80 80 80 00 11 00 00 00 00 00 00 "
    "f0 3f 1a 14 08 80 80 80 80 80 80 80 80 80 "
    "00 11 00 00 00 00 00 00 10 40 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 00 "
    "00 00 f0 7f ";
// info: no labels / labels / help (28, 63, 70 bytes)
inline constexpr std::string_view k_info_empty =
    "1b 0a 0a 65 6d 70 74 79 5f 69 6e 66 6f 18 "
    "01 22 0b 12 09 09 00 00 00 00 00 00 f0 3f ";
inline constexpr std::string_view k_info_build =
    "3e 0a 0a 62 75 69 6c 64 5f 69 6e 66 6f 18 "
    "01 22 2e 0a 11 0a 09 63 6f 6d 70 6f 6e 65 "
    "6e 74 12 04 61 75 74 68 0a 0e 0a 07 76 65 "
    "72 73 69 6f 6e 12 03 30 2e 31 12 09 09 00 "
    "00 00 00 00 00 f0 3f ";
inline constexpr std::string_view k_info_help =
    "45 0a 0e 6c 69 62 72 61 72 69 65 73 5f 69 "
    "6e 66 6f 12 13 49 6e 73 74 61 6c 6c 65 64 "
    "20 6c 69 62 72 61 72 69 65 73 18 01 22 1c "
    "0a 0f 0a 05 62 6f 6f 73 74 12 06 31 2e 39 "
    "30 2e 30 12 09 09 00 00 00 00 00 00 f0 3f ";
// counter_vec "http_requests", labels {first, second}
inline constexpr std::string_view k_cvec_1 =
    "bd 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 f0 3f ";
inline constexpr std::string_view k_cvec_2 =
    "bd 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 40 ";
inline constexpr std::string_view k_cvec_2children =
    "e3 80 80 80 00 0a 13 68 74 74 70 5f 72 65 "
    "71 75 65 73 74 73 5f 74 6f 74 61 6c 18 00 "
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 40 22 24 0a 0a "
    "0a 05 66 69 72 73 74 12 01 33 0a 0b 0a 06 "
    "73 65 63 6f 6e 64 12 01 34 1a 09 09 00 00 "
    "00 00 00 00 f0 3f ";
inline constexpr std::string_view k_cvec_3children =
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
inline constexpr std::string_view k_gvec_1 =
    "a8 80 80 80 00 0a 0a 66 72 65 65 5f 62 79 "
    "74 65 73 18 01 22 18 0a 0b 0a 04 6b 69 6e "
    "64 12 03 72 73 73 12 09 09 00 00 00 00 00 "
    "00 90 40 ";
// histogram_vec "test_h", labels {method}, buckets {0.25, 1}
inline constexpr std::string_view k_hvec_1 =
    "f3 80 80 80 00 0a 06 74 65 73 74 5f 68 18 "
    "04 22 67 0a 0d 0a 06 6d 65 74 68 6f 64 12 "
    "03 47 45 54 3a 56 08 81 80 80 80 80 80 80 "
    "80 80 00 11 00 00 00 00 00 00 e0 3f 1a 14 "
    "08 80 80 80 80 80 80 80 80 80 00 11 00 00 "
    "00 00 00 00 d0 3f 1a 14 08 81 80 80 80 80 "
    "80 80 80 80 00 11 00 00 00 00 00 00 f0 3f "
    "1a 14 08 81 80 80 80 80 80 80 80 80 00 11 "
    "00 00 00 00 00 00 f0 7f ";
inline constexpr std::string_view k_hvec_2 =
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
inline constexpr std::string_view k_ghvec_1 =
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
inline constexpr std::string_view k_ivec_1 =
    "be 80 80 80 00 0a 0a 62 75 69 6c 64 5f 69 "
    "6e 66 6f 18 01 22 2e 0a 11 0a 09 63 6f 6d "
    "70 6f 6e 65 6e 74 12 04 61 75 74 68 0a 0e "
    "0a 07 76 65 72 73 69 6f 6e 12 03 30 2e 31 "
    "12 09 09 00 00 00 00 00 00 f0 3f ";
inline constexpr std::string_view k_ivec_2 =
    "ed 80 80 80 00 0a 0a 62 75 69 6c 64 5f 69 "
    "6e 66 6f 18 01 22 2d 0a 10 0a 09 63 6f 6d "
    "70 6f 6e 65 6e 74 12 03 61 70 69 0a 0e 0a "
    "07 76 65 72 73 69 6f 6e 12 03 30 2e 32 12 "
    "09 09 00 00 00 00 00 00 f0 3f 22 2e 0a 11 "
    "0a 09 63 6f 6d 70 6f 6e 65 6e 74 12 04 61 "
    "75 74 68 0a 0e 0a 07 76 65 72 73 69 6f 6e "
    "12 03 30 2e 31 12 09 09 00 00 00 00 00 00 "
    "f0 3f ";

} // namespace boost::prometheus::test

#endif
