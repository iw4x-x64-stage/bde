// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_CRYPTO_HXX
#define LIBOBE_CRYPTO_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Thrown if the underlying cryptography library fails, which normally
  // indicates that it is misconfigured or out of memory rather than that
  // the data is bad.
  //
  struct LIBOBE_SYMEXPORT crypto_error: runtime_error
  {
    using runtime_error::runtime_error;
  };

  // Fill the buffer with cryptographically secure random bytes.
  //
  LIBOBE_SYMEXPORT void
  random_bytes (uint8_t*, size_t);

  // Message encryption.
  //
  // After the handshake, lobby messages are encrypted with 3DES in the CBC
  // mode using the key negotiated for the session. Each message carries a
  // random seed from which the IV is derived (the first 8 bytes of the
  // Tiger digest of the seed in little-endian) and the first 4 bytes of the
  // HMAC-SHA1 of its content keyed with the same session key.
  //
  using session_key = array<uint8_t, 24>;
  using message_iv  = array<uint8_t, 8>;

  LIBOBE_SYMEXPORT uint32_t
  random_iv_seed ();

  LIBOBE_SYMEXPORT message_iv
  message_iv_from_seed (uint32_t) noexcept;

  // Encrypt the message in place, first padding it with zeros to a whole
  // number of 8-byte blocks.
  //
  LIBOBE_SYMEXPORT void
  encrypt_message (vector<uint8_t>&, const session_key&, const message_iv&);

  // Decrypt the message in place. Its size must be a whole number of 8-byte
  // blocks and any zero padding is left for the caller to deal with.
  //
  LIBOBE_SYMEXPORT void
  decrypt_message (uint8_t*, size_t,
                   const session_key&,
                   const message_iv&);

  // Return the first 4 bytes of the HMAC-SHA1 of the data as a
  // little-endian integer.
  //
  LIBOBE_SYMEXPORT uint32_t
  message_hmac (const uint8_t*, size_t, const session_key&);
}

#endif // LIBOBE_CRYPTO_HXX
