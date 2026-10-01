// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>   // snprintf()
#include <cstring>  // strcmp()
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/base32.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [--decode]
//
// Read the data from stdin and print it encoded in base32 or, with
// --decode, read the base32 data and print it decoded in hex, failing if it
// is invalid.
//
int
main (int argc, char* argv[])
{
  assert (argc <= 2);
  bool decode (argc == 2 && strcmp (argv[1], "--decode") == 0);

  cin >> noskipws;
  string s ((istreambuf_iterator<char> (cin)), istreambuf_iterator<char> ());

  if (!decode)
  {
    cout << base32_encode (reinterpret_cast<const uint8_t*> (s.data ()),
                           s.size ()) << endl;
    return 0;
  }

  optional<vector<uint8_t>> d (base32_decode (s));

  if (!d)
  {
    cerr << "error: invalid base32" << endl;
    return 1;
  }

  for (uint8_t b: *d)
  {
    char x[3];
    snprintf (x, sizeof (x), "%02x", b);
    cout << x;
  }

  cout << endl;
}
