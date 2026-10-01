// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <atomic>
#include <thread>
#include <string>
#include <cstdlib>  // strtoul()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static uint32_t
number (const char* s)
{
  return static_cast<uint32_t> (strtoul (s, nullptr, 10));
}

// Usage: argv[0] <command> <file> [<argument>...]
//
// publish <file> <version> <players> <pid> [<connections> <busy> <max>
//         <handler>]
//
//   Publish the status to the file, creating it if it does not exist. The
//   loop times are in nanoseconds.
//
// read <file>
//
//   Print the status published to the file or 'unavailable'.
//
// lock <file>
//
//   Open the file for publishing twice, which is expected to fail.
//
// consistency <file>
//
//   Publish many different values from one thread while reading them in
//   another, verifying that every snapshot is consistent, and print
//   'consistent'.
//
int
main (int argc, char* argv[])
try
{
  assert (argc >= 3);

  string c (argv[1]);
  path p (argv[2]);

  if (c == "publish")
  {
    assert (argc == 6 || argc == 10);

    status_file f (create_status_file (p));

    status s;
    s.version = argv[3];
    s.players = number (argv[4]);
    s.pid = number (argv[5]);

    if (argc == 10)
    {
      s.connections = number (argv[6]);
      s.loop_busy = chrono::nanoseconds (number (argv[7]));
      s.loop_max = chrono::nanoseconds (number (argv[8]));
      s.handler_max = chrono::nanoseconds (number (argv[9]));
    }
    s.started = s.updated = system_clock::now ();

    publish_status (f, s);
  }
  else if (c == "read")
  {
    status_file f (open_status_file (p));

    if (optional<status> s = read_status (f))
    {
      assert (s->started <= s->updated);

      cout << "version: " << s->version << endl
           << "pid: " << s->pid << endl
           << "players: " << s->players << endl
           << "connections: " << s->connections << endl
           << "loop: " << s->loop_busy.count () << ' '
                       << s->loop_max.count () << ' '
                       << s->handler_max.count () << endl;
    }
    else
      cout << "unavailable" << endl;
  }
  else if (c == "lock")
  {
    status_file f (create_status_file (p));
    create_status_file (p);
    assert (false);
  }
  else if (c == "consistency")
  {
    status_file w (create_status_file (p));
    status_file r (open_status_file (p));

    constexpr uint32_t n (200000);
    atomic<bool> done (false);

    jthread t ([&w, &done] ()
    {
      status s;
      for (uint32_t i (1); i <= n; ++i)
      {
        s.version = to_string (i);
        s.players = i;
        s.pid = i;
        s.connections = i;
        s.loop_busy = chrono::nanoseconds (i);
        s.loop_max = chrono::nanoseconds (i);
        s.handler_max = chrono::nanoseconds (i);
        s.started = timestamp (chrono::seconds (i));
        s.updated = s.started;
        publish_status (w, s);
      }

      done.store (true, memory_order_release);
    });

    // Every field of a snapshot must come from the same publication.
    //
    // Note that the reader may give up while the writer keeps publishing
    // (see read_status()), say, because it is descheduled in the middle of
    // a publication on a busy machine, but it must not keep giving up.
    //
    size_t snapshots (0);

    for (;;)
    {
      bool d (done.load (memory_order_acquire));

      if (optional<status> s = read_status (r))
      {
        ++snapshots;

        if (s->pid != 0)
        {
          assert (s->version == to_string (s->pid));
          assert (s->players == s->pid);
          assert (s->connections == s->pid);
          assert (s->loop_busy.count () == s->pid);
          assert (s->loop_max.count () == s->pid);
          assert (s->handler_max.count () == s->pid);
          assert (s->started == timestamp (chrono::seconds (s->pid)));
          assert (s->updated == s->started);
        }
      }

      if (d)
        break;
    }

    // Once the writer is done, the reader cannot give up.
    //
    assert (read_status (r));
    assert (snapshots != 0);

    t.join ();
    cout << "consistent" << endl;
  }
  else
    assert (false);
}
catch (const system_error& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
