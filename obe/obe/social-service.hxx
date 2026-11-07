// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_SOCIAL_SERVICE_HXX
#define OBE_SOCIAL_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>
#include <obe/throttle.hxx>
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
  // and the requests, acceptances, removals, searches, joins, and
  // invitations (POST /iw4x/friends/{request,accept,remove,search,join,
  // invite}), the name a user declares (PUT /iw4x/users/<who>), and the
  // singleplayer co-op sessions: a host advertises its session (PUT and
  // DELETE /iw4x/activity/<who>) and a guest searches them (GET
  // /iw4x/coop/sessions).
  //
  // Note that IW4x identifies the players by what they claim to be (the
  // /iw4x/ interface names the user in the request body), which is all
  // there is to go on. The activities and invitations are therefore bounded
  // rather than authenticated: the session string and the number of people
  // invited at once are capped at what the game sends, a sender has at most
  // so many invitations waiting, the rows expire (see prune_social_state()),
  // and the Xbox POSTs are throttled per client address (see
  // social_post_policy). Everything the game does fits comfortably within
  // these limits, so it never sees them; a flood of forged requests does.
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

  // Expire the invitations nobody picked up and the activities nobody
  // updated, and forget the throttling windows that have ended. Call it
  // periodically (every minute is plenty).
  //
  void
  prune_social_state (service_state&, int64_t now);

  // The limits: the longest the long-poll waits, how long a user who stops
  // asking is considered online, and how many players a search finds.
  //
  constexpr std::chrono::seconds social_max_wait   {30};
  constexpr std::chrono::seconds social_online_for {45};
  const size_t                   social_max_found = 64;

  // The bounds on what the Xbox activity and invitation requests store.
  //
  // A session string as the game writes it (the serialized address, the
  // host's xuid, the security id and key, and the executable name, as JSON)
  // is some 250 bytes. A lobby holds 18 players, so an invitation to more
  // is not the game's; the users beyond are ignored. An invitation is to a
  // game that is on now, and a recipient who is online picks it up within
  // the long-poll's wait, so one that waited for minutes is to nobody. An
  // activity is a session; the game replaces or deletes it when the player
  // moves on and the sessions do not last for days, so one untouched for a
  // day is a leftover (say, of a crash).
  //
  const size_t                   social_max_connection = 1024;
  const size_t                   social_max_name       = 63;
  const size_t                   social_max_map        = 63;
  const size_t                   social_max_invited    = 18;
  const size_t                   social_max_invites    = 64; // Per sender.
  constexpr std::chrono::seconds social_invite_for     {300};
  constexpr std::chrono::seconds social_activity_for   {86400};

  // How long a co-op session lives without its host refreshing it. The
  // client refreshes every 30 seconds, so three missed refreshes mean the
  // host is gone.
  //
  constexpr std::chrono::seconds social_coop_for {90};

  // The most co-op sessions a search returns.
  //
  const size_t social_coop_max_found = 100;

  // How long a friend request waits to be accepted before it is forgotten
  // (the requester may ask again). A request costs its sender nothing and
  // the recipient need never answer, so left alone the unanswered ones
  // would pile up without end.
  //
  constexpr std::chrono::seconds social_request_for {30 * 86400};

  // How many Xbox POSTs (activities and invitations) a client address may
  // make in a window. A player makes a few a minute at most, and even a
  // household behind one address stays well within.
  //
  const throttle_policy social_post_policy {60, 300};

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
