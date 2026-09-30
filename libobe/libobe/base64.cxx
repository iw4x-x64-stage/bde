// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/base64.hxx>

using namespace std;

namespace obe
{
  string
  base64_encode (const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    static const char a[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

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
      r += k == 2 ? a[(v >> 6) & 0x3f] : '=';
      r += '=';
    }

    return r;
  }
}
