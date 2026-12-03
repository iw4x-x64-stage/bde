// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: GPL-3.0-only WITH AdditionRef-IW4x-Exception-1.1

#include <libbde/authenticator-xbl.hxx>

#include <format>
#include <charconv> // from_chars()

#include <libopenssl-cxx/pkey.hxx>
#include <libopenssl-cxx/types.hxx>
#include <libopenssl-cxx/digest.hxx>
#include <libopenssl-cxx/signature.hxx>

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>

#include <libbase64/encoder.hxx>
#include <libbase64/decoder.hxx>

#include <libbde/ticket.hxx> // client_ticket::max_user_name
#include <libbde/contract.hxx>

using namespace std;

namespace bde
{
  using std::ranges::copy;
  using std::ranges::any_of;

  namespace json = boost::json;

  // The token prefix up to the user hash.
  //
  static const string_view prefix ("XBL3.0 x=");

  // The high 16 bits of the XUIDs.
  //
  static const uint64_t xuid_shape (0x0009000000000000ULL);

  // Return the token digest, which we fetch once.
  //
  static const openssl::digest_algorithm&
  sha256 ()
  {
    static const openssl::digest_algorithm r ("SHA2-256");
    return r;
  }

  // The token parts are base64url-encoded without padding (RFC 7515, 2).
  //
  static string
  url_decode (string_view s)
  {
    return base64::decode (s,
                           base64::encoding::base64url,
                           base64::padding::omitted);
  }

  static string
  url_encode (span<const uint8_t> d)
  {
    return base64::encode (as_chars (d),
                           base64::encoding::base64url,
                           base64::padding::omitted);
  }

  // Parse the base64url-encoded JSON object. Throw invalid_argument if it
  // is not one.
  //
  static json::object
  parse_object (string_view s, const char* what)
  {
    string d;
    try
    {
      d = url_decode (s);
    }
    catch (const std::invalid_argument& e)
    {
      throw invalid_input ("invalid token {}: {}", what, e.what ());
    }

    boost::system::error_code ec;
    json::value v (json::parse (d, ec));

    if (ec)
      throw invalid_input ("invalid token {}: {}", what, ec.message ());

    if (!v.is_object ())
      throw invalid_input ("invalid token {}: object expected", what);

    return move (v.as_object ());
  }

  // Return the object's string member. Throw invalid_argument if there is
  // none.
  //
  static string_view
  string_member (const json::object& o, string_view n, const char* what)
  {
    const json::value* v (o.if_contains (n));

    if (v == nullptr || !v->is_string ())
      throw invalid_input ("invalid token {}: string {} expected", what, n);

    const json::string& s (v->get_string ());
    return string_view (s.data (), s.size ());
  }

  // Return the object's integer member. Throw invalid_argument if there is
  // none.
  //
  static int64_t
  integer_member (const json::object& o, string_view n, const char* what)
  {
    const json::value* v (o.if_contains (n));

    if (v != nullptr && v->is_int64 ())
      return v->get_int64 ();

    throw invalid_input ("invalid token {}: integer {} expected", what, n);
  }

  // Return the base64url-encoded P-256 coordinate. Throw invalid_argument if
  // it is not one.
  //
  static bytes
  coordinate (const json::object& jwk, string_view n)
  {
    string d;
    try
    {
      d = url_decode (string_member (jwk, n, "key"));
    }
    catch (const std::invalid_argument& e)
    {
      throw invalid_input ("invalid token key {}: {}", n, e.what ());
    }

    if (d.size () != 32)
      throw invalid_input ("invalid token key {}: {} bytes instead of 32",
                           n, d.size ());

    return bytes (d.begin (), d.end ());
  }

  // Return the P-256 public key with the coordinates. Throw invalid_argument
  // if the point is not on the curve.
  //
  static openssl::pkey
  public_key (span<const uint8_t> x, span<const uint8_t> y)
  {
    // The key is made from its uncompressed point (SEC 1, 2.3.3), which the
    // library checks is on the curve.
    //
    array<uint8_t, 65> pt;
    pt[0] = 0x04;
    copy (x, pt.begin () + 1);
    copy (y, pt.begin () + 33);

    try
    {
      return openssl::pkey::from_raw_public ("EC", as_chars (pt), "P-256");
    }
    catch (const openssl::invalid_data&)
    {
      throw invalid_input ("invalid token key: point not on curve");
    }
  }

  // Verify the ES256 signature of the data with the P-256 public key. Throw
  // invalid_argument if the key or the signature is not valid.
  //
  static void
  verify_signature (span<const uint8_t> x,
                    span<const uint8_t> y,
                    string_view data,
                    string_view sig)
  {
    if (sig.size () != 64)
      throw invalid_input ("invalid token signature: {} bytes instead of 64",
                           sig.size ());

    // Convert the signature from the JWS form (the big-endian r and s) to
    // DER, which OpenSSL expects.
    //
    if (!openssl::verify (public_key (x, y),
                          sha256 (),
                          data,
                          openssl::ecdsa_der_signature (sig)))
      throw invalid_input ("invalid token signature");
  }

  user_id
  xbl_user (span<const uint8_t> x, span<const uint8_t> y)
  {
    LIBBDE_PRE (x.size () == 32 && y.size () == 32);

    // The thumbprint input is the key's required members in lexicographic
    // order without whitespace (RFC 7638, section 3.2).
    //
    const string m (format (R"({{"crv":"P-256","kty":"EC","x":"{}","y":"{}"}})",
                            url_encode (x),
                            url_encode (y)));

    const string h (openssl::digest (sha256 (), m));

    uint64_t r (0);
    for (size_t i (0); i != 6; ++i)
      r = r << 8 | static_cast<uint8_t> (h[i]);

    return user_id {xuid_shape | r};
  }

  auth_identity
  verify_xbl_token (string_view t, timestamp now, const xbl_settings& s)
  {
    using std::chrono::seconds;

    // Split the token into the user hash and the signature parts.
    //
    if (!t.starts_with (prefix))
      throw invalid_input ("expected '{}' token", prefix.substr (0, 6));

    t.remove_prefix (prefix.size ());

    const size_t p (t.find (';'));
    if (p == string_view::npos || p == 0)
      throw invalid_input ("missing token user hash");

    const string_view uhs (t.substr (0, p));
    const string_view jws (t.substr (p + 1));

    const size_t d1 (jws.find ('.'));
    const size_t d2 (d1 != string_view::npos ? jws.find ('.', d1 + 1)
                                             : string_view::npos);

    if (d2 == string_view::npos || jws.find ('.', d2 + 1) != string_view::npos)
      throw invalid_input ("invalid token signature form");

    // Verify the signature with the key from the header.
    //
    const json::object h (parse_object (jws.substr (0, d1), "header"));

    if (const string_view a (string_member (h, "alg", "header")); a != "ES256")
      throw invalid_input ("unsupported token algorithm '{}'", a);

    const json::value* jv (h.if_contains ("jwk"));
    if (jv == nullptr || !jv->is_object ())
      throw invalid_input ("invalid token header: object jwk expected");

    const json::object& jwk (jv->get_object ());

    if (string_member (jwk, "kty", "key") != "EC" ||
        string_member (jwk, "crv", "key") != "P-256")
      throw invalid_input ("unsupported token key type");

    const bytes x (coordinate (jwk, "x"));
    const bytes y (coordinate (jwk, "y"));

    string sig;
    try
    {
      sig = url_decode (jws.substr (d2 + 1));
    }
    catch (const std::invalid_argument& e)
    {
      throw invalid_input ("invalid token signature: {}", e.what ());
    }

    verify_signature (x, y, jws.substr (0, d2), sig);

    // Check the audience and the validity period.
    //
    const json::object c (parse_object (jws.substr (d1 + 1, d2 - d1 - 1),
                                        "claims"));

    if (const string_view a (string_member (c, "aud", "claims"));
        a != s.audience)
      throw invalid_input ("token is for '{}' instead of '{}'", a, s.audience);

    const timestamp nbf (seconds (integer_member (c, "nbf", "claims")));
    const timestamp exp (seconds (integer_member (c, "exp", "claims")));

    if (exp <= nbf)
      throw invalid_input ("token expires before it is valid");

    if (exp - nbf > s.max_lifetime)
      throw invalid_input (
        "token validity period of {} exceeds {}",
        chrono::duration_cast<seconds> (exp - nbf),
        chrono::duration_cast<seconds> (s.max_lifetime));

    if (now + s.clock_skew < nbf)
      throw invalid_input ("token is not valid yet");

    if (exp + s.clock_skew <= now)
      throw invalid_input ("token expired");

    // Find the user's claims and make sure the XUID belongs to the key.
    //
    const json::value* uv (c.if_contains ("xui"));
    if (uv == nullptr || !uv->is_array ())
      throw invalid_input ("invalid token claims: array xui expected");

    const json::object* u (nullptr);
    for (const json::value& v: uv->get_array ())
    {
      if (!v.is_object ())
        throw invalid_input ("invalid token claims: object xui entry expected");

      if (string_member (v.get_object (), "uhs", "user claims") == uhs)
      {
        u = &v.get_object ();
        break;
      }
    }

    if (u == nullptr)
      throw invalid_input ("no token claims for user hash '{}'", uhs);

    const string_view xs (string_member (*u, "xid", "user claims"));

    uint64_t xid (0);
    const char* e (xs.data () + xs.size ());
    if (from_chars_result r (from_chars (xs.data (), e, xid));
        !r || r.ptr != e)
      throw invalid_input ("invalid token XUID '{}'", xs);

    if (const user_id k (xbl_user (x, y)); xid != to_underlying (k))
      throw invalid_input ("token XUID {} instead of key XUID {}",
                           xid, to_underlying (k));

    // The gamertag becomes the user name in the client ticket.
    //
    const string_view gtg (string_member (*u, "gtg", "user claims"));

    auto control = [] (char ch)
    {
      return static_cast<unsigned char> (ch) < 0x20 || ch == 0x7f;
    };

    if (gtg.empty () ||
        gtg.size () > client_ticket::max_user_name ||
        any_of (gtg, control))
      throw invalid_input ("invalid token gamertag");

    return auth_identity {user_id {xid}, license_id {0}, string (gtg)};
  }

  xbl_authenticator::
  xbl_authenticator (xbl_settings s)
    : settings_ (move (s))
  {
  }

  boost::asio::awaitable<optional<auth_identity>> xbl_authenticator::
  authenticate (string t, title_id)
  {
    co_return verify_xbl_token (t, system_clock::now (), settings_);
  }
}
