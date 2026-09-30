// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_MESSAGING_SERVICE_HXX
#define OBE_MESSAGING_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The messaging service.
  //
  // A player sends data (for example, a party invitation) to other
  // players, which receive it as custom push messages (see lobby.hxx) from
  // the sender. A message to a player that is not online is dropped.
  //
  // Since every recipient gets a copy of the message, messaging lends itself
  // to flooding, both the server and the recipients. So a message is also
  // dropped (but the sender is told it is sent all the same) if:
  //
  // - The sender exceeds the rate of message_interval with bursts of up to
  //   message_burst messages.
  //
  // - The recipient has more than max_push_backlog bytes yet to receive,
  //   since a recipient that reads too slowly would otherwise be
  //   disconnected over what others push to it.
  //
  // Also, a recipient listed several times only gets one copy.
  //
  // The reader is expected to be at the task id.
  //
  void
  handle_messaging (service_state&,
                    connection&,
                    buffer_reader&,
                    timestamp now);

  // The most recipients of a message, each of which gets a copy of it. The
  // rest are ignored.
  //
  const size_t max_message_recipients = 100;

  constexpr std::chrono::milliseconds message_interval {200};
  constexpr size_t                    message_burst = 20;

  const size_t max_push_backlog = 64 * 1024;
}

#endif // OBE_MESSAGING_SERVICE_HXX
