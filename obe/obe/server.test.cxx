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

#include <libobe/frame.hxx>
#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>
#include <libobe/status.hxx>
#include <libobe/auto-fd.hxx>

#include <obe/server.hxx>
#include <libobe/database.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Connect to the server on the loopback port, giving up on receiving after
// the specified time, from the loopback address specified (so that the
// connections can come from different hosts).
//
static auto_fd
connect_to (uint16_t port,
            chrono::milliseconds timeout,
            const char* from = "127.0.0.1")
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
  assert (inet_pton (AF_INET, from, &a.sin_addr) == 1);
  assert (bind (fd.get (), reinterpret_cast<sockaddr*> (&a), sizeof (a))
          == 0);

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
      if (errno == ECONNRESET)
        return received::closed;

      assert (errno == EAGAIN || errno == EWOULDBLOCK);
      return received::timeout;
    }

    n += static_cast<size_t> (r);
  }

  assert (d == e);
  return received::data;
}

// Receive the HTTP response (or the interim response) in full, returning
// it with its head, or nullopt if the connection is closed first.
//
static optional<string>
receive_response (const auto_fd& fd)
{
  string r;
  char b[4096];

  auto more = [&fd, &r, &b] () -> bool
  {
    ssize_t n (recv (fd.get (), b, sizeof (b), 0));
    assert (n != -1);

    if (n == 0)
      return false;

    r.append (b, static_cast<size_t> (n));
    return true;
  };

  size_t h;
  while ((h = r.find ("\r\n\r\n")) == string::npos)
  {
    if (!more ())
      return nullopt;
  }

  h += 4;

  size_t n (0);
  if (size_t i = r.find ("Content-Length: "); i != string::npos && i < h)
    n = stoul (r.substr (i + 16));

  while (r.size () < h + n)
  {
    if (!more ())
      return nullopt;
  }

  assert (r.size () == h + n);
  return r;
}

static void
send_text (const auto_fd& fd, const string& s)
{
  send_data (fd, vector<uint8_t> (s.begin (), s.end ()));
}

static uint16_t
local_port (const auto_fd& fd)
{
  sockaddr_in a;
  socklen_t n (sizeof (a));
  assert (getsockname (fd.get (), reinterpret_cast<sockaddr*> (&a), &n) == 0);
  return ntohs (a.sin_port);
}

// The buffer space notice followed by a keepalive, and the keepalive echo.
//
static const vector<uint8_t> hello {0xb4, 0, 0, 0, 0xff, 0xff, 0, 0,
                                    0, 0, 0, 0};
static const vector<uint8_t> keepalive {0, 0, 0, 0};

// Run the server in this process, exercise its lobby and HTTP connections,
// and then ask it to stop the way the service manager would.
//
int
main ()
{
  path p (std::filesystem::temp_directory_path () /
          ("obe-server-" + to_string (getpid ())));
  path db (p.string () + ".sqlite");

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
    c.http = listen_socket ("127.0.0.1", 0);
    c.bandwidth = datagram_socket ("127.0.0.1", 0);
    c.db = open_database (db);
    c.max_connections = 3;
    c.max_connections_per_host = 2;
    c.lobby_idle_timeout = chrono::seconds (3);
    c.lobby_handshake_timeout = chrono::seconds (1);

    uint16_t port (local_port (c.lobby));
    uint16_t http_port (local_port (c.http));

    uint16_t bandwidth_port (socket_port (c.bandwidth));

    jthread t ([&r, port, http_port, bandwidth_port] ()
    {
      using chrono::milliseconds;

      // Test that the bandwidth test datagrams are dropped (and so do not
      // disturb what follows).
      //
      {
        auto_fd u (socket (AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
        assert (u);

        sockaddr_in a {};
        a.sin_family = AF_INET;
        a.sin_port = htons (bandwidth_port);
        a.sin_addr.s_addr = htonl (INADDR_LOOPBACK);

        char d[1024] {};
        for (size_t i (0); i != 400; ++i)
          sendto (u.get (), d, sizeof (d), 0,
                  reinterpret_cast<sockaddr*> (&a), sizeof (a));
      }

      // Test that the HTTP connection is kept alive between the requests.
      //
      {
        auto_fd a (connect_to (http_port, milliseconds (5000)));

        for (size_t i (0); i != 2; ++i)
        {
          send_text (a, "GET /nothing HTTP/1.1\r\nHost: obe\r\n\r\n");

          optional<string> s (receive_response (a));
          assert (s);
          assert (s->starts_with ("HTTP/1.1 404 Not Found\r\n"));
          assert (s->find ("\r\nContent-Length: 10\r\n") != string::npos);
          assert (s->find ("\r\nDate: ") != string::npos);
          assert (s->find ("Connection: close") == string::npos);
          assert (s->ends_with ("\r\n\r\nnot found\n"));
        }
      }

      // Test authenticating and rejecting other methods on the auth
      // service.
      //
      {
        auto_fd a (connect_to (http_port, milliseconds (5000)));

        string b ("{\"auth_task\":\"44\",\"title_id\":\"2010\","
                  "\"iv_seed\":\"1\"}");

        send_text (a,
                   "POST /auth/ HTTP/1.1\r\nHost: obe\r\n"
                   "Authorization: IW4x1.0 xuid=1;gamertag=a\r\n"
                   "Content-Type: application/json\r\n"
                   "Content-Length: " + to_string (b.size ()) + "\r\n\r\n" +
                   b);

        // The head arrives first, on its own (see handle_auth() for why),
        // and then the body.
        //
        char h[4096];
        ssize_t n (recv (a.get (), h, sizeof (h), 0));
        assert (n > 0);

        string hs (h, static_cast<size_t> (n));
        assert (hs.starts_with ("HTTP/1.1 200 OK\r\n"));
        assert (hs.ends_with ("\r\n\r\n"));
        assert (hs.find ("\r\nContent-Type: application/json\r\n") !=
                string::npos);

        size_t bn (stoul (hs.substr (hs.find ("Content-Length: ") + 16)));
        string rb (bn, '\0');
        for (size_t i (0); i != bn; )
        {
          ssize_t k (recv (a.get (), rb.data () + i, bn - i, 0));
          assert (k > 0);
          i += static_cast<size_t> (k);
        }

        assert (rb.find ("\"code\":700") != string::npos);

        optional<string> s;

        send_text (a, "GET /auth/ HTTP/1.1\r\nHost: obe\r\n\r\n");

        s = receive_response (a);
        assert (s);
        assert (s->starts_with ("HTTP/1.1 405 Method Not Allowed\r\n"));
        assert (s->find ("\r\nAllow: POST\r\n") != string::npos);
      }

      // Test closing the HTTP connection when asked to.
      //
      {
        auto_fd a (connect_to (http_port, milliseconds (5000)));

        send_text (a,
                   "GET / HTTP/1.1\r\nHost: obe\r\nConnection: close\r\n\r\n");

        optional<string> s (receive_response (a));
        assert (s);
        assert (s->find ("\r\nConnection: close\r\n") != string::npos);
        assert (!receive_response (a));
      }

      // Test telling the client that waits for it to send the body.
      //
      {
        auto_fd a (connect_to (http_port, milliseconds (5000)));

        send_text (a,
                   "POST /nothing HTTP/1.1\r\nHost: obe\r\n"
                   "Content-Length: 3\r\nExpect: 100-continue\r\n\r\n");

        assert (receive_response (a) == "HTTP/1.1 100 Continue\r\n\r\n");

        send_text (a, "abc");

        optional<string> s (receive_response (a));
        assert (s);
        assert (s->starts_with ("HTTP/1.1 404 Not Found\r\n"));
      }

      // Test rejecting a malformed request and closing the connection.
      //
      {
        auto_fd a (connect_to (http_port, milliseconds (5000)));

        send_text (a, "BOGUS\r\n\r\n");

        optional<string> s (receive_response (a));
        assert (s);
        assert (s->starts_with ("HTTP/1.1 400 Bad Request\r\n"));
        assert (!receive_response (a));
      }

      // Test that the connections beyond the maximum wait for others to
      // close.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        auto_fd b (connect_to (port, milliseconds (5000)));
        auto_fd x (connect_to (port, milliseconds (5000), "127.0.0.2"));

        for (const auto_fd* f: {&a, &b, &x})
        {
          send_data (*f, hello);
          assert (receive_data (*f, keepalive) == received::data);
        }

        auto_fd y (connect_to (port, milliseconds (500), "127.0.0.2"));
        send_data (y, hello);
        assert (receive_data (y, keepalive) == received::timeout);

        a.reset ();
        assert (receive_data (y, keepalive) == received::data);
      }

      // Test that a host's connections beyond its share are closed at once
      // (with room to spare for another host's).
      //
      {
        // Wait for the server to see the connections above go, as a status
        // published from now on shows.
        //
        timestamp since (system_clock::now ());

        for (;; this_thread::sleep_for (milliseconds (10)))
        {
          optional<status> s (read_status (r));

          if (s && s->updated >= since && s->connections == 0)
            break;
        }

        auto_fd a (connect_to (port, milliseconds (5000)));
        auto_fd b (connect_to (port, milliseconds (5000)));

        for (const auto_fd* f: {&a, &b})
        {
          send_data (*f, hello);
          assert (receive_data (*f, keepalive) == received::data);
        }

        auto_fd z (connect_to (port, milliseconds (5000)));
        assert (receive_data (z, keepalive) == received::closed);

        auto_fd w (connect_to (port, milliseconds (5000), "127.0.0.2"));
        send_data (w, hello);
        assert (receive_data (w, keepalive) == received::data);

        // And the share is given back.
        //
        a.reset ();
        auto_fd v (connect_to (port, milliseconds (5000)));
        send_data (v, hello);
        assert (receive_data (v, keepalive) == received::data);
      }

      // Test that the lobby messages are dispatched to the services, which
      // deny the connection that has not authenticated.
      //
      {
        vector<uint8_t> rq;
        {
          vector<uint8_t> m;
          buffer_writer bw (m);
          bw.write_uint8 (static_cast<uint8_t> (service_id::storage));
          bw.bit_mode (true);
          bw.type_checked (true);
          bw.write_type_checked ();
          bw.write_uint8 (1);
          bw.flush ();

          append_message (rq, m.data (), m.size ());
        }

        vector<uint8_t> rs;
        {
          vector<uint8_t> m;
          buffer_writer bw (m);
          write_task_reply (bw, 1, lobby_error::access_denied, 0);
          bw.flush ();

          append_message (rs, m.data (), m.size ());
        }

        auto_fd a (connect_to (port, milliseconds (5000)));
        send_data (a, hello);
        assert (receive_data (a, keepalive) == received::data);

        send_data (a, rq);
        assert (receive_data (a, rs) == received::data);
      }

      // Test that an oversized frame closes the connection.
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        send_data (a, {0x06, 0x00, 0x01, 0x00});
        assert (receive_data (a, keepalive) == received::closed);
      }

      // Test that a silent connection is closed, and that one that keeps
      // talking but never authenticates is closed just the same, both by
      // the handshake deadline (before the idle timeout would).
      //
      {
        auto_fd a (connect_to (port, milliseconds (5000)));
        chrono::steady_clock::time_point s (chrono::steady_clock::now ());
        assert (receive_data (a, keepalive) == received::closed);
        assert (chrono::steady_clock::now () - s < chrono::seconds (3));
      }

      {
        auto_fd a (connect_to (port, milliseconds (200)));
        chrono::steady_clock::time_point s (chrono::steady_clock::now ());
        send_data (a, hello);
        assert (receive_data (a, keepalive) == received::data);

        // Keep sending keepalives (which are echoed) until closed. Note
        // that one may be sent after the server closed (and be reset),
        // which is what the next receive then reports.
        //
        while (receive_data (a, keepalive) != received::closed)
        {
          assert (chrono::steady_clock::now () - s < chrono::seconds (3));
          send (a.get (), keepalive.data (), keepalive.size (), MSG_NOSIGNAL);
        }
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

  for (const char* s: {"", "-wal", "-shm"})
    std::filesystem::remove (db.string () + s);
}
