// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/mod-root.hxx>

#include <libobe/version.hxx>
#include <libobe/web/version.hxx>

#include <libobe/mod/version.hxx>
#include <libobe/mod/mod-api.hxx>
#include <libobe/mod/mod-auth.hxx>
#include <libobe/mod/mod-status-report.hxx>

using namespace std;
using namespace obe::cli;

namespace obe
{
  root::
  root ()
      : status_report_ (make_shared<status_report> ()),
        api_ (make_shared<api> ()),
        auth_ (make_shared<auth> ())
  {
  }

  root::
  root (const root& r)
      : handler (r),
        status_report_ (r.initialized_
                        ? r.status_report_
                        : make_shared<status_report> (*r.status_report_)),
        api_ (r.initialized_ ? r.api_ : make_shared<api> (*r.api_)),
        auth_ (r.initialized_ ? r.auth_ : make_shared<auth> (*r.auth_)),
        options_ (r.initialized_ ? r.options_ : nullptr)
  {
  }

  // The options of all the handlers.
  //
  option_descriptions root::
  options ()
  {
    option_descriptions r (handler::options ());

    append (r, status_report_->options ());
    append (r, api_->options ());
    append (r, auth_->options ());

    return r;
  }

  void root::
  init (const name_values& v)
  {
    // Initialize the handlers with their options.
    //
    auto sub_init = [this, &v] (handler& h, const char* name)
    {
      try
      {
        h.init (filter (v, h.options ()), *log_);
      }
      catch (const std::exception& e)
      {
        throw runtime_error (string (name) + ": " + e.what ());
      }
    };

    sub_init (*status_report_, "status_report");
    sub_init (*api_, "api");
    sub_init (*auth_, "auth");

    // And then ourselves.
    //
    handler::init (filter (v, convert (options::dashboard::description ())));
  }

  void root::
  init (scanner& s)
  {
    HANDLER_DIAG;

    options_ = make_shared<options::dashboard> (
      s, unknown_mode::fail, unknown_mode::fail);

    // Normalize the root as starting and ending with a slash.
    //
    string r (options_->root ());

    if (r.empty () || r.front () != '/')
      r.insert (0, 1, '/');

    if (r.back () != '/')
      r += '/';

    options_->root (move (r));
  }

  bool root::
  handle (request& rq, response& rs)
  {
    HANDLER_DIAG;

    const string& r (options_->root ());
    string p (rq.path ().string ());

    if (p.compare (0, r.size (), r) != 0)
      return false;

    string l (p, r.size ());

    bool authn (l.compare (0, 9, "api/auth/") == 0);

    if (!authn &&
        l != "status" &&
        l != "api" && l.compare (0, 4, "api/") != 0)
      return false;

    rs.header ("Cache-Control", "no-store");
    rs.header ("X-Content-Type-Options", "nosniff");

    // Note that the handler instance only lives as long as the request.
    //
    if (authn)
    {
      unique_ptr<auth> h (new auth (*auth_));
      h->subpath = path (string (l, 9));
      handler_ = move (h);
    }
    else
    {
      if (!auth (*auth_).authorize (rq, rs, *log_))
        return true;

      if (l == "status")
      {
        handler_.reset (new status_report (*status_report_));
      }
      else
      {
        unique_ptr<api> h (new api (*api_));
        h->subpath = path (l.size () > 4 ? string (l, 4) : string ());
        handler_ = move (h);
      }
    }

    return handler_->handle (rq, rs, *log_);
  }

  void root::
  version ()
  {
    HANDLER_DIAG;

    info << "module " << LIBOBE_MOD_VERSION_ID
         << ", libobe " << LIBOBE_VERSION_ID
         << ", libobe-web " << LIBOBE_WEB_VERSION_ID;
  }
}
