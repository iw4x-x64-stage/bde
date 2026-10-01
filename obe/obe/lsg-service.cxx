// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/lsg-service.hxx>

#include <libobe/auth.hxx>
#include <libobe/lobby.hxx>

#include <obe/presence.hxx>
#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  // Fail the handshake: tell the client why (for its log) and close.
  //
  [[noreturn]] static void
  fail (connection& c, lobby_error e, const string& what)
  {
    vector<uint8_t> m;
    buffer_writer w (m);
    write_lsg_error (w, e);
    w.flush ();

    send_reply (c, m);
    c.closing = true;

    throw invalid_message (what);
  }

  void
  handle_lsg (service_state& st,
              connection& c,
              buffer_reader& r,
              timestamp now)
  {
    uint32_t title (r.read_uint32 ());
    r.read_uint32 (); // IV seed, which we have no use for.

    proof_data d;
    r.read_bytes (d.data (), d.size ());

    // Note that a replay of the handshake would switch the connection to
    // someone else's session.
    //
    if (c.session)
      throw invalid_message ("repeated handshake");

    optional<auth_proof> p (open_proof (st.proofs, d, now));

    // Note that there is no telling an expired proof from an inauthentic
    // one since the former may well be sealed with a retired key.
    //
    if (!p)
      fail (c, lobby_error::auth_bad_account, "invalid or expired proof");

    if (title != static_cast<uint32_t> (p->title))
      fail (c,
            lobby_error::auth_bad_title,
            "title " + to_string (title) + " does not match proof title " +
            to_string (static_cast<uint32_t> (p->title)));

    c.session = lobby_session {st.next_connection_id++,
                               p->user_id,
                               p->username,
                               p->key,
                               timestamp (),
                               p->title};

    // Make this connection the one that the user is reached through,
    // recording them as online unless they already are (and are only
    // reconnecting).
    //
    auto i (st.users.try_emplace (p->user_id, &c));
    if (i.second)
    {
      try
      {
        record_online (*st.db, p->user_id, now);
      }
      catch (...)
      {
        st.users.erase (i.first);
        throw;
      }
    }
    else
      i.first->second = &c;

    vector<uint8_t> m;
    buffer_writer w (m);
    write_connection_id (w, c.session->connection_id);
    w.flush ();

    // Encrypted with the key the client has just proved to have.
    //
    send_reply (c, m);
  }
}
