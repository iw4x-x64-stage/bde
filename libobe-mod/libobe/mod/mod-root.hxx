// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_MOD_ROOT_HXX
#define LIBOBE_MOD_MOD_ROOT_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/mod/module.hxx>
#include <libobe/mod/module-options.hxx>

namespace obe
{
  class api;
  class auth;
  class status_report;

  // Dispatch the request to the handler of its path under the dashboard root
  // (see the root option): the authentication (api/auth/...), the status
  // report (status), or the API (api/...). Only serve the last two to the
  // administrators who have logged in (see auth::authorize()). Decline the
  // other requests, for the web server to serve (for example, the
  // dashboard pages).
  //
  // Note that the responses are never to be cached, since they are about
  // the moment and may be confidential.
  //
  class root: public handler
  {
  public:
    root ();

    // Create a shallow copy (handling instance) if initialized and a deep
    // copy (context exemplar) otherwise.
    //
    explicit
    root (const root&);

  private:
    virtual bool
    handle (request&, response&);

    virtual const cli::options&
    cli_options () const
    {
      return options::dashboard::description ();
    }

    virtual option_descriptions
    options ();

    virtual void
    init (const name_values&);

    virtual void
    init (cli::scanner&);

    virtual void
    version ();

  private:
    shared_ptr<status_report> status_report_;
    shared_ptr<api> api_;
    shared_ptr<auth> auth_;

    shared_ptr<options::dashboard> options_;

    // The handler of the request being handled.
    //
    unique_ptr<handler> handler_;
  };
}

#endif // LIBOBE_MOD_MOD_ROOT_HXX
