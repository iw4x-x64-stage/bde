// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_WORKER_HXX
#define OBE_WORKER_HXX

#include <mutex>
#include <atomic>
#include <functional>

#include <boost/asio/thread_pool.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auto-fd.hxx>

namespace obe
{
  struct service_state;

  // The work done off the event loop.
  //
  // Some work blocks for longer than the loop can afford (hashing a
  // password, looking up a domain, handing a mail over to sendmail), and so
  // is done by a pool of worker threads instead. A job runs on a worker
  // thread and returns its continuation, which runs on the loop thread, the
  // only one to touch the service state (see state.hxx), once the loop
  // takes the completions.
  //
  // Note that a job must not touch the service state (or the database),
  // only what it has captured, and that the continuations run in the order
  // the jobs complete, which need not be the order they were submitted in.
  //
  using job_continuation = std::function<void (service_state&)>;
  using job = std::function<job_continuation ()>;

  struct worker_pool
  {
    // The number of jobs submitted and not yet completed, and the most
    // that may be (see submit()).
    //
    std::atomic<size_t> jobs {0};
    size_t              max_jobs = 0;

    // The event descriptor that is readable while there are completions
    // (see take_completions()), for the loop to wait for.
    //
    auto_fd event;

    std::mutex               mutex;
    vector<job_continuation> done; // Guarded by mutex.

    // Note: last, so that the threads are stopped and joined before the
    // rest is destroyed (and the jobs not yet started are discarded).
    //
    optional<boost::asio::thread_pool> threads;
  };

  // Start the worker threads, allowing up to max_jobs jobs at once (see
  // submit()).
  //
  // Throw std::system_error if unable to create the event descriptor or the
  // threads.
  //
  void
  start_workers (worker_pool&, size_t threads, size_t max_jobs);

  // Submit the job, returning false if there are already max_jobs jobs
  // submitted and not completed (and so the work should be refused rather
  // than queued for longer than anyone is willing to wait).
  //
  // If the job throws, then its continuation does nothing (and the failure
  // is logged), so a job that needs to report failures should catch them
  // itself.
  //
  bool
  submit (worker_pool&, job);

  // Take the continuations of the jobs completed so far, clearing the
  // event.
  //
  vector<job_continuation>
  take_completions (worker_pool&);
}

#endif // OBE_WORKER_HXX
