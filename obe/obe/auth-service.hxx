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
  // identity comes in the Authorization header, which is either the ticket
  // issued to an account (see account-service.hxx), which identifies the
  // account:
  //
  // IW4x2.0 ticket=<ticket>
  //
  // Or the identity the client makes up for itself, which IW4x sets to:
  //
  // IW4x1.0 xuid=<user id in hex>;gamertag=<username>
  //
  // Or, with the newer clients, with a space instead of the semicolon. A
  // username longer than max_username_size is cut short. Such an identity
  // is refused if its user id is an account's (see account_user_id()) or
  // the server requires accounts (see the --require-accounts option).
  //
  // The service replies with a JSON object that contains the reply task
  // (45), the code (700 for success), and, if successful, the IV seed
  // echoed, the ticket and proof (see auth.hxx) in base64, and some extra
  // data the client insists on. Otherwise, it contains the message that
  // describes the error. Note that the reply is 200 (OK) either way, since
  // the client only looks at the code if it is.
  //
  // Note also that the reply body is sent auth_body_delay after its head,
  // because of a quirk of the client, which only sees the reply status if
  // the body arrives separately. Its HTTP worker (bdHTTPWorker, over
  // asynchronous WinHTTP) queries the status in one place only: the
  // WINHTTP_CALLBACK_STATUS_RECEIVING_RESPONSE callback (see the status
  // callback around 0x1403779BA), which WinHTTP makes before each network
  // read. Before the first read the head is yet to be parsed and the query
  // fails (the client logs "Unable to retrieve HTTP Status Code" with
  // 0x80072EF3, ERROR_WINHTTP_INCORRECT_HANDLE_STATE, which is harmless).
  // It only succeeds if WinHTTP reads again after the head, that is, if the
  // body has not arrived with it. Otherwise, the status remains 0 and the
  // client fails the authentication ("Auth task failed with HTTP code
  // [0]") and never gets past connecting. With a distant server the body
  // usually arrives later anyway, which is why this goes unnoticed until
  // the server is close (for example, on the same machine).
  //
  http_response
  handle_auth (service_state&, const http_request&, timestamp now);

  // How long after its head the auth reply body is sent. Long enough for
  // the client to read the head on its own even when busy or far.
  //
  constexpr std::chrono::milliseconds auth_body_delay {50};

  struct identity
  {
    uint64_t user_id;
    string   username;
  };

  // Return the ticket from the Authorization header value, if it is one
  // (see above).
  //
  optional<string_view>
  parse_ticket (string_view);

  // Parse the identity from the Authorization header value, returning
  // nullopt if it is invalid.
  //
  optional<identity>
  parse_identity (string_view);
}

#endif // OBE_AUTH_SERVICE_HXX
