// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/bandwidth-service.hxx>

#include <libobe/lobby.hxx>
#include <libobe/crypto.hxx>

#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  enum class bandwidth_task: uint8_t
  {
    test = 1
  };

  enum class bandwidth_operation: uint8_t
  {
    start    = 0,
    finalize = 1
  };

  void
  handle_bandwidth (service_state& st, connection& c, buffer_reader& r)
  {
    uint8_t t (r.read_uint8 ());

    if (static_cast<bandwidth_task> (t) != bandwidth_task::test)
    {
      send_task_error (st, c, lobby_error::service_not_available, t);
      return;
    }

    uint8_t o (r.read_uint8 ());

    vector<uint8_t> m;
    buffer_writer w (m);

    switch (static_cast<bandwidth_operation> (o))
    {
    case bandwidth_operation::start:
      {
        r.read_uint8 (); // Test type (upload, or upload and download).

        write_lsg_task_reply (w, 0);

        // The datagrams are sent to the client's IPv4 address (as seen by
        // us), so a client without one cannot be tested.
        //
        if (!c.ipv4)
        {
          w.write_bool (true); // Rejected.
          w.write_uint16 (
            static_cast<uint16_t> (lobby_error::service_not_available));
          break;
        }

        w.write_bool (false); // Accepted.
        w.write_uint32 (bandwidth_packet_size);
        w.write_uint32 (bandwidth_packet_count);
        w.write_uint32 (0);
        w.write_uint32 (bandwidth_duration);
        w.write_uint32 (0);
        w.write_uint32 (0);
        w.write_uint32 (0);
        w.write_uint16 (st.bandwidth_port);
        w.write_bytes (c.ipv4->data (), c.ipv4->size ());

        // The test token, which the client puts into the datagrams and we
        // have no use for.
        //
        uint8_t k[8];
        random_bytes (k, sizeof (k));
        w.write_bytes (k, sizeof (k));
        break;
      }
    case bandwidth_operation::finalize:
      {
        // The client's results follow, which we have no use for.
        //
        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        break;
      }
    default:
      {
        send_task_error (st, c, lobby_error::service_not_available, o);
        return;
      }
    }

    w.flush ();
    send_reply (c, m);
  }
}
