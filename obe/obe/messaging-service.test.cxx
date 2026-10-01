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

#include <libobe/database.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>
#include <obe/lobby-service.hxx>
#include <obe/messaging-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Return the payloads of the (encrypted) messages sent to the connection and
// consume its output.
//
static vector<vector<uint8_t>>
received (connection& c)
{
  vector<vector<uint8_t>> r;

  for (size_t i (0); i != c.out.size (); )
  {
    uint32_t n;
    memcpy (&n, c.out.data () + i, 4);

    uint8_t* d (c.out.data () + i + 4);
    assert (d[0] == 1);

    uint32_t seed;
    memcpy (&seed, d + 1, 4);
    decrypt_message (d + 5, n - 5,
                     c.session->key,
                     message_iv_from_seed (seed));

    r.emplace_back (d + 9, d + n);
    i += 4 + n;
  }

  c.out.clear ();
  return r;
}

struct push
{
  uint64_t        recipient;
  uint64_t        id;
  uint32_t        time;
  uint64_t        sender;
  string          name;
  vector<uint8_t> data;
};

// Parse the custom push message the way the client does (see the
// bdLobbyMessage, bdFriendMessage, and bdFriendCustomMessage classes).
//
static push
parse_push (const vector<uint8_t>& p)
{
  buffer_reader r (p.data (), p.size ());
  assert (r.read_uint8 () ==
          static_cast<uint8_t> (message_type::push_message));

  r.bit_mode (true);
  r.read_type_checked ();
  assert (r.type_checked ());
  assert (r.read_uint32 () == 40);

  push m;
  m.recipient = r.read_uint64 ();
  m.id = r.read_uint64 ();
  m.time = r.read_uint32 ();
  assert (!r.read_bool ());
  m.sender = r.read_uint64 ();
  m.name = r.read_string ();
  m.data = r.read_blob ();
  return m;
}

// Return the error of the task reply.
//
static lobby_error
reply_error (const vector<uint8_t>& p, uint8_t task)
{
  buffer_reader r (p.data (), p.size ());
  assert (r.read_uint8 () == static_cast<uint8_t> (message_type::task_reply));

  r.bit_mode (true);
  r.read_type_checked ();
  r.read_uint64 ();
  lobby_error e (static_cast<lobby_error> (r.read_uint32 ()));
  assert (r.read_uint8 () == task);
  return e;
}

static const timestamp epoch_now (std::chrono::seconds (1700000000));

// Send the message to the recipients (a single one if there is only one) at
// the time and return the reply to the sender.
//
static vector<uint8_t>
send (service_state& st,
      connection& c,
      const vector<uint8_t>& data,
      const vector<uint64_t>& to,
      uint8_t task = 8,
      timestamp now = epoch_now)
{
  vector<uint8_t> m;
  {
    buffer_writer w (m);
    w.bit_mode (true);
    w.type_checked (true);
    w.write_uint8 (task);
    w.write_uint8 (0);
    w.write_blob (data.data (), data.size ());
    w.write_uint32 (0);
    w.write_bool (to.size () == 1);

    for (uint64_t u: to)
      w.write_uint64 (u);

    w.flush ();
  }

  buffer_reader r (m.data (), m.size ());
  r.bit_mode (true);
  r.type_checked (true);

  handle_messaging (st, c, r, now);

  vector<vector<uint8_t>> rs (received (c));
  assert (!rs.empty ());

  // The reply is the last one (the sender may be one of the recipients).
  //
  return rs.back ();
}

static connection&
login (service_state& st, connection& c, uint64_t user, const char* name)
{
  session_key k;
  random_bytes (k.data (), k.size ());

  c.session = lobby_session {st.next_connection_id++, user, name, k};
  st.users[user] = &c;
  return c;
}

int
main ()
{
  const vector<uint8_t> hi {'h', 'i'};

  // Test delivering to a single recipient.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    assert (reply_error (send (st, a, hi, {2}), 8) == lobby_error::no_error);
    assert (st.woken.size () == 1 && st.woken[0] == &b);

    vector<vector<uint8_t>> rs (received (b));
    assert (rs.size () == 1);

    push m (parse_push (rs[0]));
    assert (m.recipient == 2 && m.id == 1 && m.time == 1700000000);
    assert (m.sender == 1 && m.name == "a" && m.data == hi);
  }

  // Test delivering to several recipients, including the sender, and
  // dropping the message to the one that is not online.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    vector<uint8_t> p (send (st, a, hi, {2, 3, 1}));
    assert (reply_error (p, 8) == lobby_error::no_error);

    vector<vector<uint8_t>> rs (received (b));
    assert (rs.size () == 1 && parse_push (rs[0]).id == 1);

    // The sender got its own message (consumed with the reply by send()).
    //
    assert (st.woken.size () == 2);
    assert (st.next_message_id == 3);
  }

  // Test not delivering the message larger than the client has room for.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    vector<uint8_t> big (max_custom_message_size + 1, 'x');
    assert (reply_error (send (st, a, big, {2}), 8) == lobby_error::no_error);
    assert (b.out.empty () && st.woken.empty ());

    big.pop_back ();
    send (st, a, big, {2});
    assert (parse_push (received (b).at (0)).data == big);
  }

  // Test ignoring the recipients beyond the limit.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    vector<uint64_t> to;
    for (uint64_t u (100); to.size () != max_message_recipients; ++u)
      to.push_back (u);

    to.push_back (2);

    send (st, a, hi, to);
    assert (b.out.empty ());

    to.erase (to.begin ());
    send (st, a, hi, to);
    assert (received (b).size () == 1);
  }

  // Test reaching the user through its latest connection, which the end of
  // the previous one does not affect.
  //
  {
    unique_ptr<database> db (open_database (":memory:"));

    service_state st;
    st.db = db.get ();

    connection a, b1, b2;
    login (st, a, 1, "a");
    login (st, b1, 2, "b");
    login (st, b2, 2, "b");

    end_session (st, b1);
    assert (st.users.size () == 2);

    send (st, a, hi, {2});
    assert (b1.out.empty () && received (b2).size () == 1);

    end_session (st, b2);
    assert (st.users.size () == 1);
  }

  // Test delivering one copy to the recipient listed several times.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    send (st, a, hi, {2, 2, 2});
    assert (received (b).size () == 1);
  }

  // Test not pushing to the recipient that is behind on receiving.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    b.out.assign (max_push_backlog + 1, 0);
    send (st, a, hi, {2});
    assert (b.out.size () == max_push_backlog + 1);

    // Once it catches up, it receives again.
    //
    b.out_begin = b.out.size ();
    send (st, a, hi, {2});
    assert (b.out.size () > max_push_backlog + 1);
  }

  // Test limiting the rate of the messages from the sender.
  //
  {
    service_state st;
    connection a, b;
    login (st, a, 1, "a");
    login (st, b, 2, "b");

    // The burst goes through at once but not any more.
    //
    for (size_t i (0); i != message_burst + 1; ++i)
    {
      vector<uint8_t> p (send (st, a, hi, {2}));
      assert (reply_error (p, 8) == lobby_error::no_error);
    }

    assert (received (b).size () == message_burst);

    // Until the interval passes.
    //
    send (st, a, hi, {2}, 8, epoch_now + message_interval / 2);
    assert (received (b).empty ());

    send (st, a, hi, {2}, 8, epoch_now + message_interval);
    assert (received (b).size () == 1);

    // Other senders are not affected.
    //
    connection c;
    login (st, c, 3, "c");
    send (st, c, hi, {2});
    assert (received (b).size () == 1);

    // Test starting over if the clock goes back.
    //
    send (st, a, hi, {2}, 8, epoch_now - std::chrono::hours (1));
    assert (received (b).size () == 1);
  }

  // Test replying to an unknown task.
  //
  {
    service_state st;
    connection a;
    login (st, a, 1, "a");

    assert (reply_error (send (st, a, hi, {1}, 9), 9) ==
            lobby_error::service_not_available);
  }
}
