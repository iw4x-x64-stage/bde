// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <poll.h> // poll()

#include <map>
#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/account.hxx>
#include <libobe/database.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>
#include <obe/worker.hxx>
#include <obe/connection.hxx>
#include <obe/account-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace json = boost::json;
namespace fs = std::filesystem;

// The test fixture: the service state with an in-memory database, the
// workers, a fake sendmail that appends the messages to a file, and fake
// mail host lookups.
//
struct fixture
{
  fs::path         dir;
  unique_ptr<database> db;
  worker_pool      workers;
  service_state    st;

  explicit
  fixture (const string& name)
    : dir (fs::temp_directory_path () /
           ("obe-account-test-" + to_string (getpid ()) + '-' + name)),
      db (open_database (":memory:"))
  {
    fs::remove_all (dir);
    fs::create_directories (dir);

    start_workers (workers, 2, 64);

    st.db = db.get ();
    st.workers = &workers;

    // Sendmail.
    //
    path s (dir / "sendmail");
    {
      ofstream f (s);
      f << "#!/bin/sh\ncat >>" << (dir / "mail").string () << "\n";
    }
    fs::permissions (s, fs::perms::owner_all);

    st.mail.config.sendmail = s.string ();
    st.mail.config.from = "IW4x <noreply@example.org>";

    // The disposable email services.
    //
    st.accounts.disposable.domains = {"mailinator.com"};
    st.accounts.disposable.hosts = {"in.mail.tm"};

    // The mail hosts of the domains.
    //
    st.accounts.lookup_mail_hosts = [] (const string& d)
    {
      static const map<string, mx_lookup> m {
        {"example.org", {dns_status::found,     {"mx.example.org"}}},
        {"tempish.org", {dns_status::found,     {"in.mail.tm"}}},
        {"nomail.org",  {dns_status::no_data,   {}}},
        {"nowhere.org", {dns_status::no_domain, {}}},
        {"failing.org", {dns_status::failure,   {}}}};

      auto i (m.find (d));
      return i != m.end () ? i->second : mx_lookup {dns_status::failure, {}};
    };
  }

  ~fixture ()
  {
    fs::remove_all (dir);
  }

  // Run the continuations until the connection gets its response and the
  // mail is handed over.
  //
  void
  settle (const connection& c)
  {
    while (c.waiting || st.mail.sending)
    {
      pollfd f {workers.event.get (), POLLIN, 0};
      assert (poll (&f, 1, 10000) == 1);

      for (job_continuation& k: take_completions (workers))
        k (st);
    }
  }

  // Return the code in the subject of the last mail to the recipient (or
  // the empty string if it has none), if any.
  //
  optional<string>
  code (const string& to)
  {
    ifstream f (dir / "mail");

    optional<string> r;
    bool ours (false);

    for (string l; getline (f, l); )
    {
      if (l.starts_with ("To: "))
        ours = l == "To: " + to;
      else if (l.starts_with ("Subject: ") && ours)
      {
        size_t p (l.find (": ", 9));
        r = p != string::npos ? optional<string> (l.substr (p + 2))
                              : optional<string> (string ());
      }
    }

    return r;
  }

  // The number of mails sent.
  //
  size_t
  mails ()
  {
    ifstream f (dir / "mail");

    size_t r (0);
    for (string l; getline (f, l); )
      r += l.starts_with ("To: ") ? 1 : 0;

    return r;
  }
};

struct result
{
  unsigned     status;
  json::object body;
  string       retry_after;
};

static result
call (fixture& x,
      http::verb m,
      const string& target,
      const json::object& body = json::object (),
      const string& token = string (),
      int64_t now = 1700000000,
      const char* host = "192.0.2.1")
{
  http_request rq (m, target, 11);
  rq.keep_alive (true);

  if (m == http::verb::post)
    rq.body () = json::serialize (body);

  if (!token.empty ())
    rq.set (http::field::authorization, "Bearer " + token);

  connection c;
  c.host = host;

  timestamp t {std::chrono::seconds (now)};
  optional<http_response> r (handle_account_request (x.st, c, rq, t));

  result res;

  if (r)
  {
    res.status = static_cast<unsigned> (r->status);

    if (!r->body.empty ())
      res.body = json::parse (r->body).as_object ();

    for (const auto& f: r->fields)
      if (f.first == "Retry-After")
        res.retry_after = f.second;
  }
  else
  {
    // The deferred response is written to the connection.
    //
    x.settle (c);

    string o (c.out.begin (), c.out.end ());
    res.status = static_cast<unsigned> (stoul (o.substr (9, 3)));

    size_t p (o.find ("\r\n\r\n"));
    string b (o.substr (p + 4));
    if (!b.empty ())
      res.body = json::parse (b).as_object ();
  }

  x.settle (c); // Mail.
  return res;
}

static string
str (const json::object& o, const char* n)
{
  return string (o.at (n).as_string ());
}

static json::object
obj (initializer_list<pair<const char*, const char*>> fs)
{
  json::object r;
  for (const auto& f: fs)
    r[f.first] = f.second;
  return r;
}

// Sign up and verify, returning the session token.
//
static string
create (fixture& x, const char* email, const char* user, const char* pass)
{
  using http::verb;

  result r (call (x, verb::post, "/v1/account/signup",
                  obj ({{"email", email},
                        {"username", user},
                        {"password", pass}})));
  assert (r.status == 202);

  optional<string> k (x.code (email));
  assert (k && k->size () == 6);

  r = call (x, verb::post, "/v1/account/verify",
            obj ({{"email", email}, {"code", k->c_str ()}}));
  assert (r.status == 201);

  return str (r.body, "token");
}

int
main ()
{
  using http::verb;

  const char* pass ("correct horse");

  // Sign up, verify, and use the account.
  //
  {
    fixture x ("signup");

    result r (call (x, verb::post, "/v1/account/signup",
                    obj ({{"email", "Alice@Example.ORG"},
                          {"username", "Alice"},
                          {"password", pass}})));
    assert (r.status == 202 && r.body.empty ());

    // The address is mailed with its domain lower-cased.
    //
    optional<string> k (x.code ("Alice@example.org"));
    assert (k && k->size () == 6);

    // A wrong code, and then the right one.
    //
    r = call (x, verb::post, "/v1/account/verify",
              obj ({{"email", "alice@example.org"}, {"code", "x"}}));
    assert (r.status == 400 && str (r.body, "code") == "invalid_code");

    r = call (x, verb::post, "/v1/account/verify",
              obj ({{"email", "alice@example.org"}, {"code", k->c_str ()}}));
    assert (r.status == 201);

    json::object a (r.body.at ("account").as_object ());
    assert (str (a, "username") == "Alice");
    assert (str (a, "email") == "Alice@example.org");
    assert (str (a, "xuid").starts_with ("00ac"));
    assert (account_user_id (stoull (str (a, "id"))));

    string t (str (r.body, "token"));

    // The account and a ticket for the game.
    //
    r = call (x, verb::get, "/v1/account", {}, t);
    assert (r.status == 200 && str (r.body, "username") == "Alice");

    r = call (x, verb::post, "/v1/account/ticket", {}, t);
    assert (r.status == 200);

    string ticket (str (r.body, "ticket"));
    int64_t exp (r.body.at ("expires").as_int64 ());
    assert (exp == 1700000000 + ticket_lifetime);

    // The ticket can be redeemed once, before it expires.
    //
    optional<account_ticket> at (redeem_ticket (x.st.accounts, ticket,
                                                exp - 1));
    assert (at && at->username == "Alice" && account_user_id (at->user_id));
    assert (!redeem_ticket (x.st.accounts, ticket, exp - 1));

    r = call (x, verb::post, "/v1/account/ticket", {}, t);
    assert (!redeem_ticket (x.st.accounts, str (r.body, "ticket"), exp));

    // Without the session.
    //
    r = call (x, verb::get, "/v1/account");
    assert (r.status == 401 && str (r.body, "code") == "unauthorized");

    r = call (x, verb::post, "/v1/account/ticket", {}, "bogus");
    assert (r.status == 401);
  }

  // Refuse the invalid sign-ups.
  //
  {
    fixture x ("invalid");

    auto signup = [&x] (const char* e, const char* u, const char* p)
    {
      return call (x, verb::post, "/v1/account/signup",
                   obj ({{"email", e}, {"username", u}, {"password", p}}));
    };

    auto refused = [] (const result& r, unsigned s, const char* c)
    {
      return r.status == s && str (r.body, "code") == c;
    };

    assert (refused (signup ("alice", "Alice", pass), 422, "invalid_email"));
    assert (refused (signup ("alice@example.org", "A", pass),
                     422, "invalid_username"));
    assert (refused (signup ("alice@example.org", "Alice", "short"),
                     422, "invalid_password"));

    // The disposable domain is refused right away and the disposable host
    // once looked up.
    //
    assert (refused (signup ("a@mailinator.com", "Alice", pass),
                     422, "disposable_email"));
    assert (refused (signup ("a@eu.mailinator.com", "Alice", pass),
                     422, "disposable_email"));
    assert (refused (signup ("a@tempish.org", "Alice", pass),
                     422, "disposable_email"));

    assert (refused (signup ("a@nomail.org", "Alice", pass),
                     422, "undeliverable_email"));
    assert (refused (signup ("a@nowhere.org", "Alice", pass),
                     422, "undeliverable_email"));

    // Nothing is mailed for them.
    //
    assert (x.mails () == 0);

    // But a failed lookup is no reason to refuse.
    //
    assert (signup ("a@failing.org", "Alice", pass).status == 202);
    assert (x.code ("a@failing.org"));

    // The malformed requests.
    //
    result r (call (x, verb::post, "/v1/account/signup",
                    obj ({{"email", "a@example.org"}})));
    assert (refused (r, 400, "invalid_request"));
  }

  // Refuse the taken username, and mail the registered address that.
  //
  {
    fixture x ("taken");

    create (x, "alice@example.org", "Alice", pass);

    result r (call (x, verb::post, "/v1/account/signup",
                    obj ({{"email", "bob@example.org"},
                          {"username", "alice"},
                          {"password", pass}})));
    assert (r.status == 409 && str (r.body, "code") == "username_taken");

    size_t n (x.mails ());

    r = call (x, verb::post, "/v1/account/signup",
              obj ({{"email", "ALICE@example.org"},
                    {"username", "Other"},
                    {"password", pass}}));
    assert (r.status == 202 && r.body.empty ());

    // The mail says there is an account rather than carries a code.
    //
    assert (x.mails () == n + 1);
    assert (x.code ("ALICE@example.org") == string ());
  }

  // Throttle the mail to an address.
  //
  {
    fixture x ("mail-throttle");

    auto signup = [&x, pass] ()
    {
      return call (x, verb::post, "/v1/account/signup",
                   obj ({{"email", "alice@example.org"},
                         {"username", "Alice"},
                         {"password", pass}}));
    };

    assert (signup ().status == 202);
    assert (signup ().status == 202);
    assert (signup ().status == 202);

    result r (signup ());
    assert (r.status == 429 && r.retry_after == "3600");
    assert (x.mails () == 3);
  }

  // Sign in with the email address or username, and out.
  //
  {
    fixture x ("signin");

    create (x, "alice@example.org", "Alice", pass);

    auto signin = [&x] (const char* l, const char* p)
    {
      return call (x, verb::post, "/v1/account/signin",
                   obj ({{"login", l}, {"password", p}}));
    };

    result r (signin ("alice", pass));
    assert (r.status == 200);
    assert (str (r.body.at ("account").as_object (), "username") == "Alice");

    r = signin ("ALICE@example.org", pass);
    assert (r.status == 200);

    string t (str (r.body, "token"));

    r = signin ("alice", "wrong password");
    assert (r.status == 401 && str (r.body, "code") == "invalid_credentials");

    r = signin ("bob", pass);
    assert (r.status == 401 && str (r.body, "code") == "invalid_credentials");

    // Sign out.
    //
    r = call (x, verb::post, "/v1/account/signout", {}, t);
    assert (r.status == 204);

    r = call (x, verb::get, "/v1/account", {}, t);
    assert (r.status == 401);

    r = call (x, verb::post, "/v1/account/signout", {}, t);
    assert (r.status == 401);
  }

  // Throttle the failed sign-ins for a login from a client, until the
  // window ends, without locking the login for the other clients (the
  // logins are public), but locking it once the guessing from everywhere
  // adds up.
  //
  {
    fixture x ("signin-throttle");

    create (x, "alice@example.org", "Alice", pass);

    auto signin = [&x] (const char* p,
                        int64_t now,
                        const char* host = "192.0.2.1")
    {
      return call (x, verb::post, "/v1/account/signin",
                   obj ({{"login", "alice"}, {"password", p}}), {}, now,
                   host);
    };

    for (int i (0); i != 5; ++i)
      assert (signin ("wrong password", 1700000000).status == 401);

    result r (signin (pass, 1700000000));
    assert (r.status == 429 && r.retry_after == "900");

    assert (signin (pass, 1700000000, "192.0.2.2").status == 200);
    assert (signin (pass, 1700000900).status == 200);

    // Five guesses from each of ten clients lock the login for all.
    //
    for (int i (0); i != 50; ++i)
    {
      string h ("192.0.2." + to_string (10 + i / 5));
      assert (signin ("wrong password", 1700001000, h.c_str ()).status ==
              401);
    }

    r = signin (pass, 1700001000, "192.0.2.99");
    assert (r.status == 429 && r.retry_after == "900");
    assert (signin (pass, 1700001900, "192.0.2.99").status == 200);
  }

  // Reset the password.
  //
  {
    fixture x ("reset");

    string t (create (x, "alice@example.org", "Alice", pass));

    // Nothing is mailed to an address without an account, but the
    // response is the same.
    //
    size_t n (x.mails ());

    result r (call (x, verb::post, "/v1/account/password/forgot",
                    obj ({{"email", "bob@example.org"}})));
    assert (r.status == 202 && x.mails () == n);

    r = call (x, verb::post, "/v1/account/password/forgot",
              obj ({{"email", "alice@example.org"}}));
    assert (r.status == 202 && x.mails () == n + 1);

    optional<string> k (x.code ("alice@example.org"));
    assert (k && k->size () == 6);

    r = call (x, verb::post, "/v1/account/password/reset",
              obj ({{"email", "alice@example.org"},
                    {"code", "000000x"},
                    {"password", "battery staple"}}));
    assert (r.status == 400 && str (r.body, "code") == "invalid_code");

    r = call (x, verb::post, "/v1/account/password/reset",
              obj ({{"email", "alice@example.org"},
                    {"code", k->c_str ()},
                    {"password", "battery staple"}}));
    assert (r.status == 200);

    // The old session has ended, the new one works, and so does the new
    // password (but not the old one).
    //
    assert (call (x, verb::get, "/v1/account", {}, t).status == 401);
    assert (call (x, verb::get, "/v1/account", {},
                  str (r.body, "token")).status == 200);

    assert (call (x, verb::post, "/v1/account/signin",
                  obj ({{"login", "alice"},
                        {"password", "battery staple"}})).status == 200);
    assert (call (x, verb::post, "/v1/account/signin",
                  obj ({{"login", "alice"},
                        {"password", pass}})).status == 401);

    // The code is used up.
    //
    r = call (x, verb::post, "/v1/account/password/reset",
              obj ({{"email", "alice@example.org"},
                    {"code", k->c_str ()},
                    {"password", "another password"}}));
    assert (r.status == 400);
  }

  // Change the password, ending the other sessions.
  //
  {
    fixture x ("change");

    string t1 (create (x, "alice@example.org", "Alice", pass));

    string t2 (str (call (x, verb::post, "/v1/account/signin",
                          obj ({{"login", "alice"},
                                {"password", pass}})).body, "token"));

    result r (call (x, verb::post, "/v1/account/password",
                    obj ({{"password", "wrong password"},
                          {"new_password", "battery staple"}}), t2));
    assert (r.status == 401 && str (r.body, "code") == "invalid_credentials");

    r = call (x, verb::post, "/v1/account/password",
              obj ({{"password", pass},
                    {"new_password", "battery staple"}}), t2);
    assert (r.status == 204);

    assert (call (x, verb::get, "/v1/account", {}, t1).status == 401);
    assert (call (x, verb::get, "/v1/account", {}, t2).status == 200);
  }

  // Routing.
  //
  {
    fixture x ("routing");

    result r (call (x, verb::get, "/v1/account/signup"));
    assert (r.status == 405 && str (r.body, "code") == "method_not_allowed");

    r = call (x, verb::get, "/v1/account/nonexistent");
    assert (r.status == 404 && str (r.body, "code") == "not_found");

    // Malformed JSON.
    //
    http_request rq (verb::post, "/v1/account/signin", 11);
    rq.body () = "{";

    connection c;
    optional<http_response> p (handle_account_request (x.st, c, rq,
                                                       timestamp ()));
    assert (p && p->status == http::status::bad_request);
  }
}
