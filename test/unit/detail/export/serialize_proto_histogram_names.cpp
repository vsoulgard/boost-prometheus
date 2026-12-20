//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/serialize_proto_histogram_names.hpp>

#include <boost/prometheus/metric_options.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <array>
#include <limits>
#include <string>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

namespace {

// observe(0.5) over buckets {0.25, 1}: le=0.25 -> 0, le=1 -> 1, le=+Inf -> 1
void observe_half(proto_histogram_cache& r, std::string& body)
{
    proto::patch_count(body.data() + r.count_offset, 1);
    proto::patch_double(body.data() + r.sum_offset, 0.5);
    for (std::size_t i = 0; i < r.buckets_count; i++)
        proto::patch_count(body.data() + r.buckets_offset + i * proto::bucket_field_size,
                           i == 0 ? 0u : 1u);
}

std::vector<double> default_bounds = std::vector<double>(
    boost::prometheus::default_buckets::values.cbegin(),
    boost::prometheus::default_buckets::values.cend());

} // namespace

BOOST_AUTO_TEST_SUITE(test_serialize_proto_histogram_names)

BOOST_AUTO_TEST_CASE(basic)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    auto r = serialize_proto_histogram_names<"histogram">("test_h", histogram_opts{}, bounds);
    expect_exact(r.base_string, k_hist_empty);
    BOOST_TEST(r.buckets_count == bounds.size() + 1);
    BOOST_TEST(framing_valid(r.base_string));

    std::string body = r.base_string;
    observe_half(r, body);
    expect_exact(body, k_hist_1);
}

BOOST_AUTO_TEST_CASE(help_unit)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    auto r = serialize_proto_histogram_names<"histogram">("test_h_seconds",
        histogram_opts{.help = "help text", .unit = "seconds", .buckets = default_bounds}, bounds);
    std::string body = r.base_string;
    observe_half(r, body);
    expect_exact(body, k_hist_help_unit);
}

BOOST_AUTO_TEST_CASE(default_buckets)
{
    auto r = serialize_proto_histogram_names<"histogram">("request_duration_seconds",
        histogram_opts{.help = "", .unit = "seconds", .buckets = default_bounds}, default_bounds);
    BOOST_TEST(r.buckets_count == default_bounds.size() + 1);
    BOOST_TEST(framing_valid(r.base_string));
    for (std::size_t i = 0; i < default_bounds.size(); i++)
        BOOST_TEST(read_double(r.base_string,
            r.buckets_offset + i * proto::bucket_field_size + 11) == default_bounds[i]);
    BOOST_TEST(read_double(r.base_string,
        r.buckets_offset + default_bounds.size() * proto::bucket_field_size + 11)
        == std::numeric_limits<double>::infinity());
}

BOOST_AUTO_TEST_CASE(gaugehistogram_has_no_gsum_gcount)
{
    const std::array<double, 2> bounds{1.0, 4.0};
    auto r = serialize_proto_histogram_names<"gaugehistogram">("test_gh", histogram_opts{}, bounds);
    expect_exact(r.base_string, k_gh_empty);
    const auto parts = parse_family(split_families(r.base_string).front());
    // GAUGE_HISTOGRAM with the bare family name: Prometheus derives the series
    BOOST_TEST(parts.header.find("test_gh") != std::string_view::npos);
    BOOST_TEST(parts.header.find("_gsum") == std::string_view::npos);
    BOOST_TEST(parts.header.find("_gcount") == std::string_view::npos);
    BOOST_TEST(static_cast<unsigned char>(parts.header.back()) == 5u);
}

BOOST_AUTO_TEST_CASE(no_finite_buckets)
{
    auto r = serialize_proto_histogram_names<"histogram">("h", histogram_opts{},
        std::span<const double>{});
    BOOST_TEST(r.buckets_count == 1u);
    BOOST_TEST(read_double(r.base_string, r.buckets_offset + 11)
               == std::numeric_limits<double>::infinity());
    BOOST_TEST(framing_valid(r.base_string));
}

BOOST_AUTO_TEST_CASE(patching_preserves_size)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    auto r = serialize_proto_histogram_names<"histogram">("test_h", histogram_opts{}, bounds);
    std::string body = r.base_string;
    const std::size_t before = body.size();
    proto::patch_count(body.data() + r.count_offset, std::uint64_t{1} << 62);
    for (std::size_t i = 0; i < r.buckets_count; i++)
        proto::patch_count(body.data() + r.buckets_offset + i * proto::bucket_field_size,
                           std::uint64_t{1} << 62);
    proto::patch_double(body.data() + r.sum_offset, std::numeric_limits<double>::max());
    BOOST_TEST(body.size() == before);
    BOOST_TEST(framing_valid(body));
}

BOOST_AUTO_TEST_SUITE_END()
