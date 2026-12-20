//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_PROTO_WIRE_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_PROTO_WIRE_HPP

#include <boost/assert.hpp>

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <span>
#include <string_view>
#include <type_traits>

namespace boost::prometheus::detail::proto {

// io.prometheus.client.MetricType
enum class metric_type : std::uint8_t
{
    counter = 0,
    gauge = 1,
    summary = 2,
    untyped = 3,
    histogram = 4,
    gauge_histogram = 5
};

inline constexpr std::uint8_t wire_varint  = 0;
inline constexpr std::uint8_t wire_fixed64 = 1;
inline constexpr std::uint8_t wire_bytes   = 2;

consteval std::uint8_t make_tag(unsigned field_number, std::uint8_t wire_type) noexcept
{
    BOOST_ASSERT_MSG(field_number >= 1 && field_number <= 15, "Tag must fit into a single byte");
    return static_cast<std::uint8_t>((field_number << 3) | wire_type);
}

// MetricFamily
inline constexpr std::uint8_t tag_family_name   = make_tag(1, wire_bytes);
inline constexpr std::uint8_t tag_family_help   = make_tag(2, wire_bytes);
inline constexpr std::uint8_t tag_family_type   = make_tag(3, wire_varint);
inline constexpr std::uint8_t tag_family_metric = make_tag(4, wire_bytes);
inline constexpr std::uint8_t tag_family_unit   = make_tag(5, wire_bytes);
// Metric
inline constexpr std::uint8_t tag_metric_label     = make_tag(1, wire_bytes);
inline constexpr std::uint8_t tag_metric_gauge     = make_tag(2, wire_bytes);
inline constexpr std::uint8_t tag_metric_counter   = make_tag(3, wire_bytes);
inline constexpr std::uint8_t tag_metric_summary   = make_tag(4, wire_bytes);
inline constexpr std::uint8_t tag_metric_untyped   = make_tag(5, wire_bytes);
inline constexpr std::uint8_t tag_metric_histogram = make_tag(7, wire_bytes);
// LabelPair
inline constexpr std::uint8_t tag_label_name  = make_tag(1, wire_bytes);
inline constexpr std::uint8_t tag_label_value = make_tag(2, wire_bytes);
// Counter/Gauge/Untyped/Histogram/Bucket
inline constexpr std::uint8_t tag_value_double = make_tag(1, wire_fixed64);
inline constexpr std::uint8_t tag_count_uint64 = make_tag(1, wire_varint);
inline constexpr std::uint8_t tag_sum_double   = make_tag(2, wire_fixed64);
inline constexpr std::uint8_t tag_bucket       = make_tag(3, wire_bytes);
inline constexpr std::uint8_t tag_upper_bound  = make_tag(2, wire_fixed64);

inline constexpr std::size_t max_varint_size = 10;

constexpr std::size_t varint_size(std::uint64_t v) noexcept
{
    std::size_t n = 1;
    while (v >= 0x80) { v >>= 7; n++; }
    return n;
}

constexpr char* write_varint(char* p, std::uint64_t v) noexcept
{
    while (v >= 0x80)
    {
        *p++ = static_cast<char>((v & 0x7f) | 0x80);
        v >>= 7;
    }
    *p++ = static_cast<char>(v);
    return p;
}

// Non-minimal ("padded") varint: always 10 bytes, so the value can be replaced
// in place without shifting anything. Bytes 0..8 carry bits 0..62 with the
// continuation bit set, byte 9 carries bit 63. Accepted by protobuf decoders
// (gogo/protobuf, protobuf-go, libprotobuf) for 64-bit fields.
inline constexpr std::size_t padded_varint_size = 10;

constexpr void write_padded_varint(char* p, std::uint64_t v) noexcept
{
    for (std::size_t i = 0; i < padded_varint_size - 1; i++)
    {
        p[i] = static_cast<char>((v & 0x7f) | 0x80);
        v >>= 7;
    }
    p[padded_varint_size - 1] = static_cast<char>(v);  // 0 or 1
}

constexpr void write_fixed64(char* p, std::uint64_t u) noexcept
{
    // Little endian, byte by byte: portable, compiles to a single store on LE
    for (unsigned i = 0; i < 8; i++)
        p[i] = static_cast<char>((u >> (8 * i)) & 0xff);
}

constexpr void write_double(char* p, double v) noexcept
{
    write_fixed64(p, std::bit_cast<std::uint64_t>(v));
}

inline constexpr std::size_t double_field_size        = 1 + 8;                   // tag + fixed64
inline constexpr std::size_t padded_uint64_field_size = 1 + padded_varint_size;  // tag + padded varint

constexpr std::size_t bytes_field_size(std::size_t n) noexcept
{
    return 1 + varint_size(n) + n;
}

constexpr char* write_raw(char* p, std::string_view s) noexcept
{
    if (s.size()) std::copy_n(s.data(), s.size(), p);
    return p + s.size();
}

constexpr char* write_bytes_field(char* p, std::uint8_t tag, std::string_view s) noexcept
{
    *p++ = static_cast<char>(tag);
    p = write_varint(p, s.size());
    return write_raw(p, s);
}

constexpr char* write_message_header(char* p, std::uint8_t tag, std::size_t size) noexcept
{
    *p++ = static_cast<char>(tag);
    return write_varint(p, size);
}

constexpr char* write_double_field(char* p, std::uint8_t tag, double v) noexcept
{
    *p++ = static_cast<char>(tag);
    write_double(p, v);
    return p + 8;
}

constexpr char* write_padded_uint64_field(char* p, std::uint8_t tag, std::uint64_t v) noexcept
{
    *p++ = static_cast<char>(tag);
    write_padded_varint(p, v);
    return p + padded_varint_size;
}

// Scrape-time patching. Never changes the buffer size.
constexpr void patch_double(char* p, double v) noexcept { write_double(p, v); }
constexpr void patch_count(char* p, std::uint64_t v) noexcept { write_padded_varint(p, v); }

// ---------------- MetricFamily metadata ----------------

// The family name is name + Suffix + series_suffix ("_total" for counters,
// "_info" for info). Same as the Prometheus 0.0.4 metadata name.
struct family_meta
{
    std::string_view name;
    std::string_view suffix;
    std::string_view series_suffix;
    std::string_view help;
    std::string_view unit;
    metric_type type;

    constexpr std::size_t name_size() const noexcept
    {
        return name.size() + suffix.size() + series_suffix.size();
    }
};

constexpr std::size_t header_size(const family_meta& m) noexcept
{
    return bytes_field_size(m.name_size())
        + (m.help.empty() ? 0 : bytes_field_size(m.help.size()))
        + 1 + varint_size(static_cast<std::uint64_t>(m.type))
        + (m.unit.empty() ? 0 : bytes_field_size(m.unit.size()));
}

constexpr char* write_header(char* p, const family_meta& m) noexcept
{
    *p++ = static_cast<char>(tag_family_name);
    p = write_varint(p, m.name_size());
    p = write_raw(p, m.name);
    p = write_raw(p, m.suffix);
    p = write_raw(p, m.series_suffix);
    // help is raw UTF-8 here: no text-format escaping in protobuf
    if (!m.help.empty()) p = write_bytes_field(p, tag_family_help, m.help);
    *p++ = static_cast<char>(tag_family_type);
    p = write_varint(p, static_cast<std::uint64_t>(m.type));
    if (!m.unit.empty()) p = write_bytes_field(p, tag_family_unit, m.unit);
    return p;
}

// OpenMetrics type string is the single source of truth (metric_type_string<T>)
consteval metric_type type_from_om(std::string_view om) noexcept
{
    if (om == "counter")        return metric_type::counter;
    if (om == "gauge")          return metric_type::gauge;
    if (om == "info")           return metric_type::gauge;  // no INFO in MetricType
    if (om == "histogram")      return metric_type::histogram;
    if (om == "gaugehistogram") return metric_type::gauge_histogram;
    if (om == "summary")        return metric_type::summary;
    return metric_type::untyped;
}

constexpr std::uint8_t simple_submessage_tag(metric_type t) noexcept
{
    return t == metric_type::counter ? tag_metric_counter
         : t == metric_type::untyped ? tag_metric_untyped
                                     : tag_metric_gauge;
}

// A single fixed64 value: Counter/Gauge/Untyped payload
inline constexpr std::size_t simple_payload_size = double_field_size;  // 9
inline constexpr std::size_t simple_payload_field_size = bytes_field_size(simple_payload_size);  // 11

// ---------------- labels ----------------

constexpr std::size_t labelpair_size(std::size_t name_size, std::size_t value_size) noexcept
{
    return bytes_field_size(name_size) + bytes_field_size(value_size);
}

template <typename LabelsWithIndexType, typename LabelValuesType>
constexpr std::size_t labels_size(const LabelsWithIndexType& labels, const LabelValuesType& labelvalues) noexcept
{
    std::size_t size = 0;
    for (std::size_t i = 0; i < labels.size(); i++)
        size += bytes_field_size(labelpair_size(
            labels[i].first.size(), labelvalues[labels[i].second].size()));
    return size;
}

constexpr char* write_label_pair(char* p, std::string_view name, std::string_view value) noexcept
{
    p = write_message_header(p, tag_metric_label, labelpair_size(name.size(), value.size()));
    p = write_bytes_field(p, tag_label_name, name);
    p = write_bytes_field(p, tag_label_value, value);
    return p;
}

template <typename LabelsWithIndexType, typename LabelValuesType>
constexpr char* write_labels(char* p, const LabelsWithIndexType& labels, const LabelValuesType& labelvalues) noexcept
{
    for (std::size_t i = 0; i < labels.size(); ++i)
        p = write_label_pair(p, labels[i].first, labelvalues[labels[i].second]);
    return p;
}

// ---------------- classic histogram payload ----------------

// Bucket { cumulative_count (padded varint), upper_bound (fixed64) }
inline constexpr std::size_t bucket_body_size = padded_uint64_field_size + double_field_size;  // 20
inline constexpr std::size_t bucket_field_size = bytes_field_size(bucket_body_size);  // 22

// Histogram { sample_count, sample_sum, bucket[n], bucket[+Inf] }
// No spans / zero_threshold / zero_count: those would make Prometheus treat
// the histogram as a native one.
constexpr std::size_t histogram_payload_size(std::size_t bucket_count) noexcept
{
    return padded_uint64_field_size + double_field_size + (bucket_count + 1) * bucket_field_size;
}

inline constexpr std::size_t bucket_header_size = bucket_field_size - bucket_body_size; // 2

template <typename ResultType>
constexpr char* write_histogram_payload(
    char* p, char* base, std::span<const double> buckets, ResultType& result)
{
    BOOST_ASSERT_MSG(
        std::is_sorted(buckets.begin(), buckets.end(), std::less_equal<>{}),
        "Bucket boundaries must be strictly increasing");
    BOOST_ASSERT_MSG(
        buckets.empty() || buckets.back() < std::numeric_limits<double>::infinity(),
        "The +Inf bucket is appended here; do not pass it in buckets");

    p = write_message_header(p, tag_metric_histogram, histogram_payload_size(buckets.size()));

    result.count_offset = static_cast<std::size_t>(p - base) + 1;
    p = write_padded_uint64_field(p, tag_count_uint64, 0);

    result.sum_offset = static_cast<std::size_t>(p - base) + 1;
    p = write_double_field(p, tag_sum_double, 0.0);

    const std::size_t first_bucket = static_cast<std::size_t>(p - base);
    result.buckets_offset = first_bucket + bucket_header_size + 1;  // skip entry header + count tag
    result.buckets_count = buckets.size() + 1;

    auto write_bucket = [&](double upper_bound) {
        p = write_message_header(p, tag_bucket, bucket_body_size);
        p = write_padded_uint64_field(p, tag_count_uint64, 0);
        p = write_double_field(p, tag_upper_bound, upper_bound);  // constant
    };

    for (double bound : buckets)
        write_bucket(bound);
    write_bucket(std::numeric_limits<double>::infinity());

    // Fixed-width buckets: the stride is a compile-time constant
    BOOST_ASSERT(static_cast<std::size_t>(p - base) ==
                 first_bucket + result.buckets_count * bucket_field_size);
    return p;
}

inline constexpr std::size_t padded_delimiter_size = 5;  // <= binary.MaxVarintLen32

constexpr void write_padded_delimiter(char* p, std::uint32_t size) noexcept
{
    for (std::size_t i = 0; i < padded_delimiter_size - 1; i++)
    {
        p[i] = static_cast<char>((size & 0x7f) | 0x80);
        size >>= 7;
    }
    p[padded_delimiter_size - 1] = static_cast<char>(size);  // bits 28..31, <= 0x0f
}

} // namespace boost::prometheus::detail::proto

#endif
