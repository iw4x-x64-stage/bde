// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>  // snprintf()
#include <cstring> // memcpy()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/crypto.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

static vector<uint8_t>
parse_hex (const string& s)
{
  assert (s.size () % 2 == 0);

  vector<uint8_t> r;
  for (size_t i (0); i != s.size (); i += 2)
    r.push_back (static_cast<uint8_t> (stoul (s.substr (i, 2), nullptr, 16)));

  return r;
}

static string
format_hex (const uint8_t* d, size_t n)
{
  string r;
  for (size_t i (0); i != n; ++i)
  {
    char b[3];
    snprintf (b, sizeof (b), "%02x", d[i]);
    r += b;
  }

  return r;
}

static session_key
parse_key (const string& s)
{
  vector<uint8_t> v (parse_hex (s));
  assert (v.size () == session_key ().size ());

  session_key r;
  memcpy (r.data (), v.data (), r.size ());
  return r;
}

static uint32_t
parse_seed (const string& s)
{
  return static_cast<uint32_t> (stoul (s));
}

// Usage: argv[0] iv <seed>
//        argv[0] encrypt <key> <seed> <data>
//        argv[0] decrypt <key> <seed> <data>
//        argv[0] hmac <key> <data>
//        argv[0] random <size>
//
// Print in hex the IV derived from the seed, the data encrypted or
// decrypted with the key and the IV derived from the seed, the HMAC of the
// data, or the specified number of random bytes. The key and data are
// specified in hex and the seed in decimal.
//
int
main (int argc, char* argv[])
try
{
  assert (argc >= 2);

  string c (argv[1]);

  if (c == "iv")
  {
    assert (argc == 3);

    message_iv iv (message_iv_from_seed (parse_seed (argv[2])));
    cout << format_hex (iv.data (), iv.size ()) << endl;
  }
  else if (c == "encrypt" || c == "decrypt")
  {
    assert (argc == 5);

    session_key k (parse_key (argv[2]));
    message_iv iv (message_iv_from_seed (parse_seed (argv[3])));
    vector<uint8_t> d (parse_hex (argv[4]));

    if (c == "encrypt")
      encrypt_message (d, k, iv);
    else
      decrypt_message (d.data (), d.size (), k, iv);

    cout << format_hex (d.data (), d.size ()) << endl;
  }
  else if (c == "hmac")
  {
    assert (argc == 4);

    session_key k (parse_key (argv[2]));
    vector<uint8_t> d (parse_hex (argv[3]));

    char b[9];
    snprintf (b, sizeof (b), "%08x", message_hmac (d.data (), d.size (), k));
    cout << b << endl;
  }
  else if (c == "random")
  {
    assert (argc == 3);

    vector<uint8_t> d (stoul (argv[2]));
    random_bytes (d.data (), d.size ());
    cout << format_hex (d.data (), d.size ()) << endl;
  }
  else
    assert (false);
}
catch (const crypto_error& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
