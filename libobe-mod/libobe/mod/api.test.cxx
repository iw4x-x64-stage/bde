// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <sstream>
#include <iostream>
#include <stdexcept> // invalid_argument

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>

#include <odb/transaction.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/storage-odb.hxx>

#include <libobe/mod/api.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace json = boost::json;

template <typename T>
static void
persist (database& db, T o)
{
  odb::transaction t (db.begin ());
  db.persist (o);
  t.commit ();
}

static json::object
players (database& db, players_query q)
{
  ostringstream os;
  serialize_players (os, db, q);
  return json::parse (os.str ()).as_object ();
}

// Return the names of the users on the page.
//
static vector<string>
names (const json::object& o)
{
  vector<string> r;
  for (const json::value& v: o.at ("items").as_array ())
    r.push_back (string (v.at ("name").as_string ()));
  return r;
}

static bool
invalid (const players_query& q, database& db)
{
  try
  {
    ostringstream os;
    serialize_players (os, db, q);
    return false;
  }
  catch (const invalid_argument&)
  {
    return true;
  }
}

int
main ()
{
  unique_ptr<database> db (open_database (":memory:"));

  const uint64_t alice (0x0009d27a47a1df92);
  const uint64_t bob (2);
  const uint64_t carol (3);

  persist (*db, known_user {alice, "Alice", 300, 100});
  persist (*db, known_user {bob, "bob_", 200, 200});
  persist (*db, known_user {carol, "Carol", 100, 50});

  persist (*db, online_user {alice, 250});

  // Test the users list.
  //
  {
    players_query q;

    json::object o (players (*db, q));
    assert (o.at ("total").to_number<uint64_t> () == 3);
    assert ((names (o) == vector<string> {"Alice", "bob_", "Carol"}));

    const json::object& a (o.at ("items").at (0).as_object ());
    assert (a.at ("id").as_string () == to_string (alice));
    assert (a.at ("xuid").as_string () == "0009d27a47a1df92");
    assert (a.at ("first_seen").to_number<int64_t> () == 100);
    assert (a.at ("last_seen").to_number<int64_t> () == 300);
    assert (a.at ("online_since").to_number<int64_t> () == 250);
    assert (o.at ("items").at (1).at ("online_since").is_null ());

    // Sorting.
    //
    q.sort = "name";
    assert ((names (players (*db, q)) ==
             vector<string> {"Alice", "bob_", "Carol"}));
    q.sort = "-first_seen";
    assert ((names (players (*db, q)) ==
             vector<string> {"bob_", "Alice", "Carol"}));
    q.sort = "first_seen";
    assert ((names (players (*db, q)) ==
             vector<string> {"Carol", "Alice", "bob_"}));

    // Paging.
    //
    q.sort = "name";
    q.per_page = 2;
    q.page = 2;
    o = players (*db, q);
    assert (o.at ("total").to_number<uint64_t> () == 3);
    assert ((names (o) == vector<string> {"Carol"}));

    q.page = 9;
    assert (names (players (*db, q)).empty ());

    // Searching by a part of the name (with _ not a wildcard), the decimal
    // id, and the hexadecimal one.
    //
    q = players_query ();
    q.search = " AR ";
    assert ((names (players (*db, q)) == vector<string> {"Carol"}));

    q.search = "b_";
    assert ((names (players (*db, q)) == vector<string> {"bob_"}));

    q.search = "a_";
    assert (players (*db, q).at ("total").to_number<uint64_t> () == 0);

    q.search = to_string (alice);
    assert ((names (players (*db, q)) == vector<string> {"Alice"}));

    q.search = "0009d27a47a1df92";
    assert ((names (players (*db, q)) == vector<string> {"Alice"}));

    q.search = "0x9D27A47A1DF92";
    assert ((names (players (*db, q)) == vector<string> {"Alice"}));

    // Online only.
    //
    q = players_query ();
    q.online = true;
    o = players (*db, q);
    assert (o.at ("total").to_number<uint64_t> () == 1);
    assert ((names (o) == vector<string> {"Alice"}));

    // Invalid queries.
    //
    q = players_query ();
    q.sort = "id; DROP TABLE known_user";
    assert (invalid (q, *db));

    q = players_query ();
    q.page = 0;
    assert (invalid (q, *db));

    q = players_query ();
    q.per_page = max_players_per_page + 1;
    assert (invalid (q, *db));
  }

  // Test the user details.
  //
  {
    persist (*db, friendship {0, alice, bob, 10});
    persist (*db, friendship {0, bob, alice, 10});
    persist (*db, friendship {0, alice, carol, 20});
    persist (*db, friend_request {0, carol, bob, 30});
    persist (*db, activity {alice, "{\"dw_sec_kid\":\"01\"}", 40});
    persist (*db, invite {0, alice, carol, "{}", 50});
    persist (*db, user_file {0, alice, 2010, "stats", 60, 70, true,
                             vector<unsigned char> (5, 'x')});
    persist (*db, recording {0, alice, "mp_rust", "war", 80, "1.0", 1000,
                             "a.iw4rec.zst", 90});
    persist (*db, recording {0, alice, "mp_derail", "dom", 85, "1.0", 500,
                             "b.iw4rec.zst", 95});

    ostringstream os;
    assert (serialize_player (os, *db, alice));
    json::object o (json::parse (os.str ()).as_object ());

    assert (o.at ("name").as_string () == "Alice");
    assert (o.at ("online_since").to_number<int64_t> () == 250);
    assert (o.at ("activity").as_string () == "{\"dw_sec_kid\":\"01\"}");

    const json::array& fs (o.at ("friends").as_array ());
    assert (fs.size () == 2);
    assert (fs[0].at ("name").as_string () == "bob_");
    assert (fs[0].at ("mutual").as_bool ());
    assert (fs[0].at ("online_since").is_null ());
    assert (fs[1].at ("name").as_string () == "Carol");
    assert (!fs[1].at ("mutual").as_bool ());

    const json::object& rs (o.at ("requests").as_object ());
    assert (rs.at ("incoming").as_array ().empty ());
    assert (rs.at ("outgoing").as_array ().empty ());

    const json::array& is (o.at ("invites").as_array ());
    assert (is.size () == 1 && is[0].at ("name").as_string () == "Carol");

    const json::array& files (o.at ("files").as_array ());
    assert (files.size () == 1);
    assert (files[0].at ("name").as_string () == "stats");
    assert (files[0].at ("size").to_number<uint64_t> () == 5);
    assert (files[0].at ("shared").as_bool ());

    const json::object& rec (o.at ("recordings").as_object ());
    assert (rec.at ("count").to_number<uint64_t> () == 2);
    assert (rec.at ("size").to_number<uint64_t> () == 1500);
    assert (rec.at ("items").at (0).at ("map").as_string () == "mp_derail");

    // Bob's request to Carol, from both sides.
    //
    os.str ("");
    assert (serialize_player (os, *db, carol));
    o = json::parse (os.str ()).as_object ();
    assert (o.at ("requests").at ("outgoing").at (0).at ("name") == "bob_");
    assert (o.at ("activity").is_null ());
    assert (o.at ("recordings").at ("count").to_number<uint64_t> () == 0);

    os.str ("");
    assert (!serialize_player (os, *db, 99));
    assert (os.str ().empty ());
  }

  // Test the metrics history, combined into larger periods.
  //
  {
    auto sample = [&db] (int64_t t, uint32_t p, int64_t busy, int64_t max)
    {
      persist (*db, metric_sample {t, p, p + 1, p / 2, 1, busy, max, max / 2});
    };

    sample (6000, 3, 100, 50);
    sample (6060, 7, 300, 80);
    sample (6120, 5, 200, 10);
    sample (6180, 1, 0, 0);

    persist (*db, playlist_sample {0, 6000, 5, 2});
    persist (*db, playlist_sample {0, 6060, 5, 4});
    persist (*db, playlist_sample {0, 6060, 6, 1});

    // At most two points over 4 minutes is one every 2 minutes.
    //
    ostringstream os;
    serialize_metrics (os, *db, metrics_query {6000, 6240, 2});
    json::object o (json::parse (os.str ()).as_object ());

    assert (o.at ("step").to_number<int64_t> () == 120);

    const json::array& ss (o.at ("samples").as_array ());
    assert (ss.size () == 2);
    assert (ss[0].at ("time").to_number<int64_t> () == 6000);
    assert (ss[0].at ("players").to_number<int64_t> () == 7);
    assert (ss[0].at ("loop").at ("busy").to_number<int64_t> () == 200);
    assert (ss[0].at ("loop").at ("max").to_number<int64_t> () == 80);
    assert (ss[1].at ("time").to_number<int64_t> () == 6120);
    assert (ss[1].at ("players").to_number<int64_t> () == 5);

    const json::array& ps (o.at ("playlists").as_array ());
    assert (ps.size () == 2);
    assert (ps[0].at ("playlist").to_number<int64_t> () == 5);
    assert (ps[0].at ("players").to_number<int64_t> () == 4);

    // The period is half-open.
    //
    os.str ("");
    serialize_metrics (os, *db, metrics_query {6060, 6120, 10});
    o = json::parse (os.str ()).as_object ();
    assert (o.at ("samples").as_array ().size () == 1);

    try
    {
      os.str ("");
      serialize_metrics (os, *db, metrics_query {6000, 6000, 10});
      assert (false);
    }
    catch (const invalid_argument&) {}
  }

  // Test the totals.
  //
  {
    ostringstream os;
    serialize_summary (os, *db);
    json::object o (json::parse (os.str ()).as_object ());

    assert (o.at ("players").at ("known").to_number<uint64_t> () == 3);
    assert (o.at ("players").at ("online").to_number<uint64_t> () == 1);
    assert (o.at ("recordings").at ("count").to_number<uint64_t> () == 2);
    assert (o.at ("recordings").at ("size").to_number<uint64_t> () == 1500);
  }

  // Test parsing the user ids.
  //
  assert (parse_user_id ("2764697420029842") == 2764697420029842ULL);
  assert (!parse_user_id ("0x1") && !parse_user_id ("") &&
          !parse_user_id ("1a"));
}
