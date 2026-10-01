// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/auth.hxx>

#include <strings.h> // strcasecmp()

#include <boost/json/value.hpp>

using namespace std;

namespace json = boost::json;

namespace obe
{
  optional<string>
  session_token (const web::name_values& cs)
  {
    for (const web::name_value& c: cs)
    {
      if (c.name == session_cookie && c.value)
        return *c.value;
    }

    return nullopt;
  }

  optional<string>
  header (const web::name_values& hs, const char* n)
  {
    for (const web::name_value& h: hs)
    {
      if (strcasecmp (h.name.c_str (), n) == 0)
        return h.value ? *h.value : string ();
    }

    return nullopt;
  }

  // Return the ASCII lower case version of the string.
  //
  static string
  lower (string s)
  {
    for (char& c: s)
    {
      if (c >= 'A' && c <= 'Z')
        c = static_cast<char> (c - 'A' + 'a');
    }

    return s;
  }

  bool
  same_origin (const web::name_values& hs)
  {
    if (optional<string> s = header (hs, "Sec-Fetch-Site"))
      return lower (*s) == "same-origin";

    if (optional<string> o = header (hs, "Origin"))
    {
      // The origin is <scheme>://<host>[:<port>] (or null, for an opaque
      // origin, which never matches).
      //
      size_t p (o->find ("://"));
      optional<string> h (header (hs, "Host"));

      return p != string::npos && h && !h->empty () &&
             lower (o->substr (p + 3)) == lower (*h);
    }

    return true;
  }

  string
  sanitize (string_view s)
  {
    string r (s);

    for (char& c: r)
    {
      unsigned char u (static_cast<unsigned char> (c));
      if (u < 0x20 || u == 0x7f)
        c = '?';
    }

    return r;
  }

  json::object
  session_json (const session_info& s)
  {
    json::object o;
    o["email"] = s.email;
    o["created"] = s.created;
    o["expires"] = s.expires;
    o["verified"] = s.verified;

    if (!s.verified)
      o["second_factor"] = s.factor == second_factor::enroll ? "enroll"
                                                             : "verify";
    return o;
  }
}
