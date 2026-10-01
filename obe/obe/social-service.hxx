// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_SOCIAL_SERVICE_HXX
#define OBE_SOCIAL_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>
#include <libobe/storage.hxx>
#include <libobe/database.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The social service.
  //
  // The players befriend each other, see which of their friends are online
  // and in a game, and invite them to (or follow them into) theirs. It
  // serves two HTTP interfaces over the same social graph:
  //
  // The Xbox services the game itself calls, which IW4x forwards to us: the
  // friends list (GET /users/xuid(<id>)/people), the session a player is in
  // (PUT, POST, and DELETE /titles/<title>/users/xuid(<id>)/activities), and
  // the invitations to it (POST /titles/<title>/invites).
  //
  // The IW4x social interface of the client's friends menu (under /iw4x/):
  // the social state (friends with their presence, requests, and
  // invitations), which the client long-polls (GET /iw4x/social/<who>), the
  // friends and invitations (GET /iw4x/friends/<who> and /iw4x/invites/<who>),
  // and the requests, acceptances, removals, searches, and joins (POST
  // /iw4x/friends/{request,accept,remove,search,join}).
  //
  // Note that IW4x identifies the players by what they claim to be (the
  // /iw4x/ interface names the user in the request body), which is all
  // there is to go on.
  //
  // Return nullopt if the response is deferred (the long-poll), in which
  // case the connection is marked as waiting until the response is sent
  // (see answer_social_waiters()), or the response otherwise. The path is
  // expected to be under one of the above.
  //
  optional<http_response>
  handle_social (service_state&,
                 connection&,
                 const http_request&,
                 string_view path,
                 timestamp now);

  // Return true if the path is the social service's.
  //
  bool
  social_path (string_view) noexcept;

  // Answer the waiters whose social state has changed or whose deadline has
  // passed, appending the responses to their connections (and noting them
  // as woken). Also forget the users not seen for long enough (at most
  // every second is plenty).
  //
  void
  answer_social_waiters (service_state&, steady_clock::time_point now);

  // Forget the waiter of the connection that is closing, if any.
  //
  void
  forget_social_waiter (service_state&, const connection&);

  // Note the user that has authenticated, under the name they now use.
  //
  void
  note_user (service_state&, uint64_t user, const string& name, timestamp);

  // The limits: the longest the long-poll waits, how long a user who stops
  // asking is considered online, and how many players a search finds.
  //
  constexpr std::chrono::seconds social_max_wait   {30};
  constexpr std::chrono::seconds social_online_for {45};
  const size_t                   social_max_found = 64;

  // A user's friend, requester, or requestee, with their name and whether
  // they are friends both ways.
  //
  struct social_person
  {
    uint64_t id;
    string   name;
    bool     mutual;
  };

  // An invitation with the name of who sent it.
  //
  struct social_invite
  {
    uint64_t from;
    string   name;
    string   connection;
  };

  // The data operations (which are exposed for testing).
  //
  vector<social_person>
  list_friends (database&, uint64_t user);

  vector<social_person>
  incoming_requests (database&, uint64_t user);

  vector<social_person>
  outgoing_requests (database&, uint64_t user);

  vector<social_person>
  search_users (database&, const string& name);

  // Return the users with the name (regardless of the case), the most
  // recently seen first.
  //
  vector<uint64_t>
  lookup_users (database&, const string& name);

  optional<string>
  activity_of (database&, uint64_t user);

  // Return the revision of the user's social state.
  //
  uint64_t
  social_revision (const social_state&, uint64_t user);
}

#endif // OBE_SOCIAL_SERVICE_HXX
