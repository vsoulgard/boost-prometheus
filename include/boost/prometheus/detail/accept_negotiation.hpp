//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_ACCEPT_NEGOTIATION_HPP
#define BOOST_PROMETHEUS_DETAIL_ACCEPT_NEGOTIATION_HPP

#include <boost/prometheus/detail/config.hpp>

#include <cstddef>
#include <string_view>

namespace boost::prometheus::detail {

enum class exposition_format
{
    prometheus_0_0_4 = 0,
    openmetrics_1_0  = 1,
    prometheus_proto = 2
};

constexpr int format_priority(exposition_format f) noexcept
{
    switch (f)
    {
    case exposition_format::openmetrics_1_0:  return 2;
    case exposition_format::prometheus_proto: return 1;
    case exposition_format::prometheus_0_0_4:
    default: return 0;
    }
}

constexpr std::string_view trim_ows(std::string_view s) noexcept
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back()  == ' ' || s.back()  == '\t')) s.remove_suffix(1);
    return s;
}

constexpr char to_lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

constexpr bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); i++)
        if (to_lower(a[i]) != to_lower(b[i])) return false;
    return true;
}

// q-value in thousandths: 0..1000. Malformed values are ignored (=> 1000).
constexpr int parse_q(std::string_view v) noexcept
{
    v = trim_ows(v);
    if (v.empty()) return 1000;
    if (v[0] != '0' && v[0] != '1') return 1000;

    const int whole = v[0] - '0';
    std::size_t i = 1;
    int frac = 0;

    if (i < v.size() && v[i] == '.')
    {
        ++i;
        int scale = 100;
        unsigned digits = 0;
        while (i < v.size() && v[i] >= '0' && v[i] <= '9')
        {
            if (++digits > 3) return 1000;  // 0*3DIGIT
            const int d = v[i] - '0';
            if (whole == 1 && d != 0) return 1000;  // 1 [ "." 0*3("0") ]
            frac += d * scale;
            scale /= 10;
            i++;
        }
    }

    if (i != v.size()) return 1000;  // trailing garbage
    return whole * 1000 + frac;
}

constexpr bool media_match(
    std::string_view type, std::string_view sub,
    std::string_view want_type, std::string_view want_sub) noexcept
{
    if (!iequals(type, want_type)) return false;
    return iequals(sub, want_sub);
}

// First occurrence of `delim` that is not inside a quoted-string.
// Honors quoted-pair escapes (RFC 9110 §5.6.4).
constexpr std::size_t find_unquoted(std::string_view s, char delim) noexcept
{
    bool in_quotes = false;
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (in_quotes)
        {
            if (c == '\\' && i + 1 < s.size()) { ++i; continue; }
            if (c == '"') in_quotes = false;
            continue;
        }
        if (c == '"') { in_quotes = true; continue; }
        if (c == delim) return i;
    }
    return std::string_view::npos;
}

// One parsed media range. q is kept in thousandths, 0 means "not acceptable".
struct media_range
{
    std::string_view type;
    std::string_view sub;
    int q = 1000;
    std::string_view version;
    std::string_view proto;
    std::string_view encoding;
    bool has_version = false;
    bool has_proto = false;
    bool has_encoding = false;
};

// Consumes the next comma-separated range. Skips empty and malformed ones.
constexpr bool next_media_range(std::string_view& accept, media_range& out) noexcept
{
    while (!accept.empty())
    {
        const auto comma = find_unquoted(accept, ',');
        const std::string_view range = trim_ows(accept.substr(0, comma));
        accept = (comma == std::string_view::npos) ? std::string_view{} : accept.substr(comma + 1);
        if (range.empty()) continue;

        const auto semi = find_unquoted(range, ';');
        const std::string_view media = trim_ows(range.substr(0, semi));
        std::string_view params =
            (semi == std::string_view::npos) ? std::string_view{} : range.substr(semi + 1);

        const auto slash = media.find('/');
        if (slash == std::string_view::npos) continue;
        const std::string_view type = media.substr(0, slash);
        const std::string_view sub  = media.substr(slash + 1);
        if (type.empty() || sub.empty()) continue;

        out = media_range{};
        out.type = type;
        out.sub  = sub;
        while (!params.empty())
        {
            const auto s = find_unquoted(params, ';');
            const std::string_view p = params.substr(0, s);
            params = (s == std::string_view::npos) ? std::string_view{} : params.substr(s + 1);
            const auto eq = p.find('=');
            if (eq == std::string_view::npos) continue;
            const std::string_view key = trim_ows(p.substr(0, eq));
            std::string_view val = trim_ows(p.substr(eq + 1));
            if (val.size() >= 2 && val.front() == '"' && val.back() == '"')
                val = val.substr(1, val.size() - 2);

            if (iequals(key, "q"))             out.q = parse_q(val);
            else if (iequals(key, "version"))  { out.version = val;  out.has_version = true; }
            else if (iequals(key, "proto"))    { out.proto = val;    out.has_proto = true; }
            else if (iequals(key, "encoding")) { out.encoding = val; out.has_encoding = true; }
            // Unknown parameters (escaping, charset, ...) are ignored.
        }
        return true;
    }
    return false;
}

// What a format accepts on the wire. An empty field means "parameter not used
// by this format", in which case it is ignored rather than rejected.
struct format_descriptor
{
    exposition_format format;
    std::string_view type;
    std::string_view sub;
    std::string_view version;
    std::string_view version_alt;
    std::string_view proto;
    std::string_view encoding;
};

inline constexpr format_descriptor format_descriptors[3] = {
    {exposition_format::prometheus_0_0_4, "text", "plain",
     "0.0.4", "", "", ""},
    {exposition_format::openmetrics_1_0, "application", "openmetrics-text",
     "1.0.0", "1.0", "", ""},
    {exposition_format::prometheus_proto, "application", "vnd.google.protobuf",
     "", "", "io.prometheus.client.MetricFamily", "delimited"},
};

constexpr bool format_enabled(exposition_format f) noexcept
{
    return f != exposition_format::prometheus_proto || supported_formats::prometheus_proto;
}

// -1 = the range does not apply to this format at all.
constexpr int match_specificity(const media_range& r, const format_descriptor& d) noexcept
{
    // A media range carrying a format-defining parameter that this format does
    // not define cannot match it (RFC 9110 §12.5.1). Parameters that no
    // supported format defines (charset, escaping, ...) are ignored.
    int params = 0;
    if (r.has_version)
    {
        if (d.version.empty()) return -1;
        if (r.version != d.version &&
            (d.version_alt.empty() || r.version != d.version_alt)) return -1;
        params++;
    }
    if (r.has_proto)
    {
        if (d.proto.empty() || !iequals(r.proto, d.proto)) return -1;
        params++;
    }
    if (r.has_encoding)
    {
        if (d.encoding.empty() || !iequals(r.encoding, d.encoding)) return -1;
        params++;
    }

    if (iequals(r.type, "*") && iequals(r.sub, "*")) return 0;
    if (!iequals(r.type, d.type)) return -1;
    if (iequals(r.sub, "*")) return 1;
    if (!iequals(r.sub, d.sub)) return -1;
    return 2 + params;
}

// Accumulates the most specific match per format across
// any number of Accept header fields (RFC 9110 §12.5.1).
class accept_negotiator
{
    static constexpr std::size_t num_formats = 3;
    static constexpr exposition_format fallback = exposition_format::prometheus_0_0_4;

    int spec_[num_formats] = {-1, -1, -1};
    int q_[num_formats]    = {0, 0, 0};

public:
    constexpr void add(std::string_view accept) noexcept
    {
        for (std::size_t i = 0; i < num_formats; i++)
        {
            const format_descriptor& d = format_descriptors[i];
            if (!format_enabled(d.format)) continue;

            std::string_view rest = accept;
            media_range r{};
            while (next_media_range(rest, r))
            {
                const int s = match_specificity(r, d);
                // Higher specificity wins; on a tie the first range wins.
                if (s > spec_[i]) { spec_[i] = s; q_[i] = r.q; }
            }
        }
    }

    constexpr exposition_format result() const noexcept
    {
        int best_q = -1, best_prio = -1;
        auto best = fallback;
        int max_spec = -1;
        bool fallback_acceptable = false;

        for (std::size_t i = 0; i < num_formats; i++)
        {
            const format_descriptor& d = format_descriptors[i];
            if (!format_enabled(d.format) || spec_[i] < 0) continue;
            if (spec_[i] > max_spec) max_spec = spec_[i];
            if (d.format == fallback && q_[i] > 0) fallback_acceptable = true;
            if (q_[i] == 0) continue;  // explicitly forbidden, keep the 0
            const int prio = format_priority(d.format);
            if (q_[i] > best_q || (q_[i] == best_q && prio > best_prio))
            { best_q = q_[i]; best_prio = prio; best = d.format; }
        }

        if (best_q < 0) return fallback;  // nothing acceptable
        if (max_spec == 0 && fallback_acceptable) return fallback;  // only */*
        return best;
    }
};

constexpr exposition_format negotiate_format(std::string_view accept) noexcept
{
    accept_negotiator n;
    n.add(accept);
    return n.result();
}

} // namespace boost::prometheus::detail

#endif
