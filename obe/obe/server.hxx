// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_SERVER_HXX
#define OBE_SERVER_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

namespace obe
{
  // The status publication period, which is also the heartbeat by which the
  // readers of the status file tell that the server is running.
  //
  constexpr std::chrono::seconds status_period (1);

  // Run the server until it receives SIGINT or SIGTERM.
  //
  // The server publishes its status to the status file (which must be open
  // for publishing) when it starts, then every status period, and finally,
  // when it stops, with the process id cleared.
  //
  // The signals are received through a signal file descriptor, which
  // requires them to be blocked in every thread of the process. This
  // function blocks them in the calling thread (and leaves them blocked), so
  // it is enough to call it before any other threads are created. Otherwise,
  // they must be blocked in every thread beforehand.
  //
  // Throw std::system_error if unable to set up or wait for the events.
  //
  void
  run_server (status_file&, const string& version);
}

#endif // OBE_SERVER_HXX
