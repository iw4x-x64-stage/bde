// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_LSG_SERVICE_HXX
#define OBE_LSG_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The lobby service gateway, which authenticates the lobby connection.
  //
  // Right after connecting, the client sends the title id and IV seed (both
  // as uint32) followed by the 128 bytes of the proof it has received from
  // the auth service (see auth-service.hxx). If the proof is authentic,
  // current, and for the same title, then the connection gets a session with
  // the user and key from the proof, and the service replies (encrypted
  // with that key) with the connection id.
  //
  // Otherwise, the service replies with the LSG error, marks the connection
  // as closing, and throws invalid_message.
  //
  // The reader is expected to be at the title id.
  //
  void
  handle_lsg (service_state&, connection&, buffer_reader&, timestamp now);
}

#endif // OBE_LSG_SERVICE_HXX
