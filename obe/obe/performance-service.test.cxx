// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstring> // memcpy()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>
#include <libobe/crypto.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>
#include <obe/performance-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Handle the performance request with the task and the fields written by the
// function, and return the reader positioned after the reply's operation,
// verifying its error.
//
struct reply
{
  vector<uint8_t> payload;
  buffer_reader   reader;

  template <typename F>
  reply (uint8_t task, F&& write, lobby_error e)
      : payload (handle (task, write)),
        reader (payload.data (), payload.size ())
  {
    assert (reader.read_uint8 () == 1);
    reader.bit_mode (true);
    reader.read_type_checked ();
    reader.read_uint64 ();
    assert (reader.read_uint32 () == static_cast<uint32_t> (e));
    assert (reader.read_uint8 () == task);
  }

  template <typename F>
  static vector<uint8_t>
  handle (uint8_t task, F&& write)
  {
    vector<uint8_t> m;
    {
      buffer_writer w (m);
      w.bit_mode (true);
      w.type_checked (true);
      w.write_uint8 (task);
      write (w);
      w.flush ();
    }

    service_state st;
    connection c;
    c.session = lobby_session {1, 1, "a", {}};

    buffer_reader r (m.data (), m.size ());
    r.bit_mode (true);
    r.type_checked (true);
    handle_performance (st, c, r);

    uint8_t* d (c.out.data () + 4);
    size_t n (c.out.size () - 4);

    uint32_t seed;
    memcpy (&seed, d + 1, 4);
    decrypt_message (d + 5, n - 5,
                     c.session->key,
                     message_iv_from_seed (seed));

    return vector<uint8_t> (d + 9, d + n);
  }
};

int
main ()
{
  // Test acknowledging the performance counters.
  //
  {
    reply r (1, [] (buffer_writer& w)
    {
      w.write_uint32 (7);
      w.write_uint64 (1);
      w.write_int32 (-5);
      w.write_uint64 (2);
      w.write_int32 (5);
    }, lobby_error::no_error);
  }

  // Test acknowledging the players with an empty list.
  //
  {
    reply r (2, [] (buffer_writer& w)
    {
      w.write_uint32 (5);
      w.write_uint64 (10);
      w.write_uint64 (11);
    }, lobby_error::no_error);

    assert (r.reader.read_uint32 () == 0);
  }

  // Test replying to an unknown task.
  //
  {
    reply r (3, [] (buffer_writer&) {}, lobby_error::service_not_available);
  }
}
