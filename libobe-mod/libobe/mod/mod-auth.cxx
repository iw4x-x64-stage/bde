// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/mod-auth.hxx>

#include <sstream>
#include <stdexcept> // runtime_error, invalid_argument

#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/exception.hxx>

#include <libobe/crypto.hxx>

#include <libobe/mod/auth.hxx>

using namespace std;
using namespace obe::cli;

namespace json = boost::json;

// The most of the login form content we read, which is plenty for an email
// address and a password of the maximum length.
//
static const size_t max_login_content = 4096;

// The most of the user agent we keep.
//
static const size_t max_agent = 256;

static int64_t
now ()
{
  return chrono::duration_cast<chrono::seconds> (
    obe::system_clock::now ().time_since_epoch ()).count ();
}

static bool
respond (obe::response& rs, obe::status_code s, const json::object& o)
{
  rs.content (s, "application/json;charset=utf-8") << json::serialize (o);
  return true;
}

static bool
respond_error (obe::response& rs, obe::status_code s, const string& m)
{
  json::object o;
  o["error"] = m;
  return respond (rs, s, o);
}

// Return the value of the request parameter, if any (see api for the
// same).
//
static optional<string>
parameter (const obe::name_values& ps, const char* n)
{
  for (const obe::name_value& p: ps)
  {
    if (p.name == n)
      return p.value ? *p.value : string ();
  }

  return nullopt;
}

obe::auth::
auth (const auth& r)
    : handler (r),
      options_ (r.initialized_ ? r.options_ : nullptr),
      source_ (r.initialized_ ? r.source_ : nullptr),
      policy_ (r.policy_)
{
}

void obe::auth::
init (scanner& s)
{
  HANDLER_DIAG;

  options_ = make_shared<options::auth> (
    s, unknown_mode::fail, unknown_mode::fail);

  if (options_->session_lifetime () == 0)
    fail << "session-lifetime must be positive";

  if (options_->session_idle () == 0)
    fail << "session-idle must be positive";

  policy_.lifetime = options_->session_lifetime ();
  policy_.idle = options_->session_idle ();

  source_ = make_shared<source> ();
  source_->file = path (options_->access ());
}

shared_ptr<obe::database> obe::auth::
open (string& reason)
{
  HANDLER_DIAG;

  source& src (*source_);
  lock_guard<std::mutex> l (src.mutex);

  if (src.db == nullptr)
  {
    try
    {
      src.db = open_access_database (src.file);
    }
    catch (const odb::exception& e)
    {
      reason = "unable to open access database: " + string (e.what ());
    }
    catch (const system_error& e)
    {
      reason = "unable to open access database: " + string (e.what ());
    }

    // Unlike the server's database, this one must always be usable, and so
    // not being able to open it is an error rather than an irregularity.
    //
    if (src.db == nullptr)
      error << src.file.string () << ": " << reason;
  }

  return src.db;
}

void obe::auth::
forget ()
{
  lock_guard<std::mutex> l (source_->mutex);
  source_->db = nullptr;
}

void obe::auth::
set_cookie (response& rs, const string& token, int64_t max_age)
{
  chrono::seconds a (max_age);

  rs.cookie (session_cookie,
             token.c_str (),
             &a,
             "/",
             nullptr /* domain */,
             true    /* secure */,
             true    /* http_only */,
             "Strict",
             false   /* buffer */);
}

bool obe::auth::
authorize (request& rq, response& rs, log& l)
{
  log_ = &l;

  HANDLER_DIAG;

  optional<string> t (session_token (rq.cookies ()));

  if (t)
  {
    string reason;
    shared_ptr<database> db (open (reason));

    if (db == nullptr)
    {
      respond_error (rs, web::status_service_unavailable, reason);
      return false;
    }

    try
    {
      if (authenticate (*db, *t, now (), policy_))
        return true;
    }
    catch (const odb::exception& e)
    {
      error << "access database failure: " << e.what ();

      forget ();
      respond_error (rs, web::status_service_unavailable,
                     string ("access database failure: ") + e.what ());
      return false;
    }

    // The session has ended, so clear its cookie.
    //
    set_cookie (rs, string (), 0);
  }

  respond_error (rs, web::status_unauthorized, "authentication required");
  return false;
}

bool obe::auth::
handle (request& rq, response& rs)
{
  HANDLER_DIAG;

  string op (subpath.string ());

  // Check the method and, for the requests that change the state, the
  // origin.
  //
  const char* m (op == "session" ? "GET" :
                 op == "login" || op == "logout" ? "POST" :
                 nullptr);

  if (m == nullptr)
    return respond_error (rs, web::status_not_found,
                          "unknown API auth/" + op);

  if (rq.method () != m)
  {
    rs.header ("Allow", m);
    return respond_error (rs, web::status_method_not_allowed,
                          string ("method must be ") + m);
  }

  if (op != "session" && !same_origin (rq.headers ()))
  {
    l1 ([&]{trace << "cross-site request for auth/" << op << " from "
                  << sanitize (header (rq.headers (), ":Client-IP")
                               .value_or (string ()));});

    return respond_error (rs, web::status_forbidden, "cross-site request");
  }

  string reason;
  shared_ptr<database> db (open (reason));

  if (db == nullptr)
    return respond_error (rs, web::status_service_unavailable, reason);

  try
  {
    return op == "login"  ? login (rq, rs, *db)  :
           op == "logout" ? logout (rq, rs, *db) :
                            session (rq, rs, *db);
  }
  catch (const odb::exception& e)
  {
    error << "access database failure: " << e.what ();

    forget ();
    return respond_error (rs, web::status_service_unavailable,
                          string ("access database failure: ") + e.what ());
  }
}

bool obe::auth::
login (request& rq, response& rs, database& db)
{
  HANDLER_DIAG;

  // Note that the parameters must be read before the cookie is set, which
  // discards the unread content.
  //
  const name_values& ps (rq.parameters (max_login_content));
  const name_values& hs (rq.headers ());

  optional<string> e (parameter (ps, "email"));
  optional<string> p (parameter (ps, "password"));

  if (!e || e->empty () || !p || p->empty ())
    return respond_error (rs, web::status_bad_request,
                          "email and password are required");

  login_request lr;
  lr.email = move (*e);
  lr.password = move (*p);
  lr.address = header (hs, ":Client-IP").value_or (string ());
  lr.agent = header (hs, "User-Agent").value_or (string ()).substr (
    0, max_agent);
  lr.now = now ();

  login_result r;
  try
  {
    r = obe::login (db, lr, policy_);
  }
  catch (const invalid_argument& x)
  {
    // The password hash in the database is invalid, which is for the
    // operator to fix. Note that the response must not tell this case apart
    // (as the diagnostics would), since that would tell that the
    // administrator exists.
    //
    error << "administrator " << sanitize (lr.email) << ": " << x.what ();

    return respond_error (rs, web::status_internal_server_error,
                          "internal server error");
  }

  // Log the outcome for the operator (and, say, fail2ban), with the values
  // that come from the client sanitized.
  //
  string who (sanitize (lr.email) + " from " + sanitize (lr.address));

  switch (r.status)
  {
  case login_status::success:
    {
      info << "administrator " << who << " logged in";

      set_cookie (rs, r.token, r.expires - lr.now);

      json::object o;
      o["email"] = r.email;
      o["created"] = lr.now;
      o["expires"] = r.expires;
      return respond (rs, web::status_ok, o);
    }
  case login_status::invalid:
    {
      warn << "failed login for " << who;

      return respond_error (rs, web::status_bad_request,
                            "invalid login credentials");
    }
  case login_status::throttled:
    {
      warn << "throttled login for " << who;

      string a (to_string (r.retry_after));
      rs.header ("Retry-After", a.c_str ());

      json::object o;
      o["error"] = "too many failed logins, try again later";
      o["retry_after"] = r.retry_after;
      return respond (rs, web::status_too_many_requests, o);
    }
  }

  assert (false);
  return true;
}

bool obe::auth::
logout (request& rq, response& rs, database& db)
{
  HANDLER_DIAG;

  if (optional<string> t = session_token (rq.cookies ()))
  {
    obe::logout (db, *t);
    set_cookie (rs, string (), 0);
  }

  rs.status (web::status_no_content);
  return true;
}

bool obe::auth::
session (request& rq, response& rs, database& db)
{
  HANDLER_DIAG;

  optional<string> t (session_token (rq.cookies ()));
  optional<session_info> s;

  if (t)
  {
    s = authenticate (db, *t, now (), policy_);

    if (!s)
      set_cookie (rs, string (), 0);
  }

  if (!s)
    return respond_error (rs, web::status_unauthorized,
                          "authentication required");

  ostringstream os;
  serialize_session (os, *s);

  rs.content (web::status_ok, "application/json;charset=utf-8") << os.str ();
  return true;
}
