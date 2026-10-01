// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/mod-api.hxx>

#include <charconv>  // from_chars()
#include <stdexcept> // invalid_argument, runtime_error

#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/exception.hxx>

#include <libobe/mod/api.hxx>

using namespace std;
using namespace obe::cli;

namespace json = boost::json;

// Share the database with the context exemplar (see status_report for
// the same arrangement).
//
obe::api::
api (const api& r)
    : handler (r),
      options_ (r.initialized_ ? r.options_ : nullptr),
      source_ (r.initialized_ ? r.source_ : nullptr)
{
}

void obe::api::
init (scanner& s)
{
  options_ = make_shared<options::api> (
    s, unknown_mode::fail, unknown_mode::fail);

  source_ = make_shared<source> ();
  source_->file = path (options_->database ());
}

shared_ptr<obe::database> obe::api::
open (string& reason)
{
  HANDLER_DIAG;

  source& src (*source_);
  lock_guard<std::mutex> l (src.mutex);

  if (src.db == nullptr)
  {
    try
    {
      src.db = open_database_readonly (src.file);
    }
    catch (const odb::exception& e)
    {
      reason = "unable to open database: " + string (e.what ());
    }
    catch (const runtime_error& e)
    {
      reason = e.what ();
    }

    if (src.db == nullptr)
      l1 ([&]{trace << src.file.string () << ": " << reason;});
  }

  return src.db;
}

void obe::api::
forget ()
{
  lock_guard<std::mutex> l (source_->mutex);
  source_->db = nullptr;
}

// Return the value of the request parameter, if any. The parameter without
// a value is treated as having the empty one.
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

template <typename T>
static T
number (const optional<string>& v, const char* n, T def)
{
  if (!v)
    return def;

  T r;
  const char* e (v->data () + v->size ());
  from_chars_result x (from_chars (v->data (), e, r));

  if (v->empty () || x.ec != errc () || x.ptr != e)
    throw invalid_argument (string ("invalid ") + n + " '" + *v + "'");

  return r;
}

bool obe::api::
handle (request& rq, response& rs)
{
  HANDLER_DIAG;

  auto respond = [&rs] (status_code s, const string& m)
  {
    json::object o;
    o["error"] = m;
    rs.content (s, "application/json;charset=utf-8") << json::serialize (o);
    return true;
  };

  vector<string> ss;
  for (const auto& s: subpath)
  {
    if (!s.empty ())
      ss.push_back (s.string ());
  }

  string reason;
  shared_ptr<database> db (open (reason));

  if (db == nullptr)
    return respond (web::status_service_unavailable, reason);

  const name_values& ps (rq.parameters (0 /* limit */, true /* url_only */));

  ostringstream os;

  try
  {
    if (ss.size () == 1 && ss[0] == "players")
    {
      players_query q;

      if (optional<string> v = parameter (ps, "search"))
        q.search = *v;

      if (optional<string> v = parameter (ps, "sort"))
        q.sort = *v;

      if (optional<string> v = parameter (ps, "online"))
        q.online = *v != "0" && *v != "false";

      q.page = number (parameter (ps, "page"), "page", q.page);
      q.per_page = number (parameter (ps, "per_page"), "per_page",
                           q.per_page);

      serialize_players (os, *db, q);
    }
    else if (ss.size () == 2 && ss[0] == "players")
    {
      optional<uint64_t> id (parse_user_id (ss[1]));

      if (!id)
        throw invalid_argument ("invalid user id '" + ss[1] + "'");

      if (!serialize_player (os, *db, *id))
        return respond (web::status_not_found, "unknown user " + ss[1]);
    }
    else if (ss.size () == 1 && ss[0] == "metrics")
    {
      int64_t now (std::chrono::duration_cast<std::chrono::seconds> (
                     system_clock::now ().time_since_epoch ()).count ());

      metrics_query q;
      q.to = number (parameter (ps, "to"), "to", now + 1);
      q.from = number (parameter (ps, "from"), "from", q.to - 86400);
      q.max_points = number (parameter (ps, "points"), "points",
                             q.max_points);

      serialize_metrics (os, *db, q);
    }
    else if (ss.size () == 1 && ss[0] == "summary")
    {
      serialize_summary (os, *db);
    }
    else
      return respond (web::status_not_found,
                      "unknown API " + subpath.string ());
  }
  catch (const invalid_argument& e)
  {
    return respond (web::status_bad_request, e.what ());
  }
  catch (const odb::exception& e)
  {
    // Perhaps the database has been replaced or its schema migrated, so
    // reopen it next time.
    //
    error << "database failure: " << e.what ();

    forget ();
    return respond (web::status_service_unavailable,
                  string ("database failure: ") + e.what ());
  }

  rs.content (web::status_ok, "application/json;charset=utf-8") << os.str ();
  return true;
}
