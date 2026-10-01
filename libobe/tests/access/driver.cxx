// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <sstream>
#include <iostream>
#include <stdexcept> // invalid_argument

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/password.hxx>
#include <libobe/access-control.hxx>

#include <odb/transaction.hxx>

#include <libobe/access.hxx>
#include <libobe/access-odb.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [<file>]
//
// Read the commands from stdin, one per line, and run them against an
// access control database in the file or, if unspecified, in memory,
// printing the result of each. The
// passwords are hashed with the minimum cost (8 KiB, 1 pass, 1 lane) unless
// specified otherwise, which logins rehash to. The times are Unix.
//
// add <email> <password> <now> [<memory>]
//   Print added or exists.
//
// password <email> <password> <now>
//   Print changed or unknown.
//
// remove <email>
//   Print removed or unknown.
//
// list <now>
//   Print the administrators, one per line, as:
//   <email> <created> <password-changed> <last-login> <sessions>
//
// cost <email>
//   Print the cost of the administrator's password hash as m=<m>,t=<t>,p=<p>.
//
// login <email> <password> <address> <now>
//   Print success <expires> <email>, invalid, or throttled <retry-after>.
//   Remember the token of the new session as the next session number,
//   starting from 1.
//
// authenticate <session> <now>
//   Print <email> <created> <expires> or none.
//
// token <token> <now>
//   As authenticate but with the token specified literally.
//
// logout <session>
//   Print ended or none.
//
// mode
//   Print the permissions of the database file in octal.
//
// Blank lines and lines starting with # are ignored.
//
int
main (int argc, char* argv[])
{
  assert (argc <= 2);

  path f (argc == 2 ? argv[1] : ":memory:");
  shared_ptr<database> db (open_access_database (f));

  password_cost cost {8, 1, 1};
  vector<string> tokens;

  auto token = [&tokens] (size_t n) -> const string&
  {
    assert (n >= 1 && n <= tokens.size ());
    return tokens[n - 1];
  };

  for (string l; getline (cin, l); )
  {
    if (l.empty () || l[0] == '#')
      continue;

    istringstream is (l);

    string c;
    is >> c;

    if (c == "add")
    {
      string e, p;
      int64_t now;
      is >> e >> p >> now;

      password_cost pc (cost);
      if (!(is >> pc.memory))
      {
        pc.memory = cost.memory;
        is.clear ();
      }

      try
      {
        cout << (add_administrator (*db, e, hash_password (p, pc), now)
                 ? "added"
                 : "exists") << endl;
      }
      catch (const invalid_argument& x)
      {
        cout << "error: " << x.what () << endl;
      }
    }
    else if (c == "password")
    {
      string e, p;
      int64_t now;
      is >> e >> p >> now;

      cout << (change_administrator_password (*db, e,
                                              hash_password (p, cost),
                                              now)
               ? "changed"
               : "unknown") << endl;
    }
    else if (c == "remove")
    {
      string e;
      is >> e;

      cout << (remove_administrator (*db, e) ? "removed" : "unknown") << endl;
    }
    else if (c == "list")
    {
      int64_t now;
      is >> now;

      for (const administrator_info& a: list_administrators (*db, now))
        cout << a.email << ' ' << a.created << ' ' << a.password_changed
             << ' ' << a.last_login << ' ' << a.sessions << endl;
    }
    else if (c == "cost")
    {
      string e;
      is >> e;

      odb::transaction t (db->begin ());
      unique_ptr<administrator> a (
        db->query_one<administrator> (
          odb::query<administrator>::email == e));
      t.commit ();

      assert (a != nullptr);

      // $argon2id$v=19$<cost>$<salt>$<hash>
      //
      const string& h (a->password);
      size_t b (h.find ('$', 1));
      b = h.find ('$', b + 1) + 1;
      cout << h.substr (b, h.find ('$', b) - b) << endl;
    }
    else if (c == "mode")
    {
      using namespace std::filesystem;

      perms p (status (f).permissions ());
      cout << oct << static_cast<unsigned> (p & perms::mask) << dec << endl;
    }
    else if (c == "login")
    {
      login_request rq;
      is >> rq.email >> rq.password >> rq.address >> rq.now;
      rq.agent = "driver";

      login_result r (login (*db, rq, session_policy (), login_policy (),
                             cost));

      switch (r.status)
      {
      case login_status::success:
        {
          tokens.push_back (r.token);
          cout << "success " << r.expires << ' ' << r.email << endl;
          break;
        }
      case login_status::invalid:
        {
          cout << "invalid" << endl;
          break;
        }
      case login_status::throttled:
        {
          cout << "throttled " << r.retry_after << endl;
          break;
        }
      }
    }
    else if (c == "authenticate" || c == "token")
    {
      string t;
      int64_t now;

      if (c == "authenticate")
      {
        size_t n;
        is >> n >> now;
        t = token (n);
      }
      else
        is >> t >> now;

      if (optional<session_info> s = authenticate (*db, t, now))
        cout << s->email << ' ' << s->created << ' ' << s->expires << endl;
      else
        cout << "none" << endl;
    }
    else if (c == "logout")
    {
      size_t n;
      is >> n;

      cout << (logout (*db, token (n)) ? "ended" : "none") << endl;
    }
    else
      assert (false);

    assert (!is.fail ());
  }
}
