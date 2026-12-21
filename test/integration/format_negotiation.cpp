//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/exposer.hpp>
#include <boost/prometheus/static_counter.hpp>
#include <boost/prometheus/static_histogram.hpp>
#include <boost/prometheus/static_info.hpp>
#include <boost/prometheus/static_registry.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/make_request.hpp"
#include "test_common/proto_utils.hpp"

#include <string>
#include <string_view>
#include <thread>

using namespace boost;
using namespace boost::asio;
using namespace boost::prometheus;
using namespace boost::prometheus::test;

namespace {

const asio::ip::tcp::endpoint target_ep(asio::ip::address_v4::loopback(), 8080);
constexpr std::string_view host = "127.0.0.1:8080";
constexpr std::string_view route = "/metrics";

constexpr std::string_view ct_text  = "text/plain; version=0.0.4; charset=utf-8";
constexpr std::string_view ct_om    = "application/openmetrics-text; version=1.0.0; charset=utf-8";
constexpr std::string_view ct_proto =
    "application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited";

constexpr std::string_view om_range    = "application/openmetrics-text;version=1.0.0";
constexpr std::string_view text_range  = "text/plain;version=0.0.4";
constexpr std::string_view proto_range =
    "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;encoding=delimited";

struct negotiation_case
{
    std::string_view accept;
    std::string_view expected_content_type;
};

// The body must match the negotiated format, not just the header.
void check_body(std::string_view body, std::string_view content_type)
{
    if (content_type == ct_proto)
    {
        BOOST_TEST(framing_valid(body));
        BOOST_TEST(!body.empty());
    }
    else if (content_type == ct_om)
    {
        BOOST_TEST(body.ends_with("# EOF\n"));
        BOOST_TEST(body.find("# TYPE test_c_seconds counter\n") != std::string_view::npos);
    }
    else
    {
        BOOST_TEST(body.find("# TYPE test_c_seconds_total counter\n") != std::string_view::npos);
        BOOST_TEST(body.find("# EOF") == std::string_view::npos);
    }
}

} // namespace

BOOST_AUTO_TEST_SUITE(test_exposer_format_negotiation)

BOOST_AUTO_TEST_CASE(accept_selection)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    registry reg;
    counter c("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c.inc();
    reg.register_metric(c);
    exp.expose(reg);

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    const std::string om    = std::string(om_range);
    const std::string text  = std::string(text_range);
    const std::string proto = std::string(proto_range);

    const std::string cases_storage[] = {
        // no Accept at all: fallback Prometheus 0.0.4
        "", "*/*",
        // single explicit format
        text, om, proto,
        // OpenMetrics versions we do not implement must not be served as 1.0
        "application/openmetrics-text;version=0.0.1",
        "application/openmetrics-text;version=2.0.0",
        // protobuf with an encoding we do not implement
        "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;encoding=text",
        // equal q: OpenMetrics 1.0 > PrometheusProto > Prometheus 0.0.4
        om + ";q=0.5," + proto + ";q=0.5," + text + ";q=0.5",
        proto + ";q=0.5," + text + ";q=0.5",
        om + ";q=0.5," + text + ";q=0.5",
        om + ";q=0.5," + proto + ";q=0.5",
        // order in the header must not matter on ties
        text + ";q=0.5," + proto + ";q=0.5," + om + ";q=0.5",
        // explicit q wins over priority
        text + ";q=0.9," + om + ";q=0.5",
        proto + ";q=0.9," + om + ";q=0.5",
        proto + ";q=0.9," + text + ";q=0.5",
        // q=0 is a prohibition, not a low priority
        text + ";q=0," + om + ";q=0.5",
        // real Prometheus 3.x header: text has the highest q
        text + ";q=0.6," + om + ";escaping=allow-utf-8;q=0.5,"
            "application/openmetrics-text;version=0.0.1;q=0.4," + proto + ";q=0.3,*/*;q=0.2",
        // protobuf-first client
        proto + ";q=0.7," + text + ";q=0.3,*/*;q=0.2",
        // case-insensitivity and quoted parameter values
        "APPLICATION/VND.GOOGLE.PROTOBUF;PROTO=\"io.prometheus.client.MetricFamily\";Encoding=Delimited;Q=0.9",
        // nothing acceptable -> lenient fallback to Prometheus 0.0.4
        "application/json",
    };
    const std::string_view expected[] = {
        ct_text, ct_text,
        ct_text, ct_om, ct_proto,
        ct_text, ct_text,
        ct_text,
        ct_om, ct_proto, ct_om, ct_om,
        ct_om,
        ct_text, ct_proto, ct_proto,
        ct_om,
        ct_text,
        ct_proto,
        ct_proto,
        ct_text,
    };
    static_assert(std::size(cases_storage) == std::size(expected));

    for (std::size_t i = 0; i < std::size(cases_storage); i++)
    {
        BOOST_TEST_INFO("Accept: " << cases_storage[i]);
        auto res = scrape_response(stream, host, route, cases_storage[i]);
        BOOST_TEST(res.result() == http::status::ok);
        BOOST_TEST(res[http::field::content_type] == expected[i]);
        check_body(res.body(), expected[i]);
    }

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(equal_q_priority)
{
    //Focused regression for the tie-break order, with all three formats at q=1.
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    registry reg;
    counter c("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c.inc();
    reg.register_metric(c);
    exp.expose(reg);

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    const std::string all =
        std::string(text_range) + "," + std::string(proto_range) + "," + std::string(om_range);

    auto res = scrape_response(stream, host, route, all);
    BOOST_TEST(res[http::field::content_type] == ct_om);
    BOOST_TEST(res.body().ends_with("# EOF\n"));

    // Drop OpenMetrics from the list: PrometheusProto must win the tie.
    res = scrape_response(stream, host, route,
        std::string(text_range) + "," + std::string(proto_range));
    BOOST_TEST(res[http::field::content_type] == ct_proto);
    BOOST_TEST(framing_valid(res.body()));
    expect_bytes(res.body(), k_counter_help_unit);

    // Only text left.
    res = scrape_response(stream, host, route, text_range);
    BOOST_TEST(res[http::field::content_type] == ct_text);

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(static_only_exposer_negotiation)
{
    using static_reg = static_registry<"negotiation_static">;
    using c = static_counter<"negotiation_requests", help<"Number of requests">>;
    static_reg::register_metric<c>();
    c::inc();

    io_context ioc;
    exposer<decltype(ioc.get_executor()), expose_static_registry<static_reg>> exp(
        ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    // No dynamic registry, but the static one now speaks protobuf too.
    auto res = scrape_response(stream, host, route, proto_range);
    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res[http::field::content_type] == ct_proto);
    BOOST_TEST(framing_valid(res.body()));
    BOOST_TEST(split_families(res.body()).size() == 1u);

    // Ties still prefer OpenMetrics.
    res = scrape_response(stream, host, route,
        std::string(proto_range) + "," + std::string(om_range));
    BOOST_TEST(res[http::field::content_type] == ct_om);
    BOOST_TEST(res.body().ends_with("# EOF\n"));

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(repeated_accept_fields)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    registry reg;
    counter c("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c.inc();
    reg.register_metric(c);
    exp.expose(reg);

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    http::request<http::empty_body> req{http::verb::get, route, 11};
    req.set(http::field::host, host);
    req.insert(http::field::accept, "text/plain;version=0.0.4;q=0.2");
    req.insert(http::field::accept, proto_range);   // q=1, must not be ignored
    req.keep_alive(true);
    http::write(stream, req, ec);
    if (ec) BOOST_FAIL("Failed to write request: " << ec.message());

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    http::read(stream, buffer, res, ec);
    if (ec) BOOST_FAIL("Failed to read response: " << ec.message());

    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res[http::field::content_type] == ct_proto);
    BOOST_TEST(framing_valid(res.body()));
    expect_bytes(res.body(), k_counter_help_unit);

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
}

BOOST_AUTO_TEST_SUITE_END()
