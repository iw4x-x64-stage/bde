// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/auth-service.hxx>

#include <charconv> // from_chars()

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <libobe/auth.hxx>
#include <libobe/base64.hxx>
#include <libobe/crypto.hxx>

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

  optional<identity>
  parse_identity (string_view v)
  {
    const string_view scheme ("IW4x1.0 ");

    if (!v.starts_with (scheme))
      return nullopt;

    v.remove_prefix (scheme.size ());

    optional<uint64_t> id;
    optional<string_view> name;

    // Semicolon-separated key=value fields, ignoring the unknown ones.
    //
    for (size_t b (0), e; b <= v.size (); b = e + 1)
    {
      if ((e = v.find (';', b)) == string_view::npos)
        e = v.size ();

      string_view f (v.substr (b, e - b));
      size_t p (f.find ('='));

      if (p == string_view::npos)
        continue;

      string_view k (f.substr (0, p));
      string_view x (f.substr (p + 1));

      if (k == "xuid")
      {
        if (x.size () > 16 || !(id = parse_number (x, 16)))
          return nullopt;
      }
      else if (k == "gamertag")
        name = x;
    }

    if (!id || *id == 0 || !name)
      return nullopt;

    // The username ends up in the ticket and proof (so it must fit) and
    // is shown to other players (so no control characters).
    //
    if (name->empty () || name->size () > max_username_size)
      return nullopt;

    for (char c: *name)
    {
      unsigned char u (static_cast<unsigned char> (c));

      if (u < 0x20 || u == 0x7f)
        return nullopt;
    }

    return identity {*id, string (*name)};
  }

  static http_response
  reply (const json::object& o)
  {
    http_response r;
    r.content_type = "application/json";
    r.body = json::serialize (o);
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

    optional<identity> id;
    {
      auto i (rq.find (http::field::authorization));

      if (i != rq.end ())
        id = parse_identity (string_view (i->value ().data (),
                                          i->value ().size ()));
    }

    if (!id)
      return failure (auth_code::bad_account, "invalid identity");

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
