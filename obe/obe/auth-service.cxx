// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/auth-service.hxx>

#include <libobe/account.hxx>

#include <charconv> // from_chars()

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <libobe/auth.hxx>
#include <libobe/base64.hxx>
#include <libobe/crypto.hxx>

#include <obe/social-service.hxx>

using namespace std;

namespace obe
{
  namespace json = boost::json;

  static const uint64_t auth_task_request (44);
  static const uint64_t auth_task_reply (45);

  // The codes we reply with.
  //
  enum class auth_code: uint32_t
  {
    no_error    = 700,
    bad_request = 701,
    bad_title   = 703,
    bad_account = 704
  };

  // Parse the whole string as an unsigned integer in the specified base.
  //
  static optional<uint64_t>
  parse_number (string_view s, int base)
  {
    uint64_t r;
    const char* e (s.data () + s.size ());
    from_chars_result x (from_chars (s.data (), e, r, base));

    if (s.empty () || x.ec != errc () || x.ptr != e)
      return nullopt;

    return r;
  }

  // Return the length of the longest prefix of the UTF-8 string that is at
  // most the size without splitting a character.
  //
  static size_t
  utf8_prefix (string_view s, size_t n) noexcept
  {
    if (s.size () <= n)
      return s.size ();

    // Back off the continuation bytes (10xxxxxx) of a split character.
    //
    while (n != 0 && (static_cast<unsigned char> (s[n]) & 0xc0) == 0x80)
      --n;

    return n;
  }

  optional<string_view>
  parse_ticket (string_view v)
  {
    const string_view scheme ("IW4x2.0 ticket=");

    if (!v.starts_with (scheme))
      return nullopt;

    return v.substr (scheme.size ());
  }

  optional<identity>
  parse_identity (string_view v)
  {
    const string_view scheme ("IW4x1.0 ");

    if (!v.starts_with (scheme))
      return nullopt;

    v.remove_prefix (scheme.size ());

    // The user id in hex followed by the gamertag, which is the rest of the
    // value since it may contain the separators itself (the clients so far
    // separate with a semicolon or a space).
    //
    if (!v.starts_with ("xuid="))
      return nullopt;

    v.remove_prefix (5);

    size_t e (v.find_first_of ("; "));
    if (e == string_view::npos)
      return nullopt;

    string_view x (v.substr (0, e));
    v.remove_prefix (e + 1);

    optional<uint64_t> id;
    if (x.size () > 16 || !(id = parse_number (x, 16)) || *id == 0)
      return nullopt;

    if (!v.starts_with ("gamertag="))
      return nullopt;

    v.remove_prefix (9);

    // The name is shown to other players, so no control characters.
    //
    if (v.empty ())
      return nullopt;

    for (char c: v)
    {
      unsigned char u (static_cast<unsigned char> (c));

      if (u < 0x20 || u == 0x7f)
        return nullopt;
    }

    // The name has to fit into the ticket and proof, which have less room
    // than the client allows for, so rather than refuse the longer ones cut
    // them short.
    //
    size_t n (utf8_prefix (v, max_username_size));
    return identity {*id, string (v.substr (0, n))};
  }

  static http_response
  reply (const json::object& o)
  {
    http_response r;
    r.content_type = "application/json";
    r.body = json::serialize (o);
    r.body_delay = auth_body_delay;
    return r;
  }

  static http_response
  failure (auth_code c, string_view m)
  {
    json::object o;
    o["auth_task"] = auth_task_reply;
    o["code"] = static_cast<uint32_t> (c);
    o["message"] = m;
    return reply (o);
  }

  // Return the unsigned integer field, which the client sends as a string
  // (but a number is also accepted).
  //
  static optional<uint64_t>
  number_field (const json::object& o, string_view n)
  {
    const json::value* v (o.if_contains (n));

    if (v == nullptr)
      return nullopt;

    if (const json::string* s = v->if_string ())
      return parse_number (string_view (s->data (), s->size ()), 10);

    if (v->is_uint64 ())
      return v->get_uint64 ();

    if (v->is_int64 () && v->get_int64 () >= 0)
      return static_cast<uint64_t> (v->get_int64 ());

    return nullopt;
  }

  http_response
  handle_auth (service_state& st, const http_request& rq, timestamp now)
  {
    boost::system::error_code ec;
    json::value v (json::parse (rq.body (), ec));

    const json::object* o (ec ? nullptr : v.if_object ());

    if (o == nullptr)
      return failure (auth_code::bad_request, "invalid request");

    optional<uint64_t> task (number_field (*o, "auth_task"));
    optional<uint64_t> title (number_field (*o, "title_id"));
    optional<uint64_t> seed (number_field (*o, "iv_seed"));

    if (!task || !title || !seed || *seed > numeric_limits<uint32_t>::max ())
      return failure (auth_code::bad_request, "invalid request");

    if (*task != auth_task_request)
      return failure (auth_code::bad_request,
                      "unsupported auth task " + to_string (*task));

    if (*title != static_cast<uint32_t> (title_id::iw4))
      return failure (auth_code::bad_title,
                      "unknown title " + to_string (*title));

    // The identity: an account's, from the ticket issued to it (see
    // account-service.hxx), or the one the client claims for itself.
    //
    optional<identity> id;
    {
      auto i (rq.find (http::field::authorization));
      string_view v;

      if (i != rq.end ())
        v = string_view (i->value ().data (), i->value ().size ());

      if (optional<string_view> t = parse_ticket (v))
      {
        int64_t s (std::chrono::duration_cast<std::chrono::seconds> (
                     now.time_since_epoch ()).count ());

        optional<account_ticket> a (redeem_ticket (st.accounts, *t, s));
        if (!a)
          return failure (auth_code::bad_account, "invalid ticket");

        id = identity {a->user_id, a->username};
      }
      else
      {
        id = parse_identity (v);

        if (!id)
          return failure (auth_code::bad_account, "invalid identity");

        // Nobody may pose as an account (only its tickets identify it).
        //
        if (account_user_id (id->user_id))
          return failure (auth_code::bad_account,
                          "identity belongs to an account");

        if (st.accounts.required)
          return failure (auth_code::bad_account, "account required");
      }
    }

    // Remember the name the user now goes by so that the others can find
    // them.
    //
    note_user (st, id->user_id, id->username, now);

    session_key k;
    random_bytes (k.data (), k.size ());

    auth_ticket t;
    t.title = title_id::iw4;
    t.issued = now;
    t.expires = now + auth_lifetime;
    t.license_id = 1;
    t.user_id = id->user_id;
    t.username = id->username;
    t.key = k;

    auth_proof p;
    p.title = t.title;
    p.expires = t.expires;
    p.user_id = t.user_id;
    p.username = t.username;
    p.key = k;

    ticket_data td (encode_ticket (t));
    proof_data pd (seal_proof (st.proofs, p, now));

    json::object r;
    r["auth_task"] = auth_task_reply;
    r["code"] = static_cast<uint32_t> (auth_code::no_error);
    r["iv_seed"] = *seed;
    r["client_ticket"] = base64_encode (td.data (), td.size ());
    r["server_ticket"] = base64_encode (pd.data (), pd.size ());

    // The client requires this to be JSON (in a string) with these fields,
    // which seem to identify the sandbox and platform.
    //
    r["extra_data"] = R"({"sbx":"RETAIL","dpi":"0"})";

    return reply (r);
  }
}
