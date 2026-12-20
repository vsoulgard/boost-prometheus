//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/static_serialize_proto_name.hpp>

#include <boost/prometheus/static_counter.hpp>
#include <boost/prometheus/static_gauge.hpp>
#include <boost/prometheus/static_histogram.hpp>
#include <boost/prometheus/static_info.hpp>
#include <boost/prometheus/metric_options.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <array>
#include <limits>
#include <string>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

BOOST_AUTO_TEST_SUITE(test_static_serialize_proto_name)

BOOST_AUTO_TEST_CASE(counter_no_labels)
{
    using c = static_counter<"http_requests">;
    using e = static_serialize_proto_name<c>;
    static_assert(bytes_equal<"22 0b 1a 09 09 00 00 00 00 00 00 00 00">(e::value));
    static_assert(e::view.value_offset == e::value.size() - 8);
    static_assert(e::view.base_string == e::value);
    BOOST_TEST(read_double(e::value, e::view.value_offset) == 0.0);
}

BOOST_AUTO_TEST_CASE(counter_with_labels_is_sorted)
{
    // Declaration order reversed on purpose: the bytes must come out sorted,
    // identical to a metric declared as labels<"first", "second">.
    using c1 = static_counter<"http_requests", labels<"first", "second">>;
    using c2 = static_counter<"http_requests", labels<"second", "first">>;
    using e1 = static_serialize_proto_name<c1, string_buffer("1"), string_buffer("2")>;
    using e2 = static_serialize_proto_name<c2, string_buffer("2"), string_buffer("1")>;
    static_assert(e1::value == e2::value);
    static_assert(bytes_equal<
        "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
        "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
        "09 09 00 00 00 00 00 00 00 00">(e1::value));
    static_assert(e1::view.value_offset == e2::view.value_offset);
}

BOOST_AUTO_TEST_CASE(gauge_with_labels)
{
    using g = static_gauge<"free_bytes", labels<"kind">>;
    using e = static_serialize_proto_name<g, string_buffer("rss")>;
    static_assert(bytes_equal<
        "22 18 0a 0b 0a 04 6b 69 6e 64 12 03 72 73 "
        "73 12 09 09 00 00 00 00 00 00 00 00">(e::value));
}

BOOST_AUTO_TEST_CASE(info_bakes_one)
{
    using i = static_info<"build", labels<"version", "component">>;
    using e = static_serialize_proto_name<i, string_buffer("0.1"), string_buffer("auth")>;
    static_assert(bytes_equal<
        "22 2e 0a 11 0a 09 63 6f 6d 70 6f 6e 65 "
        "6e 74 12 04 61 75 74 68 0a 0e 0a 07 76 "
        "65 72 73 69 6f 6e 12 03 30 2e 31 12 09 "
        "09 00 00 00 00 00 00 f0 3f">(e::value));
    BOOST_TEST(read_double(e::value, e::view.value_offset) == 1.0);
}

BOOST_AUTO_TEST_CASE(histogram_no_labels)
{
    using h = static_histogram<"test_h", buckets<0.25, 1.0>>;
    using e = static_serialize_proto_histogram_name<h, std::array<double, 2>{0.25, 1.0}>;
    static_assert(e::view.buckets_count == 3);
    static_assert(e::view.buckets_offset + 2 * proto::bucket_field_size + 11 + 8 == e::value.size());
    // sample_count is a padded varint, sample_sum is a fixed64
    {
        std::size_t pos = e::view.count_offset;
        std::uint64_t count = 0;
        BOOST_TEST_REQUIRE(read_uvarint(e::value, pos, count));
        BOOST_TEST(count == 0u);
        BOOST_TEST(pos == e::view.count_offset + proto::padded_varint_size);
    }
    BOOST_TEST(read_double(e::value, e::view.sum_offset) == 0.0);
    BOOST_TEST(read_double(e::value, e::view.buckets_offset + 11) == 0.25);
    BOOST_TEST(read_double(e::value, e::view.buckets_offset + proto::bucket_field_size + 11) == 1.0);
    BOOST_TEST(read_double(e::value, e::view.buckets_offset + 2 * proto::bucket_field_size + 11)
               == std::numeric_limits<double>::infinity());

    // Patching every slot reproduces the observed golden entry of k_hist_1
    std::string body(e::value);
    proto::patch_count(body.data() + e::view.count_offset, 1);
    proto::patch_double(body.data() + e::view.sum_offset, 0.5);
    for (std::size_t i = 0; i < e::view.buckets_count; i++)
        proto::patch_count(body.data() + e::view.buckets_offset + i * proto::bucket_field_size,
                           i == 0 ? 0u : 1u);
    expect_exact(body,
        "22 58 3a 56 08 81 80 80 80 80 80 80 80 "
        "80 00 11 00 00 00 00 00 00 e0 3f 1a 14 "
        "08 80 80 80 80 80 80 80 80 80 00 11 00 "
        "00 00 00 00 00 d0 3f 1a 14 08 81 80 80 "
        "80 80 80 80 80 80 00 11 00 00 00 00 00 "
        "00 f0 3f 1a 14 08 81 80 80 80 80 80 80 "
        "80 80 00 11 00 00 00 00 00 00 f0 7f ");
}

BOOST_AUTO_TEST_CASE(histogram_with_labels)
{
    using h = static_histogram<"test_h", buckets<0.25, 1.0>, labels<"method">>;
    using e = static_serialize_proto_histogram_name<h, std::array<double, 2>{0.25, 1.0}, string_buffer("GET")>;
    static_assert(e::view.buckets_count == 3);
    // No "le" label: only the user labels are transmitted
    static_assert(e::value.size() == 105);
    BOOST_TEST(read_double(e::value, e::view.buckets_offset + 11) == 0.25);
}

BOOST_AUTO_TEST_CASE(default_buckets)
{
    using h = static_histogram<"request_duration_seconds", unit<"seconds">>;
    using e = static_serialize_proto_histogram_name<h, boost::prometheus::default_buckets::values>;
    static_assert(e::view.buckets_count == boost::prometheus::default_buckets::values.size() + 1);
    for (std::size_t i = 0; i < boost::prometheus::default_buckets::values.size(); i++)
        BOOST_TEST(read_double(e::value,
            e::view.buckets_offset + i * proto::bucket_field_size + 11)
            == boost::prometheus::default_buckets::values[i]);
}

BOOST_AUTO_TEST_SUITE_END()
