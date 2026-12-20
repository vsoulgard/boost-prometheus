//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/serialize_proto_histogram_names_with_labels.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <array>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

namespace {

// The Metric entry of k_hvec_1 after observe(0.5)
constexpr std::string_view k_entry_hist_get =
    "22 67 0a 0d 0a 06 6d 65 74 68 6f 64 12 "
    "03 47 45 54 3a 56 08 81 80 80 80 80 80 "
    "80 80 80 00 11 00 00 00 00 00 00 e0 3f "
    "1a 14 08 80 80 80 80 80 80 80 80 80 00 "
    "11 00 00 00 00 00 00 d0 3f 1a 14 08 81 "
    "80 80 80 80 80 80 80 80 00 11 00 00 00 "
    "00 00 00 f0 3f 1a 14 08 81 80 80 80 80 "
    "80 80 80 80 00 11 00 00 00 00 00 00 f0 7f ";

} // namespace

BOOST_AUTO_TEST_SUITE(test_serialize_proto_histogram_names_with_labels)

BOOST_AUTO_TEST_CASE(one_label)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    std::vector<std::pair<std::string, std::size_t>> labels{{"method", 0}};
    std::vector<std::string_view> values{"GET"};
    auto r = serialize_proto_histogram_names_with_labels<"histogram">(bounds, labels, values);

    // A bare Metric entry: no delimiter, no family metadata
    BOOST_TEST(static_cast<unsigned char>(r.base_string[0]) == proto::tag_family_metric);
    BOOST_TEST(r.buckets_count == bounds.size() + 1);

    std::string body = r.base_string;
    proto::patch_count(body.data() + r.count_offset, 1);
    proto::patch_double(body.data() + r.sum_offset, 0.5);
    for (std::size_t i = 0; i < r.buckets_count; i++)
        proto::patch_count(body.data() + r.buckets_offset + i * proto::bucket_field_size,
                           i == 0 ? 0u : 1u);
    expect_exact(body, k_entry_hist_get);
}

BOOST_AUTO_TEST_CASE(no_le_label_is_emitted)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    std::vector<std::pair<std::string, std::size_t>> labels{{"method", 0}};
    std::vector<std::string_view> values{"GET"};
    auto r = serialize_proto_histogram_names_with_labels<"histogram">(bounds, labels, values);
    // Exactly one LabelPair, and its size accounts for "method"/"GET" only:
    // "le" is derived by the consumer from Bucket.upper_bound.
    const std::size_t expected = proto::bytes_field_size(
        proto::labels_size(labels, values) +
        proto::bytes_field_size(proto::histogram_payload_size(bounds.size())));
    BOOST_TEST(r.base_string.size() == expected);
}

BOOST_AUTO_TEST_CASE(histogram_and_gaugehistogram_entries_are_identical)
{
    const std::array<double, 2> bounds{1.0, 4.0};
    std::vector<std::pair<std::string, std::size_t>> labels{{"pool", 0}};
    std::vector<std::string_view> values{"a"};
    auto h  = serialize_proto_histogram_names_with_labels<"histogram">(bounds, labels, values);
    auto gh = serialize_proto_histogram_names_with_labels<"gaugehistogram">(bounds, labels, values);
    // The type lives in the family header, so the entry bytes must match
    BOOST_TEST(h.base_string == gh.base_string);
    BOOST_TEST(h.buckets_offset == gh.buckets_offset);
    BOOST_TEST(h.sum_offset == gh.sum_offset);
    BOOST_TEST(h.count_offset == gh.count_offset);
}

BOOST_AUTO_TEST_CASE(no_labels)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    auto r = serialize_proto_histogram_names_with_labels<"histogram">(bounds,
        std::span<const std::pair<std::string_view, std::size_t>>{},
        std::span<const std::string_view>{});
    BOOST_TEST(r.base_string.size() ==
        proto::bytes_field_size(proto::bytes_field_size(proto::histogram_payload_size(bounds.size()))));
    BOOST_TEST(read_double(r.base_string,
        r.buckets_offset + 2 * proto::bucket_field_size + 11)
        == std::numeric_limits<double>::infinity());
}

BOOST_AUTO_TEST_SUITE_END()
