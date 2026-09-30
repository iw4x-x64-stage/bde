// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_PERFORMANCE_SERVICE_HXX
#define OBE_PERFORMANCE_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The performance service.
  //
  // The client reports its performance counters (the report info task) and
  // the players of its game (the report players task), neither of which we
  // have a use for. So the reports are checked and acknowledged but
  // otherwise dropped.
  //
  // The reader is expected to be at the task id.
  //
  void
  handle_performance (service_state&, connection&, buffer_reader&);
}

#endif // OBE_PERFORMANCE_SERVICE_HXX
