//
// Copyright (c) 2026 Vladislav Soulgard (vsoulgard at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_PROMETHEUS_DETAIL_EXPOSER_SESSION_HPP
#define BOOST_PROMETHEUS_DETAIL_EXPOSER_SESSION_HPP

#include <boost/prometheus/gzip_encode.hpp>
#include <boost/prometheus/serialize.hpp>

#include <boost/prometheus/detail/accept_negotiation.hpp>
#include <boost/prometheus/detail/ssl_traits.hpp>
#include <boost/prometheus/detail/static_allocator.hpp>
#include <boost/prometheus/detail/string_buffer.hpp>

#include <boost/assert.hpp>

#include <boost/beast/http.hpp>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/use_awaitable.hpp>

#include <coroutine>
#include <tuple>
#include <type_traits>
#include <utility>

namespace boost::prometheus::detail {

namespace beast = boost::beast;
namespace http  = beast::http;
namespace asio  = boost::asio;
using tcp       = asio::ip::tcp;

template <
    typename SocketType,
    typename ExposerType,
    typename GzipPolicy,
    typename ParseBufferSize,
    typename HeaderLimitSize,
    typename AuthorizationPolicy,
    typename StaticRegistry>
class exposer_session
{
    static constexpr std::size_t static_buffer_size = ParseBufferSize::value;
    using alloc_t = static_allocator<char, static_buffer_size>;

    using response_type = http::response<http::vector_body<char>, http::basic_fields<alloc_t>>;

    using gzip_buffer_type = std::conditional_t<
        GzipPolicy::enabled,
        typename response_type::body_type::value_type,
        std::tuple<>>;

    // gzip compression threshold
    static constexpr std::size_t gzip_min_size = 1024;

    static constexpr bool has_auth = !std::is_void_v<AuthorizationPolicy>;
    static constexpr bool has_static_registry = !std::is_void_v<StaticRegistry>;

    SocketType socket_;
    boost::beast::flat_static_buffer<static_buffer_size> buffer_;
    allocator_buffer<static_buffer_size> alloc_buffer_;
    alloc_t alloc_;

    ExposerType* exposer_;
    response_type response_;
    // Buffer to store the gzip result to.
    [[no_unique_address]]
    gzip_buffer_type gzip_buffer_;

    void init()
    {
        BOOST_ASSERT(exposer_ != nullptr);
        response_.body().reserve(4096);
    }

    constexpr bool authorize([[maybe_unused]] const auto& request) const
    {
        if constexpr (has_auth == false)
        {
            return true;
        }
        else
        {
            auto it = request.find(http::field::authorization);
            if (it == request.end())
                return false;

            return AuthorizationPolicy::validate(it->value());
        }
    }

    void assign_not_found()
    {
        response_.result(http::status::not_found);
        response_.set(http::field::content_type, "text/plain");
        constexpr std::string_view page_not_found = "Page Not Found";
        response_.body().assign(page_not_found.begin(), page_not_found.end()); 
    }

    void assign_unauthorized()
    {
        response_.result(http::status::unauthorized);
        constexpr auto www_auth = []() consteval {
            if constexpr (std::string_view(AuthorizationPolicy::realm).empty())
                return AuthorizationPolicy::auth_type;
            else
                return AuthorizationPolicy::auth_type +
                    string_buffer(" realm=\"") +
                    AuthorizationPolicy::realm +
                    string_buffer("\"");
        }();
        response_.set(http::field::www_authenticate, std::string_view(www_auth));
        response_.set(http::field::content_type, "text/plain");
        constexpr std::string_view page_not_found = "Unauthorized";
        response_.body().assign(page_not_found.begin(), page_not_found.end());
    }

    void assign_method_not_allowed()
    {
        response_.result(http::status::method_not_allowed);
        response_.set(http::field::content_type, "text/plain");
        response_.set(http::field::allow, "GET");
        constexpr std::string_view method_not_allowed = "Method Not Allowed";
        response_.body().assign(method_not_allowed.begin(), method_not_allowed.end());
    }

    void gzip_response(const auto& request)
    {
        if (response_.body().size() > gzip_min_size)
        {
            auto it = request.find(http::field::accept_encoding);
            if (it != request.end() && it->value().find("gzip") != std::string_view::npos)
            {
                // Compress response.
                bool result = gzip_encode(response_.body(), gzip_buffer_);
                BOOST_ASSERT(result);
                if (result) [[likely]]
                {
                    response_.set(http::field::content_encoding, "gzip");
                    std::swap(response_.body(), gzip_buffer_);
                }
            }
        }
    }

    void serialize_registry(const auto& request)
    {
        response_.result(http::status::ok);
        auto* registry_ptr = exposer_->get_registry();
        // RFC 9110 §5.3: repeated Accept fields are one comma-separated list.
        accept_negotiator negotiator;
        const auto accept_fields = request.equal_range(http::field::accept);
        for (auto it = accept_fields.first; it != accept_fields.second; ++it)
            negotiator.add(it->value());

        const auto format = negotiator.result();

        switch (format)
        {
        case exposition_format::prometheus_proto:
            if constexpr (supported_formats::prometheus_proto)
            {
                response_.set(http::field::content_type, format::prometheus_proto::content_type);
                if constexpr (has_static_registry)
                {
                    serialize<format::prometheus_proto, typename StaticRegistry::type>(response_.body());
                }
                if (registry_ptr)
                {
                    serialize<format::prometheus_proto>(*registry_ptr, response_.body());
                }
            }
            return;
        case exposition_format::openmetrics_1_0:
            {
                response_.set(http::field::content_type, format::openmetrics_1_0::content_type);
                if constexpr (has_static_registry)
                {
                    serialize<format::openmetrics_1_0, typename StaticRegistry::type, false>(response_.body());
                }
                if (registry_ptr)
                {
                    serialize<format::openmetrics_1_0>(*registry_ptr, response_.body());
                }
                else
                {
                    constexpr std::string_view eof = "# EOF\n";
                    format::append(eof, response_.body());
                }
            }
            return;
        case exposition_format::prometheus_0_0_4:
        default:
            {
                response_.set(http::field::content_type, format::prometheus_0_0_4::content_type);
                if constexpr (has_static_registry)
                {
                    serialize<format::prometheus_0_0_4, typename StaticRegistry::type>(response_.body());
                }
                if (registry_ptr)
                {
                    serialize<format::prometheus_0_0_4>(*registry_ptr, response_.body());
                }
            }
            return;
        }
    }

public:

    explicit exposer_session(SocketType&& socket, ExposerType& exposer)
    : socket_(std::move(socket)),
    alloc_(alloc_buffer_),
    exposer_(&exposer),
    response_(
        std::piecewise_construct,
        std::make_tuple(),
        std::make_tuple(alloc_)
    )
    {
        init();
    }

    exposer_session(const exposer_session&)            = delete;
    exposer_session& operator=(const exposer_session&) = delete;
    exposer_session(exposer_session&&)                 = delete;
    exposer_session& operator=(exposer_session&&)      = delete;

    asio::awaitable<void> run()
    {
        beast::error_code ec;
        if constexpr (is_ssl_stream<SocketType>::value)
        {
            // SSL handshake.
            co_await socket_.async_handshake(
                boost::asio::ssl::stream_base::server,
                boost::asio::redirect_error(boost::asio::use_awaitable, ec));
            if (ec) co_return;
        }

        while (true)
        {
            // Clear everything.
            response_.clear();
            response_.body().clear();
            alloc_buffer_.reset();
            buffer_.clear();

            http::request_parser<http::empty_body, alloc_t> parser(
                std::piecewise_construct,
                std::make_tuple(),
                std::make_tuple(alloc_)
            );

            parser.header_limit(HeaderLimitSize::value);
            parser.body_limit(0);

            co_await http::async_read_header(
                socket_, buffer_, parser,
                asio::redirect_error(asio::use_awaitable, ec));

            if (ec) break;

            auto& req = parser.get();
            if (req.target() != exposer_->route())
                assign_not_found();
            else
            {
                bool auth_result = authorize(req);
                bool is_get = req.method() == http::verb::get;
                if (auth_result == false)
                {
                    if constexpr (has_auth)
                    {
                        if constexpr (AuthorizationPolicy::return_not_found)
                            assign_not_found();
                        else
                            assign_unauthorized();
                    }
                }
                else if (is_get == false)
                {
                    assign_method_not_allowed();
                }
                else
                {
                    serialize_registry(req);
                    if constexpr (GzipPolicy::enabled)
                        gzip_response(req);
                }
            }

            // Prevent caches from serving mismatched content types or encodings.
            response_.set(http::field::vary, "Accept, Accept-Encoding");
            response_.version(req.version());
            response_.keep_alive(req.keep_alive());
            response_.prepare_payload();

            co_await http::async_write(
                socket_, response_,
                asio::redirect_error(asio::use_awaitable, ec));

            if constexpr (GzipPolicy::enabled)
            {
                if (gzip_buffer_.size() > 0)
                {
                    // Swap buffers back.
                    std::swap(response_.body(), gzip_buffer_);
                    gzip_buffer_.clear();
                }
            }

            if (ec || !response_.keep_alive()) break;
        }

        if constexpr (is_ssl_stream<SocketType>::value)
        {
            // Shutdown SSL stream.
            co_await socket_.async_shutdown(
                boost::asio::redirect_error(boost::asio::use_awaitable, ec));
        }
        else
        {
            // Shutdown regular TCP stream.
            socket_.shutdown(tcp::socket::shutdown_send, ec);
        }
    }
};

} // namespace boost::prometheus::detail

#endif
