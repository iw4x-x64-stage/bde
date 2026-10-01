// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_ACCOUNT_SERVICE_HXX
#define OBE_ACCOUNT_SERVICE_HXX

#include <unordered_map>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/dns.hxx>
#include <libobe/email.hxx>
#include <libobe/account.hxx>

#include <obe/http.hxx>
#include <obe/throttle.hxx>

namespace obe
{
  struct service_state;

  // The account service (see account.hxx), which the game's sign-up and
  // sign-in forms use.
  //
  // It is served on its own listener, which is only meant to be reached
  // through a reverse proxy that terminates TLS (see the --account-*
  // options), since the requests carry passwords and session tokens. The
  // proxy is expected to add the client's address as the last entry of the
  // X-Forwarded-For header, which is only trusted from a loopback peer.
  //
  // The requests and responses are JSON objects. A session is presented as
  // Authorization: Bearer <token>. The account is returned as:
  //
  // {"id":"<id>","xuid":"<xuid>","username":"<name>","email":"<email>",
  //  "created":<t>}
  //
  // Where the id is decimal and the xuid hexadecimal (see api.hxx in
  // libobe-mod for why they are strings). The services are:
  //
  // POST /v1/account/signup {"email","username","password"}
  //   Mail a code to the address to confirm the sign-up with. 202 (Accepted)
  //   with {} even if the address has an account (which is mailed that
  //   instead), so that the response does not tell who has one.
  //
  // POST /v1/account/verify {"email","code"}
  //   Create the account and sign in. 201 (Created) with
  //   {"account":{...},"token":"<token>","expires":<t>}.
  //
  // POST /v1/account/signin {"login","password"}
  //   Sign in with the email address or username. 200 with the same as
  //   above.
  //
  // POST /v1/account/signout (session)
  //   End the session. 204 (No Content).
  //
  // GET /v1/account (session)
  //   200 with the account.
  //
  // POST /v1/account/ticket (session)
  //   Issue a ticket for the game to authenticate with (see auth-service),
  //   which can be used once, within a minute. 200 with
  //   {"ticket":"<ticket>","expires":<t>}.
  //
  // POST /v1/account/password/forgot {"email"}
  //   Mail a code to reset the password with, if the address has an
  //   account. 202 (Accepted) with {} either way.
  //
  // POST /v1/account/password/reset {"email","code","password"}
  //   Set the new password, ending all the sessions, and sign in. 200 with
  //   the same as signin.
  //
  // POST /v1/account/password (session) {"password","new_password"}
  //   Change the password, ending the other sessions. 204 (No Content).
  //
  // The errors come with {"code":"<code>","error":"<description>"}, where
  // the code is one of:
  //
  // 400 invalid_request       The request is malformed.
  // 400 invalid_code          The code is wrong, has expired, or has been
  //                           tried too often.
  // 401 invalid_credentials   The login or password is wrong.
  // 401 unauthorized          There is no (such) session.
  // 404 not_found             No such service.
  // 405 method_not_allowed
  // 409 username_taken
  // 409 email_taken           (When verifying, if taken since.)
  // 422 invalid_email
  // 422 disposable_email      The address is of a disposable mail service.
  // 422 undeliverable_email   The domain does not receive mail.
  // 422 invalid_username
  // 422 invalid_password
  // 429 throttled             Too many requests (with Retry-After).
  // 500 internal_error
  // 503 unavailable           The server is too busy (with Retry-After).
  //

  // An issued ticket (see above), by the SHA-256 hash of the ticket.
  //
  struct account_ticket
  {
    uint64_t user_id;
    string   username;
    int64_t  expires;
  };

  struct account_state
  {
    account_policy  policy;
    disposable_mail disposable;
    throttle_table  throttles;

    std::unordered_map<string, account_ticket> tickets;

    // Whether the game may only authenticate with an account (see
    // auth-service.hxx).
    //
    bool required = false;

    // How to look up a domain's mail hosts (replaced for testing). Note
    // that it is called on the worker threads.
    //
    std::function<mx_lookup (const string&)> lookup_mail_hosts = &lookup_mx;
  };

  const int64_t ticket_lifetime = 60;

  // Handle the request received on the account listener. Return nullopt if
  // the response is deferred (see defer()).
  //
  optional<http_response>
  handle_account_request (service_state&,
                          connection&,
                          const http_request&,
                          timestamp now);

  // Redeem the ticket, which is used up, returning the account it was
  // issued for or nullopt if there is no such ticket (or it has expired).
  //
  optional<account_ticket>
  redeem_ticket (account_state&, string_view ticket, int64_t now);

  // Forget the expired tickets and throttling windows and remove the ended
  // sessions and codes from the database. Call it periodically.
  //
  void
  prune_account_state (service_state&, int64_t now);
}

#endif // OBE_ACCOUNT_SERVICE_HXX
