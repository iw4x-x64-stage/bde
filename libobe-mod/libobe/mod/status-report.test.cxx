// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <cstdlib>  // strtoll()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

#include <libobe/mod/status-report.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static timestamp
time (const char* s)
{
  return timestamp (chrono::seconds (strtoll (s, nullptr, 10)));
}

// Usage: argv[0] <now> [<version> <started> <updated> <pid> <players>
//                       [<connections> <busy> <max> <handler>]]
//
// Print the status report for the status with the specified fields at the
// specified time, or for no status if only the time is specified. The times
// are in seconds since the UNIX epoch, except for the loop load, which is in
// nanoseconds.
//
int
main (int argc, char* argv[])
{
  assert (argc == 2 || argc == 7 || argc == 11);

  optional<status> s;

  if (argc != 2)
  {
    s = status ();
    s->version = argv[2];
    s->started = time (argv[3]);
    s->updated = time (argv[4]);
    s->pid = static_cast<uint32_t> (strtoll (argv[5], nullptr, 10));
    s->players = static_cast<uint32_t> (strtoll (argv[6], nullptr, 10));

    if (argc == 11)
    {
      s->connections = static_cast<uint32_t> (strtoll (argv[7], nullptr, 10));
      s->loop_busy = chrono::nanoseconds (strtoll (argv[8], nullptr, 10));
      s->loop_max = chrono::nanoseconds (strtoll (argv[9], nullptr, 10));
      s->handler_max = chrono::nanoseconds (strtoll (argv[10], nullptr, 10));
    }
  }

  serialize_status_report (cout, s, time (argv[1]));
  cout << endl;
}
