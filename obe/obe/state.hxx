// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_STATE_HXX
#define OBE_STATE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auth.hxx>

namespace obe
{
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
  };
}

#endif // OBE_STATE_HXX
