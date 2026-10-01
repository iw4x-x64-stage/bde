// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_ACCESS_HXX
#define LIBOBE_ACCESS_HXX

#include <string>
#include <cstdint>

#include <odb/core.hxx>

// The persistent data of the dashboard access control (see
// access-control.hxx).
//
// It is kept in its own database (see open_access_database()), apart from
// the server's, so that the web server, which writes it, never needs to
// write the server's. Its schema is the "access" one in the schema catalog
// and is versioned like the server's (see storage.hxx), with the changes
// tracked in the access.xml changelog, which must be kept along with this
// file.
//
// Note that the ODB compiler parses this file as C++17 and so it should only
// include what it needs.
//
#pragma db model version(1, 1)

namespace obe
{
  // An administrator, who can log in to the dashboard with their email and
  // password. The times are Unix.
  //
  #pragma db object table("administrator")
  struct administrator
  {
    #pragma db id auto
    std::uint64_t id;

    // The addresses are compared regardless of the (ASCII) case.
    //
    #pragma db type("TEXT COLLATE NOCASE")
    std::string email;

    // The password hash in the PHC string format (see password.hxx).
    //
    std::string password;

    std::int64_t created;
    std::int64_t password_changed;
    std::int64_t last_login; // 0 if never.

    #pragma db index("administrator_email_i") unique member(email)
  };

  // A session of a logged in administrator.
  //
  // The session is identified by the SHA-256 hash (in hex) of its token,
  // which only the administrator's browser has, so that the database cannot
  // be used to impersonate them. It ends when it expires (Unix time) or has
  // not been used for longer than the idle timeout (see session_policy).
  //
  #pragma db object table("administrator_session")
  struct administrator_session
  {
    #pragma db id
    std::string token_hash;

    std::uint64_t administrator;

    std::int64_t created;
    std::int64_t used;
    std::int64_t expires;

    // The client's IP address and user agent at the login, for the
    // operator's information.
    //
    std::string address;
    std::string agent;

    #pragma db index("administrator_session_administrator_i") \
      member(administrator)
    #pragma db index("administrator_session_expires_i") member(expires)
  };

  // The failed logins (or those in progress) for an email address or client
  // IP address, keyed as email:<address> (in lower case) or address:<ip>,
  // since the time (Unix) the current throttling window started (see
  // login_policy).
  //
  #pragma db object table("login_throttle")
  struct login_throttle
  {
    #pragma db id
    std::string key;

    std::uint32_t failures;
    std::int64_t  since;

    #pragma db index("login_throttle_since_i") member(since)
  };
}

#endif // LIBOBE_ACCESS_HXX
