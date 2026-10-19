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

  static bool
  expects_continue (const http_request& r)
  {
    auto i (r.find (http::field::expect));
    return i != r.end () &&
           boost::beast::iequals (i->value (), "100-continue");
  }

  static void
  append_continue (connection& c)
  {
    append (c.out, "HTTP/1.1 100 Continue\r\n\r\n");
  }

  // Respond with the refusal of the streamed request and discard the rest
  // of its body or, if there is too much of it, close the connection.
  //
  static void
  refuse (connection& c, http_state& s, const http_response& r)
  {
    s.sink.reset ();

    bool d (s.keep_alive && s.remaining <= max_http_discard_size);
    append_response (c, r, d);

    if (d)
      s.discarding = true;
    else
      s.reset ();
  }

  optional<http_request>
  next_request (connection& c, http_state& s, const http_body_router& route)
  {
    for (;;)
    {
      // Ignore what arrives after the response that closes the connection.
      //
      if (c.closing)
        return nullopt;

      size_t n (c.in.size () - c.in_begin);

      // Stream the body to the sink (or discard it), responding once it is
      // all here (unless refused already).
      //
      if (s.sink != nullptr || s.discarding)
      {
        size_t k (static_cast<size_t> (min<uint64_t> (n, s.remaining)));
        const uint8_t* d (c.in.data () + c.in_begin);

        c.in_begin += k;
        s.remaining -= k;

        if (k != 0 && s.sink != nullptr)
        {
          if (optional<http_response> r = s.sink->write (d, k))
          {
            refuse (c, s, *r);
            continue;
          }
        }

        if (s.remaining != 0)
          return nullopt;

        if (s.sink != nullptr)
        {
          http_response r (s.sink->finish ());
          bool ka (s.keep_alive);

          s.reset ();
          append_response (c, r, ka);
        }
        else
          s.reset ();

        continue;
      }

      if (!s.parser)
      {
        // Parse the header first, to decide how to receive the body.
        //
        s.parser.emplace ();
        s.parser->header_limit (static_cast<uint32_t> (max_http_header_size));
        s.parser->body_limit (boost::none); // See below.
        s.parser->eager (false);
        s.continued = false;
        s.routed = false;
      }

      http_parser& p (*s.parser);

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

      if (p.is_header_done () && !s.routed)
      {
        s.routed = true;

        http_body_handling h (route (p.get ()));

        if (!holds_alternative<monostate> (h))
        {
          const http_request& r (p.get ());

          optional<uint64_t> l;
          if (auto x = p.content_length ())
            l = *x;
          bool ka (r.keep_alive ());
          bool ec (expects_continue (r));

          s.parser.reset ();

          if (!l)
          {
            http_response x;
            x.status = http::status::length_required;
            x.content_type = "text/plain";
            x.body = "length required\n";

            append_response (c, x, false /* keep_alive */);
            return nullopt;
          }

          s.remaining = *l;
          s.keep_alive = ka;

          if (auto* x = get_if<http_response> (&h))
          {
            // The client that waits for our go-ahead before sending the
            // body may or may not send it once refused, so what follows
            // cannot be made sense of.
            //
            if (ec)
              s.keep_alive = false;

            refuse (c, s, *x);
            continue;
          }

          s.sink = move (get<unique_ptr<http_body_sink>> (h));

          // The client that waits for our go-ahead before sending the body
          // gets it.
          //
          if (ec && s.remaining != 0)
            append_continue (c);

          continue;
        }

        // Collect the body. Note that the parser only checks the length
        // given upfront against the limit as it parses the header (and it
        // was not to be checked then).
        //
        if (auto l = p.content_length (); l && *l > max_http_body_size)
        {
          s.parser.reset ();

          http_response x;
          x.status = http::status::payload_too_large;
          x.content_type = "text/plain";
          x.body = "request too large\n";

          append_response (c, x, false /* keep_alive */);
          return nullopt;
        }

        p.body_limit (max_http_body_size);
        p.eager (true);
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
      if (p.is_header_done () && !s.continued && expects_continue (p.get ()))
      {
        append_continue (c);
        s.continued = true;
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
      append (o, "Connection: close\r\n");

    append (o, "\r\n");

    if (r.body_delay.count () != 0 && !r.body.empty ())
    {
      c.held.assign (r.body.begin (), r.body.end ());
      c.held_until = steady_clock::now () + r.body_delay;
      c.held_closing = !keep_alive;
      c.waiting = true;
      return;
    }

    append (o, r.body);

    if (!keep_alive)
      c.closing = true;
  }

  void
  release_body (connection& c)
  {
    c.out.insert (c.out.end (), c.held.begin (), c.held.end ());
    c.held.clear ();
    c.waiting = false;

    if (c.held_closing)
      c.closing = true;
  }

  string
  client_address (const connection& c, const http_request& rq)
  {
    if (c.loopback)
    {
      auto i (rq.find ("X-Forwarded-For"));
      if (i != rq.end ())
      {
        string_view v (i->value ().data (), i->value ().size ());
        size_t p (v.rfind (','));
        v = p != string_view::npos ? v.substr (p + 1) : v;

        while (!v.empty () && v.front () == ' ') v.remove_prefix (1);
        while (!v.empty () && v.back () == ' ') v.remove_suffix (1);

        if (!v.empty () && v.size () <= 64)
          return string (v);
      }
    }

    return c.host;
  }
}
