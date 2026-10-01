// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <map>
#include <string>
#include <sstream>
#include <iostream>
#include <filesystem> // status()
#include <stdexcept>  // invalid_argument

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/totp.hxx>
#include <libobe/base32.hxx>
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
// printing the result of each. The passwords are hashed with the minimum
// cost (8 KiB, 1 pass, 1 lane) unless specified otherwise, which logins
// rehash to. The times are Unix.
//
// The sessions are numbered in the order they are started, from 1, and
// the commands refer to them (and so to their tokens) by these numbers.
//
// add <email> <password> <now> [<memory>]
//   Print added or exists.
//
// password <email> <password> <now>
//   Print changed or unknown.
//
// reset <email>
//   Reset the second factor. Print reset or unknown.
//
// remove <email>
//   Print removed or unknown.
//
// list <now>
//   Print the administrators, one per line, as:
//   <email> <created> <password-changed> <last-login> <sessions> <totp>
//   <recovery-codes>
//
// cost <email>
//   Print the cost of the administrator's password hash as m=<m>,t=<t>,p=<p>.
//
// login <email> <password> <address> <now>
//   Print success <expires> <email> enroll|verify (starting an unverified
//   session), invalid, or throttled <retry-after>.
//
// enroll <session> <now>
//   Start enrolling the second factor, remembering the secret for the
//   session's administrator. Print enrolling or none.
//
// confirm <session> <code> <address> <now>
// verify <session> <code> <address> <now>
//   Confirm the enrollment or verify the second factor. The code is either
//   literal, @<time> for the TOTP of the remembered secret at the time,
//   !<time> for a code that is wrong at the time, #<n> for the n-th
//   recovery code of the enrollment (from 1), or ^<n> for the same in upper
//   case and without the dashes. Print
//   success <expires> <email> <recovery-left> (starting a verified session,
//   and adding recovery if a recovery code was used), invalid, throttled
//   <retry-after>, or ended.
//
// authenticate <session> <now>
//   Print <email> <created> <expires> verified|enroll|verify, or none.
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
  vector<string> emails;        // Of the sessions, parallel to tokens.
  map<string, string> secrets;  // Email to the enrolled secret.
  strings codes;                // Of the last enrollment.

  auto token = [&tokens] (size_t n) -> const string&
  {
    assert (n >= 1 && n <= tokens.size ());
    return tokens[n - 1];
  };

  // Resolve the code for the session's administrator (see above).
  //
  auto code = [&] (size_t n, const string& c) -> string
  {
    if (c[0] == '@')
    {
      optional<vector<uint8_t>> k (base32_decode (secrets.at (emails[n - 1])));
      assert (k);

      string r (to_string (hotp (k->data (), k->size (),
                                 static_cast<uint64_t> (
                                   totp_step (stoll (c.substr (1)))))));
      return string (totp_digits - r.size (), '0') + r;
    }

    if (c[0] == '!')
    {
      // The smallest code that is wrong for every step in the window.
      //
      optional<vector<uint8_t>> k (base32_decode (secrets.at (emails[n - 1])));
      assert (k);

      int64_t t (totp_step (stoll (c.substr (1))));
      uint32_t v (0);

      for (bool valid (true); valid; )
      {
        valid = false;
        for (int64_t i (t - 1); i <= t + 1; ++i)
        {
          if (hotp (k->data (), k->size (), static_cast<uint64_t> (i)) == v)
          {
            valid = true;
            ++v;
          }
        }
      }

      string r (to_string (v));
      return string (totp_digits - r.size (), '0') + r;
    }

    if (c[0] == '#' || c[0] == '^')
    {
      string r (codes.at (stoul (c.substr (1)) - 1));

      if (c[0] == '^')
      {
        string u;
        for (char x: r)
        {
          if (x != '-')
            u += (x >= 'a' && x <= 'z') ? static_cast<char> (x - 'a' + 'A')
                                        : x;
        }
        r = move (u);
      }

      return r;
    }

    return c;
  };

  auto print = [] (const login_result& r)
  {
    switch (r.status)
    {
    case login_status::success:   cout << "success"; break;
    case login_status::invalid:   cout << "invalid" << endl; return;
    case login_status::ended:     cout << "ended" << endl; return;
    case login_status::throttled:
      cout << "throttled " << r.retry_after << endl;
      return;
    }

    cout << ' ' << r.expires << ' ' << r.email;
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
    else if (c == "reset")
    {
      string e;
      is >> e;

      cout << (reset_administrator_totp (*db, e) ? "reset" : "unknown")
           << endl;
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
             << ' ' << a.last_login << ' ' << a.sessions << ' '
             << (a.totp ? "totp" : "-") << ' ' << a.recovery_codes << endl;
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
    else if (c == "login")
    {
      login_request rq;
      is >> rq.email >> rq.password >> rq.address >> rq.now;
      rq.agent = "driver";

      login_result r (login (*db, rq, session_policy (), login_policy (),
                             cost));
      print (r);

      if (r.status == login_status::success)
      {
        tokens.push_back (r.token);
        emails.push_back (r.email);

        cout << ' ' << (r.factor == second_factor::enroll ? "enroll"
                                                           : "verify")
             << endl;
      }
    }
    else if (c == "enroll")
    {
      size_t n;
      int64_t now;
      is >> n >> now;

      if (optional<totp_enrollment> e = enroll_totp (*db, token (n), now))
      {
        assert (e->uri.find ("secret=" + e->secret) != string::npos);

        secrets[emails[n - 1]] = e->secret;
        cout << "enrolling" << endl;
      }
      else
        cout << "none" << endl;
    }
    else if (c == "confirm" || c == "verify")
    {
      size_t n;
      string k;
      factor_request rq;
      is >> n >> k >> rq.address >> rq.now;

      rq.token = token (n);
      rq.code = code (n, k);

      login_result r (c == "confirm"
                      ? confirm_totp (*db, rq)
                      : verify_factor (*db, rq));
      print (r);

      if (r.status == login_status::success)
      {
        tokens.push_back (r.token);
        emails.push_back (r.email);

        if (c == "confirm")
        {
          assert (r.recovery_codes.size () == recovery_code_count);
          codes = r.recovery_codes;

          for (const string& x: codes)
            assert (x.size () == 19 && x[4] == '-' && x[9] == '-' &&
                    x[14] == '-');
        }

        cout << ' ' << r.recovery_left
             << (r.recovery_used ? " recovery" : "") << endl;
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
        cout << s->email << ' ' << s->created << ' ' << s->expires << ' '
             << (s->verified                          ? "verified" :
                 s->factor == second_factor::enroll   ? "enroll"   :
                                                        "verify")
             << endl;
      else
        cout << "none" << endl;
    }
    else if (c == "logout")
    {
      size_t n;
      is >> n;

      cout << (logout (*db, token (n)) ? "ended" : "none") << endl;
    }
    else if (c == "mode")
    {
      using namespace std::filesystem;

      perms p (status (f).permissions ());
      cout << oct << static_cast<unsigned> (p & perms::mask) << dec << endl;
    }
    else
      assert (false);

    assert (!is.fail ());
  }
}
