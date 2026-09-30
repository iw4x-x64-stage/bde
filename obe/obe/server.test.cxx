// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <signal.h>       // kill(), sig*(), SIG*
#include <unistd.h>       // getpid()
#include <arpa/inet.h>    // htonl(), ntohs()
#include <netinet/in.h>   // sockaddr_in
#include <sys/socket.h>   // socket(), connect(), send(), recv()

#include <thread>
#include <sstream>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>
#include <libobe/auto-fd.hxx>

#include <obe/server.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Connect to the server on the loopback port, giving up on receiving after
// the specified time.
//
static auto_fd
connect_to (uint16_t port, chrono::milliseconds timeout)
{
  auto_fd fd (socket (AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
  assert (fd);

  timeval t {static_cast<time_t> (timeout.count () / 1000),
             static_cast<suseconds_t> (timeout.count () % 1000 * 1000)};
  assert (setsockopt (fd.get (),
                      SOL_SOCKET, SO_RCVTIMEO,
                      &t, sizeof (t)) == 0);

  sockaddr_in a {};
  a.sin_family = AF_INET;
  a.sin_port = htons (port);
  a.sin_addr.s_addr = htonl (INADDR_LOOPBACK);

  assert (connect (fd.get (), reinterpret_cast<sockaddr*> (&a), sizeof (a))
          == 0);

  return fd;
}

static void
send_data (const auto_fd& fd, const vector<uint8_t>& d)
{
  assert (send (fd.get (), d.data (), d.size (), MSG_NOSIGNAL) ==
          static_cast<ssize_t> (d.size ()));
}

enum class received
{
  data,    // Received the expected data.
  closed,  // Connection closed.
  timeout  // Nothing received in time.
};

static received
receive_data (const auto_fd& fd, const vector<uint8_t>& e)
{
  vector<uint8_t> d (e.size ());

  for (size_t n (0); n != d.size (); )
  {
    ssize_t r (recv (fd.get (), d.data () + n, d.size () - n, 0));

    if (r == 0)
      return received::closed;

    if (r == -1)
    {
      assert (errno == EAGAIN || errno == EWOULDBLOCK);
      return received::timeout;
    }

    n += static_cast<size_t> (r);
  }

  assert (d == e);
  return received::data;
}

// The buffer space notice followed by a keepalive, and the keepalive echo.
//
static const vector<uint8_t> hello {0xb4, 0, 0, 0, 0xff, 0xff, 0, 0,
                                    0, 0, 0, 0};
static const vector<uint8_t> keepalive {0, 0, 0, 0};

// Run the server in this process, exercise its lobby connections, and then
// ask it to stop the way the service manager would.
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

    server_config c;
    c.lobby = listen_socket ("127.0.0.1", 0);
    c.max_connections = 2;
    c.idle_timeout = chrono::seconds (1);

    uint16_t port;
    {
      sockaddr_in a;
      socklen_t n (sizeof (a));
      assert (getsockname (c.lobby.get (),
                           reinterpret_cast<sockaddr*> (&a),
                           &n) == 0);
      port = ntohs (a.sin_port);
    }

    thread t ([&r, port] ()
    {
      using chrono::milliseconds;

      // Test that the connections beyond the maximum wait for others to
      // close.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        auto_fd b (connect_to (port, milliseconds (5000)));

        send_data (a, hello);
        assert (receive_data (a, keepalive) == received::data);
        send_data (b, hello);
        assert (receive_data (b, keepalive) == received::data);

        auto_fd x (connect_to (port, milliseconds (500)));
        send_data (x, hello);
        assert (receive_data (x, keepalive) == received::timeout);

        a.reset ();
        assert (receive_data (x, keepalive) == received::data);
      }

      // Test that an oversized frame closes the connection.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        send_data (a, {0x06, 0x00, 0x01, 0x00});
        assert (receive_data (a, keepalive) == received::closed);
      }

      // Test that a silent connection is closed.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        assert (receive_data (a, keepalive) == received::closed);
      }

      // Test that the connections and loop load are published, holding a
      // connection open until they are.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        send_data (a, hello);
        assert (receive_data (a, keepalive) == received::data);

        for (;; this_thread::sleep_for (milliseconds (10)))
        {
          optional<status> s (read_status (r));

          if (s                       &&
              s->pid != 0             &&
              s->updated > s->started &&
              s->connections == 1     &&
              s->loop_busy.count () != 0)
          {
            assert (s->handler_max <= s->loop_max);
            assert (s->loop_max <= s->loop_busy);
            break;
          }
        }
      }

      kill (getpid (), SIGTERM);
    });

    // Capture the diagnostics.
    //
    ostringstream d;
    streambuf* e (cerr.rdbuf (d.rdbuf ()));

    run_server (w, "1.2.3", c);
    t.join ();

    cerr.rdbuf (e);
    assert (d.str ().find (": frame of 65542 bytes exceeds 65541 bytes "
                           "limit\n") != string::npos);

    optional<status> s (read_status (r));

    assert (s);
    assert (s->version == "1.2.3");
    assert (s->pid == 0);
    assert (s->connections == 0);
    assert (s->updated - s->started >= status_period);
  }

  std::filesystem::remove (p);
}
