// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_BASE64_HXX
#define LIBOBE_BASE64_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Encode the data in base64 (RFC 4648, section 4), with or without the
  // padding. The latter is the variant that, for example, the PHC string
  // format uses for the password hashes (see password.hxx).
  //
  LIBOBE_SYMEXPORT string
  base64_encode (const uint8_t* data, size_t size, bool pad = true);

  // Decode the base64 data, with or without the padding (as encoded above),
  // returning nullopt if it is invalid.
  //
  // The decoding is strict: the characters outside the alphabet (including
  // whitespace), the padding where it is not expected (or its absence where
  // it is), and the non-zero bits beyond the data in the last character are
  // all invalid. So each data has exactly one valid encoding.
  //
  LIBOBE_SYMEXPORT optional<vector<uint8_t>>
  base64_decode (string_view, bool pad = true);
}

#endif // LIBOBE_BASE64_HXX
