// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <sstream>
#include <stdexcept>

#include <libobe/mod/version.hxx>
#include <libobe/mod/obe-mod.hxx>

#undef NDEBUG
#include <cassert>

int main ()
{
  using namespace std;
  using namespace obe_mod;

  // Basics.
  //
  {
    ostringstream o;
    say_hello (o, "World");
    assert (o.str () == "Hello, World!\n");
  }

  // Empty name.
  //
  try
  {
    ostringstream o;
    say_hello (o, "");
    assert (false);
  }
  catch (const invalid_argument& e)
  {
    assert (e.what () == string ("empty name"));
  }
}
