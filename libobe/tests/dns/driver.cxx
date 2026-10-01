// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/dns.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] parse <response>
//        argv[0] lookup <domain>
//
// Print the MX records of the DNS response (in hex), one per line, with
// the null one as ., or invalid if the response is malformed. Or look up
// the domain's mail exchangers and print the status followed by the hosts,
// one per line (which requires the network and so is not tested here).
//
int
main (int argc, char* argv[])
{
  assert (argc == 3);
  string c (argv[1]);

  if (c == "parse")
  {
    string h (argv[2]);
    assert (h.size () % 2 == 0);

    vector<uint8_t> m;
    for (size_t i (0); i != h.size (); i += 2)
      m.push_back (static_cast<uint8_t> (stoul (h.substr (i, 2), nullptr,
                                                16)));

    if (optional<strings> r = parse_mx_response (m.data (), m.size ()))
    {
      for (const string& x: *r)
        cout << (x.empty () ? "." : x) << endl;
    }
    else
      cout << "invalid" << endl;
  }
  else if (c == "lookup")
  {
    mx_lookup r (lookup_mx (argv[2]));

    switch (r.status)
    {
    case dns_status::found:     cout << "found"; break;
    case dns_status::no_domain: cout << "no-domain"; break;
    case dns_status::no_data:   cout << "no-data"; break;
    case dns_status::failure:   cout << "failure"; break;
    }

    cout << endl;

    for (const string& x: r.hosts)
      cout << (x.empty () ? "." : x) << endl;
  }
  else
    assert (false);
}
