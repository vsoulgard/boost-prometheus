//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/accept_negotiation.hpp>

#include <boost/test/unit_test.hpp>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;

BOOST_AUTO_TEST_SUITE(test_accept_negotiation)

BOOST_AUTO_TEST_CASE(specificity_and_q)
{
    struct entry { std::string_view accept; exposition_format expected; };

    const entry cases[] = {
        {"", exposition_format::prometheus_0_0_4},
        {"*/*", exposition_format::prometheus_0_0_4},
        {"application/json", exposition_format::prometheus_0_0_4},
        // Specific version forbidden, generic allowed -> must stay forbidden
        {"application/openmetrics-text;version=1.0.0;q=0,"
         "application/openmetrics-text;q=1,text/plain;q=0.5",
         exposition_format::prometheus_0_0_4},
        {"application/openmetrics-text;version=1.0;q=0,"
         "application/openmetrics-text;q=1",
         exposition_format::prometheus_0_0_4},
        // Wildcards
        {"text/*;q=1,application/openmetrics-text;q=0.1",
         exposition_format::prometheus_0_0_4},
        {"text/plain;q=0,application/*;q=1", exposition_format::openmetrics_1_0},
        {"application/*;q=1", exposition_format::openmetrics_1_0},
        {"*/*;q=1,text/plain;q=0.5", exposition_format::openmetrics_1_0},
        {"text/plain;q=0,*/*;q=1", exposition_format::openmetrics_1_0},
        // Exact beats type/*
        {"text/*;q=0.1,text/plain;q=0.9", exposition_format::prometheus_0_0_4},
        // Unsupported versions / encodings never match
        {"application/openmetrics-text;version=0.0.1", exposition_format::prometheus_0_0_4},
        {"application/vnd.google.protobuf;encoding=text", exposition_format::prometheus_0_0_4},
        // Case-insensitivity and quoting
        {"TEXT/PLAIN;VERSION=0.0.4;Q=0,application/openmetrics-text",
         exposition_format::openmetrics_1_0},
        // Malformed q-values must be ignored and treated as default q=1.0 (RFC 9110 §12.4.2)
        // More than 3 fractional digits or trailing garbage -> malformed -> q=1
        {"application/openmetrics-text;q=0.1234,text/plain;q=0.9",
         exposition_format::openmetrics_1_0},
        {"application/openmetrics-text;q=0.5abc,text/plain;q=0.9",
         exposition_format::openmetrics_1_0},
        // > 1.0 -> malformed -> q=1
        {"application/openmetrics-text;q=1.001,text/plain;q=0.9",
         exposition_format::openmetrics_1_0},
        // Valid 3-digit precision vs higher valid q
        {"application/openmetrics-text;q=0.123,text/plain;q=0.124",
         exposition_format::prometheus_0_0_4},
        // Quoted parameters containing delimiters (comma/semicolon) (RFC 9110 §5.6.4)
        // Comma inside quotes must NOT split the media-range
        {"application/openmetrics-text;note=\"a,b\";q=0.1,text/plain;q=0.5",
         exposition_format::prometheus_0_0_4},
        // Semicolon inside quotes must NOT split the parameter
        {"application/openmetrics-text;note=\"a;q=0\";q=0.9,text/plain;q=0.5",
         exposition_format::openmetrics_1_0},
        // Parameters inapplicable to the target format (RFC 9110 §12.5.1)
        // 'version' is not used by protobuf -> must NOT match protobuf
        {"application/vnd.google.protobuf;version=1.0.0,text/plain;q=0.5",
         exposition_format::prometheus_0_0_4},
        // 'proto' / 'encoding' are not used by text/plain -> must NOT match text/plain
        {"text/plain;proto=io.prometheus.client.MetricFamily,application/openmetrics-text;q=0.5",
         exposition_format::openmetrics_1_0},
        // Standard charset on text/plain is harmless and should still match
        {"text/plain;charset=utf-8;q=0.9,application/openmetrics-text;q=0.5",
         exposition_format::prometheus_0_0_4},
        // Optional whitespace (OWS) around delimiters and empty list elements
        {" , , application/openmetrics-text ; version = \"1.0.0\" ; q = 0.8 , text/plain ; q = 0.2 , ",
         exposition_format::openmetrics_1_0},
        // All formats explicitly forbidden (q=0) -> falls back to default
        {"text/plain;q=0,application/openmetrics-text;q=0,application/vnd.google.protobuf;q=0",
         exposition_format::prometheus_0_0_4},
        {"*/*;q=0",
         exposition_format::prometheus_0_0_4},
         // Quoted-pair: an escaped quote must not close the quoted-string
        {"application/openmetrics-text;note=\"a\\\",b\";q=0.1,text/plain;q=0.5",
        exposition_format::prometheus_0_0_4},
        // RFC allows zero fractional digits: "0." == 0, "1." == 1
        {"application/openmetrics-text;q=0.,text/plain;q=0.5",
        exposition_format::prometheus_0_0_4},
        {"application/openmetrics-text;q=1.,text/plain;q=0.9",
        exposition_format::openmetrics_1_0},
        // '=' inside a quoted value must not confuse key=value splitting
        {"application/openmetrics-text;note=\"a=b\";q=0.9,text/plain;q=0.5",
        exposition_format::openmetrics_1_0},
        // A defining parameter on a type/* range is still checked
        {"application/*;version=0.0.4,text/plain;q=0.5",
        exposition_format::prometheus_0_0_4},
        // Repeated q: last one wins within a single media-range
        {"application/openmetrics-text;q=0.1;q=0.9,text/plain;q=0.5",
        exposition_format::openmetrics_1_0},
    };
    for (const auto& c : cases)
    {
        BOOST_TEST_INFO("Accept: " << c.accept);
        BOOST_CHECK(negotiate_format(c.accept) == c.expected);
    }
}

BOOST_AUTO_TEST_CASE(repeated_headers_are_one_list)
{
    accept_negotiator n;
    n.add("text/plain;version=0.0.4;q=0.2");
    n.add("application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;"
          "encoding=delimited");
    BOOST_CHECK(n.result() == exposition_format::prometheus_proto);

    // Order must not matter when q differs.
    accept_negotiator m;
    m.add("application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;"
          "encoding=delimited;q=0.2");
    m.add("text/plain;version=0.0.4");
    BOOST_CHECK(m.result() == exposition_format::prometheus_0_0_4);

    // Specificity across separate header fields:
    // generic allow in header 1, specific forbid in header 2 -> must stay forbidden
    accept_negotiator cross;
    cross.add("application/openmetrics-text;q=1");
    cross.add("application/openmetrics-text;version=1.0.0;q=0");
    cross.add("text/plain;q=0.5");
    BOOST_CHECK(cross.result() == exposition_format::prometheus_0_0_4);
}

BOOST_AUTO_TEST_SUITE_END()
