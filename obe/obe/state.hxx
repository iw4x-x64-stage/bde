// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_STATE_HXX
#define OBE_STATE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <map>
#include <set>
#include <unordered_map>

#include <libobe/auth.hxx>

#include <libobe/database.hxx>
#include <obe/mail.hxx>
#include <obe/account-service.hxx>
#include <obe/connection.hxx>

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

  // A deferred HTTP response: the social state of the user, which is sent
  // once it changes or the deadline passes (see social-service.hxx).
  //
  struct social_waiter
  {
    connection*              c;
    uint64_t                 user;
    uint64_t                 since;      // Revision the client has.
    steady_clock::time_point deadline;
    bool                     keep_alive;
  };

  // A singleplayer co-op session its host advertises through the IW4x
  // platform interface (see PUT /iw4x/activity/<host> in
  // social-service.hxx). The strings are what the client sent, within the
  // limits the service checks.
  //
  struct coop_session
  {
    string  name;
    string  connection;
    string  map;
    string  join;       // public, friends, or invite.
    uint8_t difficulty; // 0 to 3.
    uint8_t players;
    uint8_t max_players;
    int64_t refreshed;  // Unix time of the last PUT.
  };

  struct social_state
  {
    // Each user's social state revision, which changes whenever anything
    // they see does (their friends, requests, and invitations, and their
    // friends' presence and activity). A revision that has never changed
    // is the epoch, which is different for every run so that a client
    // never mistakes a revision of a previous one for current.
    //
    uint64_t epoch = 0;
    std::unordered_map<uint64_t, uint64_t> revisions;

    // When each user was last seen asking about their social state, which
    // is how we tell they are online.
    //
    std::unordered_map<uint64_t, steady_clock::time_point> seen;

    vector<social_waiter> waiters;

    // Whether any revision changed since the waiters were last checked.
    //
    bool bumped = false;

    // The co-op sessions by the xuid of their host. They are not persisted
    // (a restart loses them, as the hosts refresh them within the
    // heartbeat) and a session whose host stopped refreshing is dropped
    // when it is read (see social_coop_for).
    //
    std::unordered_map<uint64_t, coop_session> coop;

    // The Xbox POSTs per client address (see social_post_policy).
    //
    throttle_table throttles;
  };

  struct worker_pool; // See worker.hxx.

  // A deferred HTTP response that waits for work done off the loop (see
  // defer()).
  //
  struct deferred_reply
  {
    connection* c;
    bool        keep_alive;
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

  // A file's metadata as the storage service's client sees it (without the
  // data; see storage-service.hxx).
  //
  struct file_info
  {
    uint64_t id;
    uint64_t owner;    // 0 for a publisher file.
    string   name;
    int64_t  created;  // Unix times.
    int64_t  modified;
    bool     shared;
    uint64_t size;
  };

  // A title's publisher files as last read from their directory (in the
  // name order), and when. Every client asks for the same few files (the
  // playlists, the message of the day), so they are read once and served
  // from here for a while (see publisher_files_of()) rather than the
  // directory listed and the files read for each of them.
  //
  struct publisher_file
  {
    file_info       info;
    vector<uint8_t> data;
  };

  struct publisher_snapshot
  {
    steady_clock::time_point read;
    vector<publisher_file>   files;

    // The files too large to serve, warned about once (see
    // max_publisher_file_size).
    //
    std::set<string> oversized;
  };

  using publisher_cache = std::map<title_id, publisher_snapshot>;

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

    // The authenticated users by their ids, each with its latest lobby
    // connection (a reconnecting client may still have the previous one
    // open for a while). The number of users is the number of players
    // online.
    //
    std::unordered_map<uint64_t, connection*> users;

    // The connections that got output while handling another connection's
    // event (for example, a message pushed to them), for the server to send
    // once it is done handling it.
    //
    vector<connection*> woken;

    // The id to give to the next pushed message.
    //
    uint64_t next_message_id = 1;

    matchmaking_state matchmaking;
    social_state      social;

    // The storage service database, the directory with the publisher files
    // and the publisher files as last read from it (see
    // storage-service.hxx).
    //
    database*       db = nullptr;
    path            publisher_files;
    publisher_cache publisher;

    // The directory to store the recordings in and the room the recordings
    // being received have spoken for (see recording-service.hxx).
    //
    path     recordings;
    uint64_t recordings_reserved = 0;

    // The port the bandwidth test datagrams are sent to (see
    // bandwidth-service.hxx).
    //
    uint16_t bandwidth_port = 0;

    // The pool doing the work off the loop (see worker.hxx) and the
    // responses waiting for it, by their ids (see defer()).
    //
    worker_pool* workers = nullptr;

    std::unordered_map<uint64_t, deferred_reply> replies;
    uint64_t next_reply_id = 1;

    // The mail delivery (see mail.hxx).
    //
    mail_state mail;

    // The player accounts (see account-service.hxx).
    //
    account_state accounts;
  };
}

#endif // OBE_STATE_HXX
