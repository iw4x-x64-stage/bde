// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <cerrno>   // EWOULDBLOCK
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>
#include <libobe/version.hxx>

#include <obe/version.hxx>
#include <obe/server.hxx>
#include <obe/obe-options.hxx>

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

    run_server (f, OBE_VERSION_ID);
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
