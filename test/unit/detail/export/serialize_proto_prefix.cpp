//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/serialize_proto_prefix.hpp>
#include <boost/prometheus/detail/export/serialize_proto_header.hpp>

#include <boost/prometheus/metric_options.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <string>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

BOOST_AUTO_TEST_SUITE(test_serialize_proto_prefix)

BOOST_AUTO_TEST_CASE(counter)
{
    auto r = serialize_proto_prefix<"counter">("http_requests", metric_opts{});
    expect_exact(r.base_string, k_counter_0);
    BOOST_TEST(read_double(r.base_string, r.value_offset) == 0.0);

    // The offset is exact: patching the slot reproduces the observed golden
    std::string body = r.base_string;
    proto::patch_double(body.data() + r.value_offset, 1.0);
    expect_exact(body, k_counter_1);
    proto::patch_double(body.data() + r.value_offset, 2.5);
    expect_exact(body, k_counter_2_5);
}

BOOST_AUTO_TEST_CASE(counter_help_unit)
{
    auto r = serialize_proto_prefix<"counter">("test_c_seconds",
        metric_opts{.help = "help text", .unit = "seconds"});
    std::string body = r.base_string;
    proto::patch_double(body.data() + r.value_offset, 1.0);
    expect_exact(body, k_counter_help_unit);
}

BOOST_AUTO_TEST_CASE(gauge)
{
    auto r = serialize_proto_prefix<"gauge">("free_bytes", metric_opts{});
    expect_exact(r.base_string, k_gauge_0);
    std::string body = r.base_string;
    proto::patch_double(body.data() + r.value_offset, -5.25);
    expect_exact(body, k_gauge_neg);
}

BOOST_AUTO_TEST_CASE(info_bakes_one)
{
    auto r = serialize_proto_prefix<"info">("empty", metric_opts{});
    expect_exact(r.base_string, k_info_empty);
    // info is always 1: nothing to patch at scrape time
    BOOST_TEST(read_double(r.base_string, r.value_offset) == 1.0);
}

BOOST_AUTO_TEST_CASE(with_suffix)
{
    auto r = serialize_proto_prefix<"gauge", true, "_x">("test_g", metric_opts{});
    const auto families = split_families(r.base_string);
    BOOST_TEST_REQUIRE(families.size() == 1u);
    const auto parts = parse_family(families.front());
    BOOST_TEST(parts.header.find("test_g_x") != std::string_view::npos);
    BOOST_TEST(parts.metrics.size() == 1u);
}

BOOST_AUTO_TEST_CASE(header_only)
{
    // serialize_proto_header == serialize_proto_prefix<..., IncludeMetric = false>
    auto h = serialize_proto_header<"counter">("http_requests", metric_opts{});
    expect_exact(h.base_string,
        "0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
        "74 73 5f 74 6f 74 61 6c 18 00");
    BOOST_TEST(h.value_offset == 0u);
    // No delimiter and no Metric entry: this is a bare family prologue
    BOOST_TEST(static_cast<unsigned char>(h.base_string[0]) == proto::tag_family_name);

    auto full = serialize_proto_prefix<"counter">("http_requests", metric_opts{});
    const auto parts = parse_family(split_families(full.base_string).front());
    BOOST_TEST(parts.header == std::string_view(h.base_string));
}

BOOST_AUTO_TEST_CASE(delimiter_stays_minimal)
{
    // A long help pushes the family size past 127: the delimiter must grow to
    // two bytes, never to the 5-byte padded form used by vec families.
    const std::string long_help(200, 'x');
    auto r = serialize_proto_prefix<"gauge">("g", metric_opts{.help = long_help, .unit = ""});
    const auto families = split_families(r.base_string);
    BOOST_TEST_REQUIRE(families.size() == 1u);
    BOOST_TEST(framing_valid(r.base_string));
}

BOOST_AUTO_TEST_SUITE_END()
