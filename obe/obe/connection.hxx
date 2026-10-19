// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_CONNECTION_HXX
#define OBE_CONNECTION_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auth.hxx>
#include <libobe/frame.hxx>
#include <libobe/crypto.hxx>
#include <libobe/auto-fd.hxx>

namespace obe
{
  using std::chrono::steady_clock;

  enum class protocol: uint8_t
  {
    lobby,  // Demonware lobby (see frame.hxx).
    http,   // HTTP/1.1 (see http.hxx).
    account // HTTP/1.1, from the account service's reverse proxy (see
            // account-service.hxx).
  };

  // An authenticated lobby session (see lsg-service.hxx).
  //
  struct lobby_session
  {
    uint64_t    connection_id;
    uint64_t    user_id;
    string      username;
    session_key key;

    // When the next message may be sent (see messaging-service.hxx).
    //
    timestamp   message_time = timestamp ();

    title_id    title = title_id::iw4;
  };

  // A client connection.
  //
  // This is plain data owned by the server loop, with the functions below
  // doing the non-blocking I/O and the lobby framing.
  //
  struct connection
  {
    protocol proto = protocol::lobby;

    // The index of the connection in the server's connection table.
    //
    uint32_t slot = 0;

    auto_fd fd;
    string  peer; // Address and port, for diagnostics.
    string  host; // Address only (numeric).

    // Whether the peer is on this machine (say, a reverse proxy).
    //
    bool loopback = false;

    // The peer IPv4 address, if it has one (see bandwidth-service.hxx).
    //
    optional<array<uint8_t, 4>> ipv4;

    // The data received and not yet consumed, starting at in_begin, and the
    // data to send, starting at out_begin.
    //
    vector<uint8_t> in;
    size_t          in_begin = 0;
    vector<uint8_t> out;
    size_t          out_begin = 0;

    // Close the connection once the pending output is sent, ignoring
    // anything received in the meantime.
    //
    bool closing = false;

    // The HTTP response is deferred (see social-service.hxx), so no more
    // requests are to be handled until it is sent.
    //
    bool waiting = false;

    // The HTTP response body held back until the time to send it (see
    // append_response()), and whether to close the connection after it.
    //
    vector<uint8_t>          held;
    steady_clock::time_point held_until;
    bool                     held_closing = false;

    // When the connection was accepted and when it last received
    // something.
    //
    steady_clock::time_point accepted;
    steady_clock::time_point active;

    // The rest is only used by the lobby connections.
    //
    // True until the first frame (the buffer space notice) is received.
    //
    bool first = true;

    // The free space in the client's receive buffer, as last reported.
    //
    uint32_t buffer_space = 0;

    // The session, once the client has authenticated.
    //
    optional<lobby_session> session;
  };

  // The data sent and not yet written above which we consider the client
  // too slow to keep up (or not reading at all) and close the connection.
  //
  const size_t max_connection_output = 1024 * 1024;

  enum class receive_result
  {
    data,   // Received some data.
    none,   // Nothing to receive right now.
    closed  // Closed by the peer or failed.
  };

  // Receive what is available on the connection (up to a limit, to be fair
  // to the other connections) and update its activity time.
  //
  receive_result
  receive (connection&, steady_clock::time_point now);

  // Return the next message received on the lobby connection, echoing the
  // keepalives and recording the buffer space notice on the way, or nullopt
  // if there are no more complete messages.
  //
  // The payload refers to the input buffer and so is only valid until the
  // next receive(). Throw frame_error if the frame is invalid.
  //
  optional<message_payload>
  next_message (connection&);

  // Send as much of the pending output as the socket accepts. Return false
  // if the connection has failed.
  //
  bool
  send (connection&);

  inline bool
  sending (const connection& c) noexcept
  {
    return c.out_begin != c.out.size ();
  }
}

#endif // OBE_CONNECTION_HXX
