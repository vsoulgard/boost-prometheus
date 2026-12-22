//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_HEADER_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_SERIALIZE_PROTO_HEADER_HPP

#include <boost/prometheus/detail/export/serialize_proto_prefix.hpp>

namespace boost::prometheus::detail {

template <string_buffer OpenMetricsTypeStr, string_buffer Suffix = "", typename OptionsType>
serialize_proto_header_result serialize_proto_header(std::string_view name, const OptionsType& options)
{
    return serialize_proto_prefix<OpenMetricsTypeStr, false, Suffix>(name, options);
}

} // namespace boost::prometheus::detail

#endif
