// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <map>
#include <string>
#include <cstdio>   // snprintf()
#include <cstring>  // memcpy()
#include <sstream>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auth.hxx>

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

static timestamp
parse_time (const string& s)
{
  return timestamp (
    std::chrono::duration_cast<duration> (std::chrono::seconds (stoll (s))));
}

static long long
format_time (timestamp t)
{
  return std::chrono::duration_cast<std::chrono::seconds> (
    t.time_since_epoch ()).count ();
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

// Usage: argv[0] ticket <issued> <expires> <user> <username> <key>
//        argv[0] proof
//
// Print the ticket for the IW4 title and license 1 in hex. Or execute the
// proof commands read from stdin, one per line, against the same keys:
//
// now <time>                         set the current time
// seal <name> <expires> <user> <username> <key>
//                                    seal the proof for the IW4 title
// open <name>                        print the opened proof or rejected
// slot <name>                        print the proof key slot
// flip <name> <offset>               flip the bits of the proof byte
// forget                             forget the keys, as after a restart
//
// The times are Unix times, the user id is hex, and the key is in hex.
//
int
main (int argc, char* argv[])
{
  assert (argc >= 2);

  string c (argv[1]);

  if (c == "ticket")
  {
    assert (argc == 7);

    auth_ticket t;
    t.title = title_id::iw4;
    t.issued = parse_time (argv[2]);
    t.expires = parse_time (argv[3]);
    t.license_id = 1;
    t.user_id = stoull (argv[4], nullptr, 16);
    t.username = argv[5];
    t.key = parse_key (argv[6]);

    ticket_data d (encode_ticket (t));
    cout << format_hex (d.data (), d.size ()) << endl;
  }
  else if (c == "proof")
  {
    assert (argc == 2);

    proof_keys ks;
    map<string, proof_data> ps;
    timestamp now;

    for (string l; getline (cin, l); )
    {
      istringstream a (l);
      string cmd, n;
      a >> cmd >> n;

      if (cmd == "now")
        now = parse_time (n);
      else if (cmd == "seal")
      {
        string e, u, un, k;
        a >> e >> u >> un >> k;

        auth_proof p;
        p.title = title_id::iw4;
        p.expires = parse_time (e);
        p.user_id = stoull (u, nullptr, 16);
        p.username = un;
        p.key = parse_key (k);

        ps[n] = seal_proof (ks, p, now);
      }
      else if (cmd == "open")
      {
        optional<auth_proof> p (open_proof (ks, ps.at (n), now));

        if (p)
          cout << static_cast<uint32_t> (p->title) << ' '
               << format_time (p->expires) << ' '
               << hex << p->user_id << dec << ' '
               << p->username << ' '
               << format_hex (p->key.data (), p->key.size ()) << endl;
        else
          cout << "rejected" << endl;
      }
      else if (cmd == "slot")
        cout << +ps.at (n)[0] << endl;
      else if (cmd == "flip")
      {
        size_t o;
        a >> o;
        ps.at (n).at (o) ^= 0xff;
      }
      else if (cmd == "forget")
        ks = proof_keys ();
      else
        assert (false);
    }
  }
  else
    assert (false);
}
