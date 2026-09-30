// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/base64.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [<data>]
//
// Print the data specified in hex or, if unspecified, read from stdin
// encoded in base64.
//
int
main (int argc, char* argv[])
{
  assert (argc <= 2);

  string s;

  if (argc == 2)
  {
    string h (argv[1]);
    assert (h.size () % 2 == 0);

    for (size_t i (0); i != h.size (); i += 2)
      s += static_cast<char> (stoul (h.substr (i, 2), nullptr, 16));
  }
  else
  {
    cin >> noskipws;
    s.assign (istreambuf_iterator<char> (cin), istreambuf_iterator<char> ());
  }

  cout << base64_encode (reinterpret_cast<const uint8_t*> (s.data ()),
                         s.size ())
       << endl;
}
