// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/administration.hxx>

#include <termios.h> // tcgetattr(), tcsetattr()
#include <unistd.h>  // isatty(), STDIN_FILENO

#include <ctime>     // gmtime_r(), strftime()
#include <cerrno>
#include <iostream>

#include <odb/exception.hxx>

#include <libobe/database.hxx>
#include <libobe/password.hxx>
#include <libobe/access-control.hxx>

using namespace std;

namespace obe
{
  bool
  administration (const options& o)
  {
    size_t n ((o.admin_add_specified () ? 1 : 0) +
              (o.admin_password_specified () ? 1 : 0) +
              (o.admin_totp_reset_specified () ? 1 : 0) +
              (o.admin_remove_specified () ? 1 : 0) +
              (o.admin_list () ? 1 : 0));

    if (n > 1)
      throw runtime_error ("more than one --admin-* option specified");

    return n == 1;
  }

  // Turn the terminal echo off for as long as the object lives.
  //
  struct echo_off
  {
    termios saved;

    echo_off ()
    {
      if (tcgetattr (STDIN_FILENO, &saved) == -1)
        throw_generic_error (errno, "unable to query terminal");

      termios t (saved);
      t.c_lflag &= ~static_cast<tcflag_t> (ECHO);
      t.c_lflag |= ECHONL;

      if (tcsetattr (STDIN_FILENO, TCSAFLUSH, &t) == -1)
        throw_generic_error (errno, "unable to configure terminal");
    }

    ~echo_off ()
    {
      tcsetattr (STDIN_FILENO, TCSAFLUSH, &saved);
    }

    echo_off (const echo_off&) = delete;
    echo_off& operator= (const echo_off&) = delete;
  };

  // Read the password (see administer()) and check that it is acceptable.
  //
  static string
  read_password ()
  {
    auto line = [] (const char* prompt)
    {
      if (prompt != nullptr)
        cerr << prompt << flush;

      string r;
      if (!getline (cin, r))
        throw runtime_error ("unable to read password");

      return r;
    };

    string r;

    if (isatty (STDIN_FILENO))
    {
      echo_off e;

      r = line ("Password: ");

      if (line ("Confirm password: ") != r)
        throw runtime_error ("passwords do not match");
    }
    else
      r = line (nullptr);

    if (optional<string> p = password_problem (r))
      throw runtime_error (*p);

    return r;
  }

  // Format the Unix time as ISO 8601 in UTC (for example,
  // 2026-10-01T12:00:00Z).
  //
  static string
  format_time (int64_t t)
  {
    time_t tt (static_cast<time_t> (t));
    tm u;
    gmtime_r (&tt, &u);

    char b[32];
    strftime (b, sizeof (b), "%Y-%m-%dT%H:%M:%SZ", &u);
    return b;
  }

  void
  administer (const options& o)
  {
    int64_t now (chrono::duration_cast<chrono::seconds> (
                   system_clock::now ().time_since_epoch ()).count ());

    // Check the email address and read the password before opening the
    // database, not to create it in vain.
    //
    string email;
    if      (o.admin_add_specified ())        email = o.admin_add ();
    else if (o.admin_password_specified ())   email = o.admin_password ();
    else if (o.admin_totp_reset_specified ()) email = o.admin_totp_reset ();
    else if (o.admin_remove_specified ())     email = o.admin_remove ();

    if (o.admin_add_specified ())
    {
      if (optional<string> p = email_problem (email))
        throw runtime_error (*p + " '" + email + "'");
    }

    string hash;
    if (o.admin_add_specified () || o.admin_password_specified ())
      hash = hash_password (read_password ());

    shared_ptr<database> db;
    try
    {
      db = open_access_database (o.access ());
    }
    catch (const odb::exception& e)
    {
      throw runtime_error ("unable to open access database " + o.access () +
                           ": " + e.what ());
    }

    try
    {
      if (o.admin_add_specified ())
      {
        if (!add_administrator (*db, email, hash, now))
          throw runtime_error ("administrator " + email + " already exists");

        cerr << "info: added administrator " << email << endl;
      }
      else if (o.admin_password_specified ())
      {
        if (!change_administrator_password (*db, email, hash, now))
          throw runtime_error ("no administrator " + email);

        cerr << "info: changed password of administrator " << email << endl;
      }
      else if (o.admin_totp_reset_specified ())
      {
        if (!reset_administrator_totp (*db, email))
          throw runtime_error ("no administrator " + email);

        cerr << "info: reset second factor of administrator " << email
             << endl;
      }
      else if (o.admin_remove_specified ())
      {
        if (!remove_administrator (*db, email))
          throw runtime_error ("no administrator " + email);

        cerr << "info: removed administrator " << email << endl;
      }
      else
      {
        for (const administrator_info& a: list_administrators (*db, now))
          cout << a.email << ' '
               << format_time (a.created) << ' '
               << format_time (a.password_changed) << ' '
               << (a.last_login != 0 ? format_time (a.last_login) : "-")
               << ' ' << a.sessions
               << ' ' << (a.totp ? "totp" : "-")
               << ' ' << a.recovery_codes << endl;
      }
    }
    catch (const odb::exception& e)
    {
      throw runtime_error ("access database " + o.access () + " failure: " +
                           e.what ());
    }
  }
}
