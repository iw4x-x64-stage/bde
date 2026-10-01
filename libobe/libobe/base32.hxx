// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_BASE32_HXX
#define LIBOBE_BASE32_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Encode the data in base32 (RFC 4648, section 6) without the padding,
  // which is how the authenticator apps take the TOTP secrets (see
  // totp.hxx).
  //
  LIBOBE_SYMEXPORT string
  base32_encode (const uint8_t* data, size_t size);

  // Decode the base32 data without the padding, returning nullopt if it is
  // invalid. The letters are accepted in either case, but otherwise the
  // decoding is strict (see base64_decode()).
  //
  LIBOBE_SYMEXPORT optional<vector<uint8_t>>
  base32_decode (string_view);
}

#endif // LIBOBE_BASE32_HXX
