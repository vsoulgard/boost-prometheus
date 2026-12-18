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

#include <boost/asio/thread_pool.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/gzip_decode.hpp"
#include "test_common/make_request.hpp"
#include "test_common/proto_utils.hpp"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace boost;
using namespace beast;
using namespace boost::asio;
using namespace boost::prometheus;
using namespace boost::prometheus::test;

namespace {

const asio::ip::tcp::endpoint target_ep(asio::ip::address_v4::loopback(), 8080);
constexpr std::string_view host = "127.0.0.1:8080";
constexpr std::string_view route = "/metrics";

// Exact string Prometheus expects for the delimited protobuf protocol.
constexpr std::string_view proto_content_type =
    "application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited";

std::string scrape_proto(beast::tcp_stream& stream)
{
    auto res = scrape_response(stream, host, route, proto_content_type);
    BOOST_TEST(res.result() == http::status::ok);
    BOOST_TEST(res.keep_alive() == true);
    BOOST_TEST(res[http::field::content_type] == proto_content_type);
    BOOST_TEST(framing_valid(res.body()));
    return std::move(res.body());
}

} // namespace

BOOST_AUTO_TEST_SUITE(test_exposer_proto_pull)

BOOST_AUTO_TEST_CASE(prometheus_proto)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    // Empty exposer: no families, no "# EOF", zero bytes
    BOOST_TEST(scrape_proto(stream).empty());

    registry reg;
    exp.expose(reg);
    BOOST_TEST(scrape_proto(stream).empty());

    // One counter with help + unit: metadata name keeps "_total"
    counter c("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c.inc();
    reg.register_metric(c);
    {
        const std::string one = scrape_proto(stream);
        expect_bytes(one, k_counter_help_unit);
    }

    // Mixed registry: counter + gauge + histogram + counter_vec
    gauge g("free_bytes");
    g.set(-5.25);
    histogram h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    h.observe(0.5);
    counter_vec cv("http_requests", {"first", "second"});
    cv.with_labels({"1", "2"}).inc();
    reg.register_metric(g);
    reg.register_metric(h);
    reg.register_metric(cv);

    const std::string result = scrape_proto(stream);
    expect_canon(result,
        std::string(k_counter_help_unit) + std::string(k_gauge_neg) +
        std::string(k_hist_1) + std::string(k_cvec_1));
    BOOST_TEST(split_families(result).size() == 4u);

    // The vec family uses the fixed-width back-patched delimiter
    bool found_vec = false;
    for (std::string_view fam : split_families(result))
        if (fam.size() > 5 && (static_cast<unsigned char>(fam[0]) & 0x80u))
        { check_vec_delimiter(fam); found_vec = true; }
    BOOST_TEST(found_vec);

    c.inc(1e300);
    BOOST_TEST(scrape_proto(stream).size() == result.size());

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(with_static_registry_prometheus_proto)
{
    using static_reg = static_registry<"proto_pull_static">;
    using c  = static_counter<"test_c_seconds", help<"help text">, unit<"seconds">>;
    using h  = static_histogram<"test_h", buckets<0.25, 1.0>>;
    using in = static_info<"build", labels<"version", "component">>;

    io_context ioc;
    exposer<decltype(ioc.get_executor()), expose_static_registry<static_reg>> exp(
        ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    static_reg::register_metric<c>();
    static_reg::register_metric<h>();
    static_reg::register_metric<in>();

    // Static series exist from program start: the body is never empty here.
    const std::string initial = scrape_proto(stream);
    BOOST_TEST(!initial.empty());
    BOOST_TEST(split_families(initial).size() == 3u);

    c::inc();
    h::observe(0.5);
    in::template create<"0.1", "auth">();

    const std::string result = scrape_proto(stream);
    expect_canon(result,
        std::string(k_counter_help_unit) + std::string(k_hist_1) + std::string(k_ivec_1));
    // 5-byte delimiters + identical bodies
    BOOST_TEST(result.size() == (5u + 57u) + (5u + 100u) + (5u + 62u));

    // Dynamic registry alongside the static one
    registry reg;
    exp.expose(reg);
    gauge g("free_bytes");
    g.set(-5.25);
    reg.register_metric(g);
    const std::string mixed = scrape_proto(stream);
    expect_canon(mixed,
        std::string(k_counter_help_unit) + std::string(k_hist_1) +
        std::string(k_ivec_1) + std::string(k_gauge_neg));
    BOOST_TEST(split_families(mixed).size() == 4u);

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(gzip_encoding)
{
    io_context ioc;
    exposer exp(ioc.get_executor(), target_ep, "/metrics");
    std::thread ioc_thread([&ioc]{ ioc.run(); });

    beast::tcp_stream stream(ioc);
    beast::error_code ec;
    stream.connect(target_ep, ec);
    if (ec) BOOST_FAIL("Failed to connect: " << ec.message());

    registry reg;
    counter_vec cv("http_requests", {"first", "second"});
    for (std::size_t j = 0; j < 40u; ++j)
        cv.with_labels({"1", std::to_string(j)}).inc();
    histogram h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    h.observe(0.5);
    reg.register_metric(cv);
    reg.register_metric(h);
    exp.expose(reg);

    // Uncompressed reference
    auto plain = scrape_response(stream, host, route, proto_content_type);
    BOOST_TEST(plain.result() == http::status::ok);
    BOOST_CHECK(plain.find(http::field::content_encoding) == plain.end());
    BOOST_TEST(plain.body().size() > 1024u);   // above the gzip threshold
    BOOST_TEST(framing_valid(plain.body()));

    // Compressed: same bytes after inflation
    auto compressed = scrape_response(stream, host, route, proto_content_type, "gzip");
    BOOST_TEST(compressed.result() == http::status::ok);
    BOOST_TEST(compressed[http::field::content_encoding] == "gzip");
    BOOST_TEST(compressed[http::field::content_type] == proto_content_type);

    std::string decoded;
    BOOST_TEST_REQUIRE(gzip_decode(compressed.body(), decoded));
    BOOST_TEST(framing_valid(decoded));
    BOOST_TEST(canonicalize(decoded) == canonicalize(plain.body()));

    stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    ioc.stop();
    if (ioc_thread.joinable()) ioc_thread.join();
    BOOST_TEST(ioc.stopped());
}

BOOST_AUTO_TEST_CASE(concurrent_scraping)
{
    constexpr std::size_t num_server_threads = 4u;
    constexpr std::size_t num_scrapers = 4u;
    constexpr std::size_t scrapes_per_thread = 200u;

    asio::thread_pool pool(num_server_threads);
    exposer exp(pool.get_executor(), target_ep, "/metrics");

    registry reg;
    counter c("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c.inc();
    gauge g("free_bytes");
    g.set(-5.25);
    histogram h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    h.observe(0.5);
    counter_vec cv("http_requests", {"first", "second"});
    reg.register_metric(c);
    reg.register_metric(g);
    reg.register_metric(h);
    reg.register_metric(cv);
    exp.expose(reg);

    std::atomic<std::size_t> successes{0u}, failures{0u};
    std::vector<std::thread> scrapers;
    scrapers.reserve(num_scrapers);

    for (std::size_t i = 0u; i < num_scrapers; i++)
    {
        scrapers.emplace_back([&, i]{
            io_context local_ioc;
            beast::tcp_stream stream(local_ioc);
            beast::error_code ec;
            stream.connect(target_ep, ec);
            if (ec) { failures.fetch_add(1u); return; }

            // One scraper keeps inserting children while everybody scrapes:
            // the record delimiter must stay consistent with what was appended.
            if (i == 0u)
                for (std::size_t j = 0u; j < 100u; j++)
                    cv.with_labels({"w", std::to_string(j)}).inc();

            for (std::size_t j = 0u; j < scrapes_per_thread; j++)
            {
                http::request<http::empty_body> req{http::verb::get, route, 11};
                req.set(http::field::host, host);
                req.set(http::field::accept, proto_content_type);
                req.keep_alive(true);
                http::write(stream, req, ec);
                if (ec) { failures.fetch_add(1u); return; }

                beast::flat_buffer buffer;
                http::response<http::string_body> res;
                http::read(stream, buffer, res, ec);
                if (ec || res.result() != http::status::ok ||
                    res[http::field::content_type] != proto_content_type ||
                    !framing_valid(res.body()))
                {
                    failures.fetch_add(1u);
                    return;
                }
                successes.fetch_add(1u);
            }
            stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);
        });
    }
    for (auto& t : scrapers) if (t.joinable()) t.join();

    pool.stop();
    pool.join();
    BOOST_TEST(failures.load() == 0u);
    BOOST_TEST(successes.load() == num_scrapers * scrapes_per_thread);
}

BOOST_AUTO_TEST_SUITE_END()
