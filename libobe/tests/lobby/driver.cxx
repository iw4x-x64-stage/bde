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
//
// Print in hex the task reply header, the connection id message, or the
// LSG error message. The numbers are in decimal except for the id, which is
// in hex.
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
