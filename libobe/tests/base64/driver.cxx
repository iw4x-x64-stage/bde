// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>   // snprintf()
#include <cstring>  // strcmp()
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/base64.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [--unpadded] [<data>]
//        argv[0] [--unpadded] --decode
//
// In the first form, print the data specified in hex or, if unspecified,
// read from stdin encoded in base64. In the second form, read the base64
// data from stdin and print it decoded in hex, failing if it is invalid.
// The --unpadded option selects the encoding without the padding.
//
int
main (int argc, char* argv[])
{
  bool pad (true);
  bool decode (false);

  int i (1);
  for (; i != argc; ++i)
  {
    if (strcmp (argv[i], "--unpadded") == 0)
      pad = false;
    else if (strcmp (argv[i], "--decode") == 0)
      decode = true;
    else
      break;
  }

  assert (argc - i <= 1 && !(decode && i != argc));

  string s;

  if (i != argc)
  {
    string h (argv[i]);
    assert (h.size () % 2 == 0);

    for (size_t j (0); j != h.size (); j += 2)
      s += static_cast<char> (stoul (h.substr (j, 2), nullptr, 16));
  }
  else
  {
    cin >> noskipws;
    s.assign (istreambuf_iterator<char> (cin), istreambuf_iterator<char> ());
  }

  if (decode)
  {
    optional<vector<uint8_t>> d (base64_decode (s, pad));

    if (!d)
    {
      cerr << "error: invalid base64" << endl;
      return 1;
    }

    for (uint8_t b: *d)
    {
      char x[3];
      snprintf (x, sizeof (x), "%02x", b);
      cout << x;
    }

    cout << endl;
    return 0;
  }

  cout << base64_encode (reinterpret_cast<const uint8_t*> (s.data ()),
                         s.size (),
                         pad)
       << endl;
}
