// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_ACCESS_CONTROL_HXX
#define LIBOBE_ACCESS_CONTROL_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/password.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // The dashboard access control.
  //
  // The dashboard is only served to the administrators, who log in with
  // their email address and password and so start a session. The session is
  // then identified by its token (which the dashboard module keeps in a
  // cookie) until the administrator logs out or the session ends. The
  // administrators themselves are managed by the operator (see obe's
  // --admin-* options).
  //
  // The functions below work on the access control database (see
  // access.hxx and open_access_database()), which several processes may
  // use at once: each function runs its own transactions and keeps the
  // writing ones short (in particular, it never hashes a password in one).
  // The times are Unix times in seconds.
  //
  // Throw odb::exception if the database fails and crypto_error if the
  // cryptography library does.

  // How long the sessions last: at most the lifetime since the login, and
  // at most the idle timeout since the session was last used.
  //
  // The default lifetime is a day, as with PocketBase's superusers, and the
  // default idle timeout is an hour (note that the dashboard refreshes what
  // it shows, and so uses the session, while it is open).
  //
  struct session_policy
  {
    int64_t lifetime = 86400;
    int64_t idle = 3600;
  };

  // How the failed logins are throttled: once there are this many failures
  // for an email address or a client IP address within the window (which
  // starts with the first failure), the logins for it are refused until the
  // window ends, whether the credentials are right or not.
  //
  // The email limit stops guessing one administrator's password and the
  // address limit, which is higher since several administrators may share
  // an address, stops trying one password against many addresses.
  //
  struct login_policy
  {
    int64_t  window = 900;
    uint32_t max_email_failures = 5;
    uint32_t max_address_failures = 20;
  };

  // Return the reason the email address is unacceptable for an
  // administrator (for example, "invalid email address") or nullopt if it is
  // acceptable.
  //
  // This is a sanity check rather than a validation of RFC 5322: the address
  // is at most 254 characters long, has no whitespace or control
  // characters, and has a non-empty local part and domain on the sides of
  // its only '@'.
  //
  LIBOBE_SYMEXPORT optional<string>
  email_problem (string_view);

  // Administrators.
  //

  // Add the administrator with the password hash (see password.hxx),
  // returning false if there is one with this email address already.
  //
  LIBOBE_SYMEXPORT bool
  add_administrator (database&,
                     const string& email,
                     const string& password_hash,
                     int64_t now);

  // Change the administrator's password hash and end their sessions,
  // returning false if there is no such administrator.
  //
  LIBOBE_SYMEXPORT bool
  change_administrator_password (database&,
                                 const string& email,
                                 const string& password_hash,
                                 int64_t now);

  // Remove the administrator and end their sessions, returning false if
  // there is no such administrator.
  //
  LIBOBE_SYMEXPORT bool
  remove_administrator (database&, const string& email);

  struct administrator_info
  {
    string  email;
    int64_t created;
    int64_t password_changed;
    int64_t last_login; // 0 if never.
    size_t  sessions;   // Current.
  };

  // Return the administrators, ordered by their email addresses.
  //
  LIBOBE_SYMEXPORT vector<administrator_info>
  list_administrators (database&, int64_t now, const session_policy& = {});

  // Sessions.
  //

  struct login_request
  {
    string email;
    string password;

    // The client's IP address (which the throttling is keyed on) and user
    // agent.
    //
    string address;
    string agent;

    int64_t now;
  };

  enum class login_status
  {
    success,   // Logged in.
    invalid,   // No such administrator or wrong password.
    throttled  // Refused (see login_policy).
  };

  struct login_result
  {
    login_status status;

    // On success, the token of the new session, when it expires, and the
    // administrator's email address as they registered it.
    //
    string  token;
    int64_t expires = 0;
    string  email;

    // If throttled, the number of seconds until the logins are accepted
    // again.
    //
    int64_t retry_after = 0;
  };

  // Log the administrator in, starting a new session.
  //
  // Note that the result is the same and takes the same time whether the
  // administrator exists or not, so that the response does not tell which
  // addresses are registered. Each attempt counts as a failure until it
  // succeeds, so that the concurrent attempts cannot bypass the throttling.
  // If the password hash was made with another cost than the specified
  // one, it is remade with that cost.
  //
  // Throw invalid_argument if the administrator's password hash is invalid
  // (see verify_password()).
  //
  LIBOBE_SYMEXPORT login_result
  login (database&,
         const login_request&,
         const session_policy& = {},
         const login_policy& = {},
         const password_cost& = {});

  // The session the token identifies (see authenticate()).
  //
  struct session_info
  {
    string  email;
    int64_t created;
    int64_t expires;
  };

  // Return the session the token identifies or nullopt if there is no such
  // session (which includes the tokens that are not well-formed) or it has
  // ended, in which case it is removed.
  //
  // Using the session postpones its idle timeout. To keep the reads cheap,
  // the session is only updated once a minute at most.
  //
  LIBOBE_SYMEXPORT optional<session_info>
  authenticate (database&,
                string_view token,
                int64_t now,
                const session_policy& = {});

  // End the session the token identifies, returning false if there is no
  // such session.
  //
  LIBOBE_SYMEXPORT bool
  logout (database&, string_view token);

  // Remove the sessions that have ended and the throttling windows that
  // have passed. Note that login() does it as well.
  //
  LIBOBE_SYMEXPORT void
  prune_access (database&,
                int64_t now,
                const session_policy& = {},
                const login_policy& = {});
}

#endif // LIBOBE_ACCESS_CONTROL_HXX
