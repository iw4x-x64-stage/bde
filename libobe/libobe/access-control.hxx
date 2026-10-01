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
  // two factors: their email address and password, and then a time-based
  // one-time password (TOTP, see totp.hxx) from their authenticator app or
  // one of their recovery codes. Logging in starts a session, which is then
  // identified by its token (which the dashboard module keeps in a cookie)
  // until the administrator logs out or the session ends. The
  // administrators themselves are managed by the operator (see obe's
  // --admin-* options).
  //
  // The second factor is enrolled when the administrator first logs in
  // (and whenever the operator resets it): the password opens an
  // unverified session, which only allows the enrollment, and the
  // enrollment is complete once the administrator has entered a TOTP for
  // the new secret, at which point they are given their recovery codes.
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
  // at most the idle timeout since the session was last used. The
  // unverified sessions (see above) last for the challenge period.
  //
  // The default lifetime is a day, as with PocketBase's superusers, and the
  // default idle timeout is an hour (note that the dashboard refreshes what
  // it shows, and so uses the session, while it is open). The default
  // challenge period is 5 minutes, which is plenty to enroll.
  //
  struct session_policy
  {
    int64_t lifetime = 86400;
    int64_t idle = 3600;
    int64_t challenge = 300;
  };

  // How the failed logins are throttled: once there are this many failures
  // for an email address or a client IP address within the window (which
  // starts with the first failure), the logins for it are refused until the
  // window ends, whether the credentials are right or not. The wrong
  // passwords and the wrong second factors are both failures, and the
  // failures for the email address are only forgotten once the second
  // factor is right (so that knowing the password does not allow guessing
  // the TOTPs without limit).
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

  // Reset the administrator's second factor (for example, because they have
  // lost their device and their recovery codes), removing the TOTP secret
  // and the recovery codes and ending their sessions, so that they enroll
  // again when they next log in. Return false if there is no such
  // administrator.
  //
  LIBOBE_SYMEXPORT bool
  reset_administrator_totp (database&, const string& email);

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
    int64_t last_login;     // 0 if never.
    size_t  sessions;       // Current, verified.
    bool    totp;           // Enrolled.
    size_t  recovery_codes; // Unused.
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
    success,   // Logged in (or the second factor accepted).
    invalid,   // No such administrator or wrong password (or second factor).
    throttled, // Refused (see login_policy).
    ended      // No such unverified session or it has ended.
  };

  // What the administrator needs to do after the password: verify their
  // second factor or enroll it.
  //
  enum class second_factor
  {
    verify,
    enroll
  };

  struct login_result
  {
    login_status status;

    // On success, the token of the new session, when it expires, and the
    // administrator's email address as they registered it (which is also
    // known if the second factor is wrong or throttled, for logging).
    //
    string  token;
    int64_t expires = 0;
    string  email;

    // After the password, what the administrator needs to do next.
    //
    second_factor factor = second_factor::verify;

    // After the enrollment, the recovery codes, which are never available
    // again. After verifying a recovery code, how many remain.
    //
    strings recovery_codes;
    size_t  recovery_left = 0;
    bool    recovery_used = false;

    // If throttled, the number of seconds until the logins are accepted
    // again.
    //
    int64_t retry_after = 0;
  };

  // Check the administrator's password, starting a new unverified session
  // for them to verify or enroll their second factor.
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

  // Start (or restart) enrolling the second factor of the administrator of
  // the unverified session, returning the new TOTP secret (in base32) and
  // its key URI (see totp_uri()) to show to the administrator, or nullopt if
  // there is no such unverified session or the administrator has already
  // enrolled.
  //
  struct totp_enrollment
  {
    string secret;
    string uri;
  };

  LIBOBE_SYMEXPORT optional<totp_enrollment>
  enroll_totp (database&,
               string_view token,
               int64_t now,
               const session_policy& = {});

  struct factor_request
  {
    string token; // Of the unverified session.
    string code;  // The TOTP or the recovery code.

    string address; // As in login_request.
    int64_t now;
  };

  // Complete enrolling the second factor with a TOTP for the new secret
  // (see enroll_totp()), generating the recovery codes, and replace the
  // unverified session with a verified one (returning its token).
  //
  LIBOBE_SYMEXPORT login_result
  confirm_totp (database&,
                const factor_request&,
                const session_policy& = {},
                const login_policy& = {});

  // Verify the second factor, a TOTP or a recovery code (which is then
  // used up), and replace the unverified session with a verified one
  // (returning its token).
  //
  LIBOBE_SYMEXPORT login_result
  verify_factor (database&,
                 const factor_request&,
                 const session_policy& = {},
                 const login_policy& = {});

  // The number of the recovery codes generated at the enrollment.
  //
  const size_t recovery_code_count = 10;

  // The session the token identifies (see authenticate()). An unverified
  // session only allows to verify or enroll the second factor, as the
  // factor value says.
  //
  struct session_info
  {
    string  email;
    int64_t created;
    int64_t expires;

    bool          verified;
    second_factor factor;
  };

  // Return the session the token identifies or nullopt if there is no such
  // session (which includes the tokens that are not well-formed) or it has
  // ended, in which case it is removed. Note that the session may be
  // unverified, which only allows the second factor to be verified or
  // enrolled.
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
