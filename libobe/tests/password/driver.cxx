// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <iostream>
#include <stdexcept> // invalid_argument

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/password.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static password_cost
parse_cost (char* argv[])
{
  password_cost r;
  r.memory = static_cast<uint32_t> (stoul (argv[0]));
  r.passes = static_cast<uint32_t> (stoul (argv[1]));
  r.lanes = static_cast<uint32_t> (stoul (argv[2]));
  return r;
}

// Usage: argv[0] <command> <arguments>
//
// hash <password> <salt> <memory> <passes> <lanes>
//   Print the hash of the password with the salt in hex.
//
// random <password>
//   Print the hash of the password with a random salt and the default cost,
//   verifying that it matches.
//
// verify <password> <hash>
//   Print whether the password matches the hash (match or mismatch).
//
// rehash <hash> [<memory> <passes> <lanes>]
//   Print whether the hash needs to be remade with the (default) cost.
//
// problem <password>
//   Print the reason the password is unacceptable, if any.
//
// Print the invalid_argument exception description, if thrown, and fail.
//
int
main (int argc, char* argv[])
try
{
  assert (argc >= 3);
  string c (argv[1]);

  if (c == "hash")
  {
    assert (argc == 7);

    string h (argv[3]);
    vector<uint8_t> s;
    for (size_t i (0); i != h.size (); i += 2)
      s.push_back (static_cast<uint8_t> (stoul (h.substr (i, 2), nullptr,
                                                16)));

    cout << hash_password (argv[2], parse_cost (argv + 4),
                           s.data (), s.size ()) << endl;
  }
  else if (c == "random")
  {
    assert (argc == 3);

    string h (hash_password (argv[2]));
    assert (verify_password (argv[2], h));
    assert (!password_rehash (h));

    cout << h << endl;
  }
  else if (c == "verify")
  {
    assert (argc == 4);
    cout << (verify_password (argv[2], argv[3]) ? "match" : "mismatch")
         << endl;
  }
  else if (c == "rehash")
  {
    assert (argc == 3 || argc == 6);
    bool r (argc == 3
            ? password_rehash (argv[2])
            : password_rehash (argv[2], parse_cost (argv + 3)));

    cout << (r ? "rehash" : "current") << endl;
  }
  else if (c == "problem")
  {
    assert (argc == 3);
    if (optional<string> p = password_problem (argv[2]))
      cout << *p << endl;
  }
  else
    assert (false);

  return 0;
}
catch (const invalid_argument& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
