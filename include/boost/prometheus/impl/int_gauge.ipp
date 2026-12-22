//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_IMPL_INT_GAUGE_IPP
#define BOOST_PROMETHEUS_IMPL_INT_GAUGE_IPP

#include <boost/prometheus/int_gauge.hpp>

#include <boost/prometheus/detail/config.hpp>

#include <boost/prometheus/detail/export/metric_type_string.hpp>
#include <boost/prometheus/detail/export/serialize_prefix.hpp>
#include <boost/prometheus/detail/export/serialize_proto_prefix.hpp>

namespace boost::prometheus {

template <typename AtomicPolicy>
int_gauge<AtomicPolicy>::internal_type
int_gauge<AtomicPolicy>::init_internal(std::string_view name, const metric_opts& options)
{
    constexpr auto om_type = detail::metric_type_string<int_gauge>::openmetrics_type;
    auto prefixes = detail::serialize_prefix<
        detail::metric_type_string<int_gauge>::prometheus_type,
        om_type
    >(name, options);
    if constexpr (detail::supported_formats::prometheus_proto)
    {
        auto proto = detail::serialize_proto_prefix<om_type>(name, options);
        return internal_type(std::move(prefixes.base_string), prefixes.openmetrics_prefix_offset, std::move(proto));
    }
    else
        return internal_type(std::move(prefixes.base_string), prefixes.openmetrics_prefix_offset);
}

#ifdef BOOST_PROMETHEUS_SEPARATE_COMPILATION

template int_gauge<atomic_policy<true>>::internal_type
int_gauge<atomic_policy<true>>::init_internal(std::string_view, const metric_opts&);
template int_gauge<atomic_policy<false>>::internal_type
int_gauge<atomic_policy<false>>::init_internal(std::string_view, const metric_opts&);

#endif

} // namespace boost::prometheus

#endif
