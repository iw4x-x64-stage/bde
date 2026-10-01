// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_AUTH_HXX
#define LIBOBE_MOD_AUTH_HXX

#include <boost/json/object.hpp>

#include <libobe/web/server/module.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/access-control.hxx>

namespace obe
{
  // The dashboard authentication.
  //
  // The functions below are the parts of the authentication handler (see
  // mod-auth.hxx) that do not need the web server, for them to be tested on
  // their own.

  // The cookie that carries the session token.
  //
  // The __Host- prefix makes the browser only accept it if it is Secure,
  // for the path /, and without a domain, so that it cannot be set by a
  // sibling domain or over plain HTTP. It is also HttpOnly, so that no
  // script (an injected one included) can read it, and SameSite=Strict, so
  // that the browser never sends it with a request another site initiates.
  //
  const char* const session_cookie = "__Host-obe-session";

  // Return the session token from the request cookies, if any.
  //
  optional<string>
  session_token (const web::name_values& cookies);

  // Return true if the request headers show that the request comes from a
  // page of the same origin, or do not show where it comes from. This is
  // the cross-site request forgery protection of the requests that change
  // the state (such as the login), on top of the SameSite cookie.
  //
  // The fetch metadata (Sec-Fetch-Site) is trusted if present, which it is
  // in all the current browsers. Otherwise, the origin (Origin) must match
  // the host (Host) the request is sent to, if present. The requests with
  // neither do not come from a browser (or come from a very old one, which
  // still won't send the SameSite cookie with another site's request).
  //
  bool
  same_origin (const web::name_values& headers);

  // Return the header value, if any, matching the name regardless of the
  // case.
  //
  optional<string>
  header (const web::name_values& headers, const char* name);

  // Replace the control characters in the text, which comes from the
  // client, with '?', for it to be logged safely.
  //
  string
  sanitize (string_view);

  // Return the session as a JSON object:
  //
  // {"email":"<email>","created":<t>,"expires":<t>,"verified":<b>,
  //  "second_factor":"verify|enroll"}
  //
  // The second factor is only present if the session is unverified.
  //
  boost::json::object
  session_json (const session_info&);
}

#endif // LIBOBE_MOD_AUTH_HXX
