// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_STORAGE_HXX
#define LIBOBE_STORAGE_HXX

#include <string>
#include <vector>
#include <cstdint>

#include <odb/core.hxx>

// The persistent data (see database.hxx).
//
// The object model is versioned so that the database schema can be migrated
// from one version to the next (see Chapter 13, "Database Schema Evolution"
// in the ODB manual), with the ODB compiler tracking the changes in the
// storage.xml changelog, which must be kept along with this file.
//
// Note that the ODB compiler parses this file as C++17 and so it should only
// include what it needs.
//
#pragma db model version(1, 1)

namespace obe
{
  // A file a user stores (see obe/storage-service.hxx).
  //
  // The file is identified by its owner, title, and name, and storing a file
  // under the same name overwrites it.
  //
  #pragma db object table("user_file")
  struct user_file
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint64_t owner;
    std::uint32_t title;
    std::string   name;

    // Unix times.
    //
    std::int64_t created;
    std::int64_t modified;

    // Whether the other users may see the file.
    //
    bool shared;

    #pragma db type("BLOB")
    std::vector<unsigned char> data;

    #pragma db index("user_file_owner_title_name_i") \
      unique members(owner, title, name)
  };

  // A user file without its data.
  //
  #pragma db view object(user_file)
  struct user_file_info
  {
    std::uint64_t id;
    std::uint64_t owner;
    std::string   name;
    std::int64_t  created;
    std::int64_t  modified;
    bool          shared;

    #pragma db column("length(" + user_file::data + ")")
    std::uint64_t size;
  };

  // The social graph (see obe/social-service.hxx).
  //
  // A user the auth service has seen, with the name they last used and
  // when it first and last saw them (Unix times).
  //
  #pragma db object table("known_user")
  struct known_user
  {
    #pragma db id
    std::uint64_t user_id;

    // The names are compared regardless of the (ASCII) case.
    //
    #pragma db type("TEXT COLLATE NOCASE")
    std::string username;

    std::int64_t seen_at;
    std::int64_t first_seen;

    #pragma db index("known_user_username_i") member(username)
    #pragma db index("known_user_seen_at_i") member(seen_at)
    #pragma db index("known_user_first_seen_i") member(first_seen)
  };

  // A player account (see account.hxx), which owns the user id it is given
  // when it is created, with the email address and the username (both
  // compared regardless of the ASCII case) and the password hash (in the
  // PHC string format, see password.hxx). The times are Unix.
  //
  #pragma db object table("account")
  struct account
  {
    #pragma db id
    std::uint64_t user_id;

    #pragma db type("TEXT COLLATE NOCASE")
    std::string email;

    #pragma db type("TEXT COLLATE NOCASE")
    std::string username;

    std::string password;

    std::int64_t created;
    std::int64_t password_changed;
    std::int64_t last_login; // 0 if never.

    #pragma db index("account_email_i") unique member(email)
    #pragma db index("account_username_i") unique member(username)
  };

  // A session of an account on a device, which the client keeps signed in
  // with its token, identified by the SHA-256 hash of the token (in hex).
  //
  #pragma db object table("account_session")
  struct account_session
  {
    #pragma db id
    std::string token_hash;

    std::uint64_t user_id;

    std::int64_t created;
    std::int64_t used;
    std::int64_t expires;

    // The client's IP address and user agent when signing in.
    //
    std::string address;
    std::string agent;

    #pragma db index("account_session_user_i") member(user_id)
    #pragma db index("account_session_expires_i") member(expires)
  };

  // A code sent to an email address to prove that it is theirs: for a
  // sign-up, which also holds the username and password hash of the account
  // to create once the code is entered, or for a password reset. The code is
  // identified by its SHA-256 hash (in hex).
  //
  #pragma db object table("email_code")
  struct email_code
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint8_t purpose; // See code_purpose in account.hxx.

    #pragma db type("TEXT COLLATE NOCASE")
    std::string email;

    std::string code_hash;

    // For a sign-up (the username compared regardless of the case, as the
    // account's).
    //
    #pragma db type("TEXT COLLATE NOCASE")
    std::string username;

    std::string password;

    std::int64_t  created;
    std::int64_t  expires;
    std::uint32_t attempts; // Wrong codes entered.

    #pragma db index("email_code_email_purpose_i") \
      unique members(email, purpose)
    #pragma db index("email_code_expires_i") member(expires)
  };

  // A mail waiting to be handed over for delivery (see obe/mail.hxx), to be
  // tried again at the time (Unix) if the previous attempt failed.
  //
  #pragma db object table("outgoing_mail")
  struct outgoing_mail
  {
    #pragma db id auto
    std::uint64_t id;

    std::string recipient;
    std::string subject;
    std::string body;

    std::int64_t  created;
    std::uint32_t attempts;
    std::int64_t  next_attempt;

    #pragma db index("outgoing_mail_next_attempt_i") member(next_attempt)
  };

  // A friendship, which is recorded both ways once a request is accepted.
  //
  #pragma db object table("friendship")
  struct friendship
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint64_t user_id;
    std::uint64_t friend_id;
    std::int64_t  created_at;

    #pragma db index("friendship_user_friend_i") \
      unique members(user_id, friend_id)
  };

  // A friend request that is yet to be accepted.
  //
  #pragma db object table("friend_request")
  struct friend_request
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint64_t from_id;
    std::uint64_t to_id;
    std::int64_t  created_at;

    #pragma db index("friend_request_from_to_i") unique members(from_id, to_id)
    #pragma db index("friend_request_to_i") member(to_id)
  };

  // The session a user hosts (or is in), as the connection string that
  // others use to join it.
  //
  #pragma db object table("activity")
  struct activity
  {
    #pragma db id
    std::uint64_t user_id;

    std::string  connection;
    std::int64_t updated_at;
  };

  // An invitation to join a session that is yet to be picked up.
  //
  #pragma db object table("invite")
  struct invite
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint64_t to_id;
    std::uint64_t from_id;
    std::string   connection;
    std::int64_t  created_at;

    #pragma db index("invite_to_from_i") unique members(to_id, from_id)
  };

  // A user who is online, that is, logged in to the lobby, since when (Unix
  // time). The server records the users as they log in and out, and forgets
  // them all when it starts or stops.
  //
  #pragma db object table("online_user")
  struct online_user
  {
    #pragma db id
    std::uint64_t user_id;

    std::int64_t since;
  };

  // A match recording a user uploaded (see obe/recording-service.hxx), with
  // the match details from the upload, the size, and the name of the file in
  // the recordings directory.
  //
  #pragma db object table("recording")
  struct recording
  {
    #pragma db id auto
    std::uint64_t id;

    std::uint64_t user_id;
    std::string   map;
    std::string   gametype;
    std::int64_t  started;     // Unix time.
    std::string   client;
    std::uint64_t size;        // Bytes, compressed.
    std::string   file;
    std::int64_t  created_at;  // Unix time.

    #pragma db index("recording_user_i") member(user_id)
    #pragma db index("recording_created_at_i") member(created_at)
  };

  // The server metrics over a period (see obe/metrics.hxx), which starts at
  // the time (Unix) that identifies it. The players and connections are the
  // most there were at any time, the event loop busy time is the average per
  // second, and the longest batch and event are the longest of all.
  //
  #pragma db object table("metric_sample")
  struct metric_sample
  {
    #pragma db id
    std::int64_t time;

    std::uint32_t players;
    std::uint32_t connections;
    std::uint32_t playing;      // In the advertised sessions.
    std::uint32_t sessions;     // Advertised.

    // Microseconds.
    //
    std::int64_t loop_busy;
    std::int64_t loop_max;
    std::int64_t handler_max;
  };

  // The most players there were in a playlist over a metrics period.
  //
  #pragma db object table("playlist_sample")
  struct playlist_sample
  {
    #pragma db id auto
    std::uint64_t id;

    std::int64_t  time;
    std::uint32_t playlist;
    std::uint32_t players;

    #pragma db index("playlist_sample_time_i") member(time)
  };

  // A user with whether they are online (and since when, otherwise 0).
  //
  #pragma db view object(known_user) \
    object(online_user: known_user::user_id == online_user::user_id)
  struct player_view
  {
    #pragma db column(known_user::user_id)
    std::uint64_t id;

    #pragma db column(known_user::username)
    std::string name;

    #pragma db column(known_user::first_seen)
    std::int64_t first_seen;

    #pragma db column(known_user::seen_at)
    std::int64_t last_seen;

    #pragma db column("COALESCE(" + online_user::since + ", 0)")
    std::int64_t online_since;
  };

  // The number of users (matching a query of player_view).
  //
  #pragma db view object(known_user) \
    object(online_user: known_user::user_id == online_user::user_id)
  struct player_count
  {
    #pragma db column("count(" + known_user::user_id + ")")
    std::uint64_t count;
  };

  // The number of users online.
  //
  #pragma db view object(online_user)
  struct online_count
  {
    #pragma db column("count(" + online_user::user_id + ")")
    std::uint64_t count;
  };

  // The number and total size of the recordings (matching a query).
  //
  #pragma db view object(recording)
  struct recording_stats
  {
    #pragma db column("count(" + recording::id + ")")
    std::uint64_t count;

    #pragma db column("COALESCE(SUM(" + recording::size + "), 0)")
    std::uint64_t size;
  };

  // The metrics over periods that are multiples of the recorded ones (chosen
  // when querying, by grouping the samples on their time divided by the
  // period), combined like the metric samples (see metric_sample). The time
  // is of the earliest sample in the period.
  //
  #pragma db view object(metric_sample)
  struct metric_bucket
  {
    #pragma db column("MIN(" + metric_sample::time + ")")
    std::int64_t time;

    #pragma db column("MAX(" + metric_sample::players + ")")
    std::uint32_t players;

    #pragma db column("MAX(" + metric_sample::connections + ")")
    std::uint32_t connections;

    #pragma db column("MAX(" + metric_sample::playing + ")")
    std::uint32_t playing;

    #pragma db column("MAX(" + metric_sample::sessions + ")")
    std::uint32_t sessions;

    #pragma db column("CAST(AVG(" + metric_sample::loop_busy + ") AS INTEGER)")
    std::int64_t loop_busy;

    #pragma db column("MAX(" + metric_sample::loop_max + ")")
    std::int64_t loop_max;

    #pragma db column("MAX(" + metric_sample::handler_max + ")")
    std::int64_t handler_max;
  };

  // The most players in each playlist over periods chosen when querying
  // (see metric_bucket).
  //
  #pragma db view object(playlist_sample)
  struct playlist_bucket
  {
    #pragma db column("MIN(" + playlist_sample::time + ")")
    std::int64_t time;

    #pragma db column(playlist_sample::playlist)
    std::uint32_t playlist;

    #pragma db column("MAX(" + playlist_sample::players + ")")
    std::uint32_t players;
  };

  // A user's friend, with their name (if known) and whether they have
  // befriended the user back.
  //
  #pragma db view object(friendship)                                   \
    object(known_user: friendship::friend_id == known_user::user_id)   \
    object(friendship = back: back::user_id == friendship::friend_id && \
                              back::friend_id == friendship::user_id)
  struct friend_view
  {
    #pragma db column(friendship::friend_id)
    std::uint64_t id;

    #pragma db column("COALESCE(" + known_user::username + ", '')")
    std::string name;

    #pragma db column("(" + back::id + " IS NOT NULL)")
    bool mutual;
  };

  // Who a user has requested, and who has requested the user, with their
  // names (if known).
  //
  #pragma db view object(friend_request) \
    object(known_user: friend_request::to_id == known_user::user_id)
  struct requestee_view
  {
    #pragma db column(friend_request::to_id)
    std::uint64_t id;

    #pragma db column("COALESCE(" + known_user::username + ", '')")
    std::string name;
  };

  #pragma db view object(friend_request) \
    object(known_user: friend_request::from_id == known_user::user_id)
  struct requester_view
  {
    #pragma db column(friend_request::from_id)
    std::uint64_t id;

    #pragma db column("COALESCE(" + known_user::username + ", '')")
    std::string name;
  };

  // An invitation with the name of who sent it (if known).
  //
  #pragma db view object(invite) \
    object(known_user: invite::from_id == known_user::user_id)
  struct invite_view
  {
    #pragma db column(invite::from_id)
    std::uint64_t from;

    #pragma db column("COALESCE(" + known_user::username + ", '')")
    std::string name;

    #pragma db column(invite::connection)
    std::string connection;
  };
}

#endif // LIBOBE_STORAGE_HXX
