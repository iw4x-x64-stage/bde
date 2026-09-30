// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <signal.h> // kill(), sig*(), SIG*
#include <unistd.h> // getpid()

#include <thread>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

#include <obe/server.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Run the server in this process until it has published its heartbeat and
// then ask it to stop the way the service manager would.
//
int
main ()
{
  path p (std::filesystem::temp_directory_path () /
          ("obe-server-" + to_string (getpid ())));

  // Block the termination signal before starting the thread that sends it,
  // so that it is received by the server rather than terminates us.
  //
  sigset_t ss;
  sigemptyset (&ss);
  sigaddset (&ss, SIGTERM);
  assert (pthread_sigmask (SIG_BLOCK, &ss, nullptr) == 0);

  {
    status_file w (create_status_file (p));
    status_file r (open_status_file (p));

    thread t ([&r] ()
    {
      for (;; this_thread::sleep_for (chrono::milliseconds (10)))
      {
        optional<status> s (read_status (r));

        if (s && s->pid != 0 && s->updated > s->started)
          break;
      }

      kill (getpid (), SIGTERM);
    });

    run_server (w, "1.2.3");
    t.join ();

    optional<status> s (read_status (r));

    assert (s);
    assert (s->version == "1.2.3");
    assert (s->pid == 0);
    assert (s->updated - s->started >= status_period);
  }

  std::filesystem::remove (p);
}
