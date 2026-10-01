// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/totp.hxx>

#include <openssl/evp.h>
#include <openssl/hmac.h>

#include <libobe/base32.hxx>
#include <libobe/crypto.hxx>

using namespace std;

namespace obe
{
  uint32_t
  hotp (const uint8_t* k, size_t kn, uint64_t c, size_t digits)
  {
    LIBOBE_PRE (k != nullptr && kn != 0);
    LIBOBE_PRE (digits >= 6 && digits <= 9);

    uint8_t m[8];
    for (size_t i (0); i != 8; ++i)
      m[i] = static_cast<uint8_t> (c >> (56 - 8 * i));

    uint8_t h[EVP_MAX_MD_SIZE];
    unsigned int hn;

    if (HMAC (EVP_sha1 (),
              k, static_cast<int> (kn),
              m, sizeof (m),
              h, &hn) == nullptr || hn != 20)
      throw crypto_error ("unable to calculate HMAC");

    // Dynamic truncation (RFC 4226, section 5.3).
    //
    size_t o (h[19] & 0x0f);
    uint32_t v ((static_cast<uint32_t> (h[o]) & 0x7f) << 24 |
                static_cast<uint32_t> (h[o + 1]) << 16 |
                static_cast<uint32_t> (h[o + 2]) << 8 |
                static_cast<uint32_t> (h[o + 3]));

    uint32_t mod (1);
    for (size_t i (0); i != digits; ++i)
      mod *= 10;

    return v % mod;
  }

  optional<int64_t>
  verify_totp (const uint8_t* k, size_t kn,
               string_view code,
               int64_t now,
               int64_t last,
               int64_t window)
  {
    // Parse the code, which must have exactly as many digits as we expect.
    //
    uint32_t v (0);
    size_t n (0);

    for (char c: code)
    {
      if (c == ' ')
        continue;

      if (c < '0' || c > '9' || ++n > totp_digits)
        return nullopt;

      v = v * 10 + static_cast<uint32_t> (c - '0');
    }

    if (n != totp_digits)
      return nullopt;

    // Check every step in the window, so that the time it takes doesn't
    // tell which one (if any) matched.
    //
    int64_t s (totp_step (now));
    optional<int64_t> r;

    for (int64_t t (s - window); t <= s + window; ++t)
    {
      if (t >= 0 &&
          hotp (k, kn, static_cast<uint64_t> (t)) == v &&
          t > last &&
          !r)
        r = t;
    }

    return r;
  }

  // Percent-encode everything but the unreserved characters (RFC 3986).
  //
  static string
  uri_encode (string_view s)
  {
    static const char hex[] = "0123456789ABCDEF";

    string r;
    for (char c: s)
    {
      if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
          (c >= '0' && c <= '9') ||
          c == '-' || c == '.' || c == '_' || c == '~')
        r += c;
      else
      {
        unsigned char u (static_cast<unsigned char> (c));
        r += '%';
        r += hex[u >> 4];
        r += hex[u & 0x0f];
      }
    }

    return r;
  }

  string
  totp_uri (string_view issuer, string_view account,
            const uint8_t* k, size_t kn)
  {
    string i (uri_encode (issuer));

    return "otpauth://totp/" + i + ':' + uri_encode (account) +
           "?secret=" + base32_encode (k, kn) +
           "&issuer=" + i +
           "&algorithm=SHA1&digits=" + to_string (totp_digits) +
           "&period=" + to_string (totp_period);
  }
}
