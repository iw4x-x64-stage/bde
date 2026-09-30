// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/lobby-service.hxx>

#include <libobe/crypto.hxx>

#include <obe/lsg-service.hxx>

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
  handle_message (service_state& st,
                  connection& c,
                  const message_payload& p,
                  timestamp now)
  {
    buffer_reader r (p.data, p.size);

    uint8_t id (r.read_uint8 ());

    switch (static_cast<service_id> (id))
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
      {
        // Note that the operation is unknown at this point, which the
        // client does not seem to mind.
        //
        send_task_error (st,
                         c,
                         (c.session
                          ? lobby_error::service_not_available
                          : lobby_error::access_denied),
                         0);
        return;
      }
    }

    throw invalid_message ("unknown service " + to_string (id));
  }
}
