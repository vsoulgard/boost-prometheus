//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/serialize_proto_name_with_labels.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

namespace {

// MetricFamily.metric entries lifted from the vec goldens
constexpr std::string_view k_entry_counter_two_labels =
    "22 24 0a 0a 0a 05 66 69 72 73 74 12 01 31 "
    "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 1a "
    "09 09 00 00 00 00 00 00 00 00 ";
constexpr std::string_view k_entry_gauge_kind =
    "22 18 0a 0b 0a 04 6b 69 6e 64 12 03 72 73 "
    "73 12 09 09 00 00 00 00 00 00 00 00 ";
constexpr std::string_view k_entry_no_labels =
    "22 0b 1a 09 09 00 00 00 00 00 00 00 00 ";
constexpr std::string_view k_entry_info_build =
    "22 2e 0a 11 0a 09 63 6f 6d 70 6f 6e 65 "
    "6e 74 12 04 61 75 74 68 0a 0e 0a 07 76 "
    "65 72 73 69 6f 6e 12 03 30 2e 31 12 09 "
    "09 00 00 00 00 00 00 f0 3f ";

} // namespace

BOOST_AUTO_TEST_SUITE(test_serialize_proto_name_with_labels)

BOOST_AUTO_TEST_CASE(counter_two_labels)
{
    std::vector<std::pair<std::string, std::size_t>> labels{{"first", 0}, {"second", 1}};
    std::vector<std::string_view> values{"1", "2"};
    auto r = serialize_proto_name_with_labels<"counter">(labels, values);
    expect_exact(r.base_string, k_entry_counter_two_labels);
    BOOST_TEST(r.base_string.size() ==
        proto::bytes_field_size(proto::labels_size(labels, values) + proto::simple_payload_field_size));

    std::string body = r.base_string;
    proto::patch_double(body.data() + r.value_offset, 1.0);
    BOOST_TEST(read_double(body, r.value_offset) == 1.0);
    BOOST_TEST(body.size() == r.base_string.size());
}

BOOST_AUTO_TEST_CASE(gauge_one_label)
{
    std::vector<std::pair<std::string, std::size_t>> labels{{"kind", 0}};
    std::vector<std::string_view> values{"rss"};
    auto r = serialize_proto_name_with_labels<"gauge">(labels, values);
    expect_exact(r.base_string, k_entry_gauge_kind);
    std::string body = r.base_string;
    proto::patch_double(body.data() + r.value_offset, 1024.0);
    expect_exact(body,
        "22 18 0a 0b 0a 04 6b 69 6e 64 12 03 72 73 "
        "73 12 09 09 00 00 00 00 00 00 90 40 ");
}

BOOST_AUTO_TEST_CASE(no_labels)
{
    auto r = serialize_proto_name_with_labels<"counter">(
        std::span<const std::pair<std::string_view, std::size_t>>{},
        std::span<const std::string_view>{});
    expect_exact(r.base_string, k_entry_no_labels);
    BOOST_TEST(r.base_string.size() == proto::bytes_field_size(proto::simple_payload_field_size));
}

BOOST_AUTO_TEST_CASE(info_bakes_one)
{
    std::vector<std::pair<std::string, std::size_t>> labels{{"component", 0}, {"version", 1}};
    std::vector<std::string_view> values{"auth", "0.1"};
    auto r = serialize_proto_name_with_labels<"info">(labels, values);
    expect_exact(r.base_string, k_entry_info_build);
    BOOST_TEST(read_double(r.base_string, r.value_offset) == 1.0);
}

BOOST_AUTO_TEST_CASE(container_order_is_preserved)
{
    // Unlike the text format, protobuf does not require sorted label pairs
    std::vector<std::pair<std::string, std::size_t>> labels{{"second", 1}, {"first", 0}};
    std::vector<std::string_view> values{"1", "2"};
    auto r = serialize_proto_name_with_labels<"counter">(labels, values);
    BOOST_TEST(r.base_string.find("second") < r.base_string.find("first"));
    expect_exact(r.base_string,
        "22 24 0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 "
        "0a 0a 0a 05 66 69 72 73 74 12 01 31 1a 09 09 "
        "00 00 00 00 00 00 00 00 ");
}

BOOST_AUTO_TEST_CASE(long_values_use_multibyte_lengths)
{
    const std::string long_value(200, 'v');
    std::vector<std::pair<std::string, std::size_t>> labels{{"k", 0}};
    std::vector<std::string_view> values{long_value};
    auto r = serialize_proto_name_with_labels<"gauge">(labels, values);
    BOOST_TEST(r.base_string.size() ==
        proto::bytes_field_size(proto::labels_size(labels, values) + proto::simple_payload_field_size));
    BOOST_TEST(r.value_offset + 8 == r.base_string.size());
    BOOST_TEST(read_double(r.base_string, r.value_offset) == 0.0);
}

BOOST_AUTO_TEST_SUITE_END()
