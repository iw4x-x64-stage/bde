// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/lobby-service.hxx>

#include <libobe/crypto.hxx>

#include <iostream>

#include <odb/exception.hxx>

#include <obe/presence.hxx>
#include <obe/lsg-service.hxx>
#include <obe/storage-service.hxx>
#include <obe/bandwidth-service.hxx>
#include <obe/performance-service.hxx>
#include <obe/messaging-service.hxx>
#include <obe/matchmaking-service.hxx>

using namespace std;

namespace obe
{
  void
  send_reply (connection& c, const vector<uint8_t>& m)
  {
    if (c.session)
      append_message (c.out, m.data (), m.size (),
                      c.session->key,
                      random_iv_seed ());
    else
      append_message (c.out, m.data (), m.size ());
  }

  void
  send_task_error (service_state& st,
                   connection& c,
                   lobby_error e,
                   uint8_t op)
  {
    vector<uint8_t> m;
    buffer_writer w (m);
    write_task_reply (w, st.next_transaction_id++, e, op);
    w.flush ();

    send_reply (c, m);
  }

  void
  end_session (service_state& st, connection& c)
  {
    if (c.session)
    {
      forget_host (st.matchmaking, c.session->connection_id);

      // Unless the user has since reconnected.
      //
      auto i (st.users.find (c.session->user_id));
      if (i != st.users.end () && i->second == &c)
      {
        st.users.erase (i);

        // Note that this is called as the connection closes, which must not
        // fail. Should the user remain recorded as online, the record is
        // forgotten when the server stops or starts.
        //
        try
        {
          record_offline (*st.db, c.session->user_id);
        }
        catch (const odb::exception& e)
        {
          cerr << "warning: unable to record user " << c.session->user_id
               << " as offline: " << e.what () << endl;
        }
      }

      c.session.reset ();
    }
  }

  void
  handle_message (service_state& st,
                  connection& c,
                  const message_payload& p,
                  timestamp now)
  {
    buffer_reader r (p.data, p.size);

    uint8_t id (r.read_uint8 ());
    service_id s (static_cast<service_id> (id));

    switch (s)
    {
    case service_id::lsg:
      {
        r.bit_mode (true);
        r.read_type_checked ();

        handle_lsg (st, c, r, now);
        return;
      }
    case service_id::matchmaking:
    case service_id::messaging:
    case service_id::storage:
    case service_id::performance:
    case service_id::bandwidth_test:
      break;
    default:
      throw invalid_message ("unknown service " + to_string (id));
    }

    // The rest of the services are only for the authenticated clients.
    //
    // Note that the operation is unknown at this point, which the client
    // does not seem to mind.
    //
    if (!c.session)
    {
      send_task_error (st, c, lobby_error::access_denied, 0);
      return;
    }

    // All but the bandwidth test continue in the bit mode.
    //
    if (s != service_id::bandwidth_test)
    {
      r.bit_mode (true);
      r.read_type_checked ();
    }

    switch (s)
    {
    case service_id::matchmaking:
      {
        handle_matchmaking (st, c, r);
        return;
      }
    case service_id::messaging:
      {
        handle_messaging (st, c, r, now);
        return;
      }
    case service_id::storage:
      {
        handle_storage (st, c, r, now);
        return;
      }
    case service_id::performance:
      {
        handle_performance (st, c, r);
        return;
      }
    case service_id::bandwidth_test:
      {
        handle_bandwidth (st, c, r);
        return;
      }
    case service_id::lsg:
      break;
    }

    LIBOBE_UNREACHABLE ();
  }
}
