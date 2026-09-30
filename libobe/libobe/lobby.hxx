// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_LOBBY_HXX
#define LIBOBE_LOBBY_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Lobby services.
  //
  // The payload of a message the client sends to the lobby starts with the
  // id of the service (as a byte). For most services it continues in the
  // bit mode, with the type-checked flag, followed by the request (see
  // buffer.hxx).
  //
  // Only the services that IW4x uses are listed.
  //
  enum class service_id: uint8_t
  {
    matchmaking    = 5,
    messaging      = 6,
    lsg            = 7, // Lobby service gateway (the handshake).
    storage        = 10,
    performance    = 17,
    bandwidth_test = 18
  };

  // The payload of a message the lobby sends to the client starts with its
  // type (as a byte).
  //
  enum class message_type: uint8_t
  {
    task_reply     = 1, // Reply to a service request.
    push_message   = 2, // Message sent to the client unprompted.
    lsg_error      = 3,
    connection_id  = 4, // Reply to the handshake.
    lsg_task_reply = 5
  };

  enum class lobby_error: uint32_t
  {
    no_error              = 0,
    access_denied         = 101,
    service_not_available = 108,
    auth_bad_title        = 703,
    auth_bad_account      = 704,
    no_file               = 1000,
    permission_denied     = 1001,
    file_too_large        = 1002,
    file_name_too_long    = 1003
  };

  // Write the task reply header: the type, followed in the bit mode by the
  // type-checked flag (on), transaction id, error code, and the id of the
  // operation replied to. The results, if any, follow.
  //
  LIBOBE_SYMEXPORT void
  write_task_reply (buffer_writer&,
                    uint64_t transaction,
                    lobby_error,
                    uint8_t operation);

  // Write the LSG task reply header: the type followed by the transaction
  // id, both in the byte mode (and not type-checked). The result follows in
  // the same mode.
  //
  LIBOBE_SYMEXPORT void
  write_lsg_task_reply (buffer_writer&, uint64_t transaction);

  // Write the connection id message that completes the handshake: the type
  // followed in the bit mode by the type-checked flag (on) and the id.
  //
  LIBOBE_SYMEXPORT void
  write_connection_id (buffer_writer&, uint64_t id);

  // Write the push message that carries the data one player sends to others
  // (the friend custom message in Demonware terms): the type followed in
  // the bit mode by the type-checked flag (on), the message type (40), the
  // recipient, message id, time (as Unix time), a flag that is always
  // false, the sender id and name, and the data.
  //
  // Note that the client only has room for max_custom_message_size bytes of
  // data (it skips the rest).
  //
  const size_t max_custom_message_size = 1024;

  struct custom_message
  {
    uint64_t       recipient;
    uint64_t       id;
    uint32_t       time;
    uint64_t       sender;
    string_view    sender_name;
    const uint8_t* data;
    size_t         size;
  };

  LIBOBE_SYMEXPORT void
  write_custom_message (buffer_writer&, const custom_message&);

  // Write the message that fails the handshake: the type followed in the
  // bit mode by the type-checked flag (on) and the error.
  //
  // Note that the client only logs the error, so it is purely diagnostic.
  // What fails the handshake for the client is the connection closing.
  //
  LIBOBE_SYMEXPORT void
  write_lsg_error (buffer_writer&, lobby_error);
}

#endif // LIBOBE_LOBBY_HXX
