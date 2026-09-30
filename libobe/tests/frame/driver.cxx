// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio>  // snprintf()
#include <cstring> // memcpy()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/frame.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Parse the data specified in hex as a comma-separated list of segments,
// each optionally repeated with the *<count> suffix (for example, 01,00*16).
//
static vector<uint8_t>
parse_hex (const string& s)
{
  vector<uint8_t> r;

  for (size_t b (0), e; b <= s.size (); b = e + 1)
  {
    if ((e = s.find (',', b)) == string::npos)
      e = s.size ();

    string g (s, b, e - b);
    size_t n (1);

    if (size_t p = g.find ('*'); p != string::npos)
    {
      n = stoul (g.substr (p + 1));
      g.resize (p);
    }

    assert (g.size () % 2 == 0);

    for (; n != 0; --n)
      for (size_t i (0); i != g.size (); i += 2)
        r.push_back (
          static_cast<uint8_t> (stoul (g.substr (i, 2), nullptr, 16)));
  }

  return r;
}

// Format the data in hex, abbreviating it to the first 8 bytes followed by
// ... and the size in parenthesis if it is longer than 32 bytes.
//
static string
format_hex (const uint8_t* d, size_t n)
{
  string r;
  for (size_t i (0); i != (n > 32 ? 8 : n); ++i)
  {
    char b[3];
    snprintf (b, sizeof (b), "%02x", d[i]);
    r += b;
  }

  if (n > 32)
    r += "...(" + to_string (n) + ')';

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

// Usage: argv[0] parse <data>
//        argv[0] open <body> [<key>]
//        argv[0] append <payload> [<key> <seed>]
//        argv[0] keepalive
//
// Parse the frames received from the client at the beginning of a
// connection, printing one line per frame (buffer-space <n>, keepalive, or
// message <body>) and incomplete if data is left. Open the message body,
// printing plain or encrypted and the payload. Print the frame of the
// message with the payload, or a keepalive. The data, key, and payload are
// specified in hex (see parse_hex() for details) and the seed in decimal.
//
int
main (int argc, char* argv[])
try
{
  assert (argc >= 2);

  string c (argv[1]);

  if (c == "parse")
  {
    assert (argc == 3);

    vector<uint8_t> d (parse_hex (argv[2]));

    size_t p (0);
    for (bool first (true); ; first = false)
    {
      optional<frame> f (parse_frame (d.data () + p, d.size () - p, first));

      if (!f)
        break;

      switch (f->type)
      {
      case frame_type::buffer_space:
        cout << "buffer-space " << f->buffer_space << endl;
        break;
      case frame_type::keepalive:
        cout << "keepalive" << endl;
        break;
      case frame_type::message:
        cout << "message " << format_hex (d.data () + p + 4, f->size - 4)
             << endl;
        break;
      }

      p += f->size;
    }

    if (p != d.size ())
      cout << "incomplete" << endl;
  }
  else if (c == "open")
  {
    assert (argc == 3 || argc == 4);

    vector<uint8_t> d (parse_hex (argv[2]));

    optional<session_key> k;
    if (argc == 4)
      k = parse_key (argv[3]);

    message_payload p (open_message (d.data (), d.size (), k ? &*k : nullptr));

    cout << (p.encrypted ? "encrypted " : "plain ")
         << format_hex (p.data, p.size) << endl;
  }
  else if (c == "append")
  {
    assert (argc == 3 || argc == 5);

    vector<uint8_t> d (parse_hex (argv[2]));
    vector<uint8_t> o;

    if (argc == 5)
      append_message (o, d.data (), d.size (),
                      parse_key (argv[3]),
                      static_cast<uint32_t> (stoul (argv[4])));
    else
      append_message (o, d.data (), d.size ());

    cout << format_hex (o.data (), o.size ()) << endl;
  }
  else if (c == "keepalive")
  {
    vector<uint8_t> o;
    append_keepalive (o);
    cout << format_hex (o.data (), o.size ()) << endl;
  }
  else
    assert (false);
}
catch (const frame_error& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
