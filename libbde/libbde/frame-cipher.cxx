// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: GPL-3.0-only WITH AdditionRef-IW4x-Exception-1.1

#include <libbde/frame-cipher.hxx>

#include <cstring> // memcpy()

#include <libopenssl-cxx/mac.hxx>
#include <libopenssl-cxx/cipher.hxx>
#include <libopenssl-cxx/digest.hxx>

#include <libbde/tiger.hxx>

using namespace std;

namespace bde
{
  array<uint8_t, frame_cipher::block_size> frame_cipher::
  initial_vector (uint32_t seed)
  {
    tiger h;
    h.append (seed);

    array<uint8_t, block_size> r;
    memcpy (r.data (), h.binary (), r.size ());
    return r;
  }

  void frame_cipher::
  transform (uint32_t seed, span<uint8_t> d, bool e) const
  {
    LIBBDE_PRE (d.size () % block_size == 0);

    if (d.empty ())
      return;

    static const openssl::cipher_algorithm des ("DES-EDE3-CBC");

    const array<uint8_t, block_size> iv (initial_vector (seed));

    // The data is always a whole number of blocks, so no padding.
    //
    const size_t n (
      e
      ? openssl::encrypt_in_place (des,
                                   as_chars (key_),
                                   as_chars (iv),
                                   as_writable_chars (d),
                                   d.size (),
                                   openssl::cipher_padding::none)
      : openssl::decrypt_in_place (des,
                                   as_chars (key_),
                                   as_chars (iv),
                                   as_writable_chars (d),
                                   openssl::cipher_padding::none));

    LIBBDE_ASSERT (n == d.size ());
  }

  void frame_cipher::
  encrypt (uint32_t seed, span<uint8_t> d) const
  {
    transform (seed, d, true);
  }

  void frame_cipher::
  decrypt (uint32_t seed, span<uint8_t> d) const
  {
    transform (seed, d, false);
  }

  frame_cipher::mac_type frame_cipher::
  authenticate (span<const uint8_t> d) const
  {
    static const openssl::mac_algorithm hmac ("HMAC");
    static const openssl::digest_algorithm sha1 ("SHA1");

    const string m (openssl::mac (hmac, sha1, as_chars (key_), as_chars (d)));

    mac_type r;
    memcpy (r.data (), m.data (), r.size ());
    return r;
  }
}
