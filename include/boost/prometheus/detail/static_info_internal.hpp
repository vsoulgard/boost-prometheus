//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_STATIC_INFO_INTERNAL_HPP
#define BOOST_PROMETHEUS_DETAIL_STATIC_INFO_INTERNAL_HPP

#include <boost/prometheus/detail/config.hpp>

#include <boost/container/small_vector.hpp>

#include <atomic>
#include <vector>
#include <string_view>

namespace boost::prometheus::detail {

template <typename AtomicPolicyType>
struct static_info_internal
{
    static constexpr bool has_proto = supported_formats::prometheus_proto;
    using proto_cache_type = std::conditional_t<has_proto, std::string_view, proto_disabled_cache>;
    using proto_header_type = std::conditional_t<has_proto, std::string_view, proto_disabled_cache>;

    struct info_entry
    {
        // Metric name in text format
        std::string_view formatted_name;
        // Fully constant: LabelPairs + Gauge{value: 1}, nothing to patch
        [[no_unique_address]]
        proto_cache_type proto_entry_;

        info_entry(std::string_view formatted_name) : formatted_name(formatted_name) {}

        info_entry(std::string_view formatted_name, proto_cache_type proto_entry)
        requires (has_proto)
        : formatted_name(formatted_name), proto_entry_(proto_entry) {}
    };

    std::string_view prometheus_header_;
    std::string_view openmetrics_header_;
    [[no_unique_address]]
    proto_header_type proto_header_;
    boost::container::small_vector<info_entry, 1> entries_;

    static_info_internal(std::string_view prometheus_header, std::string_view openmetrics_header)
    : prometheus_header_(prometheus_header),
      openmetrics_header_(openmetrics_header) {}

    static_info_internal(std::string_view prometheus_header, std::string_view openmetrics_header,
                         std::string_view proto_header)
    requires (has_proto)
    : prometheus_header_(prometheus_header),
      openmetrics_header_(openmetrics_header),
      proto_header_(proto_header) {}

    std::size_t size() const noexcept
    {
        return entries_.size();
    }

    // Returns index of an entry
    std::size_t add_entry(std::string_view formatted_name)
    {
        entries_.emplace_back(formatted_name);
        return entries_.size() - 1;
    }

    std::size_t add_entry(std::string_view formatted_name, proto_cache_type proto_entry)
    requires (has_proto)
    {
        entries_.emplace_back(formatted_name, proto_entry);
        return entries_.size() - 1;
    }

    info_entry& value_ref(std::size_t index) noexcept
    {
        return entries_[index];
    }
};

} // namespace boost::prometheus::detail

#endif
