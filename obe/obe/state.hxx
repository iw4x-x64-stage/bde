// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_STATE_HXX
#define OBE_STATE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <map>
#include <unordered_map>

#include <libobe/auth.hxx>

namespace obe
{
  // A game session advertised by its host through the matchmaking service
  // (see matchmaking-service.hxx).
  //
  struct game_session
  {
    array<uint8_t, 37> address; // The host address, serialized.
    array<uint8_t, 8>  id;      // Assigned by us.
    array<uint8_t, 16> key;     // Assigned by us.

    int32_t free_public_slots;
    int32_t used_public_slots;
    int32_t free_private_slots;
    int32_t used_private_slots;

    // The title-specific data. For IW4 it contains, among other things,
    // the playlist (1), playlist version (2), and protocol (4).
    //
    array<int32_t, 9> title_data;
  };

  struct matchmaking_state
  {
    // The advertised sessions by the connection ids of their hosts (each
    // connection hosts at most one) and the host connection ids by the
    // session ids.
    //
    std::unordered_map<uint64_t, game_session> sessions;
    std::unordered_map<uint64_t, uint64_t>     hosts;
  };

  // The state of the services.
  //
  // This is plain data owned by the server loop, which is the only one to
  // access it (and so there is no locking).
  //
  struct service_state
  {
    // The keys the proofs are sealed with (see auth.hxx).
    //
    proof_keys proofs;

    // The ids to give to the next lobby session and task reply.
    //
    uint64_t next_connection_id = 1;
    uint64_t next_transaction_id = 1;

    // The number of authenticated lobby connections.
    //
    size_t online = 0;

    matchmaking_state matchmaking;
  };
}

#endif // OBE_STATE_HXX
