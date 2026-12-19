//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/exposer.hpp>
#include <boost/prometheus/static_counter.hpp>
#include <boost/prometheus/static_registry.hpp>

#include <boost/prometheus/detail/config.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/make_request.hpp"

#include <string>
#include <string_view>
#include <thread>

using namespace boost;
using namespace beast;
using namespace boost::asio;
using namespace boost::prometheus;
using namespace boost::prometheus::test;

static_assert(!prometheus::detail::supported_formats::prometheus_proto,
    "this target must be built with BOOST_PROMETHEUS_DISABLE_PROMETHEUS_PROTO");

namespace {

const ip::tcp::endpoint target_ep(asio::ip::address_v4::loopback(), 8080);
constexpr std::string_view host = "127.0.0.1:8080";
constexpr std::string_view route = "/metrics";

constexpr std::string_view ct_text = "text/plain; version=0.0.4; charset=utf-8";
constexpr std::string_view ct_om   = "application/openmetrics-text; version=1.0.0; charset=utf-8";
constexpr std::string_view ct_proto =
    "application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited";

constexpr std::string_view om_range    = "application/openmetrics-text;version=1.0.0";
constexpr std::string_view text_range  = "text/plain;version=0.0.4";
constexpr std::string_view proto_range =
    "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;encoding=delimited";

void check_body(std::string_view body, std::string_view content_type)
{
    // Protobuf framing always contains NUL bytes, text formats never do.
    BOOST_TEST(body.find('\0') == std::string_view::npos);
    if (content_type == ct_om)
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

BOOST_AUTO_TEST_SUITE(test_exposer_disabled_proto_negotiation)

BOOST_AUTO_TEST_CASE(protobuf_is_never_selected)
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
        "", "*/*",
        text, om, proto,
        "application/openmetrics-text;version=0.0.1",
        "application/openmetrics-text;version=2.0.0",
        "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;encoding=text",
        om + ";q=0.5," + proto + ";q=0.5," + text + ";q=0.5",
        proto + ";q=0.5," + text + ";q=0.5",
        om + ";q=0.5," + text + ";q=0.5",
        om + ";q=0.5," + proto + ";q=0.5",
        text + ";q=0.5," + proto + ";q=0.5," + om + ";q=0.5",
        text + ";q=0.9," + om + ";q=0.5",
        proto + ";q=0.9," + om + ";q=0.5",
        proto + ";q=0.9," + text + ";q=0.5",
        text + ";q=0," + om + ";q=0.5",
        text + ";q=0.6," + om + ";escaping=allow-utf-8;q=0.5,"
            "application/openmetrics-text;version=0.0.1;q=0.4," + proto + ";q=0.3,*/*;q=0.2",
        proto + ";q=0.7," + text + ";q=0.3,*/*;q=0.2",
        "APPLICATION/VND.GOOGLE.PROTOBUF;PROTO=\"io.prometheus.client.MetricFamily\";Encoding=Delimited;Q=0.9",
        "application/json",
        // protobuf is the only thing the client wants, and it is unavailable
        proto + ";q=1.0",
        proto + ";q=0.1",
    };
    const std::string_view expected[] = {
        ct_text, ct_text,
        ct_text, ct_om, ct_text,   // proto-only -> universal fallback
        ct_text, ct_text,
        ct_text,
        ct_om, ct_text, ct_om, ct_om,
        ct_om,
        ct_text, ct_om, ct_text,   // proto's q is ignored
        ct_om,
        ct_text,
        ct_text,
        ct_text,
        ct_text,
        ct_text, ct_text,
    };
    static_assert(std::size(cases_storage) == std::size(expected));

    for (std::size_t i = 0; i < std::size(cases_storage); i++)
    {
        BOOST_TEST_INFO("Accept: " << cases_storage[i]);
        auto res = scrape_response(stream, host, route, cases_storage[i]);
        BOOST_TEST(res.result() == http::status::ok);
        BOOST_TEST(res[http::field::content_type] == expected[i]);
        BOOST_TEST(res[http::field::content_type] != ct_proto);
        check_body(res.body(), expected[i]);
    }

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(static_only_exposer_never_speaks_proto)
{
    using static_reg = static_registry<"disabled_proto_negotiation_static">;
    using c = static_counter<"disabled_proto_requests", help<"Number of requests">>;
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

    // Static metrics are still exposed — just as text, never as protobuf.
    auto res = scrape_response(stream, host, route, proto_range);
    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res[http::field::content_type] == ct_text);
    BOOST_TEST(res.body().find(
        "# TYPE disabled_proto_requests_total counter\n") != std::string::npos);

    res = scrape_response(stream, host, route,
        std::string(proto_range) + "," + std::string(om_range));
    BOOST_TEST(res[http::field::content_type] == ct_om);
    BOOST_TEST(res.body().ends_with("# EOF\n"));

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_SUITE_END()
