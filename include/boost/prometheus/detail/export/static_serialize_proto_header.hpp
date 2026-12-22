//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_SERIALIZE_PROTO_HEADER_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_SERIALIZE_PROTO_HEADER_HPP

#include <boost/prometheus/metric_options.hpp>

#include <boost/prometheus/detail/extract_option.hpp>
#include <boost/prometheus/detail/export/metric_type_string.hpp>
#include <boost/prometheus/detail/export/static_proto_wire.hpp>
#include <boost/prometheus/detail/string_buffer.hpp>

namespace boost::prometheus::detail {

// Compile-time PrometheusProto MetricFamily metadata: no record delimiter
// (the number of entries is only known after static initialization) and no
// Metric entries. One blob per metric type, shared by all label combinations.
template <typename MetricType, string_buffer MetricName, typename... Options>
class static_serialize_proto_header
{
    using help_type = extract_option<help, Options...>::type;
    using unit_type = extract_option<unit, Options...>::type;

    static constexpr auto built = []() consteval {
        constexpr std::string_view om_type = metric_type_string<MetricType>::openmetrics_type;
        constexpr proto::metric_type type = proto::type_from_om(om_type);
        constexpr std::string_view series_suffix =
            type == proto::metric_type::counter ? "_total"
            : (om_type == "info" ? "_info" : "");
        constexpr std::string_view help = []() consteval {
            if constexpr (!std::is_void_v<help_type>) return std::string_view(help_type::value);
            else return std::string_view{};
        }();
        constexpr std::string_view unit = []() consteval {
            if constexpr (!std::is_void_v<unit_type>) return std::string_view(unit_type::value);
            else return std::string_view{};
        }();

        constexpr proto::family_meta meta{
            std::string_view(MetricName), {}, series_suffix, help, unit, type};

        constexpr std::size_t n = proto::header_size(meta);
        static_proto::build_result<n> r{};
        const char* end = proto::write_header(r.data.data(), meta);
        r.size = static_cast<std::size_t>(end - r.data.data());
        return r;
    }();

public:

    inline static constexpr std::string_view value = static_proto::bytes_view<built>;
};

} // namespace boost::prometheus::detail

#endif
