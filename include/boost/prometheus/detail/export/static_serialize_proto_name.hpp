//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_SERIALIZE_PROTO_NAME_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_SERIALIZE_PROTO_NAME_HPP

#include <boost/prometheus/detail/export/static_proto_wire.hpp>
#include <boost/prometheus/detail/export/metric_type_string.hpp>
#include <boost/prometheus/detail/proto_cache.hpp>

#include <span>

namespace boost::prometheus::detail {

// One MetricFamily.metric entry: LabelPairs + a fixed-width value slot.
template <typename MetricType, auto... LabelValues>
struct static_serialize_proto_name
{
    using labels_type = MetricType::base_type::labels_type;
    using labels = std::conditional_t<
        std::is_void_v<labels_type>,
        static_proto::sorted_labels<void>,
        static_proto::sorted_labels<labels_type, LabelValues...>>;

    static constexpr auto built = []() consteval {
        constexpr std::string_view om_type = metric_type_string<MetricType>::openmetrics_type;
        constexpr proto::metric_type type = proto::type_from_om(om_type);
        constexpr bool is_info = om_type == "info";
        constexpr std::size_t metric_size =
            labels::bytes_size + proto::simple_payload_field_size;
        constexpr std::size_t cap = proto::bytes_field_size(metric_size);

        static_proto::build_result<cap> r{};
        char* const base = r.data.data();
        char* p = base;
        p = proto::write_message_header(p, proto::tag_family_metric, metric_size);
        p = labels::write(p);
        p = proto::write_message_header(p, proto::simple_submessage_tag(type), proto::simple_payload_size);
        r.value_offset = static_cast<std::size_t>(p - base) + 1;
        // info is always 1: bake it in, nothing to patch at scrape time
        p = proto::write_double_field(p, proto::tag_value_double, is_info ? 1.0 : 0.0);
        r.size = static_cast<std::size_t>(p - base);
        return r;
    }();

    static constexpr std::string_view value = static_proto::bytes_view<built>;
    static constexpr proto_value_view view{value, built.value_offset};
};

// One MetricFamily.metric entry for a classic histogram: LabelPairs + Histogram
// with fixed-width count/sum slots.
template <typename HistogramType, auto Buckets, auto... LabelValues>
struct static_serialize_proto_histogram_name
{
    using labels_type = HistogramType::base_type::labels_type;
    using labels = std::conditional_t<
        std::is_void_v<labels_type>,
        static_proto::sorted_labels<void>,
        static_proto::sorted_labels<labels_type, LabelValues...>>;

    static constexpr auto built = []() consteval {
        constexpr std::string_view om_type =
            metric_type_string<HistogramType>::openmetrics_type;
        constexpr std::size_t metric_size = labels::bytes_size +
            proto::bytes_field_size(proto::histogram_payload_size(Buckets.size()));
        constexpr std::size_t cap = proto::bytes_field_size(metric_size);

        static_proto::build_result<cap> r{};
        char* const base = r.data.data();
        char* p = base;
        p = proto::write_message_header(p, proto::tag_family_metric, metric_size);
        p = labels::write(p);
        p = proto::write_histogram_payload(p, base, std::span<const double>(Buckets), r);
        r.size = static_cast<std::size_t>(p - base);
        return r;
    }();

    static constexpr std::string_view value = static_proto::bytes_view<built>;
    static constexpr proto_histogram_view view{
        value, built.buckets_offset, built.buckets_count, built.sum_offset, built.count_offset};
};

} // namespace boost::prometheus::detail

#endif
