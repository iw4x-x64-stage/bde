// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/social-service.hxx>

#include <charconv>  // from_chars()
#include <iostream>
#include <algorithm> // sort(), unique(), min()

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/database.hxx>
#include <odb/exception.hxx>
#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>
#include <obe/auth-service.hxx>

using namespace std;

namespace obe
{
  namespace json = boost::json;

  static inline int64_t
  unix_time (timestamp t) noexcept
  {
    return std::chrono::duration_cast<std::chrono::seconds> (
      t.time_since_epoch ()).count ();
  }

  // Parse the whole string as a decimal number.
  //
  static optional<uint64_t>
  parse_decimal (string_view s)
  {
    uint64_t r;
    const char* e (s.data () + s.size ());
    from_chars_result x (from_chars (s.data (), e, r));

    if (s.empty () || x.ec != errc () || x.ptr != e)
      return nullopt;

    return r;
  }

  // Parse the user id as it appears in the Xbox paths, xuid(<id>) or <id>
  // (in decimal).
  //
  static optional<uint64_t>
  parse_xuid (string_view s)
  {
    if (s.starts_with ("xuid(") && s.ends_with (')'))
      s = s.substr (5, s.size () - 6);

    return parse_decimal (s);
  }

  // Data.
  //

  vector<social_person>
  list_friends (database& db, uint64_t u)
  {
    using query = odb::query<friend_view>;

    vector<social_person> r;

    odb::transaction t (db.begin ());

    for (const friend_view& f:
           db.query<friend_view> (
             (query::friendship::user_id == u) +
             "ORDER BY" + query::friendship::created_at + "," +
             query::friendship::id))
      r.push_back (social_person {f.id, f.name, f.mutual});

    t.commit ();
    return r;
  }

  // Return the requesters or requestees (V) of the user (as the requestee
  // or requester, respectively).
  //
  template <typename V>
  static vector<social_person>
  requests (database& db, const odb::query<V>& q)
  {
    using query = odb::query<V>;

    vector<social_person> r;

    odb::transaction t (db.begin ());

    for (const V& v:
           db.query<V> (q +
                        "ORDER BY" + query::friend_request::created_at + "," +
                        query::friend_request::id))
      r.push_back (social_person {v.id, v.name, false});

    t.commit ();
    return r;
  }

  vector<social_person>
  incoming_requests (database& db, uint64_t u)
  {
    using query = odb::query<requester_view>;
    return requests<requester_view> (db, query::friend_request::to_id == u);
  }

  vector<social_person>
  outgoing_requests (database& db, uint64_t u)
  {
    using query = odb::query<requestee_view>;
    return requests<requestee_view> (db, query::friend_request::from_id == u);
  }

  vector<uint64_t>
  lookup_users (database& db, const string& n)
  {
    using query = odb::query<known_user>;

    vector<uint64_t> r;

    odb::transaction t (db.begin ());

    for (const known_user& k:
           db.query<known_user> ((query::username == n) +
                                 "ORDER BY" + query::seen_at + "DESC"))
      r.push_back (k.user_id);

    t.commit ();
    return r;
  }

  vector<social_person>
  search_users (database& db, const string& n)
  {
    using query = odb::query<known_user>;

    vector<social_person> r;

    if (n.find_first_not_of (" \t") == string::npos)
      return r;

    // The exact matches first and then the others with the name anywhere in
    // theirs, the most recently seen first.
    //
    odb::transaction t (db.begin ());

    query qs[] {
      query::username == n,
      query::username.like ('%' + escape_like (n) + '%', "\\") &&
      query::username != n};

    for (const query& q: qs)
    {
      if (r.size () == social_max_found)
        break;

      for (const known_user& k:
             db.query<known_user> (
               q + "ORDER BY" + query::seen_at + "DESC LIMIT" +
               query::_val (static_cast<int64_t> (social_max_found -
                                                  r.size ()))))
        r.push_back (social_person {k.user_id, k.username, false});
    }

    t.commit ();
    return r;
  }

  optional<string>
  activity_of (database& db, uint64_t u)
  {
    odb::transaction t (db.begin ());
    unique_ptr<activity> a (db.find<activity> (u));
    t.commit ();

    if (a == nullptr)
      return nullopt;

    return move (a->connection);
  }

  // Watch.
  //

  uint64_t
  social_revision (const social_state& s, uint64_t u)
  {
    auto i (s.revisions.find (u));
    return i != s.revisions.end () ? i->second : s.epoch;
  }

  static void
  bump (social_state& s, uint64_t u)
  {
    s.revisions.try_emplace (u, s.epoch).first->second++;
    s.bumped = true;
  }

  // The users who see the user: their friends and the requests either way.
  //
  static vector<uint64_t>
  watchers_of (database& db, uint64_t u)
  {
    vector<uint64_t> r;

    for (auto&& ps: {list_friends (db, u),
                     incoming_requests (db, u),
                     outgoing_requests (db, u)})
      for (const social_person& p: ps)
        r.push_back (p.id);

    sort (r.begin (), r.end ());
    r.erase (unique (r.begin (), r.end ()), r.end ());
    return r;
  }

  static void
  bump_watchers_of (service_state& st, uint64_t u)
  {
    for (uint64_t w: watchers_of (*st.db, u))
      bump (st.social, w);
  }

  static bool
  online (const social_state& s, uint64_t u, steady_clock::time_point now)
  {
    auto i (s.seen.find (u));
    return i != s.seen.end () && now - i->second < social_online_for;
  }

  // Note that the user is (still) online, telling their watchers if they
  // have just arrived.
  //
  static void
  touch (service_state& st, uint64_t u, steady_clock::time_point now)
  {
    auto r (st.social.seen.try_emplace (u, now));
    bool arrived (r.second || now - r.first->second >= social_online_for);
    r.first->second = now;

    if (arrived)
      bump_watchers_of (st, u);
  }

  void
  note_user (service_state& st, uint64_t u, const string& n, timestamp now)
  {
    database& db (*st.db);
    bool renamed (false);

    odb::transaction t (db.begin ());

    if (unique_ptr<known_user> k = unique_ptr<known_user> (
          db.find<known_user> (u)))
    {
      renamed = k->username != n;
      k->username = n;
      k->seen_at = unix_time (now);
      db.update (*k);
    }
    else
    {
      known_user x {u, n, unix_time (now), unix_time (now)};
      db.persist (x);
    }

    t.commit ();

    if (renamed)
      bump_watchers_of (st, u);
  }

  // Return true if the connection string (JSON with the session's security
  // id and key) is one to join, rather than one with the placeholders the
  // game sends before its session has them. Anything else is left alone.
  //
  static bool
  usable_session (const string& s)
  {
    boost::system::error_code ec;
    json::value v (json::parse (s, ec));

    const json::object* o (ec ? nullptr : v.if_object ());

    if (o == nullptr)
      return true;

    // Whether the hex value is one byte repeated.
    //
    auto placeholder = [o] (const char* k)
    {
      const json::value* v (o->if_contains (k));
      const json::string* x (v != nullptr ? v->if_string () : nullptr);

      if (x == nullptr || x->empty () || x->size () % 2 != 0)
        return false;

      for (size_t i (2); i < x->size (); i += 2)
      {
        if ((*x)[i] != (*x)[0] || (*x)[i + 1] != (*x)[1])
          return false;
      }

      return true;
    };

    return !placeholder ("dw_sec_kid") && !placeholder ("dw_sec_key");
  }

  // Find the string member anywhere in the value.
  //
  static const json::string*
  find_string (const json::value& v, string_view k)
  {
    if (const json::object* o = v.if_object ())
    {
      for (const auto& m: *o)
      {
        if (m.key () == k && m.value ().is_string ())
          return &m.value ().get_string ();

        if (const json::string* r = find_string (m.value (), k))
          return r;
      }
    }
    else if (const json::array* a = v.if_array ())
    {
      for (const json::value& e: *a)
      {
        if (const json::string* r = find_string (e, k))
          return r;
      }
    }

    return nullptr;
  }

  static void
  set_activity (service_state& st, uint64_t u, const string& c, timestamp now)
  {
    database& db (*st.db);
    bool changed;

    odb::transaction t (db.begin ());

    if (unique_ptr<activity> a = unique_ptr<activity> (db.find<activity> (u)))
    {
      changed = a->connection != c;
      a->connection = c;
      a->updated_at = unix_time (now);
      db.update (*a);
    }
    else
    {
      activity x {u, c, unix_time (now)};
      db.persist (x);
      changed = true;
    }

    t.commit ();

    if (changed)
      bump_watchers_of (st, u);
  }

  static void
  clear_activity (service_state& st, uint64_t u)
  {
    database& db (*st.db);

    odb::transaction t (db.begin ());
    bool cleared (db.erase_query<activity> (
                    odb::query<activity>::user_id == u) != 0);
    t.commit ();

    if (cleared)
      bump_watchers_of (st, u);
  }

  // Send the invitation, returning false if the sender has as many waiting
  // already (renewing one they already sent is always allowed).
  //
  static bool
  send_invite (service_state& st,
               uint64_t from,
               uint64_t to,
               const string& c,
               timestamp now)
  {
    database& db (*st.db);

    using query = odb::query<invite>;

    odb::transaction t (db.begin ());

    unique_ptr<invite> i (
      db.query_one<invite> (query::to_id == to && query::from_id == from));

    if (i != nullptr)
    {
      i->connection = c;
      i->created_at = unix_time (now);
      db.update (*i);
    }
    else
    {
      // Count the sender's rows rather than keep a count view for it: there
      // are at most social_max_invites of them and this runs once per
      // (throttled) request.
      //
      size_t n (0);
      for (const invite& x: db.query<invite> (query::from_id == from))
      {
        (void)x;
        if (++n >= social_max_invites)
          return false;
      }

      invite r {0, to, from, c, unix_time (now)};
      db.persist (r);
    }

    t.commit ();

    bump (st.social, to);
    return true;
  }

  // Return (and forget) the invitations to the user.
  //
  static vector<social_invite>
  take_invites (service_state& st, uint64_t u)
  {
    database& db (*st.db);
    vector<social_invite> r;

    odb::transaction t (db.begin ());

    using query = odb::query<invite_view>;

    for (const invite_view& i:
           db.query<invite_view> (
             (query::invite::to_id == u) +
             "ORDER BY" + query::invite::created_at + "," + query::invite::id))
      r.push_back (social_invite {i.from, i.name, i.connection});

    if (!r.empty ())
      db.erase_query<invite> (odb::query<invite>::to_id == u);

    t.commit ();
    return r;
  }

  // Friend requests.
  //
  // Return the result on success and the reason otherwise.
  //
  struct outcome
  {
    bool   ok;
    string result;
  };

  static bool
  friends (database& db, uint64_t a, uint64_t b)
  {
    using query = odb::query<friendship>;
    return db.query_one<friendship> (query::user_id == a &&
                                     query::friend_id == b) != nullptr;
  }

  static bool
  requested (database& db, uint64_t from, uint64_t to)
  {
    using query = odb::query<friend_request>;
    return db.query_one<friend_request> (query::from_id == from &&
                                         query::to_id == to) != nullptr;
  }

  // Make the users friends (both ways), dropping the requests either way.
  // Expected to be called in a transaction.
  //
  static void
  befriend (database& db, uint64_t a, uint64_t b, int64_t now)
  {
    using query = odb::query<friend_request>;

    db.erase_query<friend_request> (
      (query::from_id == a && query::to_id == b) ||
      (query::from_id == b && query::to_id == a));

    for (auto [x, y]: {pair (a, b), pair (b, a)})
    {
      if (!friends (db, x, y))
      {
        friendship f {0, x, y, now};
        db.persist (f);
      }
    }
  }

  static outcome
  request_friend (database& db, uint64_t from, uint64_t to, timestamp now)
  {
    if (from == to)
      return outcome {false, "cannot befriend yourself"};

    odb::transaction t (db.begin ());

    // Requesting the one who has requested us is accepting.
    //
    if (friends (db, from, to) || requested (db, to, from))
    {
      befriend (db, from, to, unix_time (now));
      t.commit ();
      return outcome {true, "friends"};
    }

    if (!requested (db, from, to))
    {
      friend_request r {0, from, to, unix_time (now)};
      db.persist (r);
    }

    t.commit ();
    return outcome {true, "requested"};
  }

  static outcome
  accept_friend (database& db, uint64_t user, uint64_t from, timestamp now)
  {
    odb::transaction t (db.begin ());

    if (!requested (db, from, user))
      return outcome {false, "no such request"};

    befriend (db, user, from, unix_time (now));
    t.commit ();
    return outcome {true, "friends"};
  }

  static outcome
  remove_friend (database& db, uint64_t user, uint64_t other, timestamp)
  {
    odb::transaction t (db.begin ());

    {
      using query = odb::query<friendship>;
      db.erase_query<friendship> (
        (query::user_id == user && query::friend_id == other) ||
        (query::user_id == other && query::friend_id == user));
    }

    {
      using query = odb::query<friend_request>;
      db.erase_query<friend_request> (
        (query::from_id == user && query::to_id == other) ||
        (query::from_id == other && query::to_id == user));
    }

    t.commit ();
    return outcome {true, "removed"};
  }

  // HTTP.
  //

  static http_response
  json_response (const json::value& v, http::status s = http::status::ok)
  {
    http_response r;
    r.status = s;
    r.content_type = "application/json";
    r.body = json::serialize (v);
    return r;
  }

  static http_response
  result (http::status s, string m)
  {
    json::object o;
    o["result"] = m;
    return json_response (o, s);
  }

  static http_response
  empty (http::status s = http::status::ok)
  {
    http_response r;
    r.status = s;
    return r;
  }

  static json::object
  person_json (const social_person& p)
  {
    json::object o;
    o["id"] = p.id;
    o["name"] = p.name;
    o["mutual"] = p.mutual;
    return o;
  }

  static json::array
  invites_json (const vector<social_invite>& is)
  {
    json::array a;
    for (const social_invite& i: is)
    {
      json::object o;
      o["from"] = i.from;
      o["name"] = i.name;
      o["connection"] = i.connection;
      a.push_back (move (o));
    }

    return a;
  }

  // The user named by the path segment or the request body: their id (in
  // decimal) or, failing that, their name.
  //
  struct named
  {
    optional<uint64_t> id;
    size_t             matches = 0; // Users with the name if not an id.
  };

  static named
  resolve (database& db, string_view s)
  {
    if (optional<uint64_t> id = parse_decimal (s))
      return named {id, 1};

    vector<uint64_t> ids (lookup_users (db, string (s)));

    // Note that of several with the name the most recently seen is taken
    // (which the callers that must be precise refuse).
    //
    return named {ids.empty () ? nullopt : optional<uint64_t> (ids[0]),
                  ids.size ()};
  }

  // Return the string (or number) member of the object as a string.
  //
  static optional<string>
  member (const json::object& o, string_view k)
  {
    const json::value* v (o.if_contains (k));

    if (v == nullptr)
      return nullopt;

    if (const json::string* s = v->if_string ())
      return string (s->data (), s->size ());

    if (v->is_uint64 ())
      return to_string (v->get_uint64 ());

    if (v->is_int64 ())
      return to_string (v->get_int64 ());

    return nullopt;
  }

  static http_response
  unknown_player ()
  {
    return result (http::status::not_found,
                   "unknown player; they must have signed in at least once");
  }

  static http_response
  ambiguous (const string& n, size_t k)
  {
    return result (http::status::conflict,
                   to_string (k) + " players answer to \"" + n +
                   "\"; search and pick one");
  }

  // The acting user and the other one of a request, or the response that
  // refuses it.
  //
  struct parties
  {
    uint64_t user;
    uint64_t other;
  };

  static variant<parties, http_response>
  parse_parties (database& db, const json::object& o, bool other_by_name)
  {
    optional<string> u (member (o, "user"));

    if (!u)
      return result (http::status::bad_request, "the request names nobody");

    named n (resolve (db, *u));

    if (n.matches > 1)
      return ambiguous (*u, n.matches);

    if (!n.id)
      return unknown_player ();

    // The other one, by id (preferably) or, if allowed, by name.
    //
    optional<string> id (member (o, "id"));
    optional<string> other (member (o, "other"));

    string_view s (id ? *id : other ? *other : string_view ());

    if (!id && !other)
      return result (http::status::bad_request, "the request names nobody");

    if (optional<uint64_t> x = parse_decimal (s))
      return parties {*n.id, *x};

    if (id || !other_by_name)
      return result (http::status::bad_request,
                     '"' + string (s) + "\" is not a player id");

    vector<uint64_t> ids (lookup_users (db, *other));

    if (ids.size () > 1)
      return ambiguous (*other, ids.size ());

    if (ids.empty ())
      return unknown_player ();

    return parties {*n.id, ids[0]};
  }

  // The social state of the user as the client's friends menu shows it.
  //
  static http_response
  social_response (service_state& st,
                   uint64_t u,
                   steady_clock::time_point now)
  {
    database& db (*st.db);

    auto presence = [&st, &db, now] (const social_person& p)
    {
      bool on (p.mutual && online (st.social, p.id, now));

      optional<string> a;
      if (on)
        a = activity_of (db, p.id);

      json::object o (person_json (p));
      o["online"] = on;
      o["joinable"] = a && usable_session (*a);
      return o;
    };

    json::array fs;
    for (auto&& ps: {list_friends (db, u), outgoing_requests (db, u)})
      for (const social_person& p: ps)
        fs.push_back (presence (p));

    json::array is;
    for (const social_person& p: incoming_requests (db, u))
      is.push_back (presence (p));

    json::object o;
    o["revision"] = social_revision (st.social, u);
    o["friends"] = move (fs);
    o["incoming"] = move (is);
    o["invites"] = invites_json (take_invites (st, u));
    return json_response (o);
  }

  // Return the value of the query parameter, if any.
  //
  static optional<string_view>
  parameter (string_view target, string_view name)
  {
    size_t q (target.find ('?'));

    if (q == string_view::npos)
      return nullopt;

    for (string_view r (target.substr (q + 1)); !r.empty (); )
    {
      size_t e (r.find ('&'));
      string_view p (r.substr (0, e));
      size_t v (p.find ('='));

      if (v != string_view::npos && p.substr (0, v) == name)
        return p.substr (v + 1);

      if (e == string_view::npos)
        break;

      r.remove_prefix (e + 1);
    }

    return nullopt;
  }

  // Return the string cut to at most n bytes without splitting a UTF-8
  // sequence.
  //
  static string
  truncated (string s, size_t n)
  {
    if (s.size () <= n)
      return s;

    // Back up to the start of the sequence the cut would split.
    //
    while (n != 0 && (static_cast<unsigned char> (s[n]) & 0xc0) == 0x80)
      --n;

    s.resize (n);
    return s;
  }

  // Return true if the string has a control character.
  //
  static bool
  has_control (const string& s) noexcept
  {
    for (unsigned char c: s)
    {
      if (c < 0x20 || c == 0x7f)
        return true;
    }

    return false;
  }

  // Return the query parameter value with the percent-encoding and the plus
  // signs decoded.
  //
  static string
  decoded (string_view s)
  {
    auto hex = [] (char c) -> int
    {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
    };

    string r;
    for (size_t i (0); i != s.size (); ++i)
    {
      int h, l;
      if (s[i] == '%' && i + 2 < s.size () &&
          (h = hex (s[i + 1])) >= 0 && (l = hex (s[i + 2])) >= 0)
      {
        r += static_cast<char> (h * 16 + l);
        i += 2;
      }
      else
        r += s[i] == '+' ? ' ' : s[i];
    }

    return r;
  }

  // Return true if the strings are equal, ASCII case aside.
  //
  static bool
  equal_nocase (string_view a, string_view b) noexcept
  {
    if (a.size () != b.size ())
      return false;

    for (size_t i (0); i != a.size (); ++i)
    {
      auto l = [] (char c) {return c >= 'A' && c <= 'Z' ? c + 32 : c;};

      if (l (a[i]) != l (b[i]))
        return false;
    }

    return true;
  }

  // Drop the co-op sessions whose host has not refreshed them for long
  // enough, clearing the activity they mirrored.
  //
  static void
  expire_coop (service_state& st, int64_t now)
  {
    auto& m (st.social.coop);

    for (auto i (m.begin ()); i != m.end (); )
    {
      if (now - i->second.refreshed < social_coop_for.count ())
      {
        ++i;
        continue;
      }

      uint64_t u (i->first);
      bool mirrored (i->second.join != "invite");
      i = m.erase (i);

      if (mirrored)
        clear_activity (st, u);
    }
  }

  bool
  social_path (string_view p) noexcept
  {
    return p.starts_with ("/iw4x/social/")  ||
           p.starts_with ("/iw4x/friends/") ||
           p.starts_with ("/iw4x/invites/") ||
           p.starts_with ("/iw4x/users/")   ||
           p.starts_with ("/iw4x/activity/") ||
           p.starts_with ("/iw4x/coop/")    ||
           p.starts_with ("/users/")        ||
           p.starts_with ("/titles/");
  }

  // Split the path into its segments.
  //
  static vector<string_view>
  segments (string_view p)
  {
    vector<string_view> r;

    for (size_t b (1), e; b <= p.size (); b = e + 1)
    {
      if ((e = p.find ('/', b)) == string_view::npos)
        e = p.size ();

      r.push_back (p.substr (b, e - b));
    }

    return r;
  }

  optional<http_response>
  handle_social (service_state& st,
                 connection& c,
                 const http_request& rq,
                 string_view path,
                 timestamp now)
  {
    database& db (*st.db);
    steady_clock::time_point sn (steady_clock::now ());

    string_view target (rq.target ().data (), rq.target ().size ());
    vector<string_view> s (segments (path));
    http::verb m (rq.method ());

    auto body = [&rq] () -> optional<json::object>
    {
      boost::system::error_code ec;
      json::value v (json::parse (rq.body (), ec));

      if (ec || !v.is_object ())
        return nullopt;

      return move (v.get_object ());
    };

    auto bad_request = [] ()
    {
      return result (http::status::bad_request, "invalid request");
    };

    // Whether this Xbox write is one too many from its client address (see
    // social_post_policy). The game never gets here, so the refusal needs
    // no explanation and does not count the time until it is accepted.
    //
    auto throttled = [&st, &c, &rq, now] ()
    {
      return throttle (st.social.throttles,
                       client_address (c, rq),
                       social_post_policy,
                       unix_time (now)) != 0;
    };

    // The Xbox friends list: /users/xuid(<id>)/people.
    //
    if (s.size () == 3 && s[0] == "users" && s[2] == "people")
    {
      if (m != http::verb::get)
        return empty (http::status::method_not_allowed);

      optional<uint64_t> u (parse_xuid (s[1]));

      if (!u)
        return empty (http::status::bad_request);

      json::array ps;
      for (const social_person& f: list_friends (db, *u))
      {
        json::object o;
        o["xuid"] = to_string (f.id);
        o["isFavorite"] = false;
        o["isFollowingCaller"] = f.mutual;
        o["socialNetworks"] = json::array ();
        ps.push_back (move (o));
      }

      json::object o;
      o["totalCount"] = ps.size ();
      o["people"] = move (ps);
      return json_response (o);
    }

    // The session the user is in: /titles/<title>/users/<user>/activities.
    //
    if (s.size () == 5 && s[0] == "titles" && s[2] == "users" &&
        s[4] == "activities")
    {
      optional<uint64_t> u (parse_xuid (s[3]));

      if (!u)
        return empty (http::status::bad_request);

      // If the caller says who they are, they may only set their own.
      //
      auto i (rq.find (http::field::authorization));
      if (i != rq.end ())
      {
        optional<identity> id (
          parse_identity (string_view (i->value ().data (),
                                       i->value ().size ())));

        if (id && id->user_id != *u)
          return empty (http::status::forbidden);
      }

      if (m == http::verb::delete_)
      {
        clear_activity (st, *u);
        return empty ();
      }

      if (m != http::verb::put && m != http::verb::post)
        return empty (http::status::method_not_allowed);

      if (throttled ())
        return empty (http::status::too_many_requests);

      // Note that a session with placeholders or no session at all is
      // accepted (the game does not care) but not published. Nor is one
      // longer than the game writes, which is nobody's session.
      //
      if (optional<json::object> o = body ())
      {
        const json::value* v (o->if_contains ("connectionString"));
        const json::string* cs (v != nullptr ? v->if_string () : nullptr);

        if (cs != nullptr && !cs->empty () &&
            cs->size () <= social_max_connection)
        {
          string x (cs->data (), cs->size ());

          if (usable_session (x))
            set_activity (st, *u, x, now);
        }
      }

      return empty ();
    }

    // The invitations: /titles/<title>/invites.
    //
    if (s.size () == 3 && s[0] == "titles" && s[2] == "invites")
    {
      if (m != http::verb::post)
        return empty (http::status::method_not_allowed);

      optional<identity> from;
      {
        auto i (rq.find (http::field::authorization));
        if (i != rq.end ())
          from = parse_identity (string_view (i->value ().data (),
                                              i->value ().size ()));
      }

      if (!from)
        return empty (http::status::unauthorized);

      if (throttled ())
        return empty (http::status::too_many_requests);

      boost::system::error_code ec;
      json::value v (json::parse (rq.body (), ec));

      if (ec)
        return empty ();

      // The session is the one in the invitation or, failing that, the
      // one the sender is in.
      //
      optional<string> cs;

      if (const json::string* x = find_string (v, "connectionString"))
        cs = string (x->data (), x->size ());
      else
        cs = activity_of (db, from->user_id);

      if (!cs || cs->size () > social_max_connection || !usable_session (*cs))
        return empty ();

      if (const json::object* o = v.if_object ())
      {
        const json::value* us (o->if_contains ("invitedUsers"));

        if (us != nullptr && us->is_array ())
        {
          // The users beyond a lobby's worth are ignored, and so is the
          // rest once the sender has their fill of invitations waiting.
          //
          size_t n (0);
          for (const json::value& x: us->get_array ())
          {
            if (n++ == social_max_invited)
              break;

            optional<uint64_t> to;

            if (const json::string* xs = x.if_string ())
              to = parse_xuid (string_view (xs->data (), xs->size ()));
            else if (x.is_uint64 ())
              to = x.get_uint64 ();
            else if (x.is_int64 () && x.get_int64 () >= 0)
              to = static_cast<uint64_t> (x.get_int64 ());

            if (to && !send_invite (st, from->user_id, *to, *cs, now))
              break;
          }
        }
      }

      return empty ();
    }

    // The IW4x social interface.
    //
    if (s.size () != 3 || s[0] != "iw4x")
      return result (http::status::not_found, "not found");

    // The name the user declares: PUT /iw4x/users/<who>. It is how the
    // players that never authenticate (the singleplayer client) become
    // known to the roster and the searches.
    //
    if (s[1] == "users")
    {
      if (m != http::verb::put)
        return empty (http::status::method_not_allowed);

      optional<uint64_t> u (parse_decimal (s[2]));
      optional<json::object> o (body ());
      optional<string> n (o ? member (*o, "name") : nullopt);

      if (!u || !n || n->empty () || has_control (*n))
        return bad_request ();

      if (throttled ())
        return empty (http::status::too_many_requests);

      note_user (st, *u, truncated (move (*n), social_max_name), now);
      return empty ();
    }

    // The co-op session the user hosts: PUT and DELETE
    // /iw4x/activity/<who>.
    //
    if (s[1] == "activity")
    {
      optional<uint64_t> u (parse_decimal (s[2]));

      if (!u)
        return bad_request ();

      if (m == http::verb::delete_)
      {
        if (throttled ())
          return empty (http::status::too_many_requests);

        // Note that the activity is cleared even if the session is gone
        // already (it may have expired), which is what the client asks.
        //
        st.social.coop.erase (*u);
        clear_activity (st, *u);
        return empty ();
      }

      if (m != http::verb::put)
        return empty (http::status::method_not_allowed);

      optional<json::object> o (body ());

      if (!o)
        return bad_request ();

      // The client sends every member as a string. The user must be the
      // one in the path, as the platform has nothing else to tell who is
      // asking.
      //
      optional<string> user (member (*o, "user")), kind (member (*o, "kind")),
        connection (member (*o, "connection")), join (member (*o, "join"));

      if (!user || parse_decimal (*user) != u || !kind || *kind != "coop" ||
          !connection || connection->empty () ||
          connection->size () > social_max_connection ||
          !usable_session (*connection) ||
          !join || (*join != "public" && *join != "friends" &&
                    *join != "invite"))
        return bad_request ();

      optional<string> name (member (*o, "name")), map (member (*o, "map"));

      if ((name && has_control (*name)) || (map && has_control (*map)))
        return bad_request ();

      // The rest is clamped rather than refused: a co-op session has two
      // players and four difficulties, and the client sends nothing else.
      //
      auto number = [&o] (const char* k, uint64_t max, uint64_t def)
      {
        optional<string> v (member (*o, k));
        optional<uint64_t> n (v ? parse_decimal (*v) : nullopt);
        return static_cast<uint8_t> (min (n.value_or (def), max));
      };

      coop_session x;
      x.name = truncated (name.value_or (string ()), social_max_name);
      x.connection = move (*connection);
      x.map = truncated (map.value_or (string ()), social_max_map);
      x.join = move (*join);
      x.difficulty = number ("difficulty", 3, 0);
      x.max_players = max<uint8_t> (1, number ("max_players", 2, 2));
      x.players = max<uint8_t> (1, min (number ("players", 2, 1),
                                         x.max_players));
      x.refreshed = unix_time (now);

      if (throttled ())
        return empty (http::status::too_many_requests);

      // The friends' watch shows the host as joinable, and a join returns
      // the connection, through the activity the Xbox route writes too
      // (see activity_of()), unless the session is for the invited only.
      //
      if (x.join == "invite")
        clear_activity (st, *u);
      else
        set_activity (st, *u, x.connection, now);

      st.social.coop.insert_or_assign (*u, move (x));
      return empty ();
    }

    // The co-op sessions a guest may join: GET /iw4x/coop/sessions
    // ?map=&difficulty=&limit=.
    //
    if (s[1] == "coop")
    {
      if (s[2] != "sessions")
        return result (http::status::not_found, "not found");

      if (m != http::verb::get)
        return empty (http::status::method_not_allowed);

      optional<string> map;
      if (optional<string_view> v = parameter (target, "map"))
        map = decoded (*v);

      optional<uint64_t> difficulty;
      if (optional<string_view> v = parameter (target, "difficulty"))
      {
        difficulty = parse_decimal (*v);

        if (!difficulty || *difficulty > 3)
          return bad_request ();
      }

      size_t limit (social_coop_max_found);
      if (optional<string_view> v = parameter (target, "limit"))
      {
        optional<uint64_t> x (parse_decimal (*v));

        if (!x || *x == 0)
          return bad_request ();

        limit = min<uint64_t> (*x, social_coop_max_found);
      }

      int64_t t (unix_time (now));
      expire_coop (st, t);

      // The sessions open to anybody, the newest first. Those for friends
      // are listed to nobody: the client does not say who is asking, so
      // there is nobody to be a friend of. Those for the invited are never
      // listed.
      //
      vector<pair<uint64_t, const coop_session*>> found;
      for (const auto& p: st.social.coop)
      {
        const coop_session& x (p.second);

        if (x.join != "public")
          continue;

        if (map && !map->empty () && !equal_nocase (x.map, *map))
          continue;

        if (difficulty && x.difficulty != *difficulty)
          continue;

        found.emplace_back (p.first, &x);
      }

      sort (found.begin (), found.end (),
            [] (const auto& a, const auto& b)
            {
              return a.second->refreshed != b.second->refreshed
                     ? a.second->refreshed > b.second->refreshed
                     : a.first < b.first;
            });

      if (found.size () > limit)
        found.resize (limit);

      // The members are strings as the client reads them, and the body is
      // never empty, which the client takes for a platform without sessions.
      //
      json::array ss;
      for (const auto& f: found)
      {
        const coop_session& x (*f.second);

        json::object o;
        o["host"] = to_string (f.first);
        o["name"] = x.name;
        o["map"] = x.map;
        o["difficulty"] = to_string (x.difficulty);
        o["players"] = to_string (x.players);
        o["max_players"] = to_string (x.max_players);
        o["connection"] = x.connection;
        o["age"] = to_string (t - x.refreshed);
        ss.push_back (move (o));
      }

      json::object r;
      r["sessions"] = move (ss);
      return json_response (r);
    }

    // The actions: /iw4x/friends/{request,accept,remove,search,join,invite}.
    //
    if (m == http::verb::post && s[1] == "friends")
    {
      optional<json::object> o (body ());

      if (!o)
        return bad_request ();

      if (s[2] == "search")
      {
        optional<string> n (member (*o, "name"));

        if (!n)
          return bad_request ();

        json::array rs;
        for (const social_person& p: search_users (db, *n))
        {
          json::object x;
          x["id"] = p.id;
          x["name"] = p.name;
          rs.push_back (move (x));
        }

        json::object r;
        r["results"] = move (rs);
        return json_response (r);
      }

      bool by_name (s[2] == "request");
      variant<parties, http_response> v (parse_parties (db, *o, by_name));

      if (http_response* r = get_if<http_response> (&v))
        return move (*r);

      parties p (get<parties> (v));

      auto mutual_friends = [&db, &p] ()
      {
        bool r (false);
        for (const social_person& f: list_friends (db, p.user))
          r = r || (f.id == p.other && f.mutual);

        return r;
      };

      if (s[2] == "invite")
      {
        // Invite a friend to the session in the request, which is what
        // the client does for its co-op game (the Xbox route does the
        // same for the multiplayer one).
        //
        optional<string> c (member (*o, "connection"));

        if (!c || c->empty () || c->size () > social_max_connection ||
            !usable_session (*c))
          return bad_request ();

        if (!mutual_friends ())
          return result (http::status::forbidden, "you are not friends");

        if (!online (st.social, p.other, sn))
          return result (http::status::not_found, "they are offline");

        if (!send_invite (st, p.user, p.other, *c, now))
          return result (http::status::too_many_requests,
                         "too many invitations waiting");

        return result (http::status::ok, "invited");
      }

      if (s[2] == "join")
      {
        if (!mutual_friends ())
          return result (http::status::forbidden, "you are not friends");

        if (!online (st.social, p.other, sn))
          return result (http::status::not_found, "they are offline");

        optional<string> a (activity_of (db, p.other));

        if (!a || !usable_session (*a))
          return result (http::status::not_found, "they are not in a game");

        json::object r;
        r["result"] = "joining";
        r["connection"] = *a;
        return json_response (r);
      }

      outcome x;

      if (s[2] == "request")
        x = request_friend (db, p.user, p.other, now);
      else if (s[2] == "accept")
        x = accept_friend (db, p.user, p.other, now);
      else if (s[2] == "remove")
        x = remove_friend (db, p.user, p.other, now);
      else
        return result (http::status::not_found, "not found");

      if (!x.ok)
        return result (http::status::bad_request, x.result);

      bump (st.social, p.user);
      bump (st.social, p.other);
      return result (http::status::ok, x.result);
    }

    if (m != http::verb::get)
      return empty (http::status::method_not_allowed);

    named n (resolve (db, s[2]));

    if (!n.id)
      return result (http::status::not_found, "unknown player");

    uint64_t u (*n.id);

    // The friends and requests: /iw4x/friends/<who>.
    //
    if (s[1] == "friends")
    {
      touch (st, u, sn);

      json::array fs;
      for (auto&& ps: {list_friends (db, u), outgoing_requests (db, u)})
        for (const social_person& p: ps)
          fs.push_back (person_json (p));

      json::array is;
      for (const social_person& p: incoming_requests (db, u))
        is.push_back (person_json (p));

      json::object r;
      r["friends"] = move (fs);
      r["incoming"] = move (is);
      return json_response (r);
    }

    // The invitations: /iw4x/invites/<who>.
    //
    if (s[1] == "invites")
    {
      json::object r;
      r["invites"] = invites_json (take_invites (st, u));
      return json_response (r);
    }

    // The social state, long-polled: /iw4x/social/<who>?since=&wait=.
    //
    if (s[1] == "social")
    {
      touch (st, u, sn);

      optional<uint64_t> since;
      if (optional<string_view> v = parameter (target, "since"))
        since = parse_decimal (*v);

      std::chrono::seconds wait (social_max_wait);
      if (optional<string_view> v = parameter (target, "wait"))
      {
        if (optional<uint64_t> x = parse_decimal (*v))
          wait = min (wait,
                      std::chrono::seconds (static_cast<int64_t> (
                        min<uint64_t> (*x, social_max_wait.count ()))));
      }

      // Asked without a revision or with a stale one, answer at once.
      // Otherwise, wait for it to change (or the time to run out).
      //
      if (!since || *since != social_revision (st.social, u) ||
          wait.count () == 0)
        return social_response (st, u, sn);

      st.social.waiters.push_back (
        social_waiter {&c, u, *since, sn + wait, rq.keep_alive ()});

      c.waiting = true;
      return nullopt;
    }

    return result (http::status::not_found, "not found");
  }

  void
  answer_social_waiters (service_state& st, steady_clock::time_point now)
  {
    social_state& s (st.social);

    // Forget those not seen for long enough, telling their watchers.
    //
    {
      vector<uint64_t> gone;
      for (const auto& p: s.seen)
      {
        if (now - p.second >= social_online_for)
          gone.push_back (p.first);
      }

      for (uint64_t u: gone)
      {
        s.seen.erase (u);

        // If the database fails, the watchers only learn of it with the
        // next change.
        //
        try
        {
          bump_watchers_of (st, u);
        }
        catch (const odb::exception& e)
        {
          cerr << "warning: database failure: " << e.what () << endl;
        }
      }
    }

    s.bumped = false;

    for (size_t i (0); i != s.waiters.size (); )
    {
      social_waiter& w (s.waiters[i]);

      if (social_revision (s, w.user) == w.since && now < w.deadline)
      {
        ++i;
        continue;
      }

      social_waiter x (w);
      s.waiters.erase (s.waiters.begin () + static_cast<ptrdiff_t> (i));

      // Note that answering touches the user, which may bump (but not
      // unblock) others.
      //
      http_response r;
      try
      {
        touch (st, x.user, now);
        r = social_response (st, x.user, now);
      }
      catch (const odb::exception& e)
      {
        cerr << "warning: database failure: " << e.what () << endl;
        r = result (http::status::internal_server_error, "database failure");
      }

      append_response (*x.c, r, x.keep_alive);
      x.c->waiting = false;
      st.woken.push_back (x.c);
    }
  }

  void
  forget_social_waiter (service_state& st, const connection& c)
  {
    vector<social_waiter>& ws (st.social.waiters);

    ws.erase (remove_if (ws.begin (),
                         ws.end (),
                         [&c] (const social_waiter& w) {return w.c == &c;}),
              ws.end ());
  }

  void
  prune_social_state (service_state& st, int64_t now)
  {
    database& db (*st.db);

    // The expired invitations were never shown, so nobody's state changes
    // when they go; the activities expired are of users not online (see
    // social_activity_for), whose watchers see no activity either way. The
    // friend requests expired are shown to both parties, who are told.
    //
    vector<uint64_t> told;

    try
    {
      odb::transaction t (db.begin ());

      db.erase_query<invite> (
        odb::query<invite>::created_at < now - social_invite_for.count ());

      db.erase_query<activity> (
        odb::query<activity>::updated_at < now - social_activity_for.count ());

      {
        using query = odb::query<friend_request>;

        query q (query::created_at < now - social_request_for.count ());

        for (const friend_request& r: db.query<friend_request> (q))
        {
          told.push_back (r.from_id);
          told.push_back (r.to_id);
        }

        if (!told.empty ())
          db.erase_query<friend_request> (q);
      }

      t.commit ();
    }
    catch (const odb::exception& e)
    {
      cerr << "warning: unable to prune the social state: " << e.what ()
           << endl;
    }

    for (uint64_t u: told)
      bump (st.social, u);

    try
    {
      expire_coop (st, now);
    }
    catch (const odb::exception& e)
    {
      cerr << "warning: unable to expire the co-op sessions: " << e.what ()
           << endl;
    }

    prune_throttles (st.social.throttles, now);
  }
}
