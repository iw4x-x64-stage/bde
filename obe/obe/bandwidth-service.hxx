// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_BANDWIDTH_SERVICE_HXX
#define OBE_BANDWIDTH_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The bandwidth test service.
  //
  // The client asks to start a test, to which we reply with its parameters:
  // how many datagrams of what size it should send over what time to the
  // bandwidth port. The client then measures how fast it sent them and
  // finalizes the test. The datagrams only need to arrive, so the server
  // drops them.
  //
  // Unlike the other services, the requests are in the byte mode (and not
  // type-checked) and the start is replied to with the LSG task reply.
  //
  // The reader is expected to be at the task id.
  //
  void
  handle_bandwidth (service_state&, connection&, buffer_reader&);

  // The test parameters.
  //
  const uint32_t bandwidth_packet_size  = 1024;
  const uint32_t bandwidth_packet_count = 400;
  const uint32_t bandwidth_duration     = 2000; // Milliseconds.
}

#endif // OBE_BANDWIDTH_SERVICE_HXX
