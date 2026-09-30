// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_MATCHMAKING_SERVICE_HXX
#define OBE_MATCHMAKING_SERVICE_HXX

#include <map>
#include <limits>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The matchmaking service.
  //
  // The hosts advertise their game sessions (create, update, and delete
  // them) and the players find the sessions to join. Each lobby connection
  // hosts at most one session, which goes away with the connection.
  //
  // The reader is expected to be at the task id.
  //
  void
  handle_matchmaking (service_state&, connection&, buffer_reader&);

  // The data operations, which the handler is a (de)serializing shell
  // around.
  //
  // Advertise the session hosted by the connection, replacing its previous
  // one, if any, and return the session with the id and key assigned.
  //
  const game_session&
  create_session (matchmaking_state&, uint64_t host, game_session);

  // Update the session hosted by the connection (keeping its id and key),
  // or create it if there is none.
  //
  const game_session&
  update_session (matchmaking_state&, uint64_t host, game_session);

  // Delete the session with the id if it is hosted by the connection,
  // returning true if it was.
  //
  bool
  delete_session (matchmaking_state&, uint64_t host, const array<uint8_t, 8>&);

  // Forget the session hosted by the connection, if any, when it closes.
  //
  void
  forget_host (matchmaking_state&, uint64_t host);

  // The search criteria. Each filter is either the value to match or
  // any_value.
  //
  constexpr int32_t any_value = std::numeric_limits<int32_t>::max ();

  struct session_query
  {
    int32_t           kind;
    int32_t           limit; // Unlimited if not positive.
    array<int32_t, 6> filters;
  };

  // The most sessions a search returns, which is how many the client has
  // room for.
  //
  const size_t max_found_sessions = 50;

  // Return the sessions matching the query that the searching connection
  // could join: not its own, for the same playlist (filter 1), protocol
  // (2), and playlist version (4), with enough room (5), and each from a
  // different address.
  //
  vector<const game_session*>
  find_sessions (const matchmaking_state&,
                 uint64_t searcher,
                 const session_query&);

  struct population
  {
    size_t players = 0;
    std::map<uint32_t, size_t> playlists; // Players by playlist.
  };

  // Count the players in the advertised sessions.
  //
  population
  count_population (const matchmaking_state&);
}

#endif // OBE_MATCHMAKING_SERVICE_HXX
