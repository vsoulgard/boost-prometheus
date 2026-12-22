//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/static_serialize_proto_header.hpp>

#include <boost/prometheus/static_counter.hpp>
#include <boost/prometheus/static_gauge.hpp>
#include <boost/prometheus/static_histogram.hpp>
#include <boost/prometheus/static_info.hpp>
#include <boost/prometheus/metric_options.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

BOOST_AUTO_TEST_SUITE(test_static_serialize_proto_header)

BOOST_AUTO_TEST_CASE(counter_header)
{
    using c = static_counter<"http_requests">;
    using h = static_serialize_proto_header<c, "http_requests">;
    static_assert(h::value.size() == 23);
    static_assert(bytes_equal<
        "0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
        "74 73 5f 74 6f 74 61 6c 18 00">(h::value));

    using cu = static_counter<"test_c_seconds", help<"help text">, unit<"seconds">>;
    using hu = static_serialize_proto_header<cu, "test_c_seconds", help<"help text">, unit<"seconds">>;
    static_assert(hu::value.size() == 44);
    static_assert(bytes_equal<
        "0a 14 74 65 73 74 5f 63 5f 73 65 63 6f "
        "6e 64 73 5f 74 6f 74 61 6c 12 09 68 65 "
        "6c 70 20 74 65 78 74 18 00 2a 07 73 65 "
        "63 6f 6e 64 73">(hu::value));
}

BOOST_AUTO_TEST_CASE(gauge_header)
{
    using g = static_gauge<"free_bytes">;
    using h = static_serialize_proto_header<g, "free_bytes">;
    static_assert(bytes_equal<"0a 0a 66 72 65 65 5f 62 79 74 65 73 18 01">(h::value));

    using gu = static_gauge<"temperature_celsius", help<"help text">, unit<"celsius">>;
    using hu = static_serialize_proto_header<gu, "temperature_celsius", help<"help text">, unit<"celsius">>;
    static_assert(hu::value.size() == 43);
    static_assert(bytes_equal<
        "0a 13 74 65 6d 70 65 72 61 74 75 72 65 "
        "5f 63 65 6c 73 69 75 73 12 09 68 65 6c "
        "70 20 74 65 78 74 18 01 2a 07 63 65 6c "
        "73 69 75 73">(hu::value));
}

BOOST_AUTO_TEST_CASE(histogram_header)
{
    using hh = static_histogram<"test_h">;
    using h = static_serialize_proto_header<hh, "test_h">;
    static_assert(bytes_equal<"0a 06 74 65 73 74 5f 68 18 04">(h::value));

    using hu_t = static_histogram<"test_h_seconds", help<"help text">, unit<"seconds">>;
    using hu = static_serialize_proto_header<hu_t, "test_h_seconds", help<"help text">, unit<"seconds">>;
    static_assert(hu::value.size() == 38);
    static_assert(bytes_equal<
        "0a 0e 74 65 73 74 5f 68 5f 73 65 63 "
        "6f 6e 64 73 12 09 68 65 6c 70 20 74 "
        "65 78 74 18 04 2a 07 73 65 63 6f 6e "
        "64 73">(hu::value));
}

BOOST_AUTO_TEST_CASE(info_header)
{
    // No INFO in MetricType: gauge + "_info" on the family name
    using i = static_info<"build">;
    using h = static_serialize_proto_header<i, "build">;
    static_assert(bytes_equal<"0a 0a 62 75 69 6c 64 5f 69 6e 66 6f 18 01">(h::value));

    using ih = static_info<"libraries", help<"Installed libraries">>;
    using hih = static_serialize_proto_header<ih, "libraries", help<"Installed libraries">>;
    static_assert(hih::value.size() == 39);
    static_assert(bytes_equal<
        "0a 0e 6c 69 62 72 61 72 69 65 73 5f 69 "
        "6e 66 6f 12 13 49 6e 73 74 61 6c 6c 65 "
        "64 20 6c 69 62 72 61 72 69 65 73 18 01">(hih::value));
}

BOOST_AUTO_TEST_CASE(no_delimiter_and_no_entries)
{
    using c = static_counter<"http_requests">;
    using h = static_serialize_proto_header<c, "http_requests">;
    // The number of entries is only known after static initialization, so the
    // header carries neither a record delimiter nor Metric entries.
    static_assert(static_cast<unsigned char>(h::value[0]) == proto::tag_family_name);
    static_assert(h::value.find('\x22') == std::string_view::npos);
}

BOOST_AUTO_TEST_SUITE_END()
