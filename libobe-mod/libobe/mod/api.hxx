// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_MOD_API_HXX
#define LIBOBE_MOD_API_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

namespace obe
{
  // The dashboard API.
  //
  // The functions below query the server database (see storage.hxx) and
  // serialize the results as single-line JSON objects, for mod_obe to serve
  // under api/ (see mod-api.hxx).
  //
  // The times are Unix times in seconds and the sizes are in bytes. The user
  // ids, which do not fit the JavaScript numbers, are strings: "id" is the
  // decimal and "xuid" the hexadecimal one, as IW4x shows it. A missing time
  // (for example, when a user who is not online came online) is null.
  //
  // Throw odb::exception if the database fails and std::invalid_argument if
  // a query is invalid.

  // A page of the users the server has seen.
  //
  struct players_query
  {
    // Match the users by their id (decimal or, as "xuid", hexadecimal) or a
    // part of their name (regardless of the case). Empty matches everyone.
    //
    string search;

    // Only the users who are online.
    //
    bool online = false;

    // The order: name, first_seen, or last_seen, with a leading '-' for the
    // descending order.
    //
    string sort = "-last_seen";

    // The page, starting from 1, and the number of users per page.
    //
    uint64_t page = 1;
    uint64_t per_page = 50;
  };

  const uint64_t max_players_per_page = 100;

  // {"total":<n>,"page":<n>,"per_page":<n>,
  //  "items":[{"id":"<id>","xuid":"<xuid>","name":"<name>",
  //            "first_seen":<t>,"last_seen":<t>,"online_since":<t>},...]}
  //
  void
  serialize_players (ostream&, database&, const players_query&);

  // Everything about the user or nothing (returning false) if the server has
  // never seen them:
  //
  // {"id":...,"xuid":...,"name":...,"first_seen":...,"last_seen":...,
  //  "online_since":...,
  //  "activity":"<connection string>"|null,
  //  "friends":[{"id","xuid","name","mutual":<b>,"online_since"},...],
  //  "requests":{"incoming":[{"id","xuid","name"},...],"outgoing":[...]},
  //  "invites":[{"id","xuid","name"},...],
  //  "files":[{"id":"<id>","name","size","created","modified",
  //            "shared":<b>},...],
  //  "recordings":{"count":<n>,"size":<n>,
  //                "items":[{"id":"<id>","map","gametype","started","client",
  //                          "size","file","created"},...]}}
  //
  // Note that only the latest max_player_recordings recordings are listed.
  //
  bool
  serialize_player (ostream&, database&, uint64_t user);

  const size_t max_player_recordings = 100;

  // The metrics history over the period [from, to), combined into at most
  // max_points points (see metric_bucket):
  //
  // {"from":<t>,"to":<t>,"step":<s>,
  //  "samples":[{"time","players","connections","playing","sessions",
  //              "loop":{"busy","max","handler"}},...],
  //  "playlists":[{"time","playlist","players"},...]}
  //
  // The loop times are in microseconds (see metric_sample).
  //
  struct metrics_query
  {
    int64_t from;
    int64_t to;
    uint64_t max_points = 720;
  };

  const uint64_t max_metrics_points = 2000;

  void
  serialize_metrics (ostream&, database&, const metrics_query&);

  // The totals:
  //
  // {"players":{"known":<n>,"online":<n>},
  //  "recordings":{"count":<n>,"size":<n>}}
  //
  void
  serialize_summary (ostream&, database&);

  // Parse the decimal user id (as in "id"), returning nullopt if invalid.
  //
  optional<uint64_t>
  parse_user_id (const string&);
}

#endif // LIBOBE_MOD_API_HXX
