// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/base32.hxx>

using namespace std;

namespace obe
{
  string
  base32_encode (const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

    string r;
    r.reserve ((n * 8 + 4) / 5);

    uint32_t v (0); // The bits accumulated so far.
    size_t   b (0); // Their number.

    for (size_t i (0); i != n; ++i)
    {
      v = (v << 8) | d[i];
      b += 8;

      while (b >= 5)
      {
        b -= 5;
        r += a[(v >> b) & 0x1f];
      }

      v &= (1U << b) - 1;
    }

    if (b != 0)
      r += a[(v << (5 - b)) & 0x1f];

    return r;
  }

  optional<vector<uint8_t>>
  base32_decode (string_view s)
  {
    // The valid lengths of the last group of up to 8 characters, which
    // encode 1 to 4 bytes (the full group encodes 5).
    //
    switch (s.size () % 8)
    {
    case 0: case 2: case 4: case 5: case 7: break;
    default: return nullopt;
    }

    vector<uint8_t> r;
    r.reserve (s.size () * 5 / 8);

    uint32_t v (0);
    size_t   b (0);

    for (char c: s)
    {
      int x;
      if      (c >= 'A' && c <= 'Z') x = c - 'A';
      else if (c >= 'a' && c <= 'z') x = c - 'a';
      else if (c >= '2' && c <= '7') x = c - '2' + 26;
      else return nullopt;

      v = (v << 5) | static_cast<uint32_t> (x);
      b += 5;

      if (b >= 8)
      {
        b -= 8;
        r.push_back (static_cast<uint8_t> (v >> b));
        v &= (1U << b) - 1;
      }
    }

    // The bits left over must be zero.
    //
    if (v != 0)
      return nullopt;

    return r;
  }
}
