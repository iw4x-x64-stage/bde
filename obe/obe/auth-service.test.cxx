// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>   // snprintf()
#include <cstring>  // memcpy()
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auth.hxx>

#include <libobe/database.hxx>
#include <libobe/crypto.hxx>

#include <obe/auth-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace json = boost::json;

static vector<uint8_t>
base64_decode (string_view s)
{
  static const string_view a (
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");

  assert (s.size () % 4 == 0);

  vector<uint8_t> r;
  uint32_t v (0);
  size_t n (0);

  for (char c: s)
  {
    if (c == '=')
      break;

    size_t i (a.find (c));
    assert (i != string_view::npos);

    v = v << 6 | static_cast<uint32_t> (i);

    if (++n == 4)
    {
      r.push_back (static_cast<uint8_t> (v >> 16));
      r.push_back (static_cast<uint8_t> (v >> 8));
      r.push_back (static_cast<uint8_t> (v));
      v = 0;
      n = 0;
    }
  }

  if (n == 3)
  {
    r.push_back (static_cast<uint8_t> (v >> 10));
    r.push_back (static_cast<uint8_t> (v >> 2));
  }
  else if (n == 2)
    r.push_back (static_cast<uint8_t> (v >> 4));

  return r;
}

template <typename T>
static T
load (const vector<uint8_t>& d, size_t o)
{
  T r (0);
  for (size_t i (0); i != sizeof (T); ++i)
    r |= static_cast<T> (static_cast<T> (d[o + i]) << (i * 8));
  return r;
}

// Usage: argv[0] [--require-accounts] [--ticket <xuid>:<name>]
//                [<authorization>]
//
// Send the auth request with the body read from stdin and the Authorization
// header, if specified, to the auth service, requiring the accounts if
// requested and having issued the ticket of 64 a's to the account (with the
// user id in hex) if specified. Print the code and the message
// of the reply if it is an error. Otherwise, print the code, the IV seed,
// and the user id and name from the ticket, verifying that the ticket and
// proof are consistent.
//
int
main (int argc, char* argv[])
{
  unique_ptr<database> db (open_database (":memory:"));

  service_state st;
  st.db = db.get ();
  timestamp now (system_clock::now ());

  int i (1);
  for (; i != argc; ++i)
  {
    string o (argv[i]);

    if (o == "--require-accounts")
      st.accounts.required = true;
    else if (o == "--ticket")
    {
      assert (i + 1 != argc);
      string v (argv[++i]);
      size_t p (v.find (':'));

      // The ticket is identified by the SHA-256 hash of its text.
      //
      string t (64, 'a');
      sha256_digest d (sha256 (reinterpret_cast<const uint8_t*> (t.data ()),
                               t.size ()));
      string h;
      for (uint8_t x: d)
      {
        char c[3];
        snprintf (c, sizeof (c), "%02x", x);
        h += c;
      }

      st.accounts.tickets[h] = account_ticket {
        stoull (v.substr (0, p), nullptr, 16),
        v.substr (p + 1),
        std::chrono::duration_cast<std::chrono::seconds> (
          now.time_since_epoch ()).count () + ticket_lifetime};
    }
    else
      break;
  }

  assert (argc - i <= 1);

  cin >> noskipws;
  string b ((istreambuf_iterator<char> (cin)), istreambuf_iterator<char> ());

  http_request rq (http::verb::post, "/auth/", 11);
  rq.body () = b;

  if (i != argc)
    rq.set (http::field::authorization, argv[i]);

  http_response rs (handle_auth (st, rq, now));

  assert (rs.status == http::status::ok);
  assert (rs.content_type == "application/json");

  json::object o (json::parse (rs.body).as_object ());

  assert (o.at ("auth_task").to_number<uint64_t> () == 45);

  uint64_t code (o.at ("code").to_number<uint64_t> ());
  cout << code;

  if (code != 700)
  {
    cout << ' ' << o.at ("message").as_string ().c_str () << endl;
    return 0;
  }

  json::object x (
    json::parse (o.at ("extra_data").as_string ().c_str ()).as_object ());
  assert (x.at ("sbx").as_string () == "RETAIL");
  assert (x.at ("dpi").as_string () == "0");

  vector<uint8_t> t (base64_decode (o.at ("client_ticket").as_string ()));
  vector<uint8_t> p (base64_decode (o.at ("server_ticket").as_string ()));

  assert (t.size () == 128 && p.size () == 128);

  // The ticket as the client parses it.
  //
  assert (load<uint32_t> (t, 0) == 0xefbdadde);
  assert (t[4] == 0);                                // User to service.
  assert (load<uint32_t> (t, 5) == 2010);            // Title.
  assert (load<uint32_t> (t, 13) - load<uint32_t> (t, 9) == 300);

  uint64_t user (load<uint64_t> (t, 25));
  string name (reinterpret_cast<const char*> (t.data () + 33));

  session_key k;
  memcpy (k.data (), t.data () + 97, k.size ());

  // The proof must open and agree with the ticket.
  //
  proof_data pd;
  memcpy (pd.data (), p.data (), pd.size ());

  optional<auth_proof> ap (open_proof (st.proofs, pd, now));
  assert (ap);
  assert (ap->user_id == user && ap->username == name && ap->key == k);

  char h[17];
  snprintf (h, sizeof (h), "%llx", static_cast<unsigned long long> (user));

  cout << ' ' << o.at ("iv_seed").to_number<uint64_t> ()
       << ' ' << h << ' ' << name << endl;
}
