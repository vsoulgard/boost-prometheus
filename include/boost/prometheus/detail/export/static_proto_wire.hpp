//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_PROTO_WIRE_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPORT_STATIC_PROTO_WIRE_HPP

#include <boost/prometheus/detail/export/proto_wire.hpp>

#include <boost/prometheus/detail/string_buffer.hpp>
#include <boost/prometheus/detail/static_labelpair.hpp>
#include <boost/prometheus/detail/tuple_sorting.hpp>

#include <array>
#include <cstddef>
#include <string_view>
#include <tuple>

namespace boost::prometheus::detail::static_proto {

// Result of a compile-time encoding pass: exact-size bytes + value slot offsets.
template <std::size_t Cap>
struct build_result
{
    std::array<char, Cap> data{};
    std::size_t size = 0;
    std::size_t value_offset = 0;    // simple metrics
    std::size_t buckets_offset = 0;  // histograms
    std::size_t buckets_count = 0;
    std::size_t sum_offset = 0;
    std::size_t count_offset = 0;
};

// Materializes compile-time bytes into a string_buffer: payload + dummy NUL,
// so string_buffer::operator std::string_view() yields exactly the payload.
template <auto Built>
struct bytes_storage
{
    inline static constexpr auto value = []() consteval {
        string_buffer<Built.size + 1> b{};
        for (std::size_t i = 0; i < Built.size; ++i) b.value[i] = Built.data[i];
        b.value[Built.size] = '\0';
        return b;
    }();
};

template <auto Built>
inline constexpr std::string_view bytes_view = std::string_view(bytes_storage<Built>::value);

// Sorted LabelPairs, reusing exactly the machinery of the text serializer.
template <typename LabelsType, auto... LabelValues>
struct sorted_labels
{
    static constexpr std::size_t size = sizeof...(LabelValues);

    // Hoisted out of the expansion, exactly like static_serialize_name_impl does.
    static constexpr auto labels_tuple = LabelsType::values;
    static constexpr auto values_tuple = std::make_tuple(LabelValues...);

    // Capture-less: references only static constexpr members and template
    // parameters, and returns a type instead of mutating anything.
    using pairs_vt = decltype([]<std::size_t... Is>(std::index_sequence<Is...>) consteval {
        return value_tuple<static_labelpair(
            std::get<Is>(labels_tuple),
            std::get<Is>(values_tuple)
        )...>{};
    }(std::make_index_sequence<size>{}));

    using sorted_vt = typename sort_values_impl<pairs_vt>::type;
    static constexpr auto value = to_std_tuple<sorted_vt>::make();

    template <std::size_t... Is>
    static constexpr char* write_impl(char* p, std::index_sequence<Is...>) noexcept
    {
        ((p = proto::write_label_pair(p,
            std::string_view(std::get<Is>(value).first),
            std::string_view(std::get<Is>(value).second))), ...);
        return p;
    }

    static constexpr char* write(char* p) noexcept
    {
        return write_impl(p, std::make_index_sequence<size>{});
    }

    static constexpr std::size_t bytes_size =
        []<std::size_t... Is>(std::index_sequence<Is...>) consteval {
            return (std::size_t{0} + ... + proto::bytes_field_size(proto::labelpair_size(
                std::string_view(std::get<Is>(value).first).size(),
                std::string_view(std::get<Is>(value).second).size())));
        }(std::make_index_sequence<size>{});
};

// No labels at all.
template <>
struct sorted_labels<void>
{
    static constexpr std::size_t size = 0;
    static constexpr std::size_t bytes_size = 0;
    static constexpr char* write(char* p) noexcept { return p; }
};

} // namespace boost::prometheus::detail::static_proto

#endif
