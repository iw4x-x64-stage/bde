// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <poll.h> // poll()

#include <latch>
#include <atomic>
#include <stdexcept> // runtime_error

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/state.hxx>
#include <obe/worker.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Wait for the event to be signalled, returning false on timeout.
//
static bool
signalled (const worker_pool& p, int ms = 5000)
{
  pollfd f {p.event.get (), POLLIN, 0};
  return poll (&f, 1, ms) == 1;
}

// Take the completions until there are n, running them.
//
static void
complete (worker_pool& p, service_state& st, size_t n)
{
  for (size_t got (0); got != n; )
  {
    assert (signalled (p));

    for (job_continuation& k: take_completions (p))
    {
      k (st);
      ++got;
    }
  }
}

int
main ()
{
  service_state st;

  // Run the jobs, completing on the calling thread.
  //
  {
    worker_pool p;
    start_workers (p, 2, 16);

    vector<int> rs;
    for (int i (0); i != 10; ++i)
      assert (submit (p, [i, &rs] () -> job_continuation
                      {
                        return [i, &rs] (service_state&) {rs.push_back (i);};
                      }));

    complete (p, st, 10);

    sort (rs.begin (), rs.end ());
    for (int i (0); i != 10; ++i)
      assert (rs[i] == i);

    // Nothing more, and the event is clear.
    //
    assert (!signalled (p, 50));
    assert (take_completions (p).empty ());
  }

  // Refuse the jobs beyond the limit, until some complete.
  //
  {
    worker_pool p;
    start_workers (p, 1, 2);

    latch go (1);
    auto blocked = [&go] () -> job_continuation
    {
      go.wait ();
      return [] (service_state&) {};
    };

    assert (submit (p, blocked));
    assert (submit (p, blocked));
    assert (!submit (p, blocked));

    go.count_down ();
    complete (p, st, 2);

    assert (submit (p, blocked));
    complete (p, st, 1);
  }

  // A job that throws (or returns no continuation) completes with a
  // continuation that does nothing.
  //
  {
    worker_pool p;
    start_workers (p, 1, 4);

    assert (submit (p, [] () -> job_continuation
                    {
                      throw runtime_error ("test failure");
                    }));
    assert (submit (p, [] () {return job_continuation ();}));

    complete (p, st, 2);
  }

  // Stop with the jobs in progress and waiting, which are let complete and
  // discarded, respectively.
  //
  {
    atomic<int> ran (0);
    {
      worker_pool p;
      start_workers (p, 1, 8);

      latch started (1);
      latch go (1);

      assert (submit (p, [&] () -> job_continuation
                      {
                        started.count_down ();
                        go.wait ();
                        ++ran;
                        return [] (service_state&) {};
                      }));

      for (int i (0); i != 4; ++i)
        assert (submit (p, [&ran] () -> job_continuation
                        {
                          ++ran;
                          return [] (service_state&) {};
                        }));

      started.wait ();
      p.threads->stop ();
      go.count_down ();
    }

    assert (ran == 1);
  }
}
