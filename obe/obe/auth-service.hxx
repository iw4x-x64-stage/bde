// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_AUTH_SERVICE_HXX
#define OBE_AUTH_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>

namespace obe
{
  // The auth service (POST /auth/).
  //
  // The client requests the authentication task with a JSON object that
  // contains the task (44), title id, and IV seed, all as strings. Its
  // identity comes in the Authorization header, which IW4x sets to:
  //
  // IW4x1.0 xuid=<user id in hex>;gamertag=<username>
  //
  // Or, with the newer clients, with a space instead of the semicolon. A
  // username longer than max_username_size is cut short.
  //
  // The service replies with a JSON object that contains the reply task
  // (45), the code (700 for success), and, if successful, the IV seed
  // echoed, the ticket and proof (see auth.hxx) in base64, and some extra
  // data the client insists on. Otherwise, it contains the message that
  // describes the error. Note that the reply is 200 (OK) either way, since
  // the client only looks at the code if it is.
  //
  http_response
  handle_auth (service_state&, const http_request&, timestamp now);

  struct identity
  {
    uint64_t user_id;
    string   username;
  };

  // Parse the identity from the Authorization header value, returning
  // nullopt if it is invalid.
  //
  optional<identity>
  parse_identity (string_view);
}

#endif // OBE_AUTH_SERVICE_HXX
