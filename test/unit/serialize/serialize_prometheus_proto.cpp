//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/registry.hpp>
#include <boost/prometheus/serialize.hpp>
#include <boost/prometheus/static_counter.hpp>
#include <boost/prometheus/static_gauge.hpp>
#include <boost/prometheus/static_histogram.hpp>
#include <boost/prometheus/static_info.hpp>
#include <boost/prometheus/static_int_counter.hpp>
#include <boost/prometheus/static_int_gauge.hpp>
#include <boost/prometheus/static_registry.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::test;

// ---------------------------------------------------------------------------
// Single metrics
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_counter_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter<AtomicPolicyType> c("http_requests");
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_0);

    result.clear(); c.inc();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_1);

    result.clear(); c.inc(1.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_2_5);

    result.clear(); c.inc(5.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_8);

    // The family name keeps "_total"; unit is a separate field, not part of help
    registry<AtomicPolicyType> reg2;
    counter<AtomicPolicyType> c2("test_c_seconds", {.help = "help text", .unit = "seconds"});
    c2.inc();
    reg2.register_metric(c2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_counter_help_unit);
}

template <typename AtomicPolicyType>
void test_int_counter_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    int_counter<AtomicPolicyType> c("http_requests");
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_counter_0);

    result.clear(); c.inc(4u);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_counter_4);

    result.clear(); c.inc(5u);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_counter_9);
}

template <typename AtomicPolicyType>
void test_gauge_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gauge<AtomicPolicyType> g("free_bytes");
    reg.register_metric(g);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_0);

    result.clear(); g.set(-5.25);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_neg);

    // Special values are plain fixed64 bit patterns, size never changes
    result.clear(); g.set(std::numeric_limits<double>::quiet_NaN());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_nan);

    result.clear(); g.set(std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_inf);

    result.clear(); g.set(-std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gauge_ninf);

    registry<AtomicPolicyType> reg2;
    gauge<AtomicPolicyType> g2("temperature_celsius", {.help = "help text", .unit = "celsius"});
    g2.set(-12.25);
    reg2.register_metric(g2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_gauge_help_unit);
}

template <typename AtomicPolicyType>
void test_int_gauge_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    int_gauge<AtomicPolicyType> g("queue_size");
    reg.register_metric(g);

    std::string result;
    g.set(7);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_gauge_7);

    result.clear(); g.set(-3);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_int_gauge_neg);
}

template <typename AtomicPolicyType>
void test_histogram_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    histogram<AtomicPolicyType> h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_empty);

    result.clear(); h.observe(0.5);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_1);

    result.clear(); h.observe(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_2);

    // Repeated serialization is stable (double-buffer reset must not lose values)
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_2);

    registry<AtomicPolicyType> reg2;
    histogram<AtomicPolicyType> h2("test_h_seconds",
        {.help = "help text", .unit = "seconds", .buckets = {0.25, 1.0}});
    h2.observe(0.5);
    reg2.register_metric(h2);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_hist_help_unit);

    // Padded varints carry high bits without changing the message size
    registry<AtomicPolicyType> reg3;
    histogram<AtomicPolicyType> h3("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    h3.observe(0.5, std::uint64_t{1} << 62);
    reg3.register_metric(h3);
    result.clear();
    serialize<format::prometheus_proto>(reg3, result);
    expect_bytes(result, k_hist_huge);
}

template <typename AtomicPolicyType>
void test_gaugehistogram_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gaugehistogram<AtomicPolicyType> h("test_gh", {.help = "", .unit = "", .buckets = {1.0, 4.0}});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_empty);

    result.clear(); h.observe(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_1);

    result.clear(); h.sub(2.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_empty);

    // No _gsum/_gcount in proto: GAUGE_HISTOGRAM with the bare family name
    result.clear(); h.observe(8.0);
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_gh_8);
}

void test_info_prometheus_proto()
{
    registry reg;
    info empty_in("empty", {}, {}, {});
    reg.register_metric(empty_in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_info_empty);

    info in("build", {}, {"version", "component"}, {"0.1", "auth"});
    info in2("libraries", {.help = "Installed libraries"}, {"boost"}, {"1.90.0"});
    reg.register_metric(in);
    reg.register_metric(in2);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    // Order is not guaranteed
    expect_canon(result, std::string(k_info_empty) + std::string(k_info_build) + std::string(k_info_help));
    BOOST_TEST(result.size() == 28u + 63u + 70u);
}

// ---------------------------------------------------------------------------
// Vector metrics
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_counter_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter_vec<AtomicPolicyType> c("http_requests", {"first", "second"});
    reg.register_metric(c);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    c.with_labels({"1", "2"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_cvec_1);

    c.with_labels({"1", "2"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_cvec_2);

    c.with_labels({"3", "4"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_canon(result, k_cvec_2children);
    BOOST_TEST(result.size() == 104u);

    c.with_labels({"1", "3"}).inc();
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_canon(result, k_cvec_3children);
    BOOST_TEST(result.size() == 142u);

    // int_counter_vec produces identical bytes for the same values
    registry<AtomicPolicyType> reg2;
    int_counter_vec<AtomicPolicyType> ic("http_requests", {"first", "second"});
    ic.with_labels({"1", "2"}).inc();
    reg2.register_metric(ic);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_cvec_1);
}

template <typename AtomicPolicyType>
void test_gauge_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gauge_vec<AtomicPolicyType> g("free_bytes", {"kind"});
    reg.register_metric(g);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    g.with_labels({"rss"}).set(1024.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_gvec_1);

    registry<AtomicPolicyType> reg2;
    int_gauge_vec<AtomicPolicyType> ig("free_bytes", {"kind"});
    ig.with_labels({"rss"}).set(1024);
    reg2.register_metric(ig);
    result.clear();
    serialize<format::prometheus_proto>(reg2, result);
    expect_bytes(result, k_gvec_1);
}

template <typename AtomicPolicyType>
void test_histogram_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    histogram_vec<AtomicPolicyType> h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}}, {"method"});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    h.with_labels({"GET"}).observe(0.5);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_hvec_1);

    h.with_labels({"POST"}).observe(2.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result, k_hvec_2);
    BOOST_TEST(result.size() == 226u);
}

template <typename AtomicPolicyType>
void test_gaugehistogram_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    gaugehistogram_vec<AtomicPolicyType> h("test_gh", {.help = "", .unit = "", .buckets = {1.0, 4.0}}, {"pool"});
    reg.register_metric(h);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    h.with_labels({"a"}).observe(2.0);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_ghvec_1);
}

template <typename AtomicPolicyType>
void test_info_vec_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    info_vec<AtomicPolicyType> in("build", {"version", "component"});
    reg.register_metric(in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    in.with_labels({"0.1", "auth"});
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    expect_bytes(result, k_ivec_1);

    in.with_labels({"0.2", "api"});
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result, k_ivec_2);
    BOOST_TEST(result.size() == 114u);
}

// ---------------------------------------------------------------------------
// Registry-level and invariant tests
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType>
void test_registry_mixed_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter_vec<AtomicPolicyType> cv("http_requests", {"first", "second"});
    histogram<AtomicPolicyType> h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    gauge<AtomicPolicyType> g("free_bytes");
    info in("build", {}, {"version", "component"}, {"0.1", "auth"});
    cv.with_labels({"1", "2"}).inc();
    h.observe(0.5);
    reg.register_metric(cv);
    reg.register_metric(h);
    reg.register_metric(g);
    reg.register_metric(in);

    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    expect_canon(result,
        std::string(k_cvec_1) + std::string(k_hist_1) +
        std::string(k_info_build) + std::string(k_gauge_0));
    BOOST_TEST(result.size() == 66u + 101u + 63u + 28u);
    BOOST_TEST(split_families(result).size() == 4u);

    // AppendEOF is ignored by the binary format
    std::string without_eof;
    serialize<format::prometheus_proto, false>(reg, without_eof);
    BOOST_TEST(without_eof.size() == result.size());
    BOOST_TEST(canonicalize(without_eof) == canonicalize(result));
}

template <typename AtomicPolicyType>
void test_size_invariance_prometheus_proto()
{
    registry<AtomicPolicyType> reg;
    counter<AtomicPolicyType> c("http_requests");
    gauge<AtomicPolicyType> g("free_bytes");
    histogram<AtomicPolicyType> h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    counter_vec<AtomicPolicyType> cv("vec_requests", {"kind"});
    reg.register_metric(c);
    reg.register_metric(g);
    reg.register_metric(h);
    reg.register_metric(cv);
    cv.with_labels({"a"});

    std::string before, after;
    serialize<format::prometheus_proto>(reg, before);
    c.inc(std::numeric_limits<double>::max());
    g.set(std::numeric_limits<double>::quiet_NaN());
    h.observe(0.5, std::uint64_t{1} << 62);
    cv.with_labels({"a"}).inc(std::numeric_limits<double>::max());
    serialize<format::prometheus_proto>(reg, after);
    // The whole point of padded varints + fixed64: no length ever moves
    BOOST_TEST(before.size() == after.size());
    BOOST_TEST(split_families(before).size() == split_families(after).size());
}

template <typename BufferType>
void test_buffer_type_prometheus_proto()
{
    registry reg;
    counter c("http_requests");
    c.inc();
    gauge g("free_bytes");
    g.set(-5.25);
    histogram h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    h.observe(0.5);
    reg.register_metric(c);
    reg.register_metric(g);
    reg.register_metric(h);

    BufferType out;
    serialize<format::prometheus_proto>(reg, out);
    BOOST_TEST(framing_valid(as_bytes(out)));
    expect_canon(as_bytes(out),
        std::string(k_counter_1) + std::string(k_gauge_neg) + std::string(k_hist_1));

    // Appending a second registry preserves the bytes already written.
    const std::size_t first_size = out.size();
    registry reg2;
    counter_vec cv("http_requests", {"first", "second"});
    cv.with_labels({"1", "2"}).inc();
    reg2.register_metric(cv);
    serialize<format::prometheus_proto>(reg2, out);
    BOOST_TEST(out.size() == first_size + unhex(k_cvec_1).size());
    expect_canon(as_bytes(out),
        std::string(k_counter_1) + std::string(k_gauge_neg) +
        std::string(k_hist_1) + std::string(k_cvec_1));

    // In-place patching must work through the byte pointer for every buffer type.
    BufferType patched;
    c.inc(1e300);
    serialize<format::prometheus_proto>(reg, patched);
    BOOST_TEST(patched.size() == first_size);
    BOOST_TEST(framing_valid(as_bytes(patched)));
}

BOOST_AUTO_TEST_SUITE(test_serialize_prometheus_proto)

BOOST_AUTO_TEST_CASE(empty_prometheus_proto)
{
    registry reg;
    std::string result;
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty());

    counter_vec cv("requests", {"kind"});
    histogram_vec hv("latency", {.help = "", .unit = "", .buckets = {0.25, 1.0}}, {"method"});
    info_vec iv("build", {"version"});
    reg.register_metric(cv);
    reg.register_metric(hv);
    reg.register_metric(iv);
    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    BOOST_TEST(result.empty()); // no "# EOF", no empty families
}

BOOST_AUTO_TEST_CASE(counter_prometheus_proto)                    { test_counter_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(counter_non_atomic_prometheus_proto)         { test_counter_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(int_counter_prometheus_proto)                { test_int_counter_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(int_counter_non_atomic_prometheus_proto)     { test_int_counter_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gauge_prometheus_proto)                      { test_gauge_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gauge_non_atomic_prometheus_proto)           { test_gauge_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(int_gauge_prometheus_proto)                  { test_int_gauge_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(int_gauge_non_atomic_prometheus_proto)       { test_int_gauge_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(histogram_prometheus_proto)                  { test_histogram_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(histogram_non_atomic_prometheus_proto)       { test_histogram_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_prometheus_proto)             { test_gaugehistogram_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_non_atomic_prometheus_proto)  { test_gaugehistogram_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(info_prometheus_proto)                       { test_info_prometheus_proto(); }
BOOST_AUTO_TEST_CASE(counter_vec_prometheus_proto)                { test_counter_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(counter_vec_non_atomic_prometheus_proto)     { test_counter_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gauge_vec_prometheus_proto)                  { test_gauge_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gauge_vec_non_atomic_prometheus_proto)       { test_gauge_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(histogram_vec_prometheus_proto)              { test_histogram_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(histogram_vec_non_atomic_prometheus_proto)   { test_histogram_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_vec_prometheus_proto)         { test_gaugehistogram_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(gaugehistogram_vec_non_atomic_prometheus_proto) { test_gaugehistogram_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(info_vec_prometheus_proto)                   { test_info_vec_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(info_vec_non_atomic_prometheus_proto)        { test_info_vec_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(registry_mixed_prometheus_proto)             { test_registry_mixed_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(registry_mixed_non_atomic_prometheus_proto)  { test_registry_mixed_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(size_invariance_prometheus_proto)            { test_size_invariance_prometheus_proto<atomic_policy<true>>(); }
BOOST_AUTO_TEST_CASE(size_invariance_non_atomic_prometheus_proto) { test_size_invariance_prometheus_proto<atomic_policy<false>>(); }
BOOST_AUTO_TEST_CASE(buffer_std_string_prometheus_proto)          { test_buffer_type_prometheus_proto<std::string>(); }
BOOST_AUTO_TEST_CASE(buffer_vector_char_prometheus_proto)         { test_buffer_type_prometheus_proto<std::vector<char>>(); }
BOOST_AUTO_TEST_CASE(buffer_vector_uint8_prometheus_proto)        { test_buffer_type_prometheus_proto<std::vector<std::uint8_t>>(); }

BOOST_AUTO_TEST_CASE(concurrent_histogram_prometheus_proto)
{
    registry reg;
    histogram h("test_h", {.help = "", .unit = "", .buckets = {0.25, 1.0}});
    reg.register_metric(h);

    constexpr std::size_t num_threads = 4u;
    constexpr std::size_t iterations_per_thread = 1000u;

    std::atomic<std::size_t> ready_count{0u};
    std::atomic<bool> start_flag{false};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (std::size_t i = 0u; i < num_threads; i++)
    {
        threads.emplace_back([&]{
            ready_count.fetch_add(1u, std::memory_order_release);
            while (!start_flag.load(std::memory_order_acquire)) std::this_thread::yield();
            for (std::size_t j = 0u; j < iterations_per_thread; j++) h.observe(0.5);
        });
    }
    while (ready_count.load(std::memory_order_acquire) < num_threads) std::this_thread::yield();
    start_flag.store(true, std::memory_order_release);

    std::string result;
    for (std::size_t i = 0u; i < iterations_per_thread; i++)
    {
        serialize<format::prometheus_proto>(reg, result);
        // Every snapshot must be a well-formed delimited stream
        (void)canonicalize(result);
        result.clear();
    }
    for (auto& t : threads) t.join();

    serialize<format::prometheus_proto>(reg, result);
    expect_bytes(result, k_hist_4000);
}

BOOST_AUTO_TEST_CASE(concurrent_counter_vec_prometheus_proto)
{
    // Regression for the back-patched record delimiter: children are inserted
    // while the family is being serialized, so a precomputed size would break framing.
    registry reg;
    counter_vec cv("http_requests", {"first", "second"});
    reg.register_metric(cv);

    constexpr std::size_t num_threads = 4u;
    constexpr std::size_t children_per_thread = 250u;

    std::atomic<std::size_t> ready_count{0u}, done_count{0u};
    std::atomic<bool> start_flag{false};
    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (std::size_t i = 0u; i < num_threads; i++)
    {
        threads.emplace_back([&, i]{
            ready_count.fetch_add(1u, std::memory_order_release);
            while (!start_flag.load(std::memory_order_acquire)) std::this_thread::yield();
            std::string first = "t";
            first += std::to_string(i);
            for (std::size_t j = 0u; j < children_per_thread; j++)
                cv.with_labels({first, std::to_string(j)}).inc();
            done_count.fetch_add(1u, std::memory_order_release);
        });
    }
    while (ready_count.load(std::memory_order_acquire) < num_threads) std::this_thread::yield();
    start_flag.store(true, std::memory_order_release);

    std::string result;
    result.reserve(64u * 1024u);
    do
    {
        result.clear();
        serialize<format::prometheus_proto>(reg, result);
        BOOST_TEST(framing_valid(result));
    }
    while (done_count.load(std::memory_order_acquire) < num_threads);

    for (auto& t : threads) t.join();

    result.clear();
    serialize<format::prometheus_proto>(reg, result);
    check_vec_delimiter(result);
    const auto families = split_families(result);
    BOOST_TEST_REQUIRE(families.size() == 1u);
    BOOST_TEST(parse_family(families.front()).metrics.size() == num_threads * children_per_thread);
}

// ---------------------------------------------------------------------------
// Static metrics (compile-time cache)
// ---------------------------------------------------------------------------

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_counter_prometheus_proto()
{
    using reg = static_registry<"proto_counter" + Suffix, AtomicPolicyType>;
    using c = static_counter<"http_requests", AtomicPolicyType>;
    reg::template register_metric<c>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    check_vec_delimiter(result);              // static family: 5-byte padded delimiter
    expect_bytes(result, k_counter_0);

    result.clear(); c::inc();
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_counter_1);

    result.clear(); c::inc(1.5);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_counter_2_5);

    result.clear(); c::inc(5.5);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_counter_8);

    using reg2 = static_registry<"proto_counter_hu" + Suffix, AtomicPolicyType>;
    using c2 = static_counter<"test_c_seconds",
        help<"help text">, unit<"seconds">, AtomicPolicyType>;
    c2::inc();
    reg2::template register_metric<c2>();
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    expect_bytes(result, k_counter_help_unit);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_int_counter_prometheus_proto()
{
    using reg = static_registry<"proto_icounter" + Suffix, AtomicPolicyType>;
    using c = static_int_counter<"http_requests", AtomicPolicyType>;
    reg::template register_metric<c>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_counter_0);

    result.clear(); c::inc(4u);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_int_counter_4);

    result.clear(); c::inc(5u);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_int_counter_9);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_gauge_prometheus_proto()
{
    using reg = static_registry<"proto_gauge" + Suffix, AtomicPolicyType>;
    using g = static_gauge<"free_bytes", AtomicPolicyType>;
    reg::template register_metric<g>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_gauge_0);

    result.clear(); g::set(-5.25);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_gauge_neg);

    result.clear(); g::set(std::numeric_limits<double>::quiet_NaN());
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_gauge_nan);

    result.clear(); g::set(std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_gauge_inf);

    result.clear(); g::set(-std::numeric_limits<double>::infinity());
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_gauge_ninf);

    using reg2 = static_registry<"proto_gauge_hu" + Suffix, AtomicPolicyType>;
    using g2 = static_gauge<"temperature_celsius",
        help<"help text">, unit<"celsius">, AtomicPolicyType>;
    g2::set(-12.25);
    reg2::template register_metric<g2>();
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    expect_bytes(result, k_gauge_help_unit);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_int_gauge_prometheus_proto()
{
    using reg = static_registry<"proto_igauge" + Suffix, AtomicPolicyType>;
    using g = static_int_gauge<"queue_size", AtomicPolicyType>;
    reg::template register_metric<g>();

    std::string result;
    g::set(7);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_int_gauge_7);

    result.clear(); g::set(-3);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_int_gauge_neg);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_histogram_prometheus_proto()
{
    using reg = static_registry<"proto_hist" + Suffix, AtomicPolicyType>;
    using h = static_histogram<"test_h", buckets<0.25, 1.0>, AtomicPolicyType>;
    reg::template register_metric<h>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_hist_empty);

    result.clear(); h::observe(0.5);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_hist_1);

    result.clear(); h::observe(2.0);
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_hist_2);

    // Repeated serialization is stable (double-buffer reset must not lose values)
    result.clear();
    serialize<format::prometheus_proto, reg>(result);
    expect_bytes(result, k_hist_2);

    using reg2 = static_registry<"proto_hist_hu" + Suffix, AtomicPolicyType>;
    using h2 = static_histogram<"test_h_seconds",
        help<"help text">, unit<"seconds">, buckets<0.25, 1.0>, AtomicPolicyType>;
    h2::observe(0.5);
    reg2::template register_metric<h2>();
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    expect_bytes(result, k_hist_help_unit);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_info_prometheus_proto()
{
    using reg = static_registry<"proto_info" + Suffix, AtomicPolicyType>;
    using in_empty = static_info<"empty", AtomicPolicyType>;
    using in_libs  = static_info<"libraries",
        help<"Installed libraries">, labels<"boost">, AtomicPolicyType>;
    in_empty::create();
    in_libs::template create<"1.90.0">();
    reg::template register_metric<in_empty>();
    reg::template register_metric<in_libs>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    // Two families, order not guaranteed; value 1 is baked in, nothing to patch
    expect_canon(result, std::string(k_info_empty) + std::string(k_info_help));
    BOOST_TEST(result.size() == 5u + 27u + 5u + 69u);  // 5-byte delimiters + bodies
}

// Labeled static metrics reuse the vec goldens (same labels, same values).

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_counter_labels_prometheus_proto()
{
    using reg = static_registry<"proto_counter_lbl" + Suffix, AtomicPolicyType>;
    using c = static_counter<"http_requests", labels<"first", "second">, AtomicPolicyType>;
    reg::template register_metric<c>();

    // All three combinations used below already exist here, with value 0.
    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    check_vec_delimiter(result);
    BOOST_TEST(framing_valid(result));
    {
        const auto families = split_families(result);
        BOOST_TEST_REQUIRE(families.size() == 1u);
        BOOST_TEST(parse_family(families.front()).metrics.size() == 3u);
    }

    c::template inc<"1", "2">();
    c::template inc<"1", "2">();
    c::template inc<"3", "4">();
    c::template inc<"1", "3">();
    result.clear();
    serialize<format::prometheus_proto, reg>(result);
    expect_canon(result, k_cvec_3children);
    BOOST_TEST(result.size() == 142u);

    // Same name, same sorted label set, opposite declaration order: a distinct
    // type (hence a distinct family) whose serialized bytes must be identical,
    // because labels are sorted at compile time. Only one combination is used
    // here, so the single-child goldens apply.
    using reg2 = static_registry<"proto_counter_lbl_ord" + Suffix, AtomicPolicyType>;
    using c2 = static_counter<"http_requests", labels<"second", "first">, AtomicPolicyType>;
    reg2::template register_metric<c2>();

    c2::template inc<"2", "1">();   // second="2", first="1"
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    check_vec_delimiter(result);
    expect_bytes(result, k_cvec_1);

    c2::template inc<"2", "1">();
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    expect_bytes(result, k_cvec_2);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_gauge_labels_prometheus_proto()
{
    using reg = static_registry<"proto_gauge_lbl" + Suffix, AtomicPolicyType>;
    using g = static_gauge<"free_bytes", labels<"kind">, AtomicPolicyType>;
    reg::template register_metric<g>();

    // The series exists from program start with value 0.
    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    BOOST_TEST(framing_valid(result));
    {
        const auto families = split_families(result);
        BOOST_TEST_REQUIRE(families.size() == 1u);
        BOOST_TEST(parse_family(families.front()).metrics.size() == 1u);
    }

    g::template set<"rss">(1024.0);
    result.clear();
    serialize<format::prometheus_proto, reg>(result);
    check_vec_delimiter(result);
    expect_bytes(result, k_gvec_1);
    BOOST_TEST(result.size() == 45u);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_histogram_labels_prometheus_proto()
{
    using reg = static_registry<"proto_hist_lbl" + Suffix, AtomicPolicyType>;
    using h = static_histogram<"test_h", buckets<0.25, 1.0>, labels<"method">, AtomicPolicyType>;
    reg::template register_metric<h>();

    // Both GET and POST exist from program start, zeroed.
    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    check_vec_delimiter(result);
    BOOST_TEST(framing_valid(result));
    {
        const auto families = split_families(result);
        BOOST_TEST_REQUIRE(families.size() == 1u);
        BOOST_TEST(parse_family(families.front()).metrics.size() == 2u);
    }

    h::template observe<"GET">(0.5);
    h::template observe<"POST">(2.0);
    result.clear();
    serialize<format::prometheus_proto, reg>(result);
    expect_canon(result, k_hvec_2);
    BOOST_TEST(result.size() == 226u);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_info_labels_prometheus_proto()
{
    using reg = static_registry<"proto_info_lbl" + Suffix, AtomicPolicyType>;
    using in = static_info<"build", labels<"version", "component">, AtomicPolicyType>;
    reg::template register_metric<in>();

    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    BOOST_TEST(framing_valid(result));
    {
        const auto families = split_families(result);
        BOOST_TEST_REQUIRE(families.size() == 1u);
        BOOST_TEST(parse_family(families.front()).metrics.size() == 2u);
    }

    in::template create<"0.1", "auth">();
    in::template create<"0.2", "api">();
    result.clear();
    serialize<format::prometheus_proto, reg>(result);
    expect_canon(result, k_ivec_2);
    BOOST_TEST(result.size() == 114u);

    // Opposite declaration order → distinct type, identical sorted bytes,
    // a single combination → the single-child golden applies.
    using reg2 = static_registry<"proto_info_lbl_ord" + Suffix, AtomicPolicyType>;
    using in2 = static_info<"build", labels<"component", "version">, AtomicPolicyType>;
    reg2::template register_metric<in2>();
    in2::template create<"auth", "0.1">();
    result.clear();
    serialize<format::prometheus_proto, reg2>(result);
    check_vec_delimiter(result);
    expect_bytes(result, k_ivec_1);
    BOOST_TEST(result.size() == 67u);
}

template <typename AtomicPolicyType, detail::string_buffer Suffix>
void test_static_size_invariance_prometheus_proto()
{
    using reg = static_registry<"proto_invar" + Suffix, AtomicPolicyType>;
    using c = static_counter<"invar_requests", AtomicPolicyType>;
    using g = static_gauge<"invar_bytes", AtomicPolicyType>;
    using h = static_histogram<"invar_h", buckets<0.25, 1.0>, AtomicPolicyType>;
    reg::template register_metric<c>();
    reg::template register_metric<g>();
    reg::template register_metric<h>();

    std::string before, after;
    serialize<format::prometheus_proto, reg>(before);
    c::inc(std::numeric_limits<double>::max());
    g::set(std::numeric_limits<double>::quiet_NaN());
    h::observe(0.5, std::size_t{1} << 62);  // padded varints carry high bits
    serialize<format::prometheus_proto, reg>(after);
    // Compile-time cache + fixed-width slots: no length ever moves
    BOOST_TEST(before.size() == after.size());
    BOOST_TEST(split_families(before).size() == split_families(after).size());
    BOOST_TEST(framing_valid(after));
}

BOOST_AUTO_TEST_CASE(static_empty_prometheus_proto)
{
    using reg = static_registry<"proto_empty">;
    std::string result;
    serialize<format::prometheus_proto, reg>(result);
    BOOST_TEST(result.empty()); // no families, no "# EOF"
}

template <typename BufferType>
void test_static_buffer_type_prometheus_proto()
{
    using reg = static_registry<"proto_buffer_static">;
    using c = static_counter<"test_c_seconds", help<"help text">, unit<"seconds">>;
    using h = static_histogram<"test_h", buckets<0.25, 1.0>>;
    reg::template register_metric<c>();
    reg::template register_metric<h>();

    BufferType out;
    serialize<format::prometheus_proto, reg>(out);
    BOOST_TEST(framing_valid(as_bytes(out)));
}

BOOST_AUTO_TEST_CASE(static_counter_prometheus_proto)               { test_static_counter_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_counter_non_atomic_prometheus_proto)    { test_static_counter_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_int_counter_prometheus_proto)           { test_static_int_counter_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_int_counter_non_atomic_prometheus_proto){ test_static_int_counter_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_gauge_prometheus_proto)                 { test_static_gauge_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_gauge_non_atomic_prometheus_proto)      { test_static_gauge_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_int_gauge_prometheus_proto)             { test_static_int_gauge_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_int_gauge_non_atomic_prometheus_proto)  { test_static_int_gauge_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_histogram_prometheus_proto)             { test_static_histogram_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_histogram_non_atomic_prometheus_proto)  { test_static_histogram_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_info_prometheus_proto)                  { test_static_info_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_info_non_atomic_prometheus_proto)       { test_static_info_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_counter_labels_prometheus_proto)        { test_static_counter_labels_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_counter_labels_non_atomic_prometheus_proto){ test_static_counter_labels_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_gauge_labels_prometheus_proto)          { test_static_gauge_labels_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_gauge_labels_non_atomic_prometheus_proto){ test_static_gauge_labels_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_histogram_labels_prometheus_proto)      { test_static_histogram_labels_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_histogram_labels_non_atomic_prometheus_proto){ test_static_histogram_labels_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_info_labels_prometheus_proto)           { test_static_info_labels_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_info_labels_non_atomic_prometheus_proto){ test_static_info_labels_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_size_invariance_prometheus_proto)       { test_static_size_invariance_prometheus_proto<atomic_policy<true>, "atom">(); }
BOOST_AUTO_TEST_CASE(static_size_invariance_non_atomic_prometheus_proto){ test_static_size_invariance_prometheus_proto<atomic_policy<false>, "non_atom">(); }
BOOST_AUTO_TEST_CASE(static_buffer_std_string_prometheus_proto)   { test_static_buffer_type_prometheus_proto<std::string>(); }
BOOST_AUTO_TEST_CASE(static_buffer_vector_char_prometheus_proto)  { test_static_buffer_type_prometheus_proto<std::vector<char>>(); }
BOOST_AUTO_TEST_CASE(static_buffer_vector_uint8_prometheus_proto) { test_static_buffer_type_prometheus_proto<std::vector<std::uint8_t>>(); }

BOOST_AUTO_TEST_SUITE_END()
