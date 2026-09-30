// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>   // snprintf()
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/tiger.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [<count>]
//
// Print the Tiger digest in hex of the data read from stdin, repeated the
// specified number of times (one by default).
//
int
main (int argc, char* argv[])
{
  assert (argc <= 2);

  size_t n (argc == 2 ? stoul (argv[1]) : 1);

  cin >> noskipws;
  string s ((istreambuf_iterator<char> (cin)), istreambuf_iterator<char> ());

  vector<uint8_t> d;
  d.reserve (s.size () * n);

  for (size_t i (0); i != n; ++i)
    d.insert (d.end (), s.begin (), s.end ());

  tiger_digest r (tiger (d.data (), d.size ()));

  for (uint8_t b: r)
  {
    char h[3];
    snprintf (h, sizeof (h), "%02x", b);
    cout << h;
  }

  cout << endl;
}
