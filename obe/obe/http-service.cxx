// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/http-service.hxx>

#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <obe/auth-service.hxx>
#include <obe/social-service.hxx>
#include <obe/matchmaking-service.hxx>

using namespace std;

namespace obe
{
  static http_response
  plain (http::status s, string b)
  {
    http_response r;
    r.status = s;
    r.content_type = "text/plain";
    r.body = move (b);
    r.body += '\n';
    return r;
  }

  static http_response
  method_not_allowed (const char* allow)
  {
    http_response r (plain (http::status::method_not_allowed,
                            "method not allowed"));
    r.fields.emplace_back ("Allow", allow);
    return r;
  }

  // The number of players online, playing (that is, in the advertised
  // sessions), and playing each playlist:
  //
  // {"online":<n>,"playing":<n>,"playlists":{"<playlist>":<n>,...}}
  //
  static http_response
  handle_population (const service_state& st)
  {
    namespace json = boost::json;

    population p (count_population (st.matchmaking));

    json::object ls;
    for (const auto& l: p.playlists)
      ls[to_string (l.first)] = l.second;

    json::object o;
    o["online"] = st.users.size ();
    o["playing"] = p.players;
    o["playlists"] = move (ls);

    http_response r;
    r.content_type = "application/json";
    r.body = json::serialize (o);
    return r;
  }

  optional<http_response>
  handle_request (service_state& st,
                  connection& c,
                  const http_request& rq,
                  timestamp now)
  {
    // The path, without the query.
    //
    string_view t (rq.target ().data (), rq.target ().size ());
    string_view p (t.substr (0, t.find ('?')));

    if (p == "/auth/")
    {
      if (rq.method () != http::verb::post)
        return method_not_allowed ("POST");

      return handle_auth (st, rq, now);
    }

    if (p == "/v1/population")
    {
      if (rq.method () != http::verb::get)
        return method_not_allowed ("GET");

      return handle_population (st);
    }

    if (social_path (p))
      return handle_social (st, c, rq, p, now);

    return plain (http::status::not_found, "not found");
  }
}
