// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: GPL-3.0-only WITH AdditionRef-IW4x-Exception-1.1

#include <map>
#include <optional>
#include <array>
#include <print>
#include <chrono>
#include <string>
#include <cstdint>
#include <utility>   // to_underlying()
#include <fstream>
#include <iostream>
#include <iterator>  // istreambuf_iterator
#include <exception> // exception_ptr, rethrow_exception()
#include <stdexcept> // invalid_argument, runtime_error

#include <libopenssl-cxx/pkey.hxx>
#include <libopenssl-cxx/digest.hxx>
#include <libopenssl-cxx/signature.hxx>

#include <libbase64/encoder.hxx>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>

#include <libbde/authenticator-xbl.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace bde;

// The time the tokens are verified at, unless verified by the
// authenticator (see main()).
//
static const int64_t fixed_now (1700000000);

// The P-256 key pair.
//
struct key
{
  openssl::pkey      pkey;
  array<uint8_t, 32> x;
  array<uint8_t, 32> y;
};

static key
load_key (const char* f)
{
  ifstream s (f, ios::binary);
  if (!s)
    throw bde::runtime_error ("unable to open {}", f);

  const string d (istreambuf_iterator<char> (s), {});

  key r {openssl::pkey::load_private (d), {}, {}};

  // The public key is the uncompressed point (0x04, x, y).
  //
  const string pt (r.pkey.raw_public ());
  if (pt.size () != 65 || pt[0] != 0x04)
    throw bde::runtime_error ("unexpected public key in {}", f);

  ranges::copy (as_uint8s (pt).subspan (1, 32), r.x.begin ());
  ranges::copy (as_uint8s (pt).subspan (33), r.y.begin ());
  return r;
}

// Return the ES256 signature of the data in the JWS form (r and s).
//
static string
sign (const key& k, const string& d)
{
  static const openssl::digest_algorithm sha256 ("SHA2-256");

  return openssl::ecdsa_raw_signature (openssl::sign (k.pkey, sha256, d),
                                       32);
}

// Return the data base64url-encoded without padding, as in the token.
//
static string
encode (string_view s)
{
  return base64::encode (s,
                         base64::encoding::base64url,
                         base64::padding::omitted);
}

// Usage: argv[0] <key> [--xuid|--authenticator]
//
// Make tokens signed with the P-256 private key (PEM) and print the result
// of verifying them at the fixed time 1700000000 with the default settings:
// 'user <XUID> <gamertag>' or 'invalid: <description>'. With --xuid, print
// the key's XUID in decimal and exit. With --authenticator, make the tokens
// for the current time and verify them with xbl_authenticator.
//
// Each token starts with the 'token' line followed by the lines that
// override its parts, one per line:
//
// prefix <text>       The text up to the user hash ('XBL3.0 x=').
// uhs <text>          The user hash in the header part ('1234').
// alg <text>          The JWS algorithm ('ES256').
// x <base64url>       The key's x coordinate in the JWS header.
// header <json>       The JWS header, replacing the above two.
// aud <text>          The audience (the default audience).
// nbf <seconds>       The validity start relative to the time (-60).
// exp <seconds>       The validity end relative to the time (3600).
// xui-uhs <text>      The user hash in the claims (the uhs value).
// xid <text>          The XUID (the key's XUID).
// gtg <text>          The gamertag ('Tester').
// xui <json>          The user claims, replacing the above three.
// claims <json>       The JWS claims, replacing the above seven.
// signature <base64url>
//                     The JWS signature (computed).
// tamper              Change the claims after signing.
// jws <text>          The JWS, replacing all of the above.
//
// The values extend to the end of the line.
//
int
main (int argc, char* argv[])
{
  const string o (argc == 3 ? argv[2] : "");
  const bool xuid (o == "--xuid");
  const bool authenticator (o == "--authenticator");

  if (argc != 2 && !xuid && !authenticator)
  {
    println (cerr, "usage: {} <key> [--xuid|--authenticator]", argv[0]);
    return 1;
  }

  const int64_t now (
    authenticator
    ? chrono::duration_cast<chrono::seconds> (
        chrono::system_clock::now ().time_since_epoch ()).count ()
    : fixed_now);

  try
  {
    const key k (load_key (argv[1]));
    const user_id u (xbl_user (k.x, k.y));

    if (xuid)
    {
      println ("{}", to_underlying (u));
      return 0;
    }

    optional<map<string, string>> ov; // The current token's overrides.

    auto verify = [&k, &u, &ov, now, authenticator] ()
    {
      auto value = [&ov] (const string& n, string d)
      {
        auto i (ov->find (n));
        return i != ov->end () ? i->second : move (d);
      };

      const string uhs (value ("uhs", "1234"));

      string h (value ("header", "")), c (value ("claims", ""));

      if (h.empty ())
        h = format (R"({{"alg":"{}","jwk":{{"kty":"EC","crv":"P-256",)"
                    R"("x":"{}","y":"{}"}}}})",
                    value ("alg", "ES256"),
                    value ("x", encode (as_chars (k.x))),
                    encode (as_chars (k.y)));

      if (c.empty ())
      {
        const string xui (
          value ("xui",
                 format (R"([{{"uhs":"{}","xid":"{}","gtg":"{}"}}])",
                         value ("xui-uhs", uhs),
                         value ("xid", to_string (to_underlying (u))),
                         value ("gtg", "Tester"))));

        c = format (R"({{"aud":"{}","nbf":{},"exp":{},"xui":{}}})",
                    value ("aud", xbl_settings ().audience),
                    now + stoll (value ("nbf", "-60")),
                    now + stoll (value ("exp", "3600")),
                    xui);
      }

      const string d (encode (h) + '.' + encode (c));

      string s (value ("signature", ""));
      if (s.empty ())
        s = encode (sign (k, d));

      string jws (d + '.' + s);

      if (ov->contains ("tamper"))
        jws = encode (h) + '.' + encode (c + ' ') + '.' + s;

      jws = value ("jws", move (jws));

      const string t (value ("prefix", "XBL3.0 x=") + uhs + ';' + jws);

      try
      {
        optional<auth_identity> id;

        if (authenticator)
        {
          boost::asio::io_context ctx;
          xbl_authenticator a {xbl_settings ()};
          exception_ptr e;

          boost::asio::co_spawn (
            ctx,
            a.authenticate (t, title_id {}),
            [&id, &e] (exception_ptr x, optional<auth_identity> r)
          {
            e = x;
            id = move (r);
          });
          ctx.run ();

          if (e)
            rethrow_exception (e);

          assert (id);
        }
        else
          id = verify_xbl_token (t,
                                 timestamp (chrono::seconds (now)),
                                 xbl_settings ());

        assert (to_underlying (id->license) == 0);
        println ("user {} {}", to_underlying (id->user), id->user_name);
      }
      catch (const std::invalid_argument& e)
      {
        println ("invalid: {}", e.what ());
      }

    };

    for (string l; getline (cin, l); )
    {
      if (l == "token")
      {
        if (ov)
          verify ();

        ov.emplace ();
        continue;
      }

      if (!ov)
        throw bde::invalid_argument ("expected 'token' instead of '{}'", l);

      const size_t p (l.find (' '));
      (*ov)[l.substr (0, p)] = p != string::npos ? l.substr (p + 1) : "";
    }

    if (ov)
      verify ();
  }
  catch (const std::exception& e)
  {
    println (cerr, "error: {}", e.what ());
    return 1;
  }

  return 0;
}
