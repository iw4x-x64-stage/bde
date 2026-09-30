// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_BASE64_HXX
#define LIBOBE_BASE64_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Encode the data in base64 with padding (RFC 4648, section 4).
  //
  LIBOBE_SYMEXPORT string
  base64_encode (const uint8_t* data, size_t size);
}

#endif // LIBOBE_BASE64_HXX
