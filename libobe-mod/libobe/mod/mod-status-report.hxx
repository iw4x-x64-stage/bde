// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_MOD_STATUS_REPORT_HXX
#define LIBOBE_MOD_MOD_STATUS_REPORT_HXX

#include <mutex>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

#include <libobe/mod/module.hxx>
#include <libobe/mod/module-options.hxx>

namespace obe
{
  // Serve the status report (see serialize_status_report()) as JSON.
  //
  // The response status is 200 if the status is available and 503 if the
  // status file cannot be read (for example, because the server has never
  // run).
  //
  class status_report: public handler
  {
  public:
    status_report () = default;

    // Create a shallow copy (handling instance) if initialized and a deep
    // copy (context exemplar) otherwise.
    //
    explicit
    status_report (const status_report&);

    virtual bool
    handle (request&, response&);

    virtual const cli::options&
    cli_options () const
    {
      return options::status_report::description ();
    }

  private:
    virtual void
    init (cli::scanner&);

    virtual void
    version ();

    // Read the status, (re)opening the status file if necessary.
    //
    optional<status>
    read (timestamp now);

  private:
    // The mapping of the status file, which is shared by the handling
    // instances of a context exemplar, and so by the request threads of an
    // Apache process.
    //
    // The file is opened on the first request, since the server may start
    // after Apache, and reopened whenever the status it contains is not
    // current, in case the file has been replaced. So while the server runs,
    // a request involves no system calls.
    //
    struct source
    {
      path file;

      std::mutex mutex;
      shared_ptr<const status_file> mapping; // Guarded by mutex.
    };

    shared_ptr<options::status_report> options_;
    shared_ptr<source> source_;
  };
}

#endif // LIBOBE_MOD_MOD_STATUS_REPORT_HXX
