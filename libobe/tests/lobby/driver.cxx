// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <string>
#include <cstdio> // snprintf()
#include <iostream>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/lobby.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Usage: argv[0] task <transaction> <error> <operation>
//        argv[0] connection <id>
//        argv[0] lsg-error <error>
//        argv[0] lsg-task <transaction>
//        argv[0] custom <recipient> <id> <time> <sender> <name> <data>
//
// Print in hex the task reply header, the connection id message, the LSG
// error message, the LSG task reply header, or the custom push message. The numbers are in decimal
// except for the connection id and the data, which are in hex.
//
int
main (int argc, char* argv[])
{
  assert (argc >= 2);

  string c (argv[1]);

  vector<uint8_t> m;
  buffer_writer w (m);

  if (c == "task")
  {
    assert (argc == 5);

    write_task_reply (w,
                      stoull (argv[2]),
                      static_cast<lobby_error> (stoul (argv[3])),
                      static_cast<uint8_t> (stoul (argv[4])));
  }
  else if (c == "connection")
  {
    assert (argc == 3);

    write_connection_id (w, stoull (argv[2], nullptr, 16));
  }
  else if (c == "custom")
  {
    assert (argc == 8);

    string h (argv[7]);
    vector<uint8_t> d;
    for (size_t i (0); i != h.size (); i += 2)
      d.push_back (
        static_cast<uint8_t> (stoul (h.substr (i, 2), nullptr, 16)));

    custom_message cm {stoull (argv[2]),
                       stoull (argv[3]),
                       static_cast<uint32_t> (stoul (argv[4])),
                       stoull (argv[5]),
                       argv[6],
                       d.data (),
                       d.size ()};

    write_custom_message (w, cm);
  }
  else if (c == "lsg-task")
  {
    assert (argc == 3);

    write_lsg_task_reply (w, stoull (argv[2]));
  }
  else if (c == "lsg-error")
  {
    assert (argc == 3);

    write_lsg_error (w, static_cast<lobby_error> (stoul (argv[2])));
  }
  else
    assert (false);

  w.flush ();

  for (uint8_t b: m)
  {
    char h[3];
    snprintf (h, sizeof (h), "%02x", b);
    cout << h;
  }

  cout << endl;
}
