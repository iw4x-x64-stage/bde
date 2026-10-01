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
  class status_report;

  // Dispatch the request to the handler of its path under the dashboard root
  // (see the root option): the status report (status) or the API (api/...).
  // Decline the other requests, for the web server to serve (for example,
  // the dashboard pages).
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

    shared_ptr<options::dashboard> options_;

    // The handler of the request being handled.
    //
    unique_ptr<handler> handler_;
  };
}

#endif // LIBOBE_MOD_MOD_ROOT_HXX
