// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/matchmaking-service.hxx>

#include <set>
#include <cstring> // memcpy()

#include <libobe/lobby.hxx>
#include <libobe/crypto.hxx>

#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  enum class matchmaking_task: uint8_t
  {
    create_session = 1,
    update_session = 2,
    delete_session = 3,
    find_sessions  = 5
  };

  static inline uint64_t
  id_value (const array<uint8_t, 8>& id) noexcept
  {
    uint64_t r;
    memcpy (&r, id.data (), sizeof (r));
    return r;
  }

  // Assign the session a random id that is not taken and a random key.
  //
  static void
  mint (const matchmaking_state& s, game_session& g)
  {
    do
      random_bytes (g.id.data (), g.id.size ());
    while (s.hosts.find (id_value (g.id)) != s.hosts.end ());

    random_bytes (g.key.data (), g.key.size ());
  }

  static const game_session&
  remember (matchmaking_state& s, uint64_t host, game_session&& g)
  {
    s.hosts[id_value (g.id)] = host;
    return s.sessions[host] = move (g);
  }

  void
  forget_host (matchmaking_state& s, uint64_t host)
  {
    auto i (s.sessions.find (host));

    if (i != s.sessions.end ())
    {
      s.hosts.erase (id_value (i->second.id));
      s.sessions.erase (i);
    }
  }

  const game_session&
  create_session (matchmaking_state& s, uint64_t host, game_session g)
  {
    forget_host (s, host);
    mint (s, g);
    return remember (s, host, move (g));
  }

  const game_session&
  update_session (matchmaking_state& s, uint64_t host, game_session g)
  {
    auto i (s.sessions.find (host));

    if (i == s.sessions.end ())
      return create_session (s, host, move (g));

    g.id = i->second.id;
    g.key = i->second.key;
    return i->second = move (g);
  }

  bool
  delete_session (matchmaking_state& s,
                  uint64_t host,
                  const array<uint8_t, 8>& id)
  {
    auto i (s.hosts.find (id_value (id)));

    if (i == s.hosts.end () || i->second != host)
      return false;

    forget_host (s, host);
    return true;
  }

  static inline int32_t
  free_slots (const game_session& g) noexcept
  {
    return max (g.free_public_slots, 0) + max (g.free_private_slots, 0);
  }

  static inline bool
  matches (const game_session& g, const session_query& q) noexcept
  {
    auto wants = [] (int32_t f, int32_t v) {return f == any_value || f == v;};

    return wants (q.filters[1], g.title_data[1]) &&
           wants (q.filters[2], g.title_data[4]) &&
           wants (q.filters[4], g.title_data[2]) &&
           (q.filters[5] == any_value || free_slots (g) >= q.filters[5]);
  }

  vector<const game_session*>
  find_sessions (const matchmaking_state& s,
                 uint64_t searcher,
                 const session_query& q)
  {
    size_t n (q.limit > 0
              ? min (static_cast<size_t> (q.limit), max_found_sessions)
              : max_found_sessions);

    vector<const game_session*> r;
    set<array<uint8_t, 37>> addresses;

    for (const auto& p: s.sessions)
    {
      if (r.size () == n)
        break;

      const game_session& g (p.second);

      if (p.first != searcher                 &&
          matches (g, q)                       &&
          addresses.insert (g.address).second)
        r.push_back (&g);
    }

    return r;
  }

  population
  count_population (const matchmaking_state& s)
  {
    population r;

    for (const auto& p: s.sessions)
    {
      const game_session& g (p.second);

      size_t n (static_cast<size_t> (max (g.used_public_slots, 0) +
                                     max (g.used_private_slots, 0)));

      if (n != 0)
      {
        r.players += n;
        r.playlists[static_cast<uint32_t> (g.title_data[1])] += n;
      }
    }

    return r;
  }

  // Read the blob of exactly the specified size.
  //
  template <size_t N>
  static void
  read_blob (buffer_reader& r, array<uint8_t, N>& a, const char* what)
  {
    vector<uint8_t> b (r.read_blob ());

    if (b.size () != N)
      throw invalid_message (string (what) + " of " + to_string (b.size ()) +
                             " bytes instead of " + to_string (N));

    memcpy (a.data (), b.data (), N);
  }

  static game_session
  read_session (buffer_reader& r)
  {
    game_session g;

    read_blob (r, g.address, "session address");
    read_blob (r, g.id, "session id");
    read_blob (r, g.key, "session key");

    g.free_public_slots = r.read_int32 ();
    g.used_public_slots = r.read_int32 ();
    g.free_private_slots = r.read_int32 ();
    g.used_private_slots = r.read_int32 ();

    for (int32_t& v: g.title_data)
      v = r.read_int32 ();

    return g;
  }

  static void
  write_session (buffer_writer& w, const game_session& g)
  {
    w.write_blob (g.address.data (), g.address.size ());
    w.write_blob (g.id.data (), g.id.size ());
    w.write_blob (g.key.data (), g.key.size ());

    w.write_int32 (g.free_public_slots);
    w.write_int32 (g.used_public_slots);
    w.write_int32 (g.free_private_slots);
    w.write_int32 (g.used_private_slots);

    for (int32_t v: g.title_data)
      w.write_int32 (v);
  }

  void
  handle_matchmaking (service_state& st, connection& c, buffer_reader& r)
  {
    LIBOBE_PRE (c.session);

    uint8_t t (r.read_uint8 ());
    r.read_uint8 (); // Unknown, normally 0.

    uint64_t host (c.session->connection_id);
    matchmaking_state& s (st.matchmaking);

    vector<uint8_t> m;
    buffer_writer w (m);

    switch (static_cast<matchmaking_task> (t))
    {
    case matchmaking_task::create_session:
      {
        const game_session& g (create_session (s, host, read_session (r)));

        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        w.write_uint32 (1);
        w.write_blob (g.id.data (), g.id.size ());
        w.write_blob (g.key.data (), g.key.size ());
        break;
      }
    case matchmaking_task::update_session:
      {
        update_session (s, host, read_session (r));

        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        break;
      }
    case matchmaking_task::delete_session:
      {
        // Note that deleting someone else's (or a stale) session is not
        // worth failing over.
        //
        array<uint8_t, 8> id;
        read_blob (r, id, "session id");
        delete_session (s, host, id);

        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        break;
      }
    case matchmaking_task::find_sessions:
      {
        session_query q;
        q.kind = r.read_int32 ();
        q.limit = r.read_int32 ();

        for (int32_t& f: q.filters)
          f = r.read_int32 ();

        vector<const game_session*> gs (find_sessions (s, host, q));

        write_task_reply (w,
                          st.next_transaction_id++,
                          lobby_error::no_error,
                          t);
        w.write_uint32 (static_cast<uint32_t> (gs.size ()));

        for (const game_session* g: gs)
          write_session (w, *g);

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
