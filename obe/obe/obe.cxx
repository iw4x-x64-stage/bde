// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <sys/resource.h> // getrlimit(), setrlimit()

#include <cerrno>   // EWOULDBLOCK
#include <limits>   // numeric_limits
#include <fstream>
#include <iostream>
#include <filesystem> // read_symlink()

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/crypto.hxx> // check_ciphers()
#include <libobe/status.hxx>
#include <libobe/email.hxx>
#include <libobe/version.hxx>

#include <odb/exception.hxx>

#include <obe/version.hxx>
#include <obe/server.hxx>
#include <libobe/database.hxx>
#include <obe/obe-options.hxx>
#include <obe/administration.hxx>

using namespace std;

namespace obe
{
  static_assert (sizeof (OBE_VERSION_ID) - 1 <= status_version_size,
                 "version does not fit into the status block");

  static const char* help_info (
    "  info: run 'obe --help' for more information");

  static int
  main (int argc, char* argv[])
  try
  {
    cli::argv_scanner scan (argc, argv);
    options ops (scan, cli::unknown_mode::fail, cli::unknown_mode::fail);

    // Version.
    //
    if (ops.version ())
    {
      cout << "obe " << OBE_VERSION_ID << endl
           << "libobe " << LIBOBE_VERSION_ID << endl
           << "Copyright (c) the IW4x authors (see the AUTHORS file)." << endl
           << "This is free software released under the AGPL-3.0-only "
           << "license." << endl;

      return 0;
    }

    // Help.
    //
    if (ops.help ())
    {
      print_usage (cout);
      return 0;
    }

    // Administrators.
    //
    if (administration (ops))
    {
      administer (ops);
      return 0;
    }

    if (ops.max_connections () == 0 ||
        ops.max_connections () > numeric_limits<uint32_t>::max ())
      throw runtime_error ("invalid --max-connections value " +
                           to_string (ops.max_connections ()));

    if (ops.workers () == 0 || ops.workers () > 64)
      throw runtime_error ("invalid --workers value " +
                           to_string (ops.workers ()));

    if (ops.metrics_period () < 10 || ops.metrics_period () > 86400)
      throw runtime_error ("invalid --metrics-period value " +
                           to_string (ops.metrics_period ()));

    // Make sure we can have a descriptor for each connection (plus a few of
    // our own), raising the soft limit if necessary.
    //
    {
      rlimit l;
      if (getrlimit (RLIMIT_NOFILE, &l) == -1)
        throw_generic_error (errno, "unable to query descriptor limit");

      rlim_t n (static_cast<rlim_t> (ops.max_connections ()) + 64);

      if (l.rlim_cur != RLIM_INFINITY && l.rlim_cur < n)
      {
        if (l.rlim_max != RLIM_INFINITY && l.rlim_max < n)
          throw runtime_error ("descriptor limit " + to_string (l.rlim_max) +
                               " is too low for " +
                               to_string (ops.max_connections ()) +
                               " connections");

        l.rlim_cur = n;

        if (setrlimit (RLIMIT_NOFILE, &l) == -1)
          throw_generic_error (errno, "unable to raise descriptor limit");
      }
    }

    // Listen before creating the status file so that we don't leave it
    // behind if unable to.
    //
    server_config c;
    c.lobby = listen_socket (ops.address (), ops.lobby_port ());
    c.http = listen_socket (ops.address (), ops.http_port ());
    c.bandwidth = datagram_socket (ops.address (), ops.bandwidth_port ());
    c.max_connections = ops.max_connections ();
    c.workers = ops.workers ();

    // The accounts.
    //
    if (ops.account_port_specified ())
    {
      if (!ops.mail_from_specified () || ops.mail_from ().empty ())
        throw runtime_error ("--mail-from must be specified with "
                             "--account-port");

      c.mail.from = ops.mail_from ();
      c.mail.sendmail = ops.sendmail ();
      c.require_accounts = ops.require_accounts ();

      // The disposable email data is installed next to the executable's
      // directory (bin/../share/obe/).
      //
      auto data = [] (const char* n)
      {
        return (std::filesystem::read_symlink ("/proc/self/exe").parent_path ().
                parent_path () / "share" / "obe" / n).string ();
      };

      auto read = [] (const string& f)
      {
        ifstream is (f);
        if (!is)
          throw_generic_error (errno, "unable to open " + f);

        try
        {
          return read_domains (is, f);
        }
        catch (const invalid_argument& e)
        {
          throw runtime_error (e.what ());
        }
      };

      c.disposable.domains = read (ops.disposable_domains_specified ()
                                   ? ops.disposable_domains ()
                                   : data ("disposable-domains"));

      c.disposable.hosts = read (ops.disposable_mail_hosts_specified ()
                                 ? ops.disposable_mail_hosts ()
                                 : data ("disposable-mail-hosts"));

      if (ops.allowed_domains_specified ())
        c.disposable.allowed = read (ops.allowed_domains ());

      c.account = listen_socket (ops.account_address (), ops.account_port ());
    }
    else if (ops.require_accounts ())
      throw runtime_error ("--require-accounts requires --account-port");

    try
    {
      c.db = open_database (ops.database ());
    }
    catch (const odb::exception& e)
    {
      throw runtime_error ("unable to open database " + ops.database () +
                           ": " + e.what ());
    }

    c.publisher_files = ops.publisher_files ();
    c.recordings = ops.recordings ();
    c.metrics_period = std::chrono::seconds (ops.metrics_period ());
    c.metrics_retention = std::chrono::days (ops.metrics_retention ());

    // Better to learn now than with the first encrypted message that this
    // OpenSSL lacks a cipher the protocol needs (see crypto.hxx).
    //
    check_ciphers ();

    path sf (ops.status ());

    status_file f ([&sf] ()
    {
      try
      {
        return create_status_file (sf);
      }
      catch (const system_error& e)
      {
        // Make the common reason for failing to lock more understandable.
        //
        if (e.code ().value () == EWOULDBLOCK)
          throw runtime_error ("another obe process is publishing to " +
                               sf.native ());

        throw;
      }
    } ());

    run_server (f, OBE_VERSION_ID, c);
    return 0;
  }
  catch (const cli::exception& e)
  {
    cerr << "error: " << e << endl << help_info << endl;
    return 1;
  }
  catch (const std::exception& e)
  {
    cerr << "error: " << e.what () << endl;
    return 1;
  }
}

int
main (int argc, char* argv[])
{
  return obe::main (argc, argv);
}
