// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_SERVER_HXX
#define OBE_SERVER_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>
#include <libobe/auto-fd.hxx>

#include <libobe/email.hxx>
#include <libobe/database.hxx>

#include <obe/mail.hxx>

namespace obe
{
  // Open a non-blocking socket listening on the (numeric) address and port.
  // An empty address means all the addresses.
  //
  // Throw std::runtime_error if the address is invalid and std::system_error
  // if unable to listen on it.
  //
  auto_fd
  listen_socket (const string& address, uint16_t port);

  // Open a non-blocking datagram (UDP) socket bound to the (numeric)
  // address and port, with the same semantics as listen_socket().
  //
  auto_fd
  datagram_socket (const string& address, uint16_t port);

  // Return the port the socket is bound to.
  //
  uint16_t
  socket_port (const auto_fd&);

  struct server_config
  {
    // The sockets listening for the lobby and HTTP connections (see
    // listen_socket()).
    //
    auto_fd lobby;
    auto_fd http;

    // The socket receiving the bandwidth test datagrams (see
    // datagram_socket()).
    //
    auto_fd bandwidth;

    // The socket listening for the account service connections (see
    // account-service.hxx), if the accounts are enabled, the disposable
    // email services that the sign-ups are refused from, whether the game
    // may only authenticate with an account, and the mail delivery (see
    // mail.hxx).
    //
    auto_fd         account;
    disposable_mail disposable;
    bool            require_accounts = false;
    mail_config     mail;

    // The database (see open_database()) and the directory of the publisher
    // files (see storage-service.hxx).
    //
    unique_ptr<database> db;
    path                 publisher_files;
    path                 recordings;

    // The metrics history period and retention (see metrics.hxx).
    //
    std::chrono::seconds metrics_period {60};
    std::chrono::seconds metrics_retention {std::chrono::days (90)};

    // The number of the threads doing the work off the event loop (see
    // worker.hxx) and the most jobs they may have at once.
    //
    size_t workers = 2;
    size_t max_jobs = 256;

    // The maximum number of connections to serve at once. The connections
    // beyond it wait (in the listening backlog) for others to close.
    //
    // The last few of them are kept for the account listener, so that the
    // accounts and the dashboard (which come through the local reverse
    // proxy) stay reachable while the game's listeners are full.
    //
    // A host may hold only so many of the game's connections (the account
    // listener's are all the proxy's); the ones beyond are closed as they
    // arrive rather than left waiting, so that a game among them learns at
    // once. A household or a LAN party behind one address plays well within
    // it: a player holds a lobby connection and an HTTP connection or two.
    //
    size_t max_connections = 4096;
    size_t account_reserve = 16;
    size_t max_connections_per_host = 64;

    // How long a connection may stay silent before we close it. The client
    // sends a keepalive after 90 seconds of silence, so a live lobby
    // connection is never silent for longer than that. An HTTP connection is
    // only kept around in case the client makes another request soon.
    //
    // A lobby connection that has not authenticated gets less: the client
    // sends its handshake, with the ticket it already holds, the moment the
    // connection is made (bdLobbyServiceImpl::onConnect), so one without a
    // session this long after connecting is not the game, and anyone can
    // open one without saying anything at all.
    //
    std::chrono::seconds lobby_idle_timeout {180};
    std::chrono::seconds http_idle_timeout {60};
    std::chrono::seconds lobby_handshake_timeout {15};
  };

  // Run the server until it receives SIGINT or SIGTERM.
  //
  // The server serves the lobby and HTTP connections in a single event loop
  // and publishes its status to the status file (which must be open for
  // publishing) when it starts, then every status period (see
  // status_period), and finally, when it stops, with the process id
  // cleared.
  //
  // The signals are received through a signal file descriptor, which
  // requires them to be blocked in every thread of the process. This
  // function blocks them in the calling thread (and leaves them blocked), so
  // it is enough to call it before any other threads are created. Otherwise,
  // they must be blocked in every thread beforehand.
  //
  // Throw std::system_error if unable to set up or wait for the events.
  //
  void
  run_server (status_file&, const string& version, const server_config&);
}

#endif // OBE_SERVER_HXX
