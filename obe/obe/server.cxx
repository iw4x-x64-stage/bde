// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/server.hxx>

#include <netdb.h>         // getaddrinfo()
#include <signal.h>        // sigset_t, sig*(), SIG*
#include <unistd.h>        // read(), getpid()
#include <arpa/inet.h>     // inet_ntop(), ntohs()
#include <netinet/in.h>    // sockaddr_in*
#include <netinet/tcp.h>   // TCP_NODELAY
#include <sys/epoll.h>     // epoll_*()
#include <sys/socket.h>    // socket(), bind(), listen(), accept4()
#include <sys/signalfd.h>  // signalfd(), signalfd_siginfo
#include <sys/timerfd.h>   // timerfd_*()

#include <cerrno>
#include <limits>   // numeric_limits
#include <cstring>  // strerror(), memcpy()
#include <iostream>

#include <odb/exception.hxx>

#include <libobe/crypto.hxx> // crypto_error

#include <obe/http.hxx>
#include <obe/metrics.hxx>
#include <obe/presence.hxx>
#include <obe/worker.hxx>
#include <obe/deferral.hxx>
#include <obe/connection.hxx>
#include <obe/http-service.hxx>
#include <obe/account-service.hxx>
#include <obe/lobby-service.hxx>
#include <obe/social-service.hxx>
#include <obe/matchmaking-service.hxx>

using namespace std;

namespace obe
{
  // The event sources of the server. The source of an event is stored in
  // the top byte of the event data and, for a connection, its slot index
  // and generation (see below) in the rest. For a listener, the index is
  // the protocol of its connections.
  //
  enum class event_source: uint8_t
  {
    signal,     // Termination request.
    timer,      // Status publication and idle connection sweep.
    listener,   // Incoming connection.
    connection, // Connection I/O.
    datagram,   // Bandwidth test datagrams.
    work        // Work done off the loop completed.
  };

  static inline uint64_t
  event_data (event_source s,
              uint32_t index = 0,
              uint32_t generation = 0) noexcept
  {
    return static_cast<uint64_t> (s) << 56                     |
           static_cast<uint64_t> (generation & 0xffffff) << 32 |
           index;
  }

  static void
  watch (int epoll, int fd, uint32_t events, uint64_t data)
  {
    epoll_event e {};
    e.events = events;
    e.data.u64 = data;

    if (epoll_ctl (epoll, EPOLL_CTL_ADD, fd, &e) == -1)
      throw_generic_error (errno, "unable to watch events");
  }

  static void
  rewatch (int epoll, int fd, uint32_t events, uint64_t data)
  {
    epoll_event e {};
    e.events = events;
    e.data.u64 = data;

    if (epoll_ctl (epoll, EPOLL_CTL_MOD, fd, &e) == -1)
      throw_generic_error (errno, "unable to watch events");
  }

  // Format the address and port as a.b.c.d:port or [a:b::c]:port.
  //
  static string
  format_address (const sockaddr_storage& a)
  {
    char b[INET6_ADDRSTRLEN];

    switch (a.ss_family)
    {
    case AF_INET:
      {
        const sockaddr_in& v (reinterpret_cast<const sockaddr_in&> (a));
        inet_ntop (AF_INET, &v.sin_addr, b, sizeof (b));
        return string (b) + ':' + to_string (ntohs (v.sin_port));
      }
    case AF_INET6:
      {
        const sockaddr_in6& v (reinterpret_cast<const sockaddr_in6&> (a));
        inet_ntop (AF_INET6, &v.sin6_addr, b, sizeof (b));
        return '[' + string (b) + "]:" + to_string (ntohs (v.sin6_port));
      }
    }

    return "<unknown>";
  }

  // Open a non-blocking socket of the type bound to the address and port.
  //
  static auto_fd
  bound_socket (const string& a, uint16_t p, int type, string& name)
  {
    string ps (to_string (p));

    addrinfo h {};
    h.ai_family = AF_UNSPEC;
    h.ai_socktype = type;
    h.ai_flags = AI_PASSIVE | AI_NUMERICHOST | AI_NUMERICSERV;

    addrinfo* r;
    if (int e = getaddrinfo (a.empty () ? nullptr : a.c_str (),
                             ps.c_str (),
                             &h,
                             &r))
      throw runtime_error ("invalid address '" + a + "': " + gai_strerror (e));

    unique_ptr<addrinfo, void (*) (addrinfo*)> g (r, &freeaddrinfo);

    auto_fd fd (socket (r->ai_family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));

    if (!fd)
      throw_generic_error (errno, "unable to create socket");

    // Allow restarting while the connections of the previous run linger.
    //
    int one (1);
    if (setsockopt (fd.get (),
                    SOL_SOCKET, SO_REUSEADDR,
                    &one, sizeof (one)) == -1)
      throw_generic_error (errno, "unable to configure socket");

    sockaddr_storage sa {};
    memcpy (&sa, r->ai_addr, r->ai_addrlen);
    name = format_address (sa);

    if (bind (fd.get (), r->ai_addr, r->ai_addrlen) == -1)
      throw_generic_error (errno, "unable to bind to " + name);

    return fd;
  }

  auto_fd
  listen_socket (const string& a, uint16_t p)
  {
    string n;
    auto_fd fd (bound_socket (a, p, SOCK_STREAM, n));

    if (listen (fd.get (), SOMAXCONN) == -1)
      throw_generic_error (errno, "unable to listen on " + n);

    return fd;
  }

  auto_fd
  datagram_socket (const string& a, uint16_t p)
  {
    string n;
    return bound_socket (a, p, SOCK_DGRAM, n);
  }

  uint16_t
  socket_port (const auto_fd& fd)
  {
    sockaddr_storage a;
    socklen_t n (sizeof (a));

    if (getsockname (fd.get (), reinterpret_cast<sockaddr*> (&a), &n) == -1)
      throw_generic_error (errno, "unable to query socket address");

    switch (a.ss_family)
    {
    case AF_INET:
      return ntohs (reinterpret_cast<const sockaddr_in&> (a).sin_port);
    case AF_INET6:
      return ntohs (reinterpret_cast<const sockaddr_in6&> (a).sin6_port);
    }

    return 0;
  }

  // Format the address only (without the port), and tell whether it is a
  // loopback one.
  //
  static string
  format_host (const sockaddr_storage& a, bool& loopback)
  {
    char b[INET6_ADDRSTRLEN];
    loopback = false;

    switch (a.ss_family)
    {
    case AF_INET:
      {
        const sockaddr_in& v (reinterpret_cast<const sockaddr_in&> (a));
        inet_ntop (AF_INET, &v.sin_addr, b, sizeof (b));
        loopback = (ntohl (v.sin_addr.s_addr) >> 24) == 127;
        return b;
      }
    case AF_INET6:
      {
        const sockaddr_in6& v (reinterpret_cast<const sockaddr_in6&> (a));

        // Format an IPv4-mapped address as IPv4.
        //
        if (IN6_IS_ADDR_V4MAPPED (&v.sin6_addr))
        {
          inet_ntop (AF_INET, v.sin6_addr.s6_addr + 12, b, sizeof (b));
          loopback = v.sin6_addr.s6_addr[12] == 127;
        }
        else
        {
          inet_ntop (AF_INET6, &v.sin6_addr, b, sizeof (b));
          loopback = IN6_IS_ADDR_LOOPBACK (&v.sin6_addr);
        }

        return b;
      }
    }

    return string ();
  }

  // Return the IPv4 address, if any (including an IPv4-mapped IPv6 one).
  //
  static optional<array<uint8_t, 4>>
  ipv4_address (const sockaddr_storage& a)
  {
    array<uint8_t, 4> r;

    switch (a.ss_family)
    {
    case AF_INET:
      {
        const sockaddr_in& v (reinterpret_cast<const sockaddr_in&> (a));
        memcpy (r.data (), &v.sin_addr, 4);
        return r;
      }
    case AF_INET6:
      {
        const sockaddr_in6& v (reinterpret_cast<const sockaddr_in6&> (a));

        if (IN6_IS_ADDR_V4MAPPED (&v.sin6_addr))
        {
          memcpy (r.data (), v.sin6_addr.s6_addr + 12, 4);
          return r;
        }

        break;
      }
    }

    return nullopt;
  }

  static void
  warn (const connection& c, const string& m)
  {
    cerr << "warning: " << c.peer << ": " << m << endl;
  }

  // A connection table slot. The generation is incremented whenever the
  // slot is freed so that the events still pending for the connection that
  // used it can be told apart from the ones for its next connection.
  //
  struct connection_slot
  {
    connection c;
    http_state http;
    uint32_t   generation = 0;
    bool       used = false;
    bool       writing = false; // Watching for writability.
  };

  void
  run_server (status_file& f, const string& version, const server_config& cf)
  {
    LIBOBE_PRE (f.writable ());
    LIBOBE_PRE (version.size () <= status_version_size);
    LIBOBE_PRE (cf.lobby && cf.http && cf.bandwidth && cf.db);
    LIBOBE_PRE (cf.max_connections != 0 &&
                cf.max_connections <= numeric_limits<uint32_t>::max ());
    LIBOBE_PRE (cf.workers != 0 && cf.max_jobs != 0);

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

    int ep (efd.get ());

    watch (ep, sfd.get (), EPOLLIN, event_data (event_source::signal));
    watch (ep, tfd.get (), EPOLLIN, event_data (event_source::timer));
    // The listeners and their protocols.
    //
    vector<pair<const auto_fd*, protocol>> listeners {
      {&cf.lobby, protocol::lobby},
      {&cf.http,  protocol::http}};

    if (cf.account)
      listeners.emplace_back (&cf.account, protocol::account);

    for (const auto& l: listeners)
      watch (ep,
             l.first->get (),
             EPOLLIN,
             event_data (event_source::listener,
                         static_cast<uint32_t> (l.second)));

    watch (ep,
           cf.bandwidth.get (),
           EPOLLIN,
           event_data (event_source::datagram));

    // The work done off the loop. Note that when the loop stops, the jobs
    // in progress are let complete (and the rest discarded) as the pool is
    // destroyed, but their continuations are not run.
    //
    worker_pool workers;
    start_workers (workers, cf.workers, cf.max_jobs);

    watch (ep, workers.event.get (), EPOLLIN, event_data (event_source::work));

    // The state of the services, which the connections refer to.
    //
    service_state state;
    state.db = cf.db.get ();
    state.workers = &workers;
    state.mail.config = cf.mail;
    state.accounts.disposable = cf.disposable;
    state.accounts.required = cf.require_accounts;

    // Nobody is online yet, whatever a previous run left recorded.
    //
    forget_online (*state.db);

    // The metrics history (see metrics.hxx).
    //
    metrics_recorder recorder (cf.metrics_period, cf.metrics_retention);

    // Make the social state revisions of this run differ from those of the
    // previous ones (see social_state::epoch for details), leaving plenty of
    // room for the changes.
    //
    state.social.epoch = static_cast<uint64_t> (
      std::chrono::duration_cast<std::chrono::milliseconds> (
        system_clock::now ().time_since_epoch ()).count ()) << 16;
    state.publisher_files = cf.publisher_files;
    state.recordings = cf.recordings;
    state.bandwidth_port = socket_port (cf.bandwidth);

    // The connection table, allocated upfront so that the slots stay put,
    // and its free slots (lowest last, so that they are reused first).
    //
    vector<connection_slot> slots (cf.max_connections);
    vector<uint32_t> vacant;

    vacant.reserve (slots.size ());
    for (size_t i (slots.size ()); i != 0; --i)
      vacant.push_back (static_cast<uint32_t> (i - 1));

    // The game's connections held by each host (see
    // max_connections_per_host).
    //
    unordered_map<string, uint32_t> held_by;

    // Whether a listener has room for another connection: the account
    // listener while there is any, the game's while there is more than the
    // account's reserve.
    //
    auto room = [&cf, &vacant] (protocol p)
    {
      size_t r (p != protocol::account && cf.account ? cf.account_reserve : 0);
      return vacant.size () > r;
    };

    // Pause accepting a listener's connections while there is no room for
    // them (or no descriptors left), leaving them in the listening backlog,
    // and resume once there is.
    //
    bool accepting[3] {true, true, true}; // By protocol.

    auto set_accepting = [ep, &listeners, &accepting] (protocol p, bool v)
    {
      bool& a (accepting[static_cast<size_t> (p)]);

      if (a != v)
      {
        for (const auto& l: listeners)
        {
          if (l.second == p)
            rewatch (ep,
                     l.first->get (),
                     v ? static_cast<uint32_t> (EPOLLIN) : 0,
                     event_data (event_source::listener,
                                 static_cast<uint32_t> (l.second)));
        }

        a = v;
      }
    };

    // Resume the listeners that have room (or pause them all).
    //
    auto set_all_accepting = [&listeners, &room, &set_accepting] (bool v)
    {
      for (const auto& l: listeners)
        set_accepting (l.second, v && room (l.second));
    };

    auto disconnect = [&state, &slots, &vacant, &held_by, &set_all_accepting]
      (uint32_t i)
    {
      connection_slot& s (slots[i]);

      end_session (state, s.c);
      forget_social_waiter (state, s.c);
      forget_replies (state, s.c);

      if (s.c.proto != protocol::account)
      {
        auto h (held_by.find (s.c.host));
        if (h != held_by.end () && --h->second == 0)
          held_by.erase (h);
      }

      // Closing the descriptor also removes it from the epoll set.
      //
      s.c = connection ();
      s.http.reset ();
      s.generation++;
      s.used = false;
      s.writing = false;

      vacant.push_back (i);
      set_all_accepting (true);
    };

    // Send what the connection has produced and watch for writability while
    // there is more. Return false if the connection should be closed, which
    // includes the closing connection with nothing more to send.
    //
    auto flush = [ep, &slots] (uint32_t i) -> bool
    {
      connection_slot& s (slots[i]);
      connection& c (s.c);

      if (sending (c) && !send (c))
        return false;

      if (c.out.size () - c.out_begin > max_connection_output)
      {
        warn (c, "client is not reading");
        return false;
      }

      bool w (sending (c));

      if (c.closing && !w)
        return false;

      if (w != s.writing)
      {
        rewatch (ep,
                 c.fd.get (),
                 EPOLLIN | (w ? static_cast<uint32_t> (EPOLLOUT) : 0),
                 event_data (event_source::connection, i, s.generation));

        s.writing = w;
      }

      return true;
    };

    // Handle the HTTP requests the connection has sent, unless it is waiting
    // for a deferred response (which the requests after it must follow).
    // Return false if the connection should be closed.
    //
    const http_body_router route (
      [&state] (const http_request_header& h)
      {
        return route_body (state, h);
      });

    // The connections with a response body held back (see
    // append_response()), which may include the ones closed since.
    //
    vector<connection*> held;

    auto serve = [&state, &route, &held] (connection_slot& s) -> bool
    {
      connection& c (s.c);

      while (!c.waiting)
      {
        optional<http_request> r (next_request (c, s.http, route));

        if (!r)
          break;

        // Note that a database failure fails the request but not the
        // server.
        //
        optional<http_response> p;
        try
        {
          p = c.proto == protocol::account
            ? handle_account_request (state, c, *r, system_clock::now ())
            : handle_request (state, c, *r, system_clock::now ());
        }
        catch (const odb::exception& e)
        {
          warn (c, string ("database failure: ") + e.what ());

          http_response x;
          x.status = http::status::internal_server_error;
          x.content_type = "text/plain";
          x.body = "database failure\n";
          p = move (x);
        }
        catch (const crypto_error& e)
        {
          // Nor does a failure of the cryptography library (see
          // crypto.hxx), which the auth and account services rely on.
          //
          warn (c, string ("cryptography failure: ") + e.what ());

          http_response x;
          x.status = http::status::internal_server_error;
          x.content_type = "text/plain";
          x.body = "cryptography failure\n";
          p = move (x);
        }

        if (p)
        {
          append_response (c, *p, r->keep_alive ());

          if (!c.held.empty ())
            held.push_back (&c);
        }
      }

      // Don't let what is sent while waiting pile up.
      //
      size_t pending (c.in.size () - c.in_begin);

      if (c.waiting && pending > max_http_header_size + max_http_body_size)
      {
        warn (c, "too much sent while waiting");
        return false;
      }

      return true;
    };

    // Send the responses to the woken connections, skipping those closed
    // since. The HTTP connections among them no longer wait and so may have
    // more requests to handle.
    //
    auto flush_woken = [&state, &slots, &flush, &serve, &disconnect] ()
    {
      for (size_t k (0); k != state.woken.size (); ++k)
      {
        connection* w (state.woken[k]);
        uint32_t j (w->slot);
        connection_slot& s (slots[j]);

        // Skip the connection closed since it was woken: reset, its slot
        // reads as 0, which is somebody else's.
        //
        if (!s.used || &s.c != w)
          continue;

        bool ok (w->proto == protocol::lobby || w->waiting || serve (s));

        if (!ok || !flush (j))
          disconnect (j);
      }

      state.woken.clear ();
    };

    // The loop load over the current status period (see status for
    // details).
    //
    using std::chrono::nanoseconds;

    nanoseconds loop_busy (0);
    nanoseconds loop_max (0);
    nanoseconds handler_max (0);

    status st;
    st.version = version;
    st.pid = static_cast<uint32_t> (getpid ());
    st.started = st.updated = system_clock::now ();

    publish_status (f, st);

    // When the social state and the accounts were last pruned (see the
    // timer).
    //
    int64_t pruned (0);

    for (bool stop (false); !stop; )
    {
      // Wake up in time to release the held back response bodies.
      //
      int timeout (-1);
      if (!held.empty ())
      {
        steady_clock::time_point x (steady_clock::time_point::max ());
        for (const connection* c: held)
        {
          if (!c->held.empty ())
            x = min (x, c->held_until);
        }

        if (x != steady_clock::time_point::max ())
        {
          auto d (std::chrono::ceil<std::chrono::milliseconds> (
                    x - steady_clock::now ()));

          timeout = static_cast<int> (max<int64_t> (d.count (), 0));
        }
      }

      epoll_event es[64];
      int n (epoll_wait (ep, es, 64, timeout));

      if (n == -1)
      {
        if (errno == EINTR)
          continue;

        throw_generic_error (errno, "unable to wait for events");
      }

      // Note that the handlers use the time when the batch started as the
      // current time, which is precise enough for them and saves reading the
      // clock more than once per event.
      //
      steady_clock::time_point now (steady_clock::now ());
      steady_clock::time_point t (now); // When the event started.

      for (int ei (0); ei != n; ++ei)
      {
        const epoll_event& e (es[ei]);

        switch (static_cast<event_source> (e.data.u64 >> 56))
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

            // The players are the authenticated lobby connections.
            //
            st.players = 0;
            for (const connection_slot& s: slots)
            {
              if (s.used && s.c.session)
                st.players++;
            }

            st.updated = system_clock::now ();
            st.connections = static_cast<uint32_t> (slots.size () -
                                                    vacant.size ());
            st.loop_busy = loop_busy;
            st.loop_max = loop_max;
            st.handler_max = handler_max;

            publish_status (f, st);

            // Sample the metrics for their history.
            //
            {
              population p (count_population (state.matchmaking));

              metrics m;
              m.players = st.players;
              m.connections = st.connections;
              m.playing = static_cast<uint32_t> (p.players);
              m.sessions =
                static_cast<uint32_t> (state.matchmaking.sessions.size ());
              m.loop_busy = loop_busy;
              m.loop_max = loop_max;
              m.handler_max = handler_max;

              for (const auto& l: p.playlists)
                m.playlists[l.first] = static_cast<uint32_t> (l.second);

              try
              {
                recorder.sample (*state.db, m, st.updated);
              }
              catch (const odb::exception& e)
              {
                cerr << "warning: unable to record metrics: " << e.what ()
                     << endl;
              }
            }

            loop_busy = loop_max = handler_max = nanoseconds (0);

            // Close the connections that went silent, and the lobby
            // connections that never got around to authenticating (see
            // lobby_handshake_timeout), however talkative.
            //
            for (size_t i (0); i != slots.size (); ++i)
            {
              connection_slot& s (slots[i]);

              if (!s.used)
                continue;

              const connection& c (s.c);

              bool lobby (c.proto == protocol::lobby);

              if (now - c.active > (lobby
                                    ? cf.lobby_idle_timeout
                                    : cf.http_idle_timeout) ||
                  (lobby && !c.session &&
                   now - c.accepted > cf.lobby_handshake_timeout))
                disconnect (static_cast<uint32_t> (i));
            }

            // Retry accepting if we ran out of descriptors.
            //
            if (!vacant.empty ())
              set_all_accepting (true);

            // Answer the social state waiters whose time is up (and forget
            // the users gone quiet).
            //
            answer_social_waiters (state, now);

            // Hand the mail that is due over for delivery (including the
            // mail to try again) and, every minute, forget what has ended
            // in the social state and the accounts.
            //
            {
              int64_t t (std::chrono::duration_cast<std::chrono::seconds> (
                           st.updated.time_since_epoch ()).count ());

              if (cf.account)
              {
                try
                {
                  deliver_mail (state, t);
                }
                catch (const odb::exception& e)
                {
                  cerr << "warning: unable to deliver mail: " << e.what ()
                       << endl;
                }
              }

              if (t - pruned >= 60)
              {
                prune_social_state (state, t);

                if (cf.account)
                  prune_account_state (state, t);

                pruned = t;
              }
            }

            flush_woken ();

            break;
          }
        case event_source::listener:
          {
            protocol p (static_cast<protocol> (e.data.u64 & 0xff));
            const auto_fd& l (p == protocol::lobby ? cf.lobby   :
                              p == protocol::http  ? cf.http    :
                                                     cf.account);

            while (room (p))
            {
              sockaddr_storage a;
              socklen_t an (sizeof (a));

              int fd (accept4 (l.get (),
                               reinterpret_cast<sockaddr*> (&a), &an,
                               SOCK_NONBLOCK | SOCK_CLOEXEC));

              if (fd == -1)
              {
                int x (errno);

                if (x == EAGAIN || x == EWOULDBLOCK)
                  break;

                // The connection failed before we got to it.
                //
                if (x == EINTR || x == ECONNABORTED || x == EPROTO)
                  continue;

                // Out of descriptors or memory, so wait for some to be
                // released (see the timer).
                //
                if (x == EMFILE || x == ENFILE || x == ENOBUFS || x == ENOMEM)
                {
                  cerr << "warning: unable to accept connection: "
                       << strerror (x) << endl;

                  set_all_accepting (false);
                  break;
                }

                throw_generic_error (x, "unable to accept connection");
              }

              // Hold the host to its share of the game's connections (see
              // max_connections_per_host), closing the ones beyond at once:
              // the peer sees a close (or a reset, if it has sent already)
              // and knows it is not getting served.
              //
              bool loopback;
              string host (format_host (a, loopback));

              if (p != protocol::account)
              {
                uint32_t& n (held_by[host]);

                if (n >= cf.max_connections_per_host)
                {
                  close (fd);
                  continue;
                }

                n++;
              }

              uint32_t i (vacant.back ());
              vacant.pop_back ();

              connection_slot& s (slots[i]);
              s.used = true;

              connection& c (s.c);
              c.proto = p;
              c.slot = i;
              c.fd.reset (fd);
              c.peer = format_address (a);
              c.host = move (host);
              c.loopback = loopback;
              c.ipv4 = ipv4_address (a);
              c.accepted = c.active = now;

              // The messages are small and latency matters more than the
              // number of packets.
              //
              int one (1);
              setsockopt (fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof (one));

              watch (ep,
                     fd,
                     EPOLLIN,
                     event_data (event_source::connection, i, s.generation));
            }

            if (!room (p))
              set_accepting (p, false);

            break;
          }
        case event_source::work:
          {
            // Run the continuations of the completed work (which respond to
            // the deferred requests, see defer()).
            //
            for (job_continuation& k: take_completions (workers))
              k (state);

            if (state.social.bumped)
              answer_social_waiters (state, now);

            flush_woken ();
            break;
          }
        case event_source::datagram:
          {
            // The bandwidth test datagrams only need to arrive, so drop them
            // (up to a limit, to be fair to the other events).
            //
            char b[2048];
            int fd (cf.bandwidth.get ());

            for (size_t k (0);
                 k != 256 && recv (fd, b, sizeof (b), 0) != -1;
                 ++k) ;

            break;
          }
        case event_source::connection:
          {
            uint32_t i (static_cast<uint32_t> (e.data.u64));
            uint32_t g (static_cast<uint32_t> (e.data.u64 >> 32) & 0xffffff);

            LIBOBE_ASSERT (i < slots.size ());

            connection_slot& s (slots[i]);

            // Skip the events for the connection closed earlier in this
            // batch.
            //
            if (!s.used || (s.generation & 0xffffff) != g)
              break;

            connection& c (s.c);
            bool ok (true);

            // Note that errors and hangups are reported even if not asked
            // for and receiving is how we find out what happened.
            //
            if ((e.events & (EPOLLIN | EPOLLERR | EPOLLHUP)) != 0)
            {
              switch (receive (c, now))
              {
              case receive_result::closed:
                {
                  ok = false;
                  break;
                }
              case receive_result::none:
                break;
              case receive_result::data:
                {
                  switch (c.proto)
                  {
                  case protocol::lobby:
                    {
                      try
                      {
                        // Note that once the connection is closing, what
                        // it sends is ignored.
                        //
                        while (!c.closing)
                        {
                          optional<message_payload> m (next_message (c));

                          if (!m)
                            break;

                          // A service that failed has told the client and
                          // the connection is fine, so go on to the
                          // messages behind this one (the engine pipelines
                          // its tasks and times each out on its own) rather
                          // than leave them for the next event.
                          //
                          try
                          {
                            handle_message (state, c, *m,
                                            system_clock::now ());
                          }
                          catch (const service_failure& x)
                          {
                            warn (c, x.what ());
                          }
                        }
                      }
                      catch (const frame_error& x)
                      {
                        warn (c, x.what ());
                        ok = false;
                      }
                      catch (const buffer_error& x)
                      {
                        warn (c, string ("malformed message: ") + x.what ());
                        ok = false;
                      }
                      catch (const invalid_message& x)
                      {
                        // Close right away unless there are replies that
                        // explain why to send first.
                        //
                        warn (c, x.what ());
                        ok = c.closing;
                      }
                      catch (const odb::exception& x)
                      {
                        // The services that can tell the client handle
                        // their database failures (see service_failure),
                        // so this one leaves the session in an unknown
                        // state.
                        //
                        warn (c, string ("database failure: ") + x.what ());
                        ok = false;
                      }
                      catch (const crypto_error& x)
                      {
                        // The library failed, not the data (see
                        // crypto.hxx), so this connection cannot be served
                        // and the next one likely cannot either; still,
                        // closing it beats taking the server down with it.
                        //
                        warn (c,
                              string ("cryptography failure: ") + x.what ());
                        ok = false;
                      }

                      break;
                    }
                  case protocol::http:
                  case protocol::account:
                    {
                      ok = serve (s);
                      break;
                    }
                  }

                  break;
                }
              }
            }

            if (!ok || !flush (i))
              disconnect (i);

            // Answer the social state waiters if handling the event changed
            // what they see.
            //
            if (state.social.bumped)
              answer_social_waiters (state, now);

            // Send what handling the event has pushed to the other
            // connections.
            //
            flush_woken ();
            break;
          }
        }

        steady_clock::time_point x (steady_clock::now ());
        handler_max = max (handler_max, nanoseconds (x - t));
        t = x;
      }

      // Release the held back response bodies that are due, skipping the
      // connections closed since.
      //
      if (!held.empty ())
      {
        for (size_t i (0); i != held.size (); )
        {
          connection* c (held[i]);

          if (!c->held.empty () && t < c->held_until)
          {
            ++i;
            continue;
          }

          if (!c->held.empty () && slots[c->slot].used)
          {
            release_body (*c);
            state.woken.push_back (c);
          }

          held[i] = held.back ();
          held.pop_back ();
        }

        flush_woken ();
        t = steady_clock::now ();
      }

      nanoseconds b (t - now);
      loop_busy += b;
      loop_max = max (loop_max, b);
    }

    // And nobody is online anymore, which is the last of the metrics.
    //
    try
    {
      forget_online (*state.db);
    }
    catch (const odb::exception& e)
    {
      cerr << "warning: unable to forget online users: " << e.what () << endl;
    }

    try
    {
      recorder.flush (*state.db);
    }
    catch (const odb::exception& e)
    {
      cerr << "warning: unable to record metrics: " << e.what () << endl;
    }

    st.pid = 0;
    st.players = 0;
    st.connections = 0;
    st.loop_busy = st.loop_max = st.handler_max = nanoseconds (0);
    st.updated = system_clock::now ();
    publish_status (f, st);
  }
}
