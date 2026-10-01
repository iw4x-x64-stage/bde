// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_ACCOUNT_HXX
#define LIBOBE_ACCOUNT_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // The player accounts.
  //
  // A player signs up with their email address, a username, and a password,
  // and the account is created once they enter the code that is mailed to
  // the address. The account gets a user id of its own (the one the game
  // knows them by), which nobody else can claim. Signing in starts a
  // session, which the client keeps with its token, and the client then
  // authenticates the game with the session (see obe/account-service.hxx).
  // A forgotten password is reset with a code mailed the same way.
  //
  // The functions below keep the accounts in the server's database (see
  // storage.hxx). They are short enough for the server loop and so never
  // hash a password themselves: the hashes are made (and checked) by the
  // caller beforehand (see password.hxx). Note that, the database being the
  // server's, the functions run their own transactions and must not be
  // called in one. The times are Unix times in seconds.
  //
  // Throw odb::exception if the database fails and crypto_error if the
  // cryptography library does.

  // The account user ids are tagged with these top 16 bits, which tells
  // them apart from the ids that the clients make up for themselves (the
  // install ids, see obe/auth-service.hxx) and lets the server refuse those
  // that pose as one.
  //
  const uint64_t account_id_tag = 0x00acULL << 48;

  inline bool
  account_user_id (uint64_t id)
  {
    return (id & 0xffffULL << 48) == account_id_tag;
  }

  // The usernames are between 3 and 15 characters long (the game's classic
  // gamertag), of the ASCII letters, digits, underscores, hyphens, and dots,
  // starting with a letter or digit. They are compared regardless of the
  // case. The names that the game makes up for the players without one
  // (IW4x-<hex>) and those that could pass for the staff are reserved.
  //
  const size_t min_username_length = 3;
  const size_t max_username_length = 15;

  // Return the reason the username is unacceptable (for example, "username
  // must be at least 3 characters long") or nullopt if it is acceptable.
  //
  LIBOBE_SYMEXPORT optional<string>
  username_problem (string_view);

  struct account_policy
  {
    // How long a mailed code is valid and how many wrong codes may be
    // entered for it before it is void.
    //
    int64_t  code_lifetime = 900;
    uint32_t max_code_attempts = 5;

    // How long a session lasts at most since the sign-in and since it was
    // last used. The game is meant to stay signed in, so they are long.
    //
    int64_t session_lifetime = 365 * 86400;
    int64_t session_idle = 90 * 86400;
  };

  // Generate a code to mail: 6 random digits.
  //
  LIBOBE_SYMEXPORT string
  generate_code ();

  struct account_info
  {
    uint64_t user_id;
    string   email;
    string   username;
    int64_t  created;
  };

  struct session_token
  {
    string  token;
    int64_t expires;
  };

  // Sign-up.
  //

  enum class signup_status
  {
    pending,          // Waiting for the code.
    username_taken,   // By an account or another pending sign-up.
    email_registered  // There is an account with the address already.
  };

  // Store the sign-up, waiting for the code mailed to the address, which
  // replaces the address's previous sign-up, if any. Nothing is stored
  // unless pending is returned.
  //
  // Note that the caller should not tell the client that the address is
  // registered, since that would let anyone find out who has an account,
  // but rather mail the address that (see obe/account-service.hxx).
  //
  LIBOBE_SYMEXPORT signup_status
  start_signup (database&,
                const string& email,
                const string& username,
                const string& password_hash,
                const string& code,
                int64_t now,
                const account_policy& = {});

  enum class code_status
  {
    accepted,
    invalid,  // Wrong code (counted as an attempt).
    none,     // No such code, or it has expired or been tried too often.
    conflict  // Accepted, but the address or username has been taken
              // since (a sign-up only).
  };

  struct confirm_result
  {
    code_status status;

    // If accepted, the account and its first session.
    //
    account_info  account;
    session_token session;
  };

  // Check the sign-up code, creating the account (with a user id of its
  // own) and its first session if it is right.
  //
  LIBOBE_SYMEXPORT confirm_result
  confirm_signup (database&,
                  const string& email,
                  const string& code,
                  const string& address,
                  const string& agent,
                  int64_t now,
                  const account_policy& = {});

  // Sign-in.
  //

  // Return the account with the email address or the username (told apart
  // by the @), if any, for the caller to check the password against.
  //
  struct account_credentials
  {
    account_info info;
    string       password; // Hash.
  };

  LIBOBE_SYMEXPORT optional<account_credentials>
  find_account (database&, const string& email_or_username);

  // Start a session for the account whose password has been checked
  // against the hash, replacing the hash with the rehashed one if
  // specified (see password_rehash()). Return nullopt if the account is
  // gone or its password has changed since.
  //
  LIBOBE_SYMEXPORT optional<session_token>
  sign_in (database&,
           uint64_t user_id,
           const string& checked_hash,
           const optional<string>& rehash,
           const string& address,
           const string& agent,
           int64_t now,
           const account_policy& = {});

  // Return the account of the session the token identifies or nullopt if
  // there is no such session (or it has ended, in which case it is
  // removed). Using the session postpones its idle timeout (recorded once a
  // day at most).
  //
  LIBOBE_SYMEXPORT optional<account_info>
  authenticate_account (database&,
                        string_view token,
                        int64_t now,
                        const account_policy& = {});

  // End the session the token identifies, returning false if there is no
  // such session.
  //
  LIBOBE_SYMEXPORT bool
  sign_out (database&, string_view token);

  // Password reset.
  //

  // Store the reset code for the account with the address, replacing the
  // previous one, returning false if there is no such account (and so
  // nothing to mail).
  //
  LIBOBE_SYMEXPORT bool
  start_reset (database&,
               const string& email,
               const string& code,
               int64_t now,
               const account_policy& = {});

  // Check the reset code, counting a wrong one as an attempt, without using
  // it up (which the caller does once it has hashed the new password, see
  // reset_password()).
  //
  LIBOBE_SYMEXPORT code_status
  check_reset (database&,
               const string& email,
               const string& code,
               int64_t now,
               const account_policy& = {});

  // Check the reset code again and, if it is right, use it up, change the
  // password, end all the account's sessions, and start a new one.
  //
  LIBOBE_SYMEXPORT confirm_result
  reset_password (database&,
                  const string& email,
                  const string& code,
                  const string& password_hash,
                  const string& address,
                  const string& agent,
                  int64_t now,
                  const account_policy& = {});

  // Change the password of the account whose current one has been checked
  // against the hash, ending the account's other sessions (that is, all but
  // the one with the token). Return false if the account is gone or its
  // password has changed since.
  //
  LIBOBE_SYMEXPORT bool
  change_password (database&,
                   uint64_t user_id,
                   const string& checked_hash,
                   const string& password_hash,
                   string_view token,
                   int64_t now);

  // Remove the sessions and codes that have ended.
  //
  LIBOBE_SYMEXPORT void
  prune_accounts (database&, int64_t now, const account_policy& = {});
}

#endif // LIBOBE_ACCOUNT_HXX
