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
#include <obe/bandwidth-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Handle the bandwidth test request (task, operation, and the rest) on the
// connection and return the (decrypted) reply.
//
static vector<uint8_t>
handle (service_state& st, connection& c, const vector<uint8_t>& m)
{
  buffer_reader r (m.data (), m.size ());

  c.out.clear ();
  handle_bandwidth (st, c, r);

  uint8_t* d (c.out.data () + 4);
  size_t n (c.out.size () - 4);

  uint32_t seed;
  memcpy (&seed, d + 1, 4);
  decrypt_message (d + 5, n - 5,
                   c.session->key,
                   message_iv_from_seed (seed));

  return vector<uint8_t> (d + 9, d + n);
}

// Return the error and operation of the task reply.
//
static pair<lobby_error, uint8_t>
task_reply (const vector<uint8_t>& p)
{
  buffer_reader r (p.data (), p.size ());
  assert (r.read_uint8 () == 1);
  r.bit_mode (true);
  r.read_type_checked ();
  r.read_uint64 ();
  lobby_error e (static_cast<lobby_error> (r.read_uint32 ()));
  return make_pair (e, r.read_uint8 ());
}

int
main ()
{
  service_state st;
  st.bandwidth_port = 3076;

  connection c;
  c.session = lobby_session {1, 1, "a", {}};

  // Test starting the test, reading the reply the way the client does (see
  // bdBandwidthTestClient::handleRequestReply()).
  //
  {
    c.ipv4 = array<uint8_t, 4> {192, 168, 1, 2};

    vector<uint8_t> p (handle (st, c, {1, 0, 1}));
    buffer_reader r (p.data (), p.size ());

    assert (r.read_uint8 () == 5);
    r.read_uint64 ();
    assert (!r.read_bool ());

    assert (r.read_uint32 () == bandwidth_packet_size);
    assert (r.read_uint32 () == bandwidth_packet_count);
    assert (r.read_uint32 () == 0);
    assert (r.read_uint32 () == bandwidth_duration);
    assert (r.read_uint32 () == 0);
    assert (r.read_uint32 () == 0);
    assert (r.read_uint32 () == 0);
    assert (r.read_uint16 () == 3076);

    uint8_t a[4];
    r.read_bytes (a, 4);
    assert (a[0] == 192 && a[1] == 168 && a[2] == 1 && a[3] == 2);

    uint8_t k[8];
    r.read_bytes (k, 8);
  }

  // Test rejecting the client without an IPv4 address.
  //
  {
    c.ipv4 = nullopt;

    vector<uint8_t> p (handle (st, c, {1, 0, 1}));
    buffer_reader r (p.data (), p.size ());

    assert (r.read_uint8 () == 5);
    r.read_uint64 ();
    assert (r.read_bool ());
    assert (r.read_uint16 () ==
            static_cast<uint16_t> (lobby_error::service_not_available));
  }

  // Test finalizing the test.
  //
  assert ((task_reply (handle (st, c, {1, 1, 0xaa, 0xbb})) ==
           make_pair (lobby_error::no_error, static_cast<uint8_t> (1))));

  // Test replying to an unknown operation and task.
  //
  const lobby_error na (lobby_error::service_not_available);

  assert ((task_reply (handle (st, c, {1, 7})) ==
           make_pair (na, static_cast<uint8_t> (7))));
  assert ((task_reply (handle (st, c, {2})) ==
           make_pair (na, static_cast<uint8_t> (2))));
}
