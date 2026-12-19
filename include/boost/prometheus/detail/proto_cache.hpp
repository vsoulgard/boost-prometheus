//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_PROTO_CACHE_HPP
#define BOOST_PROMETHEUS_DETAIL_PROTO_CACHE_HPP

#include <cstddef>
#include <string>
#include <vector>
#include <type_traits>

namespace boost::prometheus::detail {

// Complete delimited MetricFamily (single metric) or a single Metric entry
// (vec child). base_string is immutable; values are patched in the scrape buffer.
struct proto_value_cache
{
    std::string base_string;
    // Offset of the 8-byte fixed64 value slot inside base_string
    std::size_t value_offset = 0;
};

struct proto_histogram_cache
{
    std::string base_string;
    // Count slot of the first bucket; slot(i) = buckets_offset + i * proto::bucket_field_size.
    // Covers n finite buckets in increasing order plus "+Inf" as the last one.
    std::size_t buckets_offset = 0;
    std::size_t buckets_count = 0; // n + 1
    std::size_t sum_offset = 0;    // 8-byte fixed64
    std::size_t count_offset = 0;  // 10-byte padded varint
};

// Family metadata for *_vec: no delimiter, no Metric entries.
struct proto_family_cache
{
    std::string base_string;
    // Sum of the cached Metric entry sizes, maintained on insert/erase
    std::size_t children_size = 0;
};

// Stand-in for a compiled-out proto cache.
struct proto_disabled_cache
{
    proto_disabled_cache() = default;

    template <typename T>
    requires (!std::same_as<std::remove_cvref_t<T>, proto_disabled_cache>)
    explicit proto_disabled_cache(T&&) noexcept {}
};

// Static metrics: the bytes live in compile-time constants, so the caches
// are non-owning views. Same offsets semantics as the owning caches above.
struct proto_value_view
{
    std::string_view base_string;
    std::size_t value_offset = 0;
};

struct proto_histogram_view
{
    std::string_view base_string;
    std::size_t buckets_offset = 0;
    std::size_t buckets_count = 0;  // n + 1, "+Inf" last
    std::size_t sum_offset = 0;
    std::size_t count_offset = 0;
};

} // namespace boost::prometheus::detail

#endif
