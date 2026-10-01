// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/base64.hxx>

using namespace std;

namespace obe
{
  static const char alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  string
  base64_encode (const uint8_t* d, size_t n, bool pad)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    const char* a (alphabet);

    string r;
    r.reserve ((n + 2) / 3 * 4);

    // Every 3 bytes make 4 characters of 6 bits each.
    //
    size_t i (0);
    for (; n - i >= 3; i += 3)
    {
      uint32_t v (static_cast<uint32_t> (d[i]) << 16 |
                  static_cast<uint32_t> (d[i + 1]) << 8 |
                  static_cast<uint32_t> (d[i + 2]));

      r += a[v >> 18];
      r += a[(v >> 12) & 0x3f];
      r += a[(v >> 6) & 0x3f];
      r += a[v & 0x3f];
    }

    // The last 1 or 2 bytes make 2 or 3 characters and the padding.
    //
    if (size_t k = n - i)
    {
      uint32_t v (static_cast<uint32_t> (d[i]) << 16);

      if (k == 2)
        v |= static_cast<uint32_t> (d[i + 1]) << 8;

      r += a[v >> 18];
      r += a[(v >> 12) & 0x3f];
      if (k == 2)
        r += a[(v >> 6) & 0x3f];

      if (pad)
        r.append (k == 2 ? 1 : 2, '=');
    }

    return r;
  }

  // Return the value of the alphabet character or -1 if it is not one.
  //
  static int
  base64_value (char c) noexcept
  {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+')             return 62;
    if (c == '/')             return 63;
    return -1;
  }

  optional<vector<uint8_t>>
  base64_decode (string_view s, bool pad)
  {
    // Strip the padding, which must make up a whole number of 4-character
    // groups (and so only follow the 2 or 3 characters of the last one).
    //
    size_t n (s.size ());

    if (pad)
    {
      if (n % 4 != 0)
        return nullopt;

      for (size_t i (0); i != 2 && n != 0 && s[n - 1] == '='; ++i)
        --n;
    }

    // A group of 1 character is never valid since it only has 6 bits.
    //
    size_t k (n % 4);
    if (k == 1)
      return nullopt;

    vector<uint8_t> r;
    r.reserve (n / 4 * 3 + (k != 0 ? k - 1 : 0));

    uint32_t v (0); // The bits accumulated so far.
    size_t   b (0); // Their number.

    for (size_t i (0); i != n; ++i)
    {
      int x (base64_value (s[i]));
      if (x < 0)
        return nullopt;

      v = (v << 6) | static_cast<uint32_t> (x);
      b += 6;

      if (b >= 8)
      {
        b -= 8;
        r.push_back (static_cast<uint8_t> (v >> b));
        v &= (1U << b) - 1;
      }
    }

    // The bits left over (2 or 4) must be zero.
    //
    if (v != 0)
      return nullopt;

    return r;
  }
}
