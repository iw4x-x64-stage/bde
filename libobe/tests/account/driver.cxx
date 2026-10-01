// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <sstream>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/account.hxx>
#include <libobe/database.hxx>
#include <libobe/password.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0]
//
// Read the commands from stdin, one per line, and run them against a
// server database in memory, printing the result of each. The passwords
// are hashed with the minimum cost (8 KiB, 1 pass, 1 lane). The times are
// Unix. The sessions are numbered in the order they are started, from 1.
//
// username <name>
//   Print ok or the reason the username is unacceptable.
//
// code
//   Print a generated code.
//
// signup <email> <username> <password> <code> <now>
//   Print pending, username-taken, or email-registered.
//
// confirm <email> <code> <now>
//   Print accepted <username> <expires> (starting a session), invalid,
//   none, or conflict. Check that the user id is an account one.
//
// signin <email-or-username> <password> <now>
//   Check the password and print signed-in <username> <expires> (starting
//   a session) or invalid.
//
// auth <session> <now>
//   Print the username of the session's account or none.
//
// signout <session>
//   Print ended or none.
//
// reset <email> <code> <now>
//   Print started or unknown.
//
// check-reset <email> <code> <now>
//   Print accepted, invalid, or none.
//
// do-reset <email> <code> <password> <now>
//   Print accepted <username> (starting a session), invalid, or none.
//
// change <session> <current> <new> <now>
//   Change the password of the session's account, printing changed or
//   invalid.
//
// prune <now>
//   Remove what has ended.
//
int
main ()
{
  unique_ptr<database> db (open_database (":memory:"));

  password_cost cost {8, 1, 1};
  vector<string> tokens;

  auto token = [&tokens] (size_t n) -> const string&
  {
    assert (n >= 1 && n <= tokens.size ());
    return tokens[n - 1];
  };

  auto status = [] (code_status s) -> const char*
  {
    switch (s)
    {
    case code_status::accepted: return "accepted";
    case code_status::invalid:  return "invalid";
    case code_status::none:     return "none";
    case code_status::conflict: return "conflict";
    }

    return "";
  };

  for (string l; getline (cin, l); )
  {
    if (l.empty () || l[0] == '#')
      continue;

    istringstream is (l);

    string c;
    is >> c;

    if (c == "username")
    {
      string n;
      getline (is >> ws, n);

      optional<string> p (username_problem (n));
      cout << (p ? *p : "ok") << endl;
    }
    else if (c == "code")
      cout << generate_code () << endl;
    else if (c == "signup")
    {
      string e, u, p, k;
      int64_t now;
      is >> e >> u >> p >> k >> now;

      switch (start_signup (*db, e, u, hash_password (p, cost), k, now))
      {
      case signup_status::pending:          cout << "pending"; break;
      case signup_status::username_taken:   cout << "username-taken"; break;
      case signup_status::email_registered: cout << "email-registered"; break;
      }

      cout << endl;
    }
    else if (c == "confirm" || c == "do-reset")
    {
      string e, k, p;
      int64_t now;
      is >> e >> k;

      if (c == "do-reset")
        is >> p;

      is >> now;

      confirm_result r (c == "confirm"
                        ? confirm_signup (*db, e, k, "192.0.2.1", "driver",
                                          now)
                        : reset_password (*db, e, k,
                                          hash_password (p, cost),
                                          "192.0.2.1", "driver", now));

      cout << status (r.status);

      if (r.status == code_status::accepted)
      {
        assert (account_user_id (r.account.user_id));
        tokens.push_back (r.session.token);

        cout << ' ' << r.account.username;

        if (c == "confirm")
          cout << ' ' << r.session.expires;
      }

      cout << endl;
    }
    else if (c == "signin")
    {
      string id, p;
      int64_t now;
      is >> id >> p >> now;

      optional<account_credentials> a (find_account (*db, id));

      if (a && verify_password (p, a->password))
      {
        optional<session_token> s (
          sign_in (*db, a->info.user_id, a->password, nullopt,
                   "192.0.2.1", "driver", now));
        assert (s);

        tokens.push_back (s->token);
        cout << "signed-in " << a->info.username << ' ' << s->expires
             << endl;
      }
      else
        cout << "invalid" << endl;
    }
    else if (c == "auth")
    {
      size_t n;
      int64_t now;
      is >> n >> now;

      if (optional<account_info> a = authenticate_account (*db, token (n),
                                                           now))
        cout << a->username << endl;
      else
        cout << "none" << endl;
    }
    else if (c == "signout")
    {
      size_t n;
      is >> n;

      cout << (sign_out (*db, token (n)) ? "ended" : "none") << endl;
    }
    else if (c == "reset")
    {
      string e, k;
      int64_t now;
      is >> e >> k >> now;

      cout << (start_reset (*db, e, k, now) ? "started" : "unknown") << endl;
    }
    else if (c == "check-reset")
    {
      string e, k;
      int64_t now;
      is >> e >> k >> now;

      cout << status (check_reset (*db, e, k, now)) << endl;
    }
    else if (c == "change")
    {
      size_t n;
      string o, p;
      int64_t now;
      is >> n >> o >> p >> now;

      optional<account_info> i (authenticate_account (*db, token (n), now));
      assert (i);

      optional<account_credentials> a (find_account (*db, i->username));
      assert (a);

      bool ok (verify_password (o, a->password) &&
               change_password (*db, i->user_id, a->password,
                                hash_password (p, cost), token (n), now));

      cout << (ok ? "changed" : "invalid") << endl;
    }
    else if (c == "prune")
    {
      int64_t now;
      is >> now;
      prune_accounts (*db, now);
    }
    else
      assert (false);

    assert (!is.fail ());
  }
}
