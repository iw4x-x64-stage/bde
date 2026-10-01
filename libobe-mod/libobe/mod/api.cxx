// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/mod/api.hxx>

#include <cstdio>    // snprintf()
#include <charconv>  // from_chars()
#include <stdexcept> // invalid_argument

#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>

using namespace std;

namespace obe
{
  namespace json = boost::json;

  // Parse the whole string as a number in the specified base.
  //
  static optional<uint64_t>
  parse_number (const string& s, int base)
  {
    uint64_t r;
    const char* e (s.data () + s.size ());
    from_chars_result x (from_chars (s.data (), e, r, base));

    if (s.empty () || x.ec != errc () || x.ptr != e)
      return nullopt;

    return r;
  }

  optional<uint64_t>
  parse_user_id (const string& s)
  {
    return parse_number (s, 10);
  }

  static string
  xuid (uint64_t id)
  {
    char b[17];
    snprintf (b, sizeof (b), "%016llx", static_cast<unsigned long long> (id));
    return b;
  }

  // Add the user id, as both the decimal "id" and the hexadecimal "xuid".
  //
  static void
  add_id (json::object& o, uint64_t id)
  {
    o["id"] = to_string (id);
    o["xuid"] = xuid (id);
  }

  // A time, which is 0 if missing.
  //
  static json::value
  time_value (int64_t t)
  {
    return t != 0 ? json::value (t) : json::value (nullptr);
  }

  static void
  write (ostream& os, const json::object& o)
  {
    os << json::serialize (o);
  }

  // Players.
  //

  void
  serialize_players (ostream& os, database& db, const players_query& pq)
  {
    using query = odb::query<player_view>;
    using count_query = odb::query<player_count>;

    if (pq.page == 0)
      throw invalid_argument ("invalid page 0");

    if (pq.per_page == 0 || pq.per_page > max_players_per_page)
      throw invalid_argument ("invalid number of players per page " +
                              to_string (pq.per_page));

    // The matching users, as queries for both the users and their count,
    // which have the same conditions.
    //
    query q (true);
    count_query cq (true);

    if (size_t b = pq.search.find_first_not_of (' '); b != string::npos)
    {
      string s (pq.search, b, pq.search.find_last_not_of (' ') - b + 1);
      string p ('%' + escape_like (s) + '%');

      query sq (query::known_user::username.like (p, "\\"));
      count_query scq (count_query::known_user::username.like (p, "\\"));

      // The id, either decimal or hexadecimal (as xuid, optionally prefixed
      // with 0x), which a string of digits could be both.
      //
      string h (s.size () > 2 && (s[1] == 'x' || s[1] == 'X') && s[0] == '0'
                ? s.substr (2)
                : s);

      for (optional<uint64_t> id: {parse_number (s, 10),
                                   parse_number (h, 16)})
      {
        if (id)
        {
          sq = sq || query::known_user::user_id == *id;
          scq = scq || count_query::known_user::user_id == *id;
        }
      }

      q = q && sq;
      cq = cq && scq;
    }

    if (pq.online)
    {
      q = q && query::online_user::user_id.is_not_null ();
      cq = cq && count_query::online_user::user_id.is_not_null ();
    }

    // The order, by one of the columns and then by the id for the pages to
    // be stable.
    //
    bool desc (!pq.sort.empty () && pq.sort[0] == '-');
    string key (desc ? pq.sort.substr (1) : pq.sort);

    query o;
    if (key == "name")
      o = "ORDER BY" + query::known_user::username;
    else if (key == "first_seen")
      o = "ORDER BY" + query::known_user::first_seen;
    else if (key == "last_seen")
      o = "ORDER BY" + query::known_user::seen_at;
    else
      throw invalid_argument ("invalid sort '" + pq.sort + "'");

    o = o + (desc ? "DESC," : "ASC,") + query::known_user::user_id;

    // Note that the page cannot overflow the offset since it is checked
    // against the total (and there cannot be that many users).
    //
    json::array items;
    uint64_t total;
    {
      odb::transaction t (db.begin ());

      total = db.query_value<player_count> (cq).count;

      if (pq.page - 1 < total / pq.per_page + 1)
      {
        int64_t offset (static_cast<int64_t> ((pq.page - 1) * pq.per_page));

        for (const player_view& p:
               db.query<player_view> (
                 q + o +
                 "LIMIT" + query::_val (static_cast<int64_t> (pq.per_page)) +
                 "OFFSET" + query::_val (offset)))
        {
          json::object x;
          add_id (x, p.id);
          x["name"] = p.name;
          x["first_seen"] = time_value (p.first_seen);
          x["last_seen"] = time_value (p.last_seen);
          x["online_since"] = time_value (p.online_since);
          items.push_back (move (x));
        }
      }

      t.commit ();
    }

    json::object r;
    r["total"] = total;
    r["page"] = pq.page;
    r["per_page"] = pq.per_page;
    r["items"] = move (items);

    write (os, r);
  }

  // Player.
  //

  bool
  serialize_player (ostream& os, database& db, uint64_t u)
  {
    json::object r;

    odb::transaction t (db.begin ());

    unique_ptr<known_user> k (db.find<known_user> (u));

    if (k == nullptr)
    {
      t.commit ();
      return false;
    }

    // Return when the user came online or 0 if they are not.
    //
    auto online_since = [&db] (uint64_t id) -> int64_t
    {
      unique_ptr<online_user> o (db.find<online_user> (id));
      return o != nullptr ? o->since : 0;
    };

    add_id (r, k->user_id);
    r["name"] = k->username;
    r["first_seen"] = time_value (k->first_seen);
    r["last_seen"] = time_value (k->seen_at);
    r["online_since"] = time_value (online_since (u));

    {
      unique_ptr<activity> a (db.find<activity> (u));
      r["activity"] = a != nullptr
        ? json::value (a->connection)
        : json::value (nullptr);
    }

    // Friends.
    //
    {
      using query = odb::query<friend_view>;

      json::array fs;
      for (const friend_view& f:
             db.query<friend_view> (
               (query::friendship::user_id == u) +
               "ORDER BY" + query::friendship::created_at + "," +
               query::friendship::id))
      {
        json::object x;
        add_id (x, f.id);
        x["name"] = f.name;
        x["mutual"] = f.mutual;
        x["online_since"] = time_value (online_since (f.id));
        fs.push_back (move (x));
      }

      r["friends"] = move (fs);
    }

    // Friend requests.
    //
    {
      json::array in, out;

      {
        using query = odb::query<requester_view>;
        for (const requester_view& v:
               db.query<requester_view> (
                 (query::friend_request::to_id == u) +
                 "ORDER BY" + query::friend_request::created_at))
        {
          json::object x;
          add_id (x, v.id);
          x["name"] = v.name;
          in.push_back (move (x));
        }
      }

      {
        using query = odb::query<requestee_view>;
        for (const requestee_view& v:
               db.query<requestee_view> (
                 (query::friend_request::from_id == u) +
                 "ORDER BY" + query::friend_request::created_at))
        {
          json::object x;
          add_id (x, v.id);
          x["name"] = v.name;
          out.push_back (move (x));
        }
      }

      json::object rs;
      rs["incoming"] = move (in);
      rs["outgoing"] = move (out);
      r["requests"] = move (rs);
    }

    // Invitations yet to be picked up.
    //
    {
      using query = odb::query<invite_view>;

      json::array is;
      for (const invite_view& i:
             db.query<invite_view> (
               (query::invite::to_id == u) +
               "ORDER BY" + query::invite::created_at))
      {
        json::object x;
        add_id (x, i.from);
        x["name"] = i.name;
        is.push_back (move (x));
      }

      r["invites"] = move (is);
    }

    // Files.
    //
    {
      using query = odb::query<user_file_info>;

      json::array fs;
      for (const user_file_info& f:
             db.query<user_file_info> (
               (query::owner == u) +
               "ORDER BY" + query::modified + "DESC," + query::id))
      {
        json::object x;
        x["id"] = to_string (f.id);
        x["name"] = f.name;
        x["size"] = f.size;
        x["created"] = f.created;
        x["modified"] = f.modified;
        x["shared"] = f.shared;
        fs.push_back (move (x));
      }

      r["files"] = move (fs);
    }

    // Recordings, the latest first.
    //
    {
      using query = odb::query<recording>;

      recording_stats s (
        db.query_value<recording_stats> (
          odb::query<recording_stats>::user_id == u));

      json::array rs;
      for (const recording& x:
             db.query<recording> (
               (query::user_id == u) +
               "ORDER BY" + query::created_at + "DESC," + query::id +
               "DESC LIMIT" +
               query::_val (static_cast<int64_t> (max_player_recordings))))
      {
        json::object o;
        o["id"] = to_string (x.id);
        o["map"] = x.map;
        o["gametype"] = x.gametype;
        o["started"] = x.started;
        o["client"] = x.client;
        o["size"] = x.size;
        o["file"] = x.file;
        o["created"] = x.created_at;
        rs.push_back (move (o));
      }

      json::object o;
      o["count"] = s.count;
      o["size"] = s.size;
      o["items"] = move (rs);
      r["recordings"] = move (o);
    }

    t.commit ();

    write (os, r);
    return true;
  }

  // Metrics.
  //

  void
  serialize_metrics (ostream& os, database& db, const metrics_query& mq)
  {
    if (mq.from >= mq.to)
      throw invalid_argument ("invalid period [" + to_string (mq.from) +
                              ", " + to_string (mq.to) + ")");

    if (mq.max_points == 0 || mq.max_points > max_metrics_points)
      throw invalid_argument ("invalid number of points " +
                              to_string (mq.max_points));

    // The step that combines the period into at most that many points.
    // Note that if it is shorter than the period the samples are recorded
    // over, then each point is just a sample.
    //
    int64_t n (static_cast<int64_t> (mq.max_points));
    int64_t step ((mq.to - mq.from + n - 1) / n);

    json::array ss, ps;

    odb::transaction t (db.begin ());

    // The start of the period that the time is in.
    //
    auto period = [step] (int64_t t) {return t - t % step;};

    {
      using query = odb::query<metric_bucket>;

      for (const metric_bucket& b:
             db.query<metric_bucket> (
               (query::time >= mq.from && query::time < mq.to) +
               "GROUP BY" + query::time + "/" + query::_val (step) +
               "ORDER BY 1"))
      {
        json::object l;
        l["busy"] = b.loop_busy;
        l["max"] = b.loop_max;
        l["handler"] = b.handler_max;

        json::object x;
        x["time"] = period (b.time);
        x["players"] = b.players;
        x["connections"] = b.connections;
        x["playing"] = b.playing;
        x["sessions"] = b.sessions;
        x["loop"] = move (l);
        ss.push_back (move (x));
      }
    }

    {
      using query = odb::query<playlist_bucket>;

      for (const playlist_bucket& b:
             db.query<playlist_bucket> (
               (query::time >= mq.from && query::time < mq.to) +
               "GROUP BY" + query::time + "/" + query::_val (step) + "," +
               query::playlist +
               "ORDER BY 1, 2"))
      {
        json::object x;
        x["time"] = period (b.time);
        x["playlist"] = b.playlist;
        x["players"] = b.players;
        ps.push_back (move (x));
      }
    }

    t.commit ();

    json::object r;
    r["from"] = mq.from;
    r["to"] = mq.to;
    r["step"] = step;
    r["samples"] = move (ss);
    r["playlists"] = move (ps);

    write (os, r);
  }

  // Summary.
  //

  void
  serialize_summary (ostream& os, database& db)
  {
    json::object ps, rs;

    odb::transaction t (db.begin ());

    ps["known"] = db.query_value<player_count> ().count;
    ps["online"] = db.query_value<online_count> ().count;

    recording_stats s (db.query_value<recording_stats> ());
    rs["count"] = s.count;
    rs["size"] = s.size;

    t.commit ();

    json::object r;
    r["players"] = move (ps);
    r["recordings"] = move (rs);

    write (os, r);
  }
}
