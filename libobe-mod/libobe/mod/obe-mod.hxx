// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#pragma once

#include <iosfwd>
#include <string>

#include <libobe/mod/export.hxx>

namespace obe_mod
{
  // Print a greeting for the specified name into the specified
  // stream. Throw std::invalid_argument if the name is empty.
  //
  LIBOBE_MOD_SYMEXPORT void
  say_hello (std::ostream&, const std::string& name);
}
