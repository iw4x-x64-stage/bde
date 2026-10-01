// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstring> // memcpy()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auth.hxx>
#include <libobe/frame.hxx>
#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>
#include <libobe/crypto.hxx>

#include <odb/transaction.hxx>

#include <libobe/database.hxx>
#include <libobe/storage-odb.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>
#include <obe/lobby-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static uint32_t
load_uint32 (const uint8_t* p)
{
  return static_cast<uint32_t> (p[0])       |
         static_cast<uint32_t> (p[1]) <<  8 |
         static_cast<uint32_t> (p[2]) << 16 |
         static_cast<uint32_t> (p[3]) << 24;
}

// Return the payloads of the messages sent to the client, decrypting the
// encrypted ones with the key, and consume the output.
//
static vector<vector<uint8_t>>
sent (connection& c, const session_key* k = nullptr)
{
  vector<vector<uint8_t>> r;

  for (size_t i (0); i != c.out.size (); )
  {
    size_t n (load_uint32 (c.out.data () + i));
    uint8_t* d (c.out.data () + i + 4);

    if (d[0] == 0)
      r.emplace_back (d + 1, d + n);
    else
    {
      assert (d[0] == 1 && k != nullptr);

      decrypt_message (d + 5, n - 5,
                       *k,
                       message_iv_from_seed (load_uint32 (d + 1)));
      assert (load_uint32 (d + 5) == 0xdeadbeef);

      r.emplace_back (d + 9, d + n);
    }

    i += 4 + n;
  }

  c.out.clear ();
  return r;
}

// Return true if the payload is the message followed by zero padding.
//
static bool
is (const vector<uint8_t>& p, const vector<uint8_t>& m)
{
  if (p.size () < m.size () || !equal (m.begin (), m.end (), p.begin ()))
    return false;

  for (size_t i (m.size ()); i != p.size (); ++i)
  {
    if (p[i] != 0)
      return false;
  }

  return true;
}

static vector<uint8_t>
task_error (uint64_t transaction, lobby_error e, uint8_t op = 0)
{
  vector<uint8_t> m;
  buffer_writer w (m);
  write_task_reply (w, transaction, e, op);
  w.flush ();
  return m;
}

// Build the handshake message the way the client does.
//
static vector<uint8_t>
handshake (uint32_t title, const proof_data& p)
{
  vector<uint8_t> m;
  buffer_writer w (m);

  w.write_uint8 (static_cast<uint8_t> (service_id::lsg));
  w.bit_mode (true);
  w.type_checked (true);
  w.write_type_checked ();
  w.write_uint32 (title);
  w.write_uint32 (0x12345678);
  w.write_bytes (p.data (), p.size ());
  w.flush ();

  return m;
}

static vector<uint8_t>
request (service_id s)
{
  vector<uint8_t> m;
  buffer_writer w (m);

  w.write_uint8 (static_cast<uint8_t> (s));
  w.bit_mode (true);
  w.type_checked (true);
  w.write_type_checked ();
  w.write_uint8 (99); // Unknown task.
  w.write_uint8 (0);
  w.flush ();

  return m;
}

static void
handle (service_state& st, connection& c, vector<uint8_t> m, timestamp now)
{
  message_payload p {m.data (), m.size (), false};
  handle_message (st, c, p, now);
}

// Return the message of the invalid_message exception thrown when handling
// the message.
//
static string
reject (service_state& st, connection& c, vector<uint8_t> m, timestamp now)
{
  try
  {
    handle (st, c, move (m), now);
  }
  catch (const invalid_message& e)
  {
    return e.what ();
  }

  assert (false);
  return string ();
}

int
main ()
{
  timestamp now (system_clock::now ());

  unique_ptr<database> db (open_database (":memory:"));

  service_state st;
  st.db = db.get ();

  // Return when the user went online, if they are.
  //
  auto online = [&db] (uint64_t u) -> optional<int64_t>
  {
    odb::transaction t (db->begin ());
    unique_ptr<online_user> o (db->find<online_user> (u));
    t.commit ();

    return o != nullptr ? optional<int64_t> (o->since) : nullopt;
  };

  session_key k;
  random_bytes (k.data (), k.size ());

  auth_proof ap;
  ap.title = title_id::iw4;
  ap.expires = now + auth_lifetime;
  ap.user_id = 0x0110000100000001;
  ap.username = "wroy";
  ap.key = k;

  proof_data pd (seal_proof (st.proofs, ap, now));

  // Test denying the services to the unauthenticated connection.
  //
  {
    connection c;
    handle (st, c, request (service_id::matchmaking), now);

    vector<vector<uint8_t>> s (sent (c));
    assert (s.size () == 1);
    assert (is (s[0], task_error (1, lobby_error::access_denied)));
    assert (!c.closing);
  }

  // Test the handshake and then a request.
  //
  {
    connection c;
    handle (st, c, handshake (2010, pd), now);

    assert (c.session);
    assert (c.session->connection_id == 1);
    assert (c.session->user_id == ap.user_id);
    assert (c.session->username == ap.username);
    assert (c.session->key == k);

    vector<uint8_t> id;
    {
      buffer_writer w (id);
      write_connection_id (w, 1);
      w.flush ();
    }

    vector<vector<uint8_t>> s (sent (c, &k));
    assert (s.size () == 1 && is (s[0], id));

    // Test replying to an unknown task of a service.
    //
    handle (st, c, request (service_id::matchmaking), now);

    s = sent (c, &k);
    assert (s.size () == 1);
    assert (is (s[0],
                task_error (2, lobby_error::service_not_available, 99)));

    // Test rejecting the repeated handshake.
    //
    assert (reject (st, c, handshake (2010, pd), now) ==
            "repeated handshake");
    assert (c.out.empty ());

    // Test recording the user as online, from when they logged in, through
    // a reconnection, and then as offline once they leave.
    //
    int64_t since (std::chrono::duration_cast<std::chrono::seconds> (
                     now.time_since_epoch ()).count ());

    assert (online (ap.user_id) == since);

    connection r;
    handle (st, r, handshake (2010, pd), now + std::chrono::seconds (5));
    assert (r.session && st.users[ap.user_id] == &r);
    assert (online (ap.user_id) == since);

    end_session (st, c);
    assert (online (ap.user_id) == since);

    end_session (st, r);
    assert (!online (ap.user_id));
  }

  // Test failing the handshake with the proof sealed with other keys.
  //
  {
    service_state o;
    proof_data f (seal_proof (o.proofs, ap, now));

    connection c;
    assert (reject (st, c, handshake (2010, f), now) ==
            "invalid or expired proof");

    assert (!c.session && c.closing);

    vector<uint8_t> e;
    {
      buffer_writer w (e);
      write_lsg_error (w, lobby_error::auth_bad_account);
      w.flush ();
    }

    vector<vector<uint8_t>> s (sent (c));
    assert (s.size () == 1 && is (s[0], e));
  }

  // Test failing the handshake with the expired proof.
  //
  {
    connection c;
    assert (reject (st, c, handshake (2010, pd), now + auth_lifetime) ==
            "invalid or expired proof");
    assert (!c.session && c.closing);
  }

  // Test failing the handshake for another title.
  //
  {
    connection c;
    assert (reject (st, c, handshake (2011, pd), now) ==
            "title 2011 does not match proof title 2010");
    assert (!c.session && c.closing);

    vector<uint8_t> e;
    {
      buffer_writer w (e);
      write_lsg_error (w, lobby_error::auth_bad_title);
      w.flush ();
    }

    vector<vector<uint8_t>> s (sent (c));
    assert (s.size () == 1 && is (s[0], e));
  }

  // Test rejecting an unknown service.
  //
  {
    connection c;
    assert (reject (st, c, {99}, now) == "unknown service 99");
    assert (!c.closing && c.out.empty ());
  }

  // Test rejecting the truncated handshake.
  //
  {
    connection c;
    vector<uint8_t> m (handshake (2010, pd));
    m.resize (20);

    try
    {
      handle (st, c, move (m), now);
      assert (false);
    }
    catch (const buffer_error&) {}

    assert (!c.session);
  }
}
