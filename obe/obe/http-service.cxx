// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/http-service.hxx>

#include <obe/auth-service.hxx>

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

  http_response
  handle_request (service_state& st, const http_request& rq, timestamp now)
  {
    // The path, without the query.
    //
    string_view t (rq.target ().data (), rq.target ().size ());
    string_view p (t.substr (0, t.find ('?')));

    if (p == "/auth/")
    {
      if (rq.method () != http::verb::post)
      {
        http_response r (plain (http::status::method_not_allowed,
                                "method not allowed"));
        r.fields.emplace_back ("Allow", "POST");
        return r;
      }

      return handle_auth (st, rq, now);
    }

    return plain (http::status::not_found, "not found");
  }
}
