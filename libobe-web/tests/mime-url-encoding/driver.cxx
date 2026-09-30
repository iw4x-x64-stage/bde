// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstring>   // strcmp()
#include <iostream>
#include <stdexcept> // invalid_argument

#include <libobe/web/server/mime-url-encoding.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace web;

// Usage: argv[0] encode|decode [--path] [--trim]
//
// Read lines from stdin and encode or decode each of them, printing the
// result to stdout. Treat the lines as the URL query part unless --path is
// specified. Trim the spaces around the decoded value if --trim is specified.
//
int
main (int argc, char* argv[])
{
  assert (argc >= 2);

  bool encode (strcmp (argv[1], "encode") == 0);
  bool query (true);
  bool trim (false);

  assert (encode || strcmp (argv[1], "decode") == 0);

  for (int i (2); i != argc; ++i)
  {
    string o (argv[i]);

    if (o == "--path")
      query = false;
    else if (o == "--trim")
      trim = true;
    else
      assert (false);
  }

  try
  {
    for (string l; getline (cin, l); )
    {
      cout << (encode
               ? mime_url_encode (l, query)
               : mime_url_decode (l.data (), l.data () + l.size (),
                                  trim,
                                  query))
           << endl;
    }
  }
  catch (const invalid_argument& e)
  {
    cerr << "error: " << e.what () << endl;
    return 1;
  }
}
