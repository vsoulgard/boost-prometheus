//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_HISTOGRAM_NAMES_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_HISTOGRAM_NAMES_HPP

#include <boost/prometheus/detail/proto_cache.hpp>
#include <boost/prometheus/detail/export/proto_wire.hpp>
#include <boost/prometheus/detail/export/serialize_prefix.hpp> // has_unit_member
#include <boost/prometheus/detail/string_buffer.hpp>

#include <boost/assert.hpp>

#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace boost::prometheus::detail {

using serialize_proto_histogram_names_result = proto_histogram_cache;

template <
    string_buffer OpenMetricsTypeStr,
    bool WithHeader,
    string_buffer Suffix = "",
    typename LabelsWithIndexType,
    typename LabelValuesType>
serialize_proto_histogram_names_result serialize_proto_histogram_impl(
    std::string_view name,
    std::string_view help,
    std::string_view unit,
    std::span<const double> buckets,
    const LabelsWithIndexType& labels,
    const LabelValuesType& labelvalues)
{
    constexpr std::string_view om_type(OpenMetricsTypeStr);
    constexpr proto::metric_type type = proto::type_from_om(om_type);
    static_assert(type == proto::metric_type::histogram || type == proto::metric_type::gauge_histogram);
    // NOTE: no "_gsum"/"_gcount" here. For GAUGE_HISTOGRAM Prometheus itself
    // appends "_count"/"_sum"/"_bucket" to the bare family name.

    const proto::family_meta meta{name, std::string_view(Suffix), {}, help, unit, type};
    const std::size_t header_sz = WithHeader ? proto::header_size(meta) : 0;
    const std::size_t labels_sz = proto::labels_size(labels, labelvalues);
    const std::size_t hist_field_sz = proto::bytes_field_size(proto::histogram_payload_size(buckets.size()));
    const std::size_t metric_size = labels_sz + hist_field_sz;
    const std::size_t metric_field_sz = proto::bytes_field_size(metric_size);
    const std::size_t family_size = header_sz + metric_field_sz;

    serialize_proto_histogram_names_result result;
    result.base_string.resize(WithHeader ? proto::varint_size(family_size) + family_size : metric_field_sz);

    char* const base = result.base_string.data();
    char* p = base;
    if constexpr (WithHeader)
    {
        p = proto::write_varint(p, family_size);
        p = proto::write_header(p, meta);
    }
    p = proto::write_message_header(p, proto::tag_family_metric, metric_size);
    p = proto::write_labels(p, labels, labelvalues);
    p = proto::write_histogram_payload(p, base, buckets, result);
    BOOST_ASSERT(p == base + result.base_string.size());
    return result;
}

// Standalone histogram / gaugehistogram: complete delimited MetricFamily
template <string_buffer OpenMetricsTypeStr, string_buffer Suffix = "", typename OptionsType>
serialize_proto_histogram_names_result serialize_proto_histogram_names(
    std::string_view name, const OptionsType& options, std::span<const double> buckets)
{
    BOOST_ASSERT_MSG(name.size() > 0, "Metric name cannot be empty");
    constexpr bool has_unit_m = has_unit_member<OptionsType>();
    const std::string_view unit = [&]() -> std::string_view {
        if constexpr (has_unit_m) return options.unit; else return {};
    }();
    return serialize_proto_histogram_impl<OpenMetricsTypeStr, true, Suffix>(
        name, options.help, unit, buckets,
        std::span<const std::pair<std::string_view, std::size_t>>{},
        std::span<const std::string_view>{});
}

} // namespace boost::prometheus::detail

#endif
