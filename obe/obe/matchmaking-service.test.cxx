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
#include <obe/http-service.hxx>
#include <obe/matchmaking-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static game_session
advertisement (uint8_t host)
{
  game_session g {};
  g.address.fill (host);
  g.id.fill (host);
  g.key.fill (host);
  return g;
}

static game_session
lobby (uint8_t host, int32_t playlist, int32_t pub, int32_t priv)
{
  game_session g (advertisement (host));
  g.used_public_slots = pub;
  g.used_private_slots = priv;
  g.title_data[1] = playlist;
  return g;
}

static game_session
open_lobby (uint8_t host, int32_t playlist, int32_t free)
{
  game_session g (advertisement (host));
  g.free_public_slots = free;
  g.title_data = {8, playlist, 3, 0, 142, 0, playlist, 0, 0};
  return g;
}

static session_query
any ()
{
  session_query q;
  q.kind = 2;
  q.limit = 50;
  q.filters.fill (any_value);
  return q;
}

static session_query
search (int32_t playlist, int32_t size)
{
  session_query q (any ());
  q.filters = {8, playlist, 142, 0, 3, size};
  return q;
}

static void
write (buffer_writer& w, const game_session& g)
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

// Read the session the way the client does (see the
// MatchMaking_JOIN_IN_PROGRESS_Result class).
//
static game_session
read (buffer_reader& r)
{
  game_session g;

  auto blob = [&r] (uint8_t* d, size_t n)
  {
    vector<uint8_t> b (r.read_blob ());
    assert (b.size () == n);
    memcpy (d, b.data (), n);
  };

  blob (g.address.data (), g.address.size ());
  blob (g.id.data (), g.id.size ());
  blob (g.key.data (), g.key.size ());
  g.free_public_slots = r.read_int32 ();
  g.used_public_slots = r.read_int32 ();
  g.free_private_slots = r.read_int32 ();
  g.used_private_slots = r.read_int32 ();

  for (int32_t& v: g.title_data)
    v = r.read_int32 ();

  return g;
}

// Handle the matchmaking request on the connection and return the payload
// of the (encrypted) reply.
//
static vector<uint8_t>
reply (service_state& st,
       connection& c,
       vector<uint8_t> m,
       const session_key& k)
{
  buffer_reader r (m.data (), m.size ());
  r.bit_mode (true);
  r.type_checked (true);

  c.out.clear ();
  handle_matchmaking (st, c, r);

  uint8_t* d (c.out.data () + 4);
  size_t n (c.out.size () - 4);
  assert (d[0] == 1);

  uint32_t seed;
  memcpy (&seed, d + 1, 4);
  decrypt_message (d + 5, n - 5, k, message_iv_from_seed (seed));

  vector<uint8_t> p (d + 9, d + n); // After the signature.
  assert (p[0] == static_cast<uint8_t> (message_type::task_reply));
  return p;
}

// Skip the task reply header, verifying that it is for the task and
// successful.
//
static void
task_results (buffer_reader& r, uint8_t task)
{
  r.read_uint8 ();
  r.bit_mode (true);
  r.read_type_checked ();
  r.read_uint64 ();
  assert (r.read_uint32 () == 0);
  assert (r.read_uint8 () == task);
}

static vector<pair<uint32_t, size_t>>
counts (const population& p)
{
  return vector<pair<uint32_t, size_t>> (p.playlists.begin (),
                                         p.playlists.end ());
}

int
main ()
{
  // Test counting the players by playlist, following the updates and
  // departures, and leaving the empty lobbies out.
  //
  {
    matchmaking_state s;
    create_session (s, 1, lobby (1, 5, 3, 1));
    create_session (s, 2, lobby (2, 5, 2, 0));
    create_session (s, 3, lobby (3, 7, 6, 0));
    create_session (s, 4, lobby (4, 9, 0, 0));

    population p (count_population (s));
    assert (p.players == 12);
    assert ((counts (p) == vector<pair<uint32_t, size_t>> {{5, 6}, {7, 6}}));

    update_session (s, 1, lobby (1, 9, 2, 0));
    forget_host (s, 2);
    forget_host (s, 3);

    p = count_population (s);
    assert (p.players == 2);
    assert ((counts (p) == vector<pair<uint32_t, size_t>> {{9, 2}}));
  }

  // Test assigning the session id and key rather than taking the host's.
  //
  {
    matchmaking_state s;
    game_session a (create_session (s, 1, advertisement (1)));
    game_session b (create_session (s, 2, advertisement (1)));

    array<uint8_t, 8> id;
    id.fill (1);
    array<uint8_t, 16> key;
    key.fill (1);

    assert (a.id != id && a.key != key);
    assert (a.id != b.id && a.key != b.key);

    vector<const game_session*> f (find_sessions (s, 2, any ()));
    assert (f.size () == 1 && f[0]->id == a.id && f[0]->key == a.key);
  }

  // Test that only the host deletes its session and that a connection takes
  // its session with it.
  //
  {
    matchmaking_state s;
    game_session a (create_session (s, 1, advertisement (1)));

    assert (!delete_session (s, 2, a.id));
    assert (find_sessions (s, 2, any ()).size () == 1);
    assert (delete_session (s, 1, a.id));
    assert (find_sessions (s, 2, any ()).empty ());
    assert (s.hosts.empty ());

    create_session (s, 1, advertisement (1));
    forget_host (s, 1);
    assert (s.sessions.empty () && s.hosts.empty ());
  }

  // Test that the searcher is never shown its own session and that
  // re-advertising replaces the session (keeping its id and key).
  //
  {
    matchmaking_state s;
    create_session (s, 1, advertisement (1));
    game_session b (create_session (s, 2, advertisement (2)));

    vector<const game_session*> f (find_sessions (s, 1, any ()));
    assert (f.size () == 1 && f[0]->id == b.id);

    update_session (s, 2, lobby (2, 5, 3, 0));
    f = find_sessions (s, 1, any ());
    assert (f.size () == 1 && f[0]->id == b.id && f[0]->key == b.key);
    assert (f[0]->used_public_slots == 3);
    assert (s.sessions.size () == 2 && s.hosts.size () == 2);

    create_session (s, 2, advertisement (2));
    assert (s.sessions.size () == 2 && s.hosts.size () == 2);
  }

  // Test finding only the sessions the searcher could join.
  //
  {
    matchmaking_state s;
    create_session (s, 1, open_lobby (1, 5, 4));

    game_session g (open_lobby (2, 7, 4));
    create_session (s, 2, g);

    g = open_lobby (3, 5, 4);
    g.title_data[2] = 2; // Old playlists.
    create_session (s, 3, g);

    g = open_lobby (4, 5, 4);
    g.title_data[4] = 141; // Old protocol.
    create_session (s, 4, g);

    create_session (s, 5, open_lobby (5, 5, 1)); // No room.

    vector<const game_session*> f (find_sessions (s, 9, search (5, 2)));
    assert (f.size () == 1 && f[0]->address[0] == 1);

    // Private slots count toward the room.
    //
    g = open_lobby (6, 5, 1);
    g.free_private_slots = 1;
    create_session (s, 6, g);

    assert (find_sessions (s, 9, search (5, 2)).size () == 2);
  }

  // Test listing each address once and the limit on the results.
  //
  {
    matchmaking_state s;
    create_session (s, 1, advertisement (1));
    create_session (s, 2, advertisement (1));
    assert (find_sessions (s, 3, any ()).size () == 1);

    for (uint8_t h (1); h <= 60; ++h)
      create_session (s, h, open_lobby (h, 5, 4));

    session_query q (search (5, 1));
    q.limit = 10;
    assert (find_sessions (s, 99, q).size () == 10);

    q.limit = 0;
    assert (find_sessions (s, 99, q).size () == max_found_sessions);
  }

  // Test the messages: create a session on one connection and find it
  // from another.
  //
  {
    service_state st;

    session_key k {};

    connection a, b;
    a.session = lobby_session {1, 1, "a", k};
    b.session = lobby_session {2, 2, "b", k};

    game_session g (open_lobby (7, 5, 4));
    g.used_public_slots = 3;

    vector<uint8_t> m;
    {
      buffer_writer w (m);
      w.bit_mode (true);
      w.type_checked (true);
      w.write_uint8 (1); // Create.
      w.write_uint8 (0);
      write (w, g);
      w.flush ();
    }

    vector<uint8_t> p (reply (st, a, m, k));
    buffer_reader r (p.data (), p.size ());
    task_results (r, 1);

    assert (r.read_uint32 () == 1);
    vector<uint8_t> id (r.read_blob ());
    vector<uint8_t> key (r.read_blob ());
    assert (id.size () == 8 && key.size () == 16);

    m.clear ();
    {
      buffer_writer w (m);
      w.bit_mode (true);
      w.type_checked (true);
      w.write_uint8 (5); // Find.
      w.write_uint8 (0);

      session_query q (search (5, 2));
      w.write_int32 (q.kind);
      w.write_int32 (q.limit);
      for (int32_t f: q.filters)
        w.write_int32 (f);

      w.flush ();
    }

    p = reply (st, b, m, k);
    buffer_reader f (p.data (), p.size ());
    task_results (f, 5);

    assert (f.read_uint32 () == 1);

    game_session x (read (f));
    assert (x.address == g.address);
    assert (memcmp (x.id.data (), id.data (), 8) == 0);
    assert (memcmp (x.key.data (), key.data (), 16) == 0);
    assert (x.free_public_slots == 4 && x.used_public_slots == 3);
    assert (x.title_data == g.title_data);

    // Test the population the HTTP service reports.
    //
    st.users[1] = &a;
    st.users[2] = &b;

    http_request rq (http::verb::get, "/v1/population", 11);
    optional<http_response> rs (
      handle_request (st, a, rq, system_clock::now ()));

    assert (rs && rs->status == http::status::ok);
    assert (rs->body == R"({"online":2,"playing":3,"playlists":{"5":3}})");

    // Test that the session goes away with its host.
    //
    forget_host (st.matchmaking, 1);
    p = reply (st, b, m, k);
    buffer_reader e (p.data (), p.size ());
    task_results (e, 5);
    assert (e.read_uint32 () == 0);
  }
}
