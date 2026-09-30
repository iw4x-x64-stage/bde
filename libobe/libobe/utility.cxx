// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/utility.hxx>

using namespace std;

namespace obe
{
  void
  throw_generic_error (int ec, const string& what)
  {
    throw system_error (ec, generic_category (), what);
  }
}
