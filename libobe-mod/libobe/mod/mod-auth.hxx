// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_MOD_AUTH_HXX
#define LIBOBE_MOD_MOD_AUTH_HXX

#include <mutex>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/access-control.hxx>

#include <libobe/mod/module.hxx>
#include <libobe/mod/module-options.hxx>

namespace obe
{
  // Serve the administrator authentication (see access-control.hxx and
  // auth.hxx) as JSON, from the access database, which is opened on the
  // first request:
  //
  // POST login    Log in with the email and password parameters (as
  //               application/x-www-form-urlencoded), starting a session
  //               and setting its cookie. Respond with the session (as
  //               session below).
  //
  // POST logout   End the session, if any, and clear its cookie. Respond
  //               with 204 (no content).
  //
  // GET  session  Respond with the session:
  //
  //               {"email":"<email>","created":<t>,"expires":<t>}
  //
  // The response status is 400 if the request is invalid or the
  // credentials are (that is, there is no such administrator or the
  // password is wrong, which are not told apart), 401 if there is no
  // session, 403 if the request is cross-site, 405 if the method is wrong,
  // 429 if the logins are throttled (with Retry-After), and 503 if the
  // database cannot be used, with the reason as the JSON object
  // {"error":"<reason>"} in all these cases.
  //
  // Also authorize the requests for the rest of the dashboard (see
  // authorize()).
  //
  class auth: public handler
  {
  public:
    auth () = default;

    // Create a shallow copy (handling instance) if initialized and a deep
    // copy (context exemplar) otherwise.
    //
    explicit
    auth (const auth&);

    // The request path relative to the authentication root (for example,
    // login), which the dispatching handler sets before handling (see
    // root).
    //
    path subpath;

    virtual bool
    handle (request&, response&);

    // Return true if the request comes with the cookie of a current
    // session. Otherwise, respond with 401 (clearing the cookie, if any) or
    // with 503 if the database cannot be used, and return false.
    //
    bool
    authorize (request&, response&, log&);

    virtual const cli::options&
    cli_options () const
    {
      return options::auth::description ();
    }

  private:
    virtual void
    init (cli::scanner&);

    // Return the database, opening it if necessary, or the reason it cannot
    // be used.
    //
    shared_ptr<database>
    open (string& reason);

    // Forget the database, for it to be reopened.
    //
    void
    forget ();

    bool
    login (request&, response&, database&);

    bool
    logout (request&, response&, database&);

    bool
    session (request&, response&, database&);

    // Set the session cookie or, if the token is empty, clear it.
    //
    static void
    set_cookie (response&, const string& token, int64_t max_age);

  private:
    // The database, which is shared by the handling instances of a context
    // exemplar, and so by the request threads of an Apache process (see
    // api for the same arrangement).
    //
    struct source
    {
      path file;

      std::mutex mutex;
      shared_ptr<database> db; // Guarded by mutex.
    };

    shared_ptr<options::auth> options_;
    shared_ptr<source> source_;

    session_policy policy_;
  };
}

#endif // LIBOBE_MOD_MOD_AUTH_HXX
