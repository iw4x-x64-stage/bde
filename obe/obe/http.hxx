// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_HTTP_HXX
#define OBE_HTTP_HXX

#include <boost/beast/http/parser.hpp>
#include <boost/beast/http/message.hpp>
#include <boost/beast/http/string_body.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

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

  // The state of the request being received.
  //
  struct http_state
  {
    optional<http_parser> parser;
    bool                  continued = false; // Sent 100 Continue.
  };

  struct http_response
  {
    http::status status = http::status::ok;
    string       content_type;
    string       body;

    // Additional header fields, as names and values.
    //
    vector<pair<string, string>> fields;
  };

  // Return the next complete request received on the connection or nullopt
  // if there is none yet.
  //
  // If the request is invalid (for example, malformed or too large), then
  // respond with 400 (Bad Request) and mark the connection as closing, since
  // the rest of what it sends cannot be made sense of.
  //
  optional<http_request>
  next_request (connection&, http_state&);

  // Append the response to the connection output. If the connection is not
  // to be kept alive, then say so and mark the connection as closing.
  //
  void
  append_response (connection&, const http_response&, bool keep_alive);
}

#endif // OBE_HTTP_HXX
