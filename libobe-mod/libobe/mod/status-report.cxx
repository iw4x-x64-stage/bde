// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/status-report.hxx>

#include <ostream>

using namespace std;

namespace obe
{
  bool
  status_online (const status& s, timestamp now) noexcept
  {
    // Note that a heartbeat from the future (the system clock went back)
    // counts as current.
    //
    return s.pid != 0 && now - s.updated <= status_timeout;
  }

  // Write the string as a JSON string literal.
  //
  static void
  serialize_string (ostream& o, string_view s)
  {
    static const char hex[] = "0123456789abcdef";

    o << '"';

    for (char c: s)
    {
      switch (c)
      {
      case '"':  o << "\\\""; break;
      case '\\': o << "\\\\"; break;
      case '\n': o << "\\n";  break;
      case '\r': o << "\\r";  break;
      case '\t': o << "\\t";  break;
      default:
        {
          unsigned char u (static_cast<unsigned char> (c));

          if (u < 0x20)
            o << "\\u00" << hex[u >> 4] << hex[u & 0xf];
          else
            o << c;
        }
      }
    }

    o << '"';
  }

  static inline int64_t
  seconds (duration d) noexcept
  {
    return chrono::duration_cast<chrono::seconds> (d).count ();
  }

  static inline int64_t
  microseconds (chrono::nanoseconds d) noexcept
  {
    return chrono::duration_cast<chrono::microseconds> (d).count ();
  }

  void
  serialize_status_report (ostream& o,
                           const optional<status>& s,
                           timestamp now)
  {
    o << "{\"online\":";

    if (!s)
      o << "false";
    else if (status_online (*s, now))
    {
      o << "true,\"version\":";
      serialize_string (o, s->version);

      // Clamp the uptime since the system clock may have gone back since
      // the server started.
      //
      duration u (now > s->started ? now - s->started : duration::zero ());

      o << ",\"started\":" << seconds (s->started.time_since_epoch ())
        << ",\"uptime\":" << seconds (u)
        << ",\"players\":" << s->players
        << ",\"connections\":" << s->connections
        << ",\"loop\":{\"busy\":" << microseconds (s->loop_busy)
        << ",\"max\":" << microseconds (s->loop_max)
        << ",\"handler\":" << microseconds (s->handler_max) << '}';
    }
    else
    {
      o << "false,\"version\":";
      serialize_string (o, s->version);
      o << ",\"updated\":" << seconds (s->updated.time_since_epoch ());
    }

    o << '}';
  }
}
