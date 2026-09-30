// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_LOBBY_SERVICE_HXX
#define OBE_LOBBY_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/frame.hxx>
#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // Thrown if the client sends a message that cannot be served (for
  // example, to an unknown service), after which the connection should be
  // closed. If it is already marked as closing, then only after the replies
  // (which say what went wrong) are sent.
  //
  struct invalid_message: runtime_error
  {
    using runtime_error::runtime_error;
  };

  // Thrown if the service fails to handle the request through no fault of
  // the client (for example, the database fails), after the reply that says
  // so is sent. The connection is fine and stays open.
  //
  struct service_failure: runtime_error
  {
    using runtime_error::runtime_error;
  };

  // Handle the message received on the lobby connection, dispatching it to
  // its service and appending the replies to the connection output.
  //
  // Only the lobby service gateway (the handshake) is available to the
  // clients that have not authenticated yet.
  //
  // Throw invalid_message or buffer_error if the message is invalid.
  //
  void
  handle_message (service_state&,
                  connection&,
                  const message_payload&,
                  timestamp now);

  // End the session of the lobby connection that is closing, if any.
  //
  void
  end_session (service_state&, connection&);

  // Append the reply message, encrypted if the client has authenticated.
  //
  void
  send_reply (connection&, const vector<uint8_t>&);

  // Append the task reply that only consists of the error.
  //
  void
  send_task_error (service_state&, connection&, lobby_error, uint8_t op);
}

#endif // OBE_LOBBY_SERVICE_HXX
