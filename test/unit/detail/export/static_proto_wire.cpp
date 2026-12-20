//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/static_proto_wire.hpp>

#include <boost/prometheus/metric_options.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <string>
#include <utility>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

namespace {

// Declaration order is deliberately reversed: sorting happens at compile time
using reversed = static_proto::sorted_labels<labels<"second", "first">, string_buffer("2"), string_buffer("1")>;

// A full compile-time encoding pass, exactly like static_serialize_proto_name
static constexpr auto built = []() consteval {
    constexpr std::size_t cap = reversed::bytes_size;
    static_proto::build_result<cap> r{};
    char* const base = r.data.data();
    char* p = reversed::write(base);
    r.size = static_cast<std::size_t>(p - base);
    return r;
}();

static constexpr std::string_view built_bytes = static_proto::bytes_view<built>;

} // namespace

BOOST_AUTO_TEST_SUITE(test_static_proto_wire)

BOOST_AUTO_TEST_CASE(labels_are_sorted_at_compile_time)
{
    static_assert(reversed::size == 2);
    static_assert(std::string_view(std::get<0>(reversed::value).first) == "first");
    static_assert(std::string_view(std::get<0>(reversed::value).second) == "1");
    static_assert(std::string_view(std::get<1>(reversed::value).first) == "second");
    static_assert(std::string_view(std::get<1>(reversed::value).second) == "2");
    BOOST_TEST(bytes_equal<
        "0a 0a 0a 05 66 69 72 73 74 12 01 31 "
        "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 ">(built_bytes));
}

BOOST_AUTO_TEST_CASE(bytes_size_matches_the_runtime_encoder)
{
    std::vector<std::pair<std::string, std::size_t>> labels{{"first", 0}, {"second", 1}};
    std::vector<std::string_view> values{"1", "2"};
    static_assert(reversed::bytes_size == 25);
    BOOST_TEST(reversed::bytes_size == proto::labels_size(labels, values));
}

BOOST_AUTO_TEST_CASE(compile_time_and_runtime_bytes_are_identical)
{
    std::vector<std::pair<std::string, std::size_t>> labels{{"first", 0}, {"second", 1}};
    std::vector<std::string_view> values{"1", "2"};
    std::string runtime;
    runtime.resize(proto::labels_size(labels, values));
    proto::write_labels(runtime.data(), labels, values);
    BOOST_TEST(runtime == built_bytes);
}

BOOST_AUTO_TEST_CASE(bytes_view_drops_the_dummy_terminator)
{
    static_assert(built.size == reversed::bytes_size);
    static_assert(built_bytes.size() == built.size);
    // string_buffer appends a dummy NUL; the view must expose the payload only
    static_assert(built_bytes.size() == 25);
    BOOST_TEST(built_bytes.back() == '2');
}

BOOST_AUTO_TEST_CASE(no_labels_specialization)
{
    using none = static_proto::sorted_labels<void>;
    static_assert(none::size == 0);
    static_assert(none::bytes_size == 0);
    std::array<char, 1> buf{};
    BOOST_TEST(none::write(buf.data()) == buf.data());
}

BOOST_AUTO_TEST_CASE(write_is_usable_in_a_constant_expression)
{
    // Regression: write() must stay a plain constexpr function, not become an
    // immediate one, otherwise it cannot be called with a builder-local pointer.
    static_assert([]() consteval {
        std::array<char, reversed::bytes_size> buf{};
        char* p = reversed::write(buf.data());
        return static_cast<std::size_t>(p - buf.data()) == reversed::bytes_size;
    }());
}

BOOST_AUTO_TEST_CASE(write_runtime)
{
    std::array<char, reversed::bytes_size> buf{};
    const char* end = reversed::write(buf.data());
    BOOST_TEST(end - buf.data() == static_cast<std::ptrdiff_t>(reversed::bytes_size));
    expect_exact(std::string_view(buf.data(), buf.size()),
        "0a 0a 0a 05 66 69 72 73 74 12 01 31 "
        "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 ");
}

BOOST_AUTO_TEST_SUITE_END()
