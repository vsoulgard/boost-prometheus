//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/prometheus/detail/export/proto_wire.hpp>

#include <boost/test/unit_test.hpp>

#include "test_common/proto_utils.hpp"

#include <array>
#include <bit>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace boost::prometheus;
using namespace boost::prometheus::detail;
using namespace boost::prometheus::test;

BOOST_AUTO_TEST_SUITE(test_proto_wire)

BOOST_AUTO_TEST_CASE(tags_match_metrics_proto)
{
    // Field numbers and wire types from metrics.proto
    static_assert(proto::tag_family_name   == 0x0a);
    static_assert(proto::tag_family_help   == 0x12);
    static_assert(proto::tag_family_type   == 0x18);
    static_assert(proto::tag_family_metric == 0x22);
    static_assert(proto::tag_family_unit   == 0x2a);
    static_assert(proto::tag_metric_label     == 0x0a);
    static_assert(proto::tag_metric_gauge     == 0x12);
    static_assert(proto::tag_metric_counter   == 0x1a);
    static_assert(proto::tag_metric_untyped   == 0x2a);
    static_assert(proto::tag_metric_histogram == 0x3a);
    static_assert(proto::tag_label_name  == 0x0a);
    static_assert(proto::tag_label_value == 0x12);
    static_assert(proto::tag_value_double == 0x09);
    static_assert(proto::tag_count_uint64 == 0x08);
    static_assert(proto::tag_sum_double   == 0x11);
    static_assert(proto::tag_bucket       == 0x1a);
    static_assert(proto::tag_upper_bound  == 0x11);
}

BOOST_AUTO_TEST_CASE(size_constants)
{
    static_assert(proto::double_field_size == 9);
    static_assert(proto::padded_varint_size == 10);
    static_assert(proto::padded_uint64_field_size == 11);
    static_assert(proto::simple_payload_size == 9);
    static_assert(proto::simple_payload_field_size == 11);
    static_assert(proto::bucket_body_size == 20);
    static_assert(proto::bucket_field_size == 22);
    static_assert(proto::bucket_header_size == 2);
    static_assert(proto::padded_delimiter_size == 5);
    static_assert(proto::bytes_field_size(0) == 2);
    static_assert(proto::bytes_field_size(127) == 129);
    static_assert(proto::bytes_field_size(128) == 131);
    static_assert(proto::histogram_payload_size(0) == 11 + 9 + 22);
    static_assert(proto::histogram_payload_size(2) == 11 + 9 + 3 * 22);
    static_assert(proto::labelpair_size(5, 1) == 10);
}

BOOST_AUTO_TEST_CASE(varint_sizes)
{
    static_assert(proto::varint_size(0) == 1);
    static_assert(proto::varint_size(0x7f) == 1);
    static_assert(proto::varint_size(0x80) == 2);
    static_assert(proto::varint_size(0x3fff) == 2);
    static_assert(proto::varint_size(0x4000) == 3);
    static_assert(proto::varint_size(std::uint64_t{1} << 62) == 9);
    static_assert(proto::varint_size(std::numeric_limits<std::uint64_t>::max()) == 10);
}

BOOST_AUTO_TEST_CASE(write_varint_minimal)
{
    std::array<char, 16> buf{};
    char* end = proto::write_varint(buf.data(), 300);
    BOOST_TEST(end - buf.data() == 2);
    expect_exact(std::string_view(buf.data(), 2), "ac 02");

    end = proto::write_varint(buf.data(), 0);
    BOOST_TEST(end - buf.data() == 1);
    BOOST_TEST(static_cast<unsigned char>(buf[0]) == 0u);
}

BOOST_AUTO_TEST_CASE(padded_varint_is_patchable)
{
    for (std::uint64_t v : {std::uint64_t{0}, std::uint64_t{1}, std::uint64_t{300},
                            std::uint64_t{1} << 62,
                            std::numeric_limits<std::uint64_t>::max()})
    {
        std::array<char, proto::padded_varint_size> buf{};
        proto::write_padded_varint(buf.data(), v);
        for (std::size_t i = 0; i < proto::padded_varint_size - 1; i++)
            BOOST_TEST((static_cast<unsigned char>(buf[i]) & 0x80u) != 0u);
        BOOST_TEST((static_cast<unsigned char>(buf.back()) & 0x80u) == 0u);

        std::size_t pos = 0;
        std::uint64_t back = 0;
        BOOST_TEST_REQUIRE(read_uvarint(std::string_view(buf.data(), buf.size()), pos, back));
        BOOST_TEST(pos == proto::padded_varint_size);
        BOOST_TEST(back == v);
    }
}

BOOST_AUTO_TEST_CASE(fixed64_bit_patterns)
{
    std::array<char, 8> buf{};
    proto::write_double(buf.data(), 1.0);
    expect_exact(std::string_view(buf.data(), 8), "00 00 00 00 00 00 f0 3f");
    proto::write_double(buf.data(), -5.25);
    expect_exact(std::string_view(buf.data(), 8), "00 00 00 00 00 00 15 c0");
    proto::write_double(buf.data(), std::numeric_limits<double>::infinity());
    expect_exact(std::string_view(buf.data(), 8), "00 00 00 00 00 00 f0 7f");
    proto::write_double(buf.data(), -std::numeric_limits<double>::infinity());
    expect_exact(std::string_view(buf.data(), 8), "00 00 00 00 00 00 f0 ff");
    // NaN travels as a plain bit pattern, size never changes
    proto::write_double(buf.data(), std::numeric_limits<double>::quiet_NaN());
    expect_exact(std::string_view(buf.data(), 8), "00 00 00 00 00 00 f8 7f");
}

BOOST_AUTO_TEST_CASE(type_from_om_mapping)
{
    static_assert(proto::type_from_om("counter") == proto::metric_type::counter);
    static_assert(proto::type_from_om("gauge") == proto::metric_type::gauge);
    // There is no INFO in MetricType: info is a gauge with the "_info" suffix
    static_assert(proto::type_from_om("info") == proto::metric_type::gauge);
    static_assert(proto::type_from_om("histogram") == proto::metric_type::histogram);
    static_assert(proto::type_from_om("gaugehistogram") == proto::metric_type::gauge_histogram);
    static_assert(proto::type_from_om("summary") == proto::metric_type::summary);
    static_assert(proto::type_from_om("whatever") == proto::metric_type::untyped);

    static_assert(proto::simple_submessage_tag(proto::metric_type::counter) == 0x1a);
    static_assert(proto::simple_submessage_tag(proto::metric_type::untyped) == 0x2a);
    static_assert(proto::simple_submessage_tag(proto::metric_type::gauge) == 0x12);
    static_assert(proto::simple_submessage_tag(proto::metric_type::histogram) == 0x12);
}

BOOST_AUTO_TEST_CASE(header_bytes)
{
    std::string buf;

    // counter: family name keeps "_total", no help / unit
    {
        const proto::family_meta m{"http_requests", "", "_total", "", "", proto::metric_type::counter};
        buf.resize(proto::header_size(m));
        BOOST_TEST(proto::write_header(buf.data(), m) == buf.data() + buf.size());
        BOOST_TEST(buf.size() == 23u);
        expect_exact(buf,
            "0a 13 68 74 74 70 5f 72 65 71 75 65 73 "
            "74 73 5f 74 6f 74 61 6c 18 00");
    }
    // help + unit, field order: name, help, type, unit
    {
        const proto::family_meta m{"test_c_seconds", "", "_total", "help text", "seconds",
                                   proto::metric_type::counter};
        buf.resize(proto::header_size(m));
        BOOST_TEST(proto::write_header(buf.data(), m) == buf.data() + buf.size());
        BOOST_TEST(buf.size() == 44u);
        expect_exact(buf,
            "0a 14 74 65 73 74 5f 63 5f 73 65 63 6f "
            "6e 64 73 5f 74 6f 74 61 6c 12 09 68 65 "
            "6c 70 20 74 65 78 74 18 00 2a 07 73 65 "
            "63 6f 6e 64 73");
    }
    // suffix is a separate piece of the family name
    {
        const proto::family_meta m{"test_g", "_x", "", "", "", proto::metric_type::gauge};
        buf.resize(proto::header_size(m));
        proto::write_header(buf.data(), m);
        expect_exact(buf, "0a 08 74 65 73 74 5f 67 5f 78 18 01");
    }
    // gauge_histogram: bare name, type 5
    {
        const proto::family_meta m{"test_gh", "", "", "", "", proto::metric_type::gauge_histogram};
        buf.resize(proto::header_size(m));
        proto::write_header(buf.data(), m);
        expect_exact(buf, "0a 07 74 65 73 74 5f 67 68 18 05");
    }
    // help is raw UTF-8: no text-format escaping
    {
        const proto::family_meta m{"g", "", "", "a\"b\\c\nd", "", proto::metric_type::gauge};
        buf.resize(proto::header_size(m));
        proto::write_header(buf.data(), m);
        expect_exact(buf, "0a 01 67 12 07 61 22 62 5c 63 0a 64 18 01");
    }
}

BOOST_AUTO_TEST_CASE(label_pairs)
{
    std::string buf;
    buf.resize(proto::bytes_field_size(proto::labelpair_size(5, 1)));
    BOOST_TEST(proto::write_label_pair(buf.data(), "first", "1") == buf.data() + buf.size());
    expect_exact(buf, "0a 0a 0a 05 66 69 72 73 74 12 01 31");

    // write_labels keeps the container order: protobuf does not require sorting
    std::vector<std::pair<std::string, std::size_t>> labels{{"second", 1}, {"first", 0}};
    std::vector<std::string_view> values{"1", "2"};
    buf.resize(proto::labels_size(labels, values));
    BOOST_TEST(proto::write_labels(buf.data(), labels, values) == buf.data() + buf.size());
    expect_exact(buf,
        "0a 0b 0a 06 73 65 63 6f 6e 64 12 01 32 "
        "0a 0a 0a 05 66 69 72 73 74 12 01 31");
    BOOST_TEST(buf.find("second") < buf.find("first"));
}

BOOST_AUTO_TEST_CASE(histogram_payload_layout)
{
    const std::array<double, 2> bounds{0.25, 1.0};
    proto_histogram_cache r;
    std::string buf;
    buf.resize(proto::bytes_field_size(proto::histogram_payload_size(bounds.size())));
    char* const base = buf.data();
    char* p = proto::write_histogram_payload(base, base, bounds, r);
    BOOST_TEST(p == base + buf.size());

    BOOST_TEST(r.buckets_count == bounds.size() + 1);   // +Inf appended
    // Called at offset 0 here: no MetricFamily.metric wrapper, so the
    // Histogram header is just "3a 56" and the count tag sits at 2.
    BOOST_TEST(r.count_offset == 3u);
    BOOST_TEST(r.sum_offset == r.count_offset + proto::padded_uint64_field_size);
    // sum_offset points at the value, so the field ends 8 bytes later; then
    // the first bucket's 2-byte entry header and its count tag follow.
    BOOST_TEST(r.buckets_offset ==
        r.sum_offset + 8u + proto::bucket_header_size + 1u);

    // Fixed-width buckets: slot(i) = buckets_offset + i * stride
    for (std::size_t i = 0; i < r.buckets_count; i++)
    {
        const std::size_t slot = r.buckets_offset + i * proto::bucket_field_size;
        BOOST_TEST(static_cast<unsigned char>(buf[slot - 1]) == proto::tag_count_uint64);
        BOOST_TEST(static_cast<unsigned char>(buf[slot + 10]) == proto::tag_upper_bound);
        std::size_t pos = slot;
        std::uint64_t count = 0;
        BOOST_TEST_REQUIRE(read_uvarint(buf, pos, count));
        BOOST_TEST(count == 0u);
        BOOST_TEST(pos == slot + proto::padded_varint_size);
    }
    BOOST_TEST(read_double(buf, r.buckets_offset + 11) == 0.25);
    BOOST_TEST(read_double(buf, r.buckets_offset + proto::bucket_field_size + 11) == 1.0);
    BOOST_TEST(read_double(buf, r.buckets_offset + 2 * proto::bucket_field_size + 11)
               == std::numeric_limits<double>::infinity());
    BOOST_TEST(read_double(buf, r.sum_offset) == 0.0);

    // Patching never moves anything
    const std::size_t before = buf.size();
    proto::patch_count(buf.data() + r.count_offset, std::uint64_t{1} << 62);
    proto::patch_double(buf.data() + r.sum_offset, 0.5);
    BOOST_TEST(buf.size() == before);
    std::size_t pos = r.count_offset;
    std::uint64_t back = 0;
    BOOST_TEST_REQUIRE(read_uvarint(buf, pos, back));
    BOOST_TEST(back == std::uint64_t{1} << 62);
    BOOST_TEST(read_double(buf, r.sum_offset) == 0.5);
}

BOOST_AUTO_TEST_CASE(histogram_payload_no_finite_buckets)
{
    proto_histogram_cache r;
    std::string buf;
    buf.resize(proto::bytes_field_size(proto::histogram_payload_size(0)));
    proto::write_histogram_payload(buf.data(), buf.data(), std::span<const double>{}, r);
    BOOST_TEST(r.buckets_count == 1u);
    BOOST_TEST(read_double(buf, r.buckets_offset + 11)
               == std::numeric_limits<double>::infinity());
}

BOOST_AUTO_TEST_CASE(padded_delimiter)
{
    for (std::uint32_t v : {0u, 127u, 128u, 1000u, 0xffffffffu})
    {
        std::array<char, proto::padded_delimiter_size> buf{};
        proto::write_padded_delimiter(buf.data(), v);
        for (std::size_t i = 0; i < proto::padded_delimiter_size - 1; i++)
            BOOST_TEST((static_cast<unsigned char>(buf[i]) & 0x80u) != 0u);
        // Prometheus rejects varIntLength > binary.MaxVarintLen32
        BOOST_TEST((static_cast<unsigned char>(buf.back()) & 0x80u) == 0u);
        BOOST_TEST(static_cast<unsigned char>(buf.back()) <= 0x0fu);

        std::size_t pos = 0;
        std::uint64_t back = 0;
        BOOST_TEST_REQUIRE(read_uvarint(std::string_view(buf.data(), buf.size()), pos, back, 5));
        BOOST_TEST(pos == proto::padded_delimiter_size);
        BOOST_TEST(back == v);
    }
}

BOOST_AUTO_TEST_SUITE_END()
