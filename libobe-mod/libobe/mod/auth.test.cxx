// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <boost/json/serialize.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/mod/auth.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

using web::name_values;

namespace json = boost::json;

static bool
same (const name_values& hs)
{
  return same_origin (hs);
}

int
main ()
{
  // Session token.
  //
  {
    assert (!session_token ({}));
    assert (!session_token ({{"obe-session", string ("x")}}));
    assert (!session_token ({{session_cookie, nullopt}}));

    optional<string> t (session_token ({{"other", string ("y")},
                                        {session_cookie, string ("x")}}));
    assert (t && *t == "x");
  }

  // Header lookup, regardless of the case.
  //
  {
    name_values hs {{"Content-Type", string ("text/plain")},
                    {"X-Empty", nullopt}};

    assert (header (hs, "content-type") == "text/plain");
    assert (header (hs, "X-Empty") == "");
    assert (!header (hs, "Origin"));
  }

  // Same origin.
  //
  {
    // The fetch metadata is trusted, regardless of the origin.
    //
    assert (same ({{"Sec-Fetch-Site", string ("same-origin")}}));
    assert (same ({{"sec-fetch-site", string ("Same-Origin")}}));
    assert (!same ({{"Sec-Fetch-Site", string ("same-site")}}));
    assert (!same ({{"Sec-Fetch-Site", string ("cross-site")}}));
    assert (!same ({{"Sec-Fetch-Site", string ("none")}}));
    assert (!same ({{"Sec-Fetch-Site", string ("cross-site")},
                    {"Origin", string ("https://obe.example.org")},
                    {"Host", string ("obe.example.org")}}));

    // Otherwise, the origin must match the host.
    //
    assert (same ({{"Origin", string ("https://obe.example.org")},
                   {"Host", string ("obe.example.org")}}));
    assert (same ({{"Origin", string ("https://OBE.example.org:8080")},
                   {"Host", string ("obe.example.org:8080")}}));
    assert (!same ({{"Origin", string ("https://evil.example.org")},
                    {"Host", string ("obe.example.org")}}));
    assert (!same ({{"Origin", string ("https://obe.example.org:8080")},
                    {"Host", string ("obe.example.org")}}));
    assert (!same ({{"Origin", string ("https://obe.example.org.evil")},
                    {"Host", string ("obe.example.org")}}));
    assert (!same ({{"Origin", string ("null")},
                    {"Host", string ("obe.example.org")}}));
    assert (!same ({{"Origin", string ("https://obe.example.org")}}));
    assert (!same ({{"Origin", string ("https://")},
                    {"Host", string ("")}}));

    // And neither is from a non-browser client.
    //
    assert (same ({{"Host", string ("obe.example.org")}}));
  }

  // Sanitizing.
  //
  {
    assert (sanitize ("alice@example.org") == "alice@example.org");
    assert (sanitize ("a\nb\rc\td\x7f") == "a?b?c?d?");
    assert (sanitize ("caf\xc3\xa9") == "caf\xc3\xa9");
  }

  // Session.
  //
  {
    auto str = [] (const session_info& s)
    {
      return json::serialize (session_json (s));
    };

    assert (str (session_info {"alice@example.org", 10, 86410,
                               true, second_factor::verify}) ==
            "{\"email\":\"alice@example.org\",\"created\":10,"
            "\"expires\":86410,\"verified\":true}");

    assert (str (session_info {"alice@example.org", 10, 310,
                               false, second_factor::enroll}) ==
            "{\"email\":\"alice@example.org\",\"created\":10,"
            "\"expires\":310,\"verified\":false,"
            "\"second_factor\":\"enroll\"}");

    assert (str (session_info {"alice@example.org", 10, 310,
                               false, second_factor::verify}) ==
            "{\"email\":\"alice@example.org\",\"created\":10,"
            "\"expires\":310,\"verified\":false,"
            "\"second_factor\":\"verify\"}");
  }
}
