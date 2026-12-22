//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_NAME_WITH_LABELS_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_NAME_WITH_LABELS_HPP

#include <boost/prometheus/detail/proto_cache.hpp>
#include <boost/prometheus/detail/export/proto_wire.hpp>
#include <boost/prometheus/detail/string_buffer.hpp>

#include <boost/assert.hpp>

#include <string>
#include <string_view>

namespace boost::prometheus::detail {

using serialize_proto_name_with_labels_result = proto_value_cache;

// One MetricFamily.metric entry: tag + length + LabelPairs + value slot.
// Label sorting is not required by the protobuf format (Prometheus sorts itself).
template <string_buffer OpenMetricsTypeStr, typename LabelsWithIndexType, typename LabelValuesType>
serialize_proto_name_with_labels_result serialize_proto_name_with_labels(
    const LabelsWithIndexType& labels,
    const LabelValuesType& labelvalues)
{
    constexpr std::string_view om_type(OpenMetricsTypeStr);
    constexpr proto::metric_type type = proto::type_from_om(om_type);
    constexpr bool is_info = om_type == "info";

    const std::size_t labels_sz = proto::labels_size(labels, labelvalues);
    const std::size_t metric_size = labels_sz + proto::simple_payload_field_size;

    serialize_proto_name_with_labels_result result;
    result.base_string.resize(proto::bytes_field_size(metric_size));

    char* const base = result.base_string.data();
    char* p = base;
    p = proto::write_message_header(p, proto::tag_family_metric, metric_size);
    p = proto::write_labels(p, labels, labelvalues);
    p = proto::write_message_header(p, proto::simple_submessage_tag(type), proto::simple_payload_size);
    result.value_offset = static_cast<std::size_t>(p - base) + 1;
    p = proto::write_double_field(p, proto::tag_value_double, is_info ? 1.0 : 0.0);
    BOOST_ASSERT(p == base + result.base_string.size());
    return result;
}

} // namespace boost::prometheus::detail

#endif
