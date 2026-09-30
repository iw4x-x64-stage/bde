// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_UTILITY_HXX
#define LIBOBE_UTILITY_HXX

#include <memory>    // make_shared()
#include <string>    // to_string()
#include <utility>   // move(), forward(), declval(), make_pair()
#include <cassert>   // assert()
#include <iterator>  // make_move_iterator()
#include <algorithm> // *

#include <libobe/types.hxx>
#include <libobe/contract.hxx>

#include <libobe/export.hxx>

namespace obe
{
  using std::move;
  using std::forward;
  using std::declval;

  using std::make_pair;
  using std::make_shared;
  using std::make_move_iterator;
  using std::to_string;

  // Throw std::system_error with the generic category for the specified
  // errno code, describing what failed (for example, "unable to open
  // /run/obe/status").
  //
  [[noreturn]] LIBOBE_SYMEXPORT void
  throw_generic_error (int errno_code, const string& what);
}

#endif // LIBOBE_UTILITY_HXX
