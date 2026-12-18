//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_METRIC_ITEM_PARAMS_HPP
#define BOOST_PROMETHEUS_DETAIL_METRIC_ITEM_PARAMS_HPP

#include <boost/prometheus/detail/proto_cache.hpp>
#include <string>

namespace boost::prometheus::detail {

struct metric_item_params
{
    /// Text: `name_total{labels} ` — as produced by serialize_*_name_with_labels.
    std::string formatted_name;
    /// Proto: one MetricFamily.metric entry (LabelPairs + fixed64 value slot).
    proto_value_cache proto;
};

} // namespace boost::prometheus::detail

#endif
