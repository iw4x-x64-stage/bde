// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_STATUS_REPORT_HXX
#define LIBOBE_MOD_STATUS_REPORT_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/status.hxx>

namespace obe
{
  // How long the server may go without publishing its status before it is
  // considered gone. This is a few status periods, which tolerates the
  // server not being scheduled for a while.
  //
  constexpr duration status_timeout (status_period * 3);

  // Return true if according to the status the server is running at the
  // specified time, that is, it has not stopped and its heartbeat is
  // current.
  //
  bool
  status_online (const status&, timestamp now) noexcept;

  // Serialize the status report, which is what the dashboard shows, as a
  // single-line JSON object. The times are in seconds, the start and update
  // times since the UNIX epoch, except for the loop load, which is in
  // microseconds over the last status period (see status for details).
  //
  // If the server is running:
  //
  // {"online":true,"version":"<v>","started":<t>,"uptime":<t>,
  //  "players":<n>,"connections":<n>,
  //  "loop":{"busy":<t>,"max":<t>,"handler":<t>}}
  //
  // If the server has stopped or its heartbeat is stale:
  //
  // {"online":false,"version":"<v>","updated":<t>}
  //
  // If there is no status (for example, the server has never run):
  //
  // {"online":false}
  //
  void
  serialize_status_report (ostream&, const optional<status>&, timestamp now);
}

#endif // LIBOBE_MOD_STATUS_REPORT_HXX
