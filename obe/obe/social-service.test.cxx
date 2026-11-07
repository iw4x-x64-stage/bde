// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <iostream>

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>
#include <libobe/database.hxx>
#include <obe/connection.hxx>
#include <obe/auth-service.hxx>
#include <obe/social-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace json = boost::json;

static const timestamp now (std::chrono::seconds (1700000000));

static vector<uint64_t>
ids (const vector<social_person>& ps)
{
  vector<uint64_t> r;
  for (const social_person& p: ps)
    r.push_back (p.id);
  return r;
}

// Handle the request, expecting an immediate response.
//
static http_response
call (service_state& st,
      http::verb m,
      const string& target,
      const string& body = string (),
      const string& auth = string ())
{
  http_request rq (m, target, 11);
  rq.body () = body;

  if (!auth.empty ())
    rq.set (http::field::authorization, auth);

  string_view t (target);
  connection c;

  optional<http_response> r (
    handle_social (st, c, rq, t.substr (0, t.find ('?')), now));

  assert (r && !c.waiting);
  return *r;
}

static json::object
object (const http_response& r)
{
  assert (r.content_type == "application/json");
  return json::parse (r.body).as_object ();
}

static http::status
post (service_state& st, const string& action, const string& body)
{
  return call (st, http::verb::post, "/iw4x/friends/" + action, body).status;
}

int
main ()
{
  unique_ptr<database> db (open_database (":memory:"));

  service_state st;
  st.db = db.get ();
  st.social.epoch = 1000;

  note_user (st, 1, "Alice", now);
  note_user (st, 2, "bob", now);
  note_user (st, 3, "Bob", now + std::chrono::seconds (1));
  note_user (st, 4, "bobby_", now);
  note_user (st, 5, "carol", now);

  // Test finding the users.
  //
  {
    assert (lookup_users (*db, "alice") == vector<uint64_t> {1});
    assert ((lookup_users (*db, "BOB") == vector<uint64_t> {3, 2}));
    assert (lookup_users (*db, "dave").empty ());

    // The exact matches first, and _ is not a wildcard.
    //
    assert ((ids (search_users (*db, "bob")) == vector<uint64_t> {3, 2, 4}));
    assert ((ids (search_users (*db, "y_")) == vector<uint64_t> {4}));
    assert (search_users (*db, "%").empty ());
    assert (search_users (*db, " ").empty ());

    // Renaming, which keeps when the user was first seen.
    //
    note_user (st, 5, "carla", now + std::chrono::hours (1));
    assert (lookup_users (*db, "carol").empty ());
    assert (lookup_users (*db, "carla") == vector<uint64_t> {5});

    {
      odb::transaction t (db->begin ());
      unique_ptr<known_user> k (db->load<known_user> (5));
      t.commit ();

      assert (k->first_seen == 1700000000);
      assert (k->seen_at == 1700000000 + 3600);
    }
  }

  // Test the friend requests.
  //
  {
    // Alice (1) requests Bob (3) by name, which is ambiguous, and then by
    // id.
    //
    assert (post (st, "request", R"({"user":"1","other":"bob"})") ==
            http::status::conflict);
    assert (post (st, "request", R"({"user":"1","other":"dave"})") ==
            http::status::not_found);
    assert (post (st, "request", R"({"user":"1","id":"x"})") ==
            http::status::bad_request);
    assert (post (st, "request", R"({"user":"1"})") ==
            http::status::bad_request);
    assert (post (st, "request", R"({"user":"1","id":"1"})") ==
            http::status::bad_request);
    assert (post (st, "request", R"({"user":"1","id":"3"})") ==
            http::status::ok);

    assert (ids (outgoing_requests (*db, 1)) == vector<uint64_t> {3});
    assert (ids (incoming_requests (*db, 3)) == vector<uint64_t> {1});
    assert (incoming_requests (*db, 3)[0].name == "Alice");
    assert (list_friends (*db, 1).empty ());

    assert (social_revision (st.social, 1) == 1001);
    assert (social_revision (st.social, 3) == 1001);
    assert (social_revision (st.social, 2) == 1000);

    // Only the requested one accepts.
    //
    assert (post (st, "accept", R"({"user":"1","id":"3"})") ==
            http::status::bad_request);
    assert (post (st, "accept", R"({"user":"3","id":"1"})") ==
            http::status::ok);

    vector<social_person> fs (list_friends (*db, 1));
    assert (fs.size () == 1 && fs[0].id == 3 && fs[0].name == "Bob");
    assert (fs[0].mutual);
    assert (incoming_requests (*db, 3).empty ());

    // Requesting the one who has requested us is accepting.
    //
    assert (post (st, "request", R"({"user":"2","id":"1"})") ==
            http::status::ok);
    assert (post (st, "request", R"({"user":"1","id":"2"})") ==
            http::status::ok);
    assert ((ids (list_friends (*db, 1)) == vector<uint64_t> {3, 2}));

    // Removing works both ways.
    //
    assert (post (st, "remove", R"({"user":"2","id":"1"})") ==
            http::status::ok);
    assert (ids (list_friends (*db, 1)) == vector<uint64_t> {3});
    assert (list_friends (*db, 2).empty ());

    // The search.
    //
    json::object r (object (call (st,
                                  http::verb::post,
                                  "/iw4x/friends/search",
                                  R"({"name":"ali"})")));
    assert (r.at ("results").as_array ().size () == 1);
    assert (r.at ("results").at (0).at ("id").to_number<uint64_t> () == 1);
  }

  // Test the Xbox friends list.
  //
  {
    json::object r (object (call (st,
                                  http::verb::get,
                                  "/users/xuid(1)/people")));

    assert (r.at ("totalCount").to_number<uint64_t> () == 1);
    const json::object& p (r.at ("people").at (0).as_object ());
    assert (p.at ("xuid").as_string () == "3");
    assert (p.at ("isFollowingCaller").as_bool ());

    assert (call (st, http::verb::get, "/users/xuid(x)/people").status ==
            http::status::bad_request);
  }

  // Test the activities, the presence, and joining.
  //
  {
    // The session (with its security id and key) as the game has it and
    // before it does.
    //
    const string connection (
      R"({"dw_sec_kid":"0102030405060708",)"
      R"("dw_sec_key":"0102030405060708090a0b0c0d0e0f10"})");

    const string placeholder (
      R"({"dw_sec_kid":"0000000000000000",)"
      R"("dw_sec_key":"11111111111111111111111111111111"})");

    auto activity = [] (const string& c)
    {
      json::object o;
      o["connectionString"] = c;
      return json::serialize (o);
    };

    const string session (activity (connection));

    const string target ("/titles/1/users/xuid(3)/activities");

    // Only the user sets their own.
    //
    assert (call (st, http::verb::put, target, session,
                  "IW4x1.0 xuid=0000000000000001 gamertag=Alice").status ==
            http::status::forbidden);

    assert (call (st, http::verb::put, target,
                  activity (placeholder)).status ==
            http::status::ok);
    assert (!activity_of (*db, 3));

    uint64_t v (social_revision (st.social, 1));

    assert (call (st, http::verb::put, target, session,
                  "IW4x1.0 xuid=0000000000000003 gamertag=Bob").status ==
            http::status::ok);
    assert (activity_of (*db, 3));
    assert (social_revision (st.social, 1) == v + 1);

    // Bob is not online (has not asked about his social state yet).
    //
    const string join (R"({"user":"1","id":"3"})");
    http_response r (call (st, http::verb::post, "/iw4x/friends/join", join));
    assert (r.status == http::status::not_found);
    assert (object (r).at ("result").as_string () == "they are offline");

    assert (call (st, http::verb::get, "/iw4x/friends/3").status ==
            http::status::ok);

    r = call (st, http::verb::post, "/iw4x/friends/join", join);
    assert (r.status == http::status::ok);
    assert (object (r).at ("connection").as_string () == connection);

    // Strangers don't join.
    //
    assert (post (st, "join", R"({"user":"5","id":"3"})") ==
            http::status::forbidden);

    // Nor after the game.
    //
    assert (call (st, http::verb::delete_, target).status ==
            http::status::ok);
    assert (post (st, "join", join) == http::status::not_found);

    call (st, http::verb::put, target, session);
  }

  // Test the invitations.
  //
  {
    assert (call (st, http::verb::post, "/titles/1/invites",
                  R"j({"invitedUsers":["xuid(1)"]})j").status ==
            http::status::unauthorized);

    // The session is the sender's.
    //
    assert (call (st, http::verb::post, "/titles/1/invites",
                  R"j({"invitedUsers":["xuid(1)", 2]})j",
                  "IW4x1.0 xuid=0000000000000003 gamertag=Bob").status ==
            http::status::ok);

    json::object r (object (call (st, http::verb::get, "/iw4x/invites/1")));
    const json::array& is (r.at ("invites").as_array ());
    assert (is.size () == 1);
    assert (is[0].at ("from").to_number<uint64_t> () == 3);
    assert (is[0].at ("name").as_string () == "Bob");

    // The invitations are picked up once.
    //
    r = object (call (st, http::verb::get, "/iw4x/invites/1"));
    assert (r.at ("invites").as_array ().empty ());

    r = object (call (st, http::verb::get, "/iw4x/invites/2"));
    assert (r.at ("invites").as_array ().size () == 1);
  }

  // Test the bounds on the activities and invitations.
  //
  {
    const string session (
      R"({"dw_sec_kid":"0102030405060708",)"
      R"("dw_sec_key":"0102030405060708090a0b0c0d0e0f10"})");

    const string from ("IW4x1.0 xuid=0000000000000005 gamertag=carol");

    auto invites = [&st] (uint64_t u)
    {
      return object (call (st, http::verb::get,
                           "/iw4x/invites/" + to_string (u))).
        at ("invites").as_array ().size ();
    };

    // A session string longer than the game's is neither published nor
    // sent along, in either request.
    //
    {
      json::object o;
      o["connectionString"] = session +
        string (social_max_connection, ' ');

      string target ("/titles/1/users/xuid(5)/activities");
      assert (call (st, http::verb::put, target, json::serialize (o)).
              status == http::status::ok);
      assert (!activity_of (*db, 5));

      o["invitedUsers"] = json::array {"xuid(1)"};
      assert (call (st, http::verb::post, "/titles/1/invites",
                    json::serialize (o), from).status == http::status::ok);
      assert (invites (1) == 0);
    }

    // Only a lobby's worth of users are invited at once, and a sender has
    // at most so many invitations waiting (renewing one is fine).
    //
    {
      json::object o;
      o["connectionString"] = session;

      json::array us;
      for (uint64_t u (100); u != 100 + social_max_invited + 1; ++u)
        us.push_back (u);
      o["invitedUsers"] = us;

      assert (call (st, http::verb::post, "/titles/1/invites",
                    json::serialize (o), from).status == http::status::ok);
      assert (invites (100 + social_max_invited - 1) == 1);
      assert (invites (100 + social_max_invited) == 0);

      // Fill the sender up (the picked up ones above are gone).
      //
      for (uint64_t b (200); b < 200 + social_max_invites; b += 10)
      {
        us.clear ();
        for (uint64_t u (b); u != b + 10; ++u)
          us.push_back (u);
        o["invitedUsers"] = us;

        assert (call (st, http::verb::post, "/titles/1/invites",
                      json::serialize (o), from).status == http::status::ok);
      }

      o["invitedUsers"] = json::array {300, 200};
      assert (call (st, http::verb::post, "/titles/1/invites",
                    json::serialize (o), from).status == http::status::ok);
      assert (invites (300) == 0);
      assert (invites (200) == 1);

      // Now that one is picked up, there is room for one more.
      //
      o["invitedUsers"] = json::array {300, 301};
      assert (call (st, http::verb::post, "/titles/1/invites",
                    json::serialize (o), from).status == http::status::ok);
      assert (invites (300) == 1);
      assert (invites (301) == 0);
    }

    // The invitations nobody picked up and the activities nobody updated
    // expire, but not before their time.
    //
    {
      int64_t t (std::chrono::duration_cast<std::chrono::seconds> (
                   now.time_since_epoch ()).count ());

      json::object o;
      o["connectionString"] = session;
      assert (call (st, http::verb::put, "/titles/1/users/xuid(5)/activities",
                    json::serialize (o)).status == http::status::ok);

      prune_social_state (st, t + social_invite_for.count ());
      assert (invites (201) == 1);
      assert (activity_of (*db, 5));

      prune_social_state (st, t + social_invite_for.count () + 1);
      assert (invites (202) == 0);
      assert (activity_of (*db, 5));

      prune_social_state (st, t + social_activity_for.count () + 1);
      assert (!activity_of (*db, 5));
      assert (!activity_of (*db, 3)); // Set at the same time.

      // An unanswered friend request lasts longer, and both are told when
      // it goes.
      //
      assert (post (st, "request", R"({"user":"4","id":"5"})") ==
              http::status::ok);
      assert (incoming_requests (*db, 5).size () == 1);

      uint64_t v4 (social_revision (st.social, 4));
      uint64_t v5 (social_revision (st.social, 5));

      prune_social_state (st, t + social_request_for.count ());
      assert (incoming_requests (*db, 5).size () == 1);

      prune_social_state (st, t + social_request_for.count () + 1);
      assert (incoming_requests (*db, 5).empty ());
      assert (social_revision (st.social, 4) != v4);
      assert (social_revision (st.social, 5) != v5);

      // The tests below expect Bob in a game.
      //
      assert (call (st, http::verb::put, "/titles/1/users/xuid(3)/activities",
                    json::serialize (o)).status == http::status::ok);
    }

    // The Xbox writes from one address are throttled, and not the others'.
    //
    {
      json::object o;
      o["connectionString"] = session;
      const string body (json::serialize (o));

      auto put = [&st, &body] (const string& host)
      {
        http_request rq (http::verb::put,
                         "/titles/1/users/xuid(5)/activities",
                         11);
        rq.body () = body;

        connection c;
        c.host = host;

        string_view p ("/titles/1/users/xuid(5)/activities");
        optional<http_response> r (handle_social (st, c, rq, p, now));
        assert (r);
        return r->status;
      };

      for (uint32_t i (0); i != social_post_policy.max; ++i)
        assert (put ("203.0.113.9") == http::status::ok);

      assert (put ("203.0.113.9") == http::status::too_many_requests);
      assert (put ("203.0.113.10") == http::status::ok);

      // Once the window has passed, the address is welcome again.
      //
      prune_social_state (st, std::chrono::duration_cast<
                            std::chrono::seconds> (
                              now.time_since_epoch ()).count () +
                          social_post_policy.window + 1);
      assert (put ("203.0.113.9") == http::status::ok);
    }
  }

  // Test the long-poll.
  //
  {
    uint64_t v (social_revision (st.social, 1));

    // Without the current revision, answered at once.
    //
    json::object r (object (call (st,
                                  http::verb::get,
                                  "/iw4x/social/1?since=1&wait=30")));
    assert (r.at ("revision").to_number<uint64_t> () == v);

    const json::object& f (r.at ("friends").at (0).as_object ());
    assert (f.at ("id").to_number<uint64_t> () == 3);
    assert (f.at ("online").as_bool () && f.at ("joinable").as_bool ());

    // With it, deferred until the state changes.
    //
    http_request rq (http::verb::get,
                     "/iw4x/social/1?since=" + to_string (v) + "&wait=30",
                     11);

    connection c;
    assert (!handle_social (st, c, rq, "/iw4x/social/1", now));
    assert (c.waiting && st.social.waiters.size () == 1);

    steady_clock::time_point sn (steady_clock::now ());

    st.social.bumped = false;
    answer_social_waiters (st, sn);
    assert (c.waiting && c.out.empty ());

    assert (post (st, "request", R"({"user":"5","id":"1"})") ==
            http::status::ok);
    assert (st.social.bumped);

    answer_social_waiters (st, sn);
    assert (!c.waiting && st.social.waiters.empty ());
    assert (st.woken.size () == 1 && st.woken[0] == &c);
    assert (!c.out.empty ());

    string o (c.out.begin (), c.out.end ());
    assert (o.find ("\"incoming\":[{\"id\":5") != string::npos);
    st.woken.clear ();

    // Or until the deadline.
    //
    rq.target ("/iw4x/social/1?since=" +
               to_string (social_revision (st.social, 1)) + "&wait=5");

    connection d;
    assert (!handle_social (st, d, rq, "/iw4x/social/1", now));

    answer_social_waiters (st, sn + std::chrono::seconds (4));
    assert (d.waiting);

    answer_social_waiters (st, sn + std::chrono::seconds (6));
    assert (!d.waiting);
    st.woken.clear ();

    // A closed connection is forgotten.
    //
    connection e;
    assert (!handle_social (st, e, rq, "/iw4x/social/1", now));
    forget_social_waiter (st, e);
    assert (st.social.waiters.empty ());

    // The users who stop asking go offline, which their friends see.
    //
    v = social_revision (st.social, 1);
    answer_social_waiters (st, sn + social_online_for + social_max_wait);
    assert (social_revision (st.social, 1) > v);

    r = object (call (st, http::verb::get, "/iw4x/social/1"));
    assert (!r.at ("friends").at (0).at ("online").as_bool ());
  }

  // Test that the users the auth service sees are noted.
  //
  {
    http_request rq (http::verb::post, "/auth/", 11);
    rq.body () = R"({"auth_task":"44","title_id":"2010","iv_seed":"1"})";
    rq.set (http::field::authorization,
            "IW4x1.0 xuid=0000000000000010 gamertag=Dave Smith");

    handle_auth (st, rq, now);
    assert (lookup_users (*db, "dave smith") == vector<uint64_t> {16});
  }

  // Test the names the clients declare, the invitations of the IW4x
  // interface, and the co-op sessions.
  //
  {
    st.social.throttles.clear ();

    auto put = [&st] (const string& target, const string& body)
    {
      return call (st, http::verb::put, target, body);
    };

    // A user that never authenticated becomes known by declaring a name.
    //
    assert (lookup_users (*db, "Host Hal").empty ());
    assert (put ("/iw4x/users/100", R"({"name":"Host Hal"})").status ==
            http::status::ok);
    assert (put ("/iw4x/users/101", R"({"name":"Guest Gus"})").status ==
            http::status::ok);
    assert (lookup_users (*db, "host hal") == vector<uint64_t> {100});

    assert (put ("/iw4x/users/100", R"({"name":""})").status ==
            http::status::bad_request);
    assert (put ("/iw4x/users/100", "not json").status ==
            http::status::bad_request);
    assert (put ("/iw4x/users/x", R"({"name":"a"})").status ==
            http::status::bad_request);
    assert (call (st, http::verb::get, "/iw4x/users/100").status ==
            http::status::method_not_allowed);

    // The name is cut to its limit without splitting a character.
    //
    assert (put ("/iw4x/users/102",
                 R"({"name":")" + string (62, 'a') + "\u00e9\u00e9\"}").
            status == http::status::ok);
    assert (lookup_users (*db, string (62, 'a')) == vector<uint64_t> {102});

    // An invitation needs friends, and an invitee that is online.
    //
    const string session (R"({"sp_host_xuid":"0000000000000064"})");

    auto invite = [&] ()
    {
      json::object o;
      o["user"] = "100";
      o["other"] = "101";
      o["connection"] = session;
      return call (st, http::verb::post, "/iw4x/friends/invite",
                   json::serialize (o));
    };

    assert (invite ().status == http::status::forbidden);

    assert (post (st, "request", R"({"user":"100","other":"101"})") ==
            http::status::ok);
    assert (post (st, "accept", R"({"user":"101","other":"100"})") ==
            http::status::ok);

    http_response r (invite ());
    assert (r.status == http::status::not_found);
    assert (object (r).at ("result").as_string () == "they are offline");

    assert (call (st, http::verb::get, "/iw4x/friends/101").status ==
            http::status::ok);

    r = invite ();
    assert (r.status == http::status::ok);
    assert (object (r).at ("result").as_string () == "invited");

    r = call (st, http::verb::get, "/iw4x/invites/101");
    json::array is (object (r).at ("invites").as_array ());
    assert (is.size () == 1);
    assert (is[0].at ("connection").as_string () == session);

    assert (post (st, "invite", R"({"user":"100","other":"101"})") ==
            http::status::bad_request);

    // The co-op sessions.
    //
    auto session_body = [&] (const string& user,
                             const string& map,
                             const string& difficulty,
                             const string& join,
                             const string& connection = string ())
    {
      json::object o;
      o["user"] = user;
      o["name"] = "Host Hal";
      o["kind"] = "coop";
      o["connection"] = connection.empty () ? session : connection;
      o["map"] = map;
      o["difficulty"] = difficulty;
      o["players"] = "1";
      o["max_players"] = "2";
      o["join"] = join;
      return json::serialize (o);
    };

    auto search = [&] (const string& query)
    {
      return object (call (st,
                           http::verb::get,
                           "/iw4x/coop/sessions?" + query));
    };

    // Nothing is hosted, which is an empty list rather than an empty body.
    //
    assert (search ("limit=10").at ("sessions").as_array ().empty ());

    // The refusals.
    //
    assert (put ("/iw4x/activity/100",
                 session_body ("101", "m", "2", "public")).status ==
            http::status::bad_request);

    assert (put ("/iw4x/activity/100",
                 session_body ("100", "m", "2", "everyone")).status ==
            http::status::bad_request);

    assert (put ("/iw4x/activity/100",
                 session_body ("100", "m", "2", "public", "x")).status ==
            http::status::ok);

    assert (call (st, http::verb::post, "/iw4x/activity/100").status ==
            http::status::method_not_allowed);

    assert (call (st, http::verb::delete_, "/iw4x/activity/100").status ==
            http::status::ok);
    assert (search ("limit=10").at ("sessions").as_array ().empty ());

    // A public session is found, filtered by map (case aside, percent-
    // decoded) and difficulty, and is the host's activity to the friends.
    //
    assert (put ("/iw4x/activity/100",
                 session_body ("100", "mp_Museum Hall", "2", "public")).
            status == http::status::ok);
    assert (activity_of (*db, 100) == session);

    json::array ss (search ("limit=10").at ("sessions").as_array ());
    assert (ss.size () == 1);
    assert (ss[0].at ("host").as_string () == "100");
    assert (ss[0].at ("name").as_string () == "Host Hal");
    assert (ss[0].at ("map").as_string () == "mp_Museum Hall");
    assert (ss[0].at ("difficulty").as_string () == "2");
    assert (ss[0].at ("players").as_string () == "1");
    assert (ss[0].at ("max_players").as_string () == "2");
    assert (ss[0].at ("connection").as_string () == session);
    assert (ss[0].at ("age").as_string () == "0");

    assert (search ("map=MP_museum%20hall&limit=1").at ("sessions").
            as_array ().size () == 1);
    assert (search ("map=other&limit=1").at ("sessions").as_array ().empty ());
    assert (search ("difficulty=2&limit=1").at ("sessions").as_array ().
            size () == 1);
    assert (search ("difficulty=1&limit=1").at ("sessions").as_array ().
            empty ());

    assert (call (st, http::verb::get, "/iw4x/coop/sessions?limit=0").status ==
            http::status::bad_request);
    assert (call (st, http::verb::get,
                  "/iw4x/coop/sessions?difficulty=4&limit=1").status ==
            http::status::bad_request);

    // Another host, listed newest first and cut to the limit.
    //
    assert (put ("/iw4x/activity/101",
                 session_body ("101", "mp_Museum Hall", "2", "public")).
            status == http::status::ok);

    assert (search ("limit=10").at ("sessions").as_array ().size () == 2);
    assert (search ("limit=1").at ("sessions").as_array ().size () == 1);

    // The sessions for friends and for the invited are not listed, and the
    // latter are not the friends' activity.
    //
    assert (put ("/iw4x/activity/100",
                 session_body ("100", "mp_Museum Hall", "2", "friends")).
            status == http::status::ok);
    assert (search ("limit=10").at ("sessions").as_array ().size () == 1);
    assert (activity_of (*db, 100));

    assert (put ("/iw4x/activity/100",
                 session_body ("100", "mp_Museum Hall", "2", "invite")).
            status == http::status::ok);
    assert (search ("limit=10").at ("sessions").as_array ().size () == 1);
    assert (!activity_of (*db, 100));

    // The session of a host that stops refreshing expires, and with it the
    // activity.
    //
    {
      st.social.throttles.clear ();

      assert (put ("/iw4x/activity/100",
                   session_body ("100", "mp_Museum Hall", "2", "public")).
              status == http::status::ok);
      assert (activity_of (*db, 100));

      http_request rq (http::verb::get, "/iw4x/coop/sessions?limit=10", 11);
      connection c;
      timestamp later (now + social_coop_for - std::chrono::seconds (1));
      optional<http_response> x (
        handle_social (st, c, rq, "/iw4x/coop/sessions", later));
      assert (x && object (*x).at ("sessions").as_array ().size () == 2);

      later += std::chrono::seconds (1);
      x = handle_social (st, c, rq, "/iw4x/coop/sessions", later);
      assert (x && object (*x).at ("sessions").as_array ().empty ());
      assert (!activity_of (*db, 100));
      assert (!activity_of (*db, 101));
    }
  }

  // Test the unknown paths and methods.
  //
  assert (call (st, http::verb::get, "/iw4x/nothing/1").status ==
          http::status::not_found);
  assert (call (st, http::verb::get, "/iw4x/friends/nobody").status ==
          http::status::not_found);
  assert (call (st, http::verb::get, "/titles/1/invites").status ==
          http::status::method_not_allowed);

  // Test that a database failure fails the deferred response rather than
  // the server.
  //
  {
    http_request rq (http::verb::get,
                     "/iw4x/social/1?since=" +
                     to_string (social_revision (st.social, 1)) + "&wait=5",
                     11);

    connection c;
    assert (!handle_social (st, c, rq, "/iw4x/social/1", now));

    {
      odb::transaction t (db->begin ());
      db->execute ("DROP TABLE friendship");
      t.commit ();
    }

    answer_social_waiters (st,
                           steady_clock::now () + std::chrono::seconds (10));

    assert (!c.waiting && st.social.waiters.empty ());

    string o (c.out.begin (), c.out.end ());
    assert (o.starts_with ("HTTP/1.1 500 "));
  }
}
