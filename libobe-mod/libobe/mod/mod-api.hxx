// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_MOD_API_HXX
#define LIBOBE_MOD_MOD_API_HXX

#include <mutex>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

#include <libobe/mod/module.hxx>
#include <libobe/mod/module-options.hxx>

namespace obe
{
  // Serve the dashboard API (see api.hxx) as JSON, from the server database,
  // which is opened for reading on the first request:
  //
  // players?search=<s>&online&sort=<s>&page=<n>&per_page=<n>
  // players/<id>
  // metrics?from=<t>&to=<t>&points=<n>
  // summary
  //
  // The metrics period is the last day by default.
  //
  // The response status is 400 if the request is invalid, 404 if there is
  // no such resource (for example, user), and 503 if the database cannot be
  // read, with the reason as the JSON object {"error":"<reason>"} in all
  // these cases.
  //
  class api: public handler
  {
  public:
    api () = default;

    // Create a shallow copy (handling instance) if initialized and a deep
    // copy (context exemplar) otherwise.
    //
    explicit
    api (const api&);

    // The request path relative to the API root (for example, players/1),
    // which the dispatching handler sets before handling (see root).
    //
    path subpath;

    virtual bool
    handle (request&, response&);

    virtual const cli::options&
    cli_options () const
    {
      return options::api::description ();
    }

  private:
    virtual void
    init (cli::scanner&);

    // Return the database, opening it if necessary, or the reason it cannot
    // be read.
    //
    shared_ptr<database>
    open (string& reason);

    // Forget the database, for it to be reopened, for example, because it
    // has been replaced or its schema migrated.
    //
    void
    forget ();

  private:
    // The database, which is shared by the handling instances of a context
    // exemplar, and so by the request threads of an Apache process.
    //
    struct source
    {
      path file;

      std::mutex mutex;
      shared_ptr<database> db; // Guarded by mutex.
    };

    shared_ptr<options::api> options_;
    shared_ptr<source> source_;
  };
}

#endif // LIBOBE_MOD_MOD_API_HXX
