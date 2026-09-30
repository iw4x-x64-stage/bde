// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/performance-service.hxx>

#include <libobe/lobby.hxx>

#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  enum class performance_task: uint8_t
  {
    report_info    = 1,
    report_players = 2
  };

  void
  handle_performance (service_state& st, connection& c, buffer_reader& r)
  {
    // Note that, unlike the other services, the task id is not followed by
    // an unknown byte.
    //
    uint8_t t (r.read_uint8 ());

    vector<uint8_t> m;
    buffer_writer w (m);

    switch (static_cast<performance_task> (t))
    {
    case performance_task::report_info:
      {
        // The context followed by the counters (ids and values).
        //
        r.read_uint32 ();

        while (r.next_is (data_type::uint64))
        {
          r.read_uint64 ();
          r.read_int32 ();
        }

        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        break;
      }
    case performance_task::report_players:
      {
        // The playlist followed by the player ids.
        //
        r.read_uint32 ();

        while (r.next_is (data_type::uint64))
          r.read_uint64 ();

        // Replied to with an (empty) list of results.
        //
        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        w.write_uint32 (0);
        break;
      }
    default:
      {
        send_task_error (st, c, lobby_error::service_not_available, t);
        return;
      }
    }

    w.flush ();
    send_reply (c, m);
  }
}
