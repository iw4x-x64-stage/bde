// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/http.hxx>

#include <time.h> // time(), gmtime_r(), strftime()

#include <boost/asio/buffer.hpp>
#include <boost/beast/core/string.hpp> // iequals()
#include <boost/beast/http/error.hpp>
#include <boost/beast/http/status.hpp>
#include <boost/beast/http/field.hpp>

using namespace std;

namespace obe
{
  static inline void
  append (vector<uint8_t>& o, string_view s)
  {
    o.insert (o.end (), s.begin (), s.end ());
  }

  optional<http_request>
  next_request (connection& c, http_state& s)
  {
    for (;;)
    {
      // Ignore what arrives after the response that closes the connection.
      //
      if (c.closing)
        return nullopt;

      if (!s.parser)
      {
        s.parser.emplace ();
        s.parser->header_limit (static_cast<uint32_t> (max_http_header_size));
        s.parser->body_limit (max_http_body_size);
        s.parser->eager (true);
        s.continued = false;
      }

      http_parser& p (*s.parser);

      size_t n (c.in.size () - c.in_begin);
      if (n == 0)
        return nullopt;

      boost::system::error_code e;
      size_t k (p.put (boost::asio::buffer (c.in.data () + c.in_begin, n), e));
      c.in_begin += k;

      if (e && e != http::error::need_more)
      {
        s.parser.reset ();

        http_response r;
        r.status = http::status::bad_request;
        r.content_type = "text/plain";
        r.body = e.message ();
        r.body += '\n';

        append_response (c, r, false /* keep_alive */);
        return nullopt;
      }

      if (p.is_done ())
      {
        http_request r (p.release ());
        s.parser.reset ();
        return r;
      }

      // Parse on while there is data left and progress is made (for
      // example, the header is parsed and the body is next).
      //
      if (k != 0 && c.in_begin != c.in.size ())
        continue;

      // Waiting for more data. Tell the client that waits for our
      // go-ahead before sending the body to send it.
      //
      if (p.is_header_done () && !s.continued)
      {
        const http_request& r (p.get ());
        auto i (r.find (http::field::expect));

        if (i != r.end () && boost::beast::iequals (i->value (),
                                                    "100-continue"))
        {
          append (c.out, "HTTP/1.1 100 Continue\r\n\r\n");
          s.continued = true;
        }
      }

      return nullopt;
    }
  }

  void
  append_response (connection& c, const http_response& r, bool keep_alive)
  {
    vector<uint8_t>& o (c.out);

    unsigned s (static_cast<unsigned> (r.status));

    append (o, "HTTP/1.1 ");
    append (o, to_string (s));
    append (o, " ");
    append (o, http::obsolete_reason (r.status));
    append (o, "\r\n");

    // The origin server with a clock must say when it responded.
    //
    {
      char b[64];
      time_t t (time (nullptr));
      tm u;
      gmtime_r (&t, &u);
      size_t n (strftime (b, sizeof (b), "%a, %d %b %Y %H:%M:%S GMT", &u));

      append (o, "Date: ");
      append (o, string_view (b, n));
      append (o, "\r\n");
    }

    if (!r.content_type.empty ())
    {
      append (o, "Content-Type: ");
      append (o, r.content_type);
      append (o, "\r\n");
    }

    for (const auto& f: r.fields)
    {
      append (o, f.first);
      append (o, ": ");
      append (o, f.second);
      append (o, "\r\n");
    }

    append (o, "Content-Length: ");
    append (o, to_string (r.body.size ()));
    append (o, "\r\n");

    if (!keep_alive)
    {
      append (o, "Connection: close\r\n");
      c.closing = true;
    }

    append (o, "\r\n");
    append (o, r.body);
  }
}
