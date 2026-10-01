// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_PRESENCE_HXX
#define OBE_PRESENCE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

namespace obe
{
  // Player presence.
  //
  // The users logged in to the lobby are recorded in the database (see
  // online_user) for the others to see, such as the dashboard. The server
  // records them as they log in and out, and forgets them all when it
  // starts (in case it did not stop cleanly) and stops.
  //
  // Throw odb::exception if the database fails.
  //
  void
  record_online (database&, uint64_t user, timestamp since);

  void
  record_offline (database&, uint64_t user);

  void
  forget_online (database&);
}

#endif // OBE_PRESENCE_HXX
