// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_TIGER_HXX
#define LIBOBE_TIGER_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // The Tiger hash function (the original one, not Tiger2, which differs in
  // padding), as specified by Ross Anderson and Eli Biham.
  //
  // Demonware derives the message encryption IVs from Tiger digests. Since
  // OpenSSL doesn't implement Tiger, we do it ourselves.
  //
  using tiger_digest = array<uint8_t, 24>;

  LIBOBE_SYMEXPORT tiger_digest
  tiger (const uint8_t* data, size_t size) noexcept;
}

#endif // LIBOBE_TIGER_HXX
