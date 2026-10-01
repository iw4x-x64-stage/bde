// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/worker.hxx>

#include <sys/eventfd.h> // eventfd()
#include <unistd.h>      // read(), write()

#include <cerrno>
#include <iostream>

#include <boost/asio/post.hpp>

using namespace std;

namespace obe
{
  // Run the job and hand its continuation over to the loop.
  //
  static void
  run (worker_pool& p, const job& j)
  {
    job_continuation c;
    try
    {
      c = j ();
    }
    catch (const std::exception& e)
    {
      cerr << "warning: job failed: " << e.what () << endl;
    }

    if (!c)
      c = [] (service_state&) {};

    bool signal;
    {
      lock_guard<std::mutex> l (p.mutex);

      signal = p.done.empty ();
      p.done.push_back (move (c));
    }

    --p.jobs;

    // Note that the event only needs to be signalled when the first
    // completion arrives, since the loop takes them all at once.
    //
    if (signal)
    {
      uint64_t one (1);
      while (write (p.event.get (), &one, sizeof (one)) == -1 &&
             errno == EINTR) ;
    }
  }

  void
  start_workers (worker_pool& p, size_t n, size_t max_jobs)
  {
    LIBOBE_PRE (n != 0 && max_jobs != 0);
    LIBOBE_PRE (!p.threads);

    p.event = auto_fd (eventfd (0, EFD_NONBLOCK | EFD_CLOEXEC));

    if (!p.event)
      throw_generic_error (errno, "unable to create event descriptor");

    p.max_jobs = max_jobs;
    p.threads.emplace (n);
  }

  bool
  submit (worker_pool& p, job j)
  {
    LIBOBE_PRE (j);
    LIBOBE_PRE (p.threads);

    // Reserve a place, giving it back if there is none.
    //
    if (++p.jobs > p.max_jobs)
    {
      --p.jobs;
      return false;
    }

    boost::asio::post (*p.threads, [&p, j = move (j)] {run (p, j);});
    return true;
  }

  vector<job_continuation>
  take_completions (worker_pool& p)
  {
    vector<job_continuation> r;

    lock_guard<std::mutex> l (p.mutex);

    // Clear the event while holding the lock, so that a completion that
    // arrives after we take them signals it anew.
    //
    uint64_t x;
    while (read (p.event.get (), &x, sizeof (x)) == -1 && errno == EINTR) ;

    r.swap (p.done);
    return r;
  }
}
