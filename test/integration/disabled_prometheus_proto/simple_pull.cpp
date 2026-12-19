//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/exposer.hpp>

#include <boost/prometheus/detail/config.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/gzip_decode.hpp"
#include "test_common/make_request.hpp"

#include <string>
#include <string_view>
#include <thread>

using namespace boost;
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
constexpr std::string_view proto_range =
    "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily;encoding=delimited";

// A protobuf-preferring scrape must come back as Prometheus 0.0.4.
std::string scrape_as_text(beast::tcp_stream& stream, std::string_view accept)
{
    auto res = scrape_response(stream, host, route, accept);
    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res[http::field::content_type] == ct_text);
    BOOST_TEST(res.body().find('\0') == std::string_view::npos);
    return std::move(res.body());
}

} // namespace

BOOST_AUTO_TEST_SUITE(test_exposer_disabled_proto_pull)

BOOST_AUTO_TEST_CASE(protobuf_accept_falls_back_to_text)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    // Empty exposer and empty registry: zero bytes, not an empty protobuf stream
    BOOST_TEST(scrape_as_text(stream, proto_range).empty());
    registry reg;
    exp.expose(reg);
    BOOST_TEST(scrape_as_text(stream, proto_range).empty());

    counter c("test_seconds", {.help = "help text", .unit = "seconds"});
    reg.register_metric(c);
    BOOST_TEST(scrape_as_text(stream, proto_range) == std::string_view(
        "# TYPE test_seconds_total counter\n"
        "# HELP test_seconds_total help text\n"
        "test_seconds_total 0\n"));

    c.inc(0.56);
    BOOST_TEST(scrape_as_text(stream, proto_range) == std::string_view(
        "# TYPE test_seconds_total counter\n"
        "# HELP test_seconds_total help text\n"
        "test_seconds_total 0.56\n"));

    // The same holds for every other way of asking for protobuf
    for (std::string_view accept : {
        "application/vnd.google.protobuf",
        "application/vnd.google.protobuf;encoding=delimited",
        "application/vnd.google.protobuf;proto=io.prometheus.client.MetricFamily",
        "APPLICATION/VND.GOOGLE.PROTOBUF;PROTO=\"io.prometheus.client.MetricFamily\";Q=1.0",
        "*/*"})
    {
        BOOST_TEST_INFO("Accept: " << accept);
        BOOST_TEST(scrape_as_text(stream, accept).find(
            "test_seconds_total 0.56\n") != std::string::npos);
    }

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(other_formats_are_unaffected)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    registry reg;
    exp.expose(reg);
    counter c("test_seconds", {.help = "help text", .unit = "seconds"});
    c.inc(0.56);
    reg.register_metric(c);

    auto res = scrape_response(stream, host, route,
        "application/openmetrics-text;version=1.0.0");
    BOOST_TEST(res[http::field::content_type] == ct_om);
    BOOST_TEST(res.body() == std::string_view(
        "# TYPE test_seconds counter\n"
        "# UNIT test_seconds seconds\n"
        "# HELP test_seconds help text\n"
        "test_seconds_total 0.56\n"
        "# EOF\n"));

    // OpenMetrics wins over an (unavailable) protobuf even at a lower q
    res = scrape_response(stream, host, route,
        std::string(proto_range) + ";q=0.9,application/openmetrics-text;version=1.0.0;q=0.1");
    BOOST_TEST(res[http::field::content_type] == ct_om);
    BOOST_TEST(res.body().ends_with("# EOF\n"));

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(gzip_with_protobuf_accept)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    registry reg;
    counter c("test_seconds", {.help = "help text", .unit = "seconds"});
    c.inc(0.56);
    counter_vec cv("http_requests", {"method"});
    for (std::size_t j = 0; j < 40u; j++)
    {
        std::string labelvalue = "m";
        labelvalue += std::to_string(j);
        cv.with_labels({labelvalue}).inc();
    }
    reg.register_metric(c);
    reg.register_metric(cv);
    exp.expose(reg);

    const std::string plain = scrape_as_text(stream, proto_range);
    BOOST_TEST(plain.size() > 1024u);   // above the gzip threshold

    http::request<http::empty_body> req{http::verb::get, route, 11};
    req.set(http::field::host, host);
    req.set(http::field::accept, proto_range);
    req.set(http::field::accept_encoding, "gzip");
    req.keep_alive(true);
    http::write(stream, req, ec);
    if (ec) BOOST_FAIL("Failed to write request: " << ec.message());

    beast::flat_buffer buffer;
    http::response<http::string_body> res;
    http::read(stream, buffer, res, ec);
    if (ec) BOOST_FAIL("Failed to read response: " << ec.message());

    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res[http::field::content_type] == ct_text);
    BOOST_TEST(res[http::field::content_encoding] == "gzip");

    std::string decoded;
    BOOST_TEST_REQUIRE(gzip_decode(res.body(), decoded));
    BOOST_TEST(decoded.size() == plain.size());
    BOOST_TEST(decoded.find("test_seconds_total 0.56\n") != std::string::npos);
    BOOST_TEST(decoded.find('\0') == std::string::npos);

    stream.socket().shutdown(ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_SUITE_END()
