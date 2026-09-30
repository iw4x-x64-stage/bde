// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/messaging-service.hxx>

#include <algorithm> // find()

#include <libobe/frame.hxx>
#include <libobe/lobby.hxx>
#include <libobe/crypto.hxx>

#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  enum class messaging_task: uint8_t
  {
    send_message = 8
  };

  // Return true if the session may send another message, accounting for it
  // if so.
  //
  // This is the generic cell rate algorithm (a token bucket in disguise):
  // the session keeps when the next message may be sent, which moves
  // message_interval into the future with every message sent, and the
  // messages may be sent early by up to the burst.
  //
  static bool
  admit (lobby_session& s, timestamp now)
  {
    const duration burst ((message_burst - 1) * message_interval);

    // If the system clock has gone back, then start over rather than keep
    // the session waiting for the time to catch up.
    //
    if (s.message_time > now + burst + message_interval)
      s.message_time = now;

    timestamp t (max (s.message_time, now));

    if (t - now > burst)
      return false;

    s.message_time = t + message_interval;
    return true;
  }

  // Push the message to the recipient, if online and not behind.
  //
  static void
  deliver (service_state& st,
           const lobby_session& from,
           uint64_t to,
           const vector<uint8_t>& data,
           uint32_t time)
  {
    auto i (st.users.find (to));

    if (i == st.users.end ())
      return;

    connection& c (*i->second);

    if (c.out.size () - c.out_begin > max_push_backlog)
      return;

    vector<uint8_t> m;
    buffer_writer w (m);
    write_custom_message (w, custom_message {to,
                                             st.next_message_id++,
                                             time,
                                             from.user_id,
                                             from.username,
                                             data.data (),
                                             data.size ()});
    w.flush ();

    // Note that the message is small enough (see below) for the frame to
    // fit.
    //
    append_message (c.out, m.data (), m.size (),
                    c.session->key,
                    random_iv_seed ());

    st.woken.push_back (&c);
  }

  void
  handle_messaging (service_state& st,
                    connection& c,
                    buffer_reader& r,
                    timestamp now)
  {
    LIBOBE_PRE (c.session);

    uint8_t t (r.read_uint8 ());
    r.read_uint8 (); // Unknown, normally 0.

    if (static_cast<messaging_task> (t) != messaging_task::send_message)
    {
      send_task_error (st, c, lobby_error::service_not_available, t);
      return;
    }

    vector<uint8_t> data (r.read_blob ());
    r.read_uint32 (); // Unknown.
    bool single (r.read_bool ());

    // A single recipient or as many as follow.
    //
    vector<uint64_t> to;

    if (single)
      to.push_back (r.read_uint64 ());
    else
    {
      while (to.size () != max_message_recipients &&
             r.next_is (data_type::uint64))
        to.push_back (r.read_uint64 ());
    }

    // Drop the duplicates, keeping the order (there are few recipients).
    //
    {
      vector<uint64_t> u;
      for (uint64_t x: to)
      {
        if (find (u.begin (), u.end (), x) == u.end ())
          u.push_back (x);
      }

      to = move (u);
    }

    // The client would only make use of the beginning of a larger message,
    // so don't deliver it at all rather than deliver a part of it.
    //
    if (data.size () <= max_custom_message_size && admit (*c.session, now))
    {
      uint32_t time (static_cast<uint32_t> (
        std::chrono::duration_cast<std::chrono::seconds> (
          now.time_since_epoch ()).count ()));

      for (uint64_t u: to)
        deliver (st, *c.session, u, data, time);
    }

    vector<uint8_t> m;
    buffer_writer w (m);
    write_task_reply (w, st.next_transaction_id++, lobby_error::no_error, t);
    w.flush ();

    send_reply (c, m);
  }
}
