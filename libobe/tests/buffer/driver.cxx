// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>   // snprintf()
#include <cstdlib>  // strtoll(), strtoull()
#include <sstream>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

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

static data_type
parse_type (const string& s)
{
  if (s == "bool")   return data_type::boolean;
  if (s == "int8")   return data_type::int8;
  if (s == "uint8")  return data_type::uint8;
  if (s == "int16")  return data_type::int16;
  if (s == "uint16") return data_type::uint16;
  if (s == "int32")  return data_type::int32;
  if (s == "uint32") return data_type::uint32;
  if (s == "int64")  return data_type::int64;
  if (s == "uint64") return data_type::uint64;
  if (s == "string") return data_type::string;
  if (s == "blob")   return data_type::blob;

  assert (false);
  return data_type::boolean;
}

// Common to both reading and writing.
//
template <typename B>
static bool
configure (B& b, const string& c, istream& a)
{
  if (c == "bit")
    b.bit_mode (true);
  else if (c == "byte")
    b.bit_mode (false);
  else if (c == "typed")
  {
    string v;
    a >> v;
    b.type_checked (v == "on");
  }
  else
    return false;

  return true;
}

// Execute the reading commands against the message.
//
static void
read (const vector<uint8_t>& m)
{
  buffer_reader r (m.data (), m.size ());

  for (string l; getline (cin, l); )
  {
    istringstream a (l);
    string c;
    a >> c;

    if (configure (r, c, a))
      continue;

    if (c == "checked")
    {
      r.read_type_checked ();
      cout << (r.type_checked () ? "on" : "off") << endl;
    }
    else if (c == "bits")
    {
      size_t n;
      a >> n;

      char b[19];
      snprintf (b, sizeof (b), "0x%llx",
                static_cast<unsigned long long> (r.read_bits (n)));
      cout << b << endl;
    }
    else if (c == "bytes")
    {
      size_t n;
      a >> n;

      vector<uint8_t> b (n);
      r.read_bytes (b.data (), n);
      cout << format_hex (b.data (), n) << endl;
    }
    else if (c == "bool")   cout << (r.read_bool () ? "true" : "false") << endl;
    else if (c == "int8")   cout << +r.read_int8 () << endl;
    else if (c == "uint8")  cout << +r.read_uint8 () << endl;
    else if (c == "int16")  cout << r.read_int16 () << endl;
    else if (c == "uint16") cout << r.read_uint16 () << endl;
    else if (c == "int32")  cout << r.read_int32 () << endl;
    else if (c == "uint32") cout << r.read_uint32 () << endl;
    else if (c == "int64")  cout << r.read_int64 () << endl;
    else if (c == "uint64") cout << r.read_uint64 () << endl;
    else if (c == "string")
    {
      string s (r.read_string ());
      cout << '\'' << s << '\'' << endl;
    }
    else if (c == "blob")
    {
      vector<uint8_t> b (r.read_blob ());
      cout << format_hex (b.data (), b.size ()) << endl;
    }
    else if (c == "next")
    {
      string t;
      a >> t;
      cout << (r.next_is (parse_type (t)) ? "true" : "false") << endl;
    }
    else if (c == "remaining")
      cout << r.remaining_bits () << ' ' << r.remaining_bytes () << endl;
    else
      assert (false);
  }
}

// Execute the writing commands and print the resulting message.
//
static void
write ()
{
  vector<uint8_t> m;
  buffer_writer w (m);

  for (string l; getline (cin, l); )
  {
    istringstream a (l);
    string c;
    a >> c;

    if (configure (w, c, a))
      continue;

    if (c == "checked")
      w.write_type_checked ();
    else if (c == "bits")
    {
      string v;
      size_t n;
      a >> v >> n;
      w.write_bits (strtoull (v.c_str (), nullptr, 0), n);
    }
    else if (c == "bytes" || c == "blob")
    {
      string h;
      a >> h;

      vector<uint8_t> b (parse_hex (h));

      if (c == "bytes")
        w.write_bytes (b.data (), b.size ());
      else
        w.write_blob (b.data (), b.size ());
    }
    else if (c == "string")
    {
      string s;
      getline (a >> ws, s);
      w.write_string (s);
    }
    else if (c == "flush")
      w.flush ();
    else
    {
      string v;
      a >> v;

      long long s (strtoll (v.c_str (), nullptr, 0));
      unsigned long long u (strtoull (v.c_str (), nullptr, 0));

      if      (c == "bool")   w.write_bool (v == "true");
      else if (c == "int8")   w.write_int8 (static_cast<int8_t> (s));
      else if (c == "uint8")  w.write_uint8 (static_cast<uint8_t> (u));
      else if (c == "int16")  w.write_int16 (static_cast<int16_t> (s));
      else if (c == "uint16") w.write_uint16 (static_cast<uint16_t> (u));
      else if (c == "int32")  w.write_int32 (static_cast<int32_t> (s));
      else if (c == "uint32") w.write_uint32 (static_cast<uint32_t> (u));
      else if (c == "int64")  w.write_int64 (static_cast<int64_t> (s));
      else if (c == "uint64") w.write_uint64 (static_cast<uint64_t> (u));
      else
        assert (false);
    }
  }

  w.flush ();
  cout << format_hex (m.data (), m.size ()) << endl;
}

// Usage: argv[0] read <hex>
//        argv[0] write
//
// Read values from the message specified in hex, or write values and print
// the resulting message in hex. The operations are read from stdin, one per
// line: the mode (bit or byte), type checking (typed on|off), the
// type-checked flag (checked), the values to read or write (by their type
// name, followed by the value to write), untyped data (bits <n> or bits <v>
// <n>, bytes <n> or bytes <hex>), type peeking (next <type>), the amount
// left to read (remaining), and flushing (flush).
//
int
main (int argc, char* argv[])
try
{
  assert (argc >= 2);

  string c (argv[1]);

  if (c == "read")
  {
    assert (argc == 3);
    read (parse_hex (argv[2]));
  }
  else if (c == "write")
    write ();
  else
    assert (false);
}
catch (const buffer_error& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
