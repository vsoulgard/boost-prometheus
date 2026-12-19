//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_PREFIX_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_PREFIX_HPP

#include <boost/prometheus/detail/proto_cache.hpp>
#include <boost/prometheus/detail/export/proto_wire.hpp>
#include <boost/prometheus/detail/export/serialize_prefix.hpp>
#include <boost/prometheus/detail/string_buffer.hpp>

#include <boost/assert.hpp>

#include <string>
#include <string_view>

namespace boost::prometheus::detail {

using serialize_proto_prefix_result = proto_value_cache;
using serialize_proto_header_result = proto_value_cache;

// Serialize a complete delimited MetricFamily with one Metric and a zeroed
// value slot (IncludeMetric == true), or family metadata only (false).
template <
    string_buffer OpenMetricsTypeStr,
    bool IncludeMetric = true,
    string_buffer Suffix = "",
    typename OptionsType>
serialize_proto_prefix_result serialize_proto_prefix(std::string_view name, const OptionsType& options)
{
    BOOST_ASSERT_MSG(name.size() > 0, "Metric name cannot be empty");

    constexpr std::string_view om_type(OpenMetricsTypeStr);
    constexpr bool is_counter = om_type == "counter";
    constexpr bool is_info    = om_type == "info";
    // Prometheus keeps the suffix in the family name, and so does PrometheusProto
    constexpr std::string_view series_suffix =
        is_counter ? "_total" : (is_info ? "_info" : "");
    constexpr proto::metric_type type = proto::type_from_om(om_type);

    constexpr bool has_unit_m = has_unit_member<OptionsType>();
    const std::string_view unit = [&]() -> std::string_view {
        if constexpr (has_unit_m) return options.unit;
        else return {};
    }();
    if constexpr (has_unit_m)
        BOOST_ASSERT_MSG(unit.empty() || name.ends_with(unit), "Metric name must have unit as suffix");

    const proto::family_meta meta{
        name, std::string_view(Suffix), series_suffix, options.help, unit, type};

    const std::size_t header_sz = proto::header_size(meta);
    constexpr std::size_t metric_field_sz = proto::bytes_field_size(proto::simple_payload_field_size);
    const std::size_t family_size = header_sz + (IncludeMetric ? metric_field_sz : 0);

    serialize_proto_prefix_result result;
    // The delimiter must stay a minimal varint: Prometheus rejects > 5 bytes
    result.base_string.resize(IncludeMetric ? proto::varint_size(family_size) + family_size : header_sz);

    char* const base = result.base_string.data();
    char* p = base;
    if constexpr (IncludeMetric)
        p = proto::write_varint(p, family_size);
    p = proto::write_header(p, meta);
    if constexpr (IncludeMetric)
    {
        p = proto::write_message_header(p, proto::tag_family_metric, proto::simple_payload_field_size);
        p = proto::write_message_header(p, proto::simple_submessage_tag(type), proto::simple_payload_size);
        result.value_offset = static_cast<std::size_t>(p - base) + 1; // skip the value tag
        // info is always 1: bake it in, nothing to patch at scrape time
        p = proto::write_double_field(p, proto::tag_value_double, is_info ? 1.0 : 0.0);
    }
    BOOST_ASSERT(p == base + result.base_string.size());
    return result;
}

} // namespace boost::prometheus::detail

#endif
