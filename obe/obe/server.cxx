// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/server.hxx>

#include <signal.h>        // sigset_t, sig*(), SIG*
#include <unistd.h>        // read(), getpid()
#include <sys/epoll.h>     // epoll_*()
#include <sys/signalfd.h>  // signalfd(), signalfd_siginfo
#include <sys/timerfd.h>   // timerfd_*()

#include <cerrno>

#include <libobe/auto-fd.hxx>

using namespace std;

namespace obe
{
  // The event sources of the server. The source of an event is stored in
  // the event data.
  //
  enum class event_source: uint32_t
  {
    signal, // Termination request.
    timer   // Status publication.
  };

  static void
  watch (const auto_fd& epoll, const auto_fd& fd, event_source s)
  {
    epoll_event e {};
    e.events = EPOLLIN;
    e.data.u32 = static_cast<uint32_t> (s);

    if (epoll_ctl (epoll.get (), EPOLL_CTL_ADD, fd.get (), &e) == -1)
      throw_generic_error (errno, "unable to watch events");
  }

  void
  run_server (status_file& f, const string& version)
  {
    LIBOBE_PRE (f.writable ());
    LIBOBE_PRE (version.size () <= status_version_size);

    // Receive the termination signals through a descriptor rather than a
    // handler, so that they are handled in the event loop, like everything
    // else.
    //
    sigset_t ss;
    sigemptyset (&ss);
    sigaddset (&ss, SIGINT);
    sigaddset (&ss, SIGTERM);

    if (int e = pthread_sigmask (SIG_BLOCK, &ss, nullptr))
      throw_generic_error (e, "unable to block signals");

    auto_fd sfd (signalfd (-1, &ss, SFD_NONBLOCK | SFD_CLOEXEC));

    if (!sfd)
      throw_generic_error (errno, "unable to create signal descriptor");

    // Note that the timer is monotonic so that adjusting the system clock
    // does not disturb the heartbeat. The published times, however, are the
    // system (wall clock) times, which is what the readers compare them to.
    //
    auto_fd tfd (timerfd_create (CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC));

    if (!tfd)
      throw_generic_error (errno, "unable to create timer descriptor");

    {
      timespec p {static_cast<time_t> (status_period.count ()), 0};
      itimerspec t {p, p};

      if (timerfd_settime (tfd.get (), 0, &t, nullptr) == -1)
        throw_generic_error (errno, "unable to start timer");
    }

    auto_fd efd (epoll_create1 (EPOLL_CLOEXEC));

    if (!efd)
      throw_generic_error (errno, "unable to create event descriptor");

    watch (efd, sfd, event_source::signal);
    watch (efd, tfd, event_source::timer);

    status s;
    s.version = version;
    s.pid = static_cast<uint32_t> (getpid ());
    s.started = s.updated = system_clock::now ();

    publish_status (f, s);

    for (bool stop (false); !stop; )
    {
      epoll_event es[2];
      int n (epoll_wait (efd.get (), es, 2, -1));

      if (n == -1)
      {
        if (errno == EINTR)
          continue;

        throw_generic_error (errno, "unable to wait for events");
      }

      for (int i (0); i != n; ++i)
      {
        switch (static_cast<event_source> (es[i].data.u32))
        {
        case event_source::signal:
          {
            // Drain the pending signals. Which one we got does not matter
            // since both mean the same.
            //
            signalfd_siginfo si;
            while (read (sfd.get (), &si, sizeof (si)) == sizeof (si)) ;

            stop = true;
            break;
          }
        case event_source::timer:
          {
            // Consume the expirations. Several of them mean we were not
            // scheduled for a while, which is no reason to publish more than
            // once.
            //
            uint64_t x;
            if (read (tfd.get (), &x, sizeof (x)) != sizeof (x))
              break; // Spurious wakeup.

            s.updated = system_clock::now ();
            publish_status (f, s);
            break;
          }
        }
      }
    }

    s.pid = 0;
    s.updated = system_clock::now ();
    publish_status (f, s);
  }
}
