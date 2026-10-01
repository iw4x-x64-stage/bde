// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <fstream>
#include <sstream>
#include <iostream>
#include <stdexcept> // invalid_argument

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/email.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] [<domains> [<hosts> [<allowed>]]]
//
// Read the disposable domains, mail hosts, and allowed domains from the
// files, if specified, and then the commands from stdin, one per line,
// printing the result of each:
//
// parse <address>
//   Print the address as parsed (<local>@<domain>) or invalid.
//
// domain <domain>
//   Print the verdict on the domain by itself.
//
// hosts <domain> [<host>...]
//   Print the verdict on the domain with the mail hosts. A host of . is
//   the null one.
//
// The verdicts are deliverable, disposable-domain, disposable-host, and
// undeliverable. If unable to read a file, print the error and fail.
//
int
main (int argc, char* argv[])
try
{
  assert (argc <= 4);

  disposable_mail m;
  domain_set* sets[] = {&m.domains, &m.hosts, &m.allowed};

  for (int i (1); i != argc; ++i)
  {
    ifstream f (argv[i]);
    assert (f);
    *sets[i - 1] = read_domains (f, argv[i]);
  }

  auto print = [] (mail_verdict v)
  {
    switch (v)
    {
    case mail_verdict::deliverable:       cout << "deliverable"; break;
    case mail_verdict::disposable_domain: cout << "disposable-domain"; break;
    case mail_verdict::disposable_host:   cout << "disposable-host"; break;
    case mail_verdict::undeliverable:     cout << "undeliverable"; break;
    }

    cout << endl;
  };

  for (string l; getline (cin, l); )
  {
    istringstream is (l);

    string c, a;
    is >> c >> a;

    if (c == "parse")
    {
      if (optional<email_address> e = parse_email (a))
        cout << format_email (*e) << endl;
      else
        cout << "invalid" << endl;
    }
    else if (c == "domain")
      print (check_mail_domain (m, a));
    else if (c == "hosts")
    {
      strings hs;
      for (string h; is >> h; )
        hs.push_back (h == "." ? string () : h);

      print (check_mail_hosts (m, a, hs));
    }
    else
      assert (false);
  }
}
catch (const invalid_argument& e)
{
  cerr << "error: " << e.what () << endl;
  return 1;
}
