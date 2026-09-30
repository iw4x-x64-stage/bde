// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/lobby.hxx>

using namespace std;

namespace obe
{
  // Write the message type and switch to the type-checked bit mode.
  //
  static void
  write_type (buffer_writer& w, message_type t)
  {
    w.bit_mode (false);
    w.type_checked (false);
    w.write_uint8 (static_cast<uint8_t> (t));

    w.bit_mode (true);
    w.type_checked (true);
    w.write_type_checked ();
  }

  void
  write_task_reply (buffer_writer& w,
                    uint64_t transaction,
                    lobby_error e,
                    uint8_t operation)
  {
    write_type (w, message_type::task_reply);

    w.write_uint64 (transaction);
    w.write_uint32 (static_cast<uint32_t> (e));
    w.write_uint8 (operation);
  }

  void
  write_lsg_task_reply (buffer_writer& w, uint64_t transaction)
  {
    w.bit_mode (false);
    w.type_checked (false);
    w.write_uint8 (static_cast<uint8_t> (message_type::lsg_task_reply));
    w.write_uint64 (transaction);
  }

  void
  write_connection_id (buffer_writer& w, uint64_t id)
  {
    write_type (w, message_type::connection_id);

    w.write_uint64 (id);
  }

  void
  write_custom_message (buffer_writer& w, const custom_message& m)
  {
    LIBOBE_PRE (m.size <= max_custom_message_size);

    write_type (w, message_type::push_message);

    w.write_uint32 (40);
    w.write_uint64 (m.recipient);
    w.write_uint64 (m.id);
    w.write_uint32 (m.time);
    w.write_bool (false);
    w.write_uint64 (m.sender);
    w.write_string (m.sender_name);
    w.write_blob (m.data, m.size);
  }

  void
  write_lsg_error (buffer_writer& w, lobby_error e)
  {
    write_type (w, message_type::lsg_error);

    w.write_uint32 (static_cast<uint32_t> (e));
  }
}
