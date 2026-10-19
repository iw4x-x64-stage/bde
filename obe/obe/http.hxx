// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_HTTP_HXX
#define OBE_HTTP_HXX

#include <boost/beast/http/parser.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/string_body.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <variant>
#include <functional>

#include <obe/connection.hxx>

namespace obe
{
  namespace http = boost::beast::http;

  // HTTP connections.
  //
  // The requests are parsed with Beast, incrementally as their data
  // arrives, and the responses are written straight into the connection
  // output. Persistent connections (and pipelining) are supported.
  //
  using http_request = http::request<http::string_body>;
  using http_parser  = http::request_parser<http::string_body>;

  // The limits above which a request is rejected. The requests the client
  // sends are small.
  //
  const size_t max_http_header_size = 8 * 1024;
  const size_t max_http_body_size   = 64 * 1024;

  // The most of a refused request body that is received (and discarded) to
  // keep the connection. Above it, the connection is closed instead.
  //
  const uint64_t max_http_discard_size = 64 * 1024 * 1024;

  using http_request_header = http::request_header<>;

  struct http_response
  {
    http::status status = http::status::ok;
    string       content_type;
    string       body;

    // Additional header fields, as names and values.
    //
    vector<pair<string, string>> fields;

    // If not zero, send the body this long after the head, separately (see
    // auth-service.hxx for why). In the meantime, the connection waits and
    // its next requests are not handled.
    //
    std::chrono::milliseconds body_delay {0};
  };

  // A request body that is streamed (for example, to a file) as it arrives
  // rather than collected, which is how the requests too large to hold in
  // memory are received. It is destroyed without finish() being called if
  // the connection closes before the whole body arrives.
  //
  class http_body_sink
  {
  public:
    virtual
    ~http_body_sink () = default;

    // Take the next part of the body. Return the response to refuse the
    // request with (see http_body_handling), or nullopt to go on.
    //
    virtual optional<http_response>
    write (const uint8_t*, size_t) = 0;

    // Complete the (whole) body and return the response.
    //
    virtual http_response
    finish () = 0;
  };

  // How to receive the body of the request with the header: collect it
  // (monostate), stream it to the sink, or refuse the request with the
  // response. The refusal is sent right away and the rest of the body is
  // discarded (see max_http_discard_size). Note that only a body with the
  // length given upfront is streamed; the others are refused with 411
  // (Length Required).
  //
  using http_body_handling =
    std::variant<std::monostate, unique_ptr<http_body_sink>, http_response>;

  using http_body_router =
    std::function<http_body_handling (const http_request_header&)>;

  // The state of the request being received.
  //
  struct http_state
  {
    optional<http_parser> parser;
    bool                  continued = false; // Sent 100 Continue.
    bool                  routed = false;    // Called the body router.

    // The body being streamed to the sink or discarded.
    //
    unique_ptr<http_body_sink> sink;
    bool                       discarding = false;
    uint64_t                   remaining = 0; // Body bytes to come.
    bool                       keep_alive = false;

    // Forget the request, as if nothing was received. Note that the sink,
    // if any, is destroyed without being finished.
    //
    void
    reset () noexcept
    {
      parser.reset ();
      continued = false;
      routed = false;
      sink.reset ();
      discarding = false;
      remaining = 0;
      keep_alive = false;
    }
  };

  // Return the next complete request received on the connection or nullopt
  // if there is none yet. Once the header of a request is received, ask the
  // router how to receive its body. The streamed requests are responded to
  // here and not returned.
  //
  // If the request is invalid (for example, malformed or too large), then
  // respond with 400 (Bad Request) and mark the connection as closing, since
  // the rest of what it sends cannot be made sense of.
  //
  optional<http_request>
  next_request (connection&, http_state&, const http_body_router&);

  // Append the response to the connection output. If the connection is not
  // to be kept alive, then say so and mark the connection as closing.
  //
  // If the body is to be delayed, then hold it back and mark the connection
  // as waiting, for the server to release the body once it is time (see
  // release_body()).
  //
  void
  append_response (connection&, const http_response&, bool keep_alive);

  // Append the held back body to the connection output, marking the
  // connection as no longer waiting (and as closing, if it is not to be
  // kept alive).
  //
  void
  release_body (connection&);

  // Return the client's address: the last entry of X-Forwarded-For if the
  // peer is a local proxy (the only one trusted to set it), and the peer's
  // otherwise.
  //
  string
  client_address (const connection&, const http_request&);
}

#endif // OBE_HTTP_HXX
