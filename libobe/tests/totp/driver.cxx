// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/totp.hxx>
#include <libobe/base32.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] <command> <arguments>
//
// hotp <key> <counter> [<digits>]
//   Print the HOTP value of the counter with the key (in ASCII), padded
//   with leading zeros.
//
// totp <key> <time> [<digits>]
//   Print the TOTP value at the Unix time with the key, as above.
//
// verify <secret> <code> <time> <last-step>
//   Print the step the code is valid for with the secret (in base32), or
//   invalid.
//
// uri <issuer> <account> <secret>
//   Print the key URI for the secret (in base32).
//
int
main (int argc, char* argv[])
{
  assert (argc >= 3);
  string c (argv[1]);

  auto print = [] (uint32_t v, size_t d)
  {
    string s (to_string (v));
    cout << string (d - s.size (), '0') << s << endl;
  };

  if (c == "hotp" || c == "totp")
  {
    assert (argc == 4 || argc == 5);

    string k (argv[2]);
    int64_t n (stoll (argv[3]));
    size_t d (argc == 5 ? stoul (argv[4]) : totp_digits);

    uint64_t counter (static_cast<uint64_t> (c == "hotp" ? n : totp_step (n)));
    print (hotp (reinterpret_cast<const uint8_t*> (k.data ()), k.size (),
                 counter, d),
           d);
  }
  else if (c == "verify")
  {
    assert (argc == 6);

    optional<vector<uint8_t>> k (base32_decode (argv[2]));
    assert (k);

    optional<int64_t> s (verify_totp (k->data (), k->size (), argv[3],
                                      stoll (argv[4]), stoll (argv[5])));
    if (s)
      cout << *s << endl;
    else
      cout << "invalid" << endl;
  }
  else if (c == "uri")
  {
    assert (argc == 5);

    optional<vector<uint8_t>> k (base32_decode (argv[4]));
    assert (k);

    cout << totp_uri (argv[2], argv[3], k->data (), k->size ()) << endl;
  }
  else
    assert (false);
}
