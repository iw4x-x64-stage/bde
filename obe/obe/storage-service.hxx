// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_STORAGE_SERVICE_HXX
#define OBE_STORAGE_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>

#include <obe/state.hxx>
#include <libobe/storage.hxx>
#include <libobe/database.hxx>
#include <obe/connection.hxx>

namespace obe
{
  // The storage service.
  //
  // The players store their files (for example, their stats) in the
  // database, each identified by its owner, title, and name. A file is
  // private to its owner (who is the only one to read or update it) unless
  // shared, which the client never asks for.
  //
  // The publisher files (for example, the playlists and the message of the
  // day) are the files in the title's subdirectory of the publisher files
  // directory (for example, publisher/2010/), which anyone can read.
  //
  // The reader is expected to be at the task id. Throw service_failure if
  // the database fails (after replying with service_not_available).
  //
  void
  handle_storage (service_state&, connection&, buffer_reader&, timestamp now);

  // The limits, beyond which the client could not make use of a file: it
  // only has room for 127 characters of the name and a larger file would not
  // fit into a message. A list is limited by the message size as well. And
  // the files a user may keep per title, well beyond the one or two the
  // game does (see store_user_file()).
  //
  const size_t max_file_name_size      = 127;
  const size_t max_user_file_size      = 50000;
  const size_t max_publisher_file_size = 64000;
  const size_t max_listed_files        = 256;
  const size_t max_user_files          = 32;

  // The data operations, which the handler is a (de)serializing shell
  // around. They throw odb::exception if the database fails.
  //
  // Store the user file, overwriting the one with the same name, if any, and
  // return its id.
  //
  lobby_error
  store_user_file (database&,
                   uint64_t owner,
                   title_id,
                   const string& name,
                   vector<uint8_t>&& data,
                   int64_t now,
                   uint64_t& id);

  // Update the data of the user file, which must belong to the user.
  //
  lobby_error
  update_user_file (database&,
                    uint64_t user,
                    title_id,
                    uint64_t id,
                    vector<uint8_t>&& data,
                    int64_t now);

  // Return the user's own file, or nullopt if there is no such file.
  //
  optional<user_file>
  load_user_file (database&, uint64_t user, title_id, uint64_t id);

  // List the owner's files the user may see (all if they are the user's own,
  // otherwise only the shared ones) created since the time, with the names
  // starting with the prefix, if specified.
  //
  vector<file_info>
  list_user_files (database&,
                   uint64_t user,
                   uint64_t owner,
                   title_id,
                   int64_t since,
                   size_t max,
                   const optional<string>& prefix);

  // The publisher file id, which is the 64-bit FNV-1a hash of the name with
  // the high bit set.
  //
  uint64_t
  publisher_file_id (const string& name) noexcept;

  // Return the title's publisher files, read from the directory if the
  // cache has none or has had them for publisher_refresh (see
  // publisher_cache). An operator's change thus shows within that time.
  //
  const publisher_snapshot&
  publisher_files_of (publisher_cache&,
                      const path& dir,
                      title_id,
                      steady_clock::time_point now);

  constexpr std::chrono::seconds publisher_refresh {10};

  // List the publisher files (which are in the name order) modified since
  // the time, with the names starting with the prefix, if specified.
  //
  vector<file_info>
  list_publisher_files (const publisher_snapshot&,
                        int64_t since,
                        size_t max,
                        const optional<string>& prefix);

  // Return the publisher file with its data, or nullopt if there is no such
  // file.
  //
  optional<pair<file_info, vector<uint8_t>>>
  load_publisher_file (const publisher_snapshot&, uint64_t id);
}

#endif // OBE_STORAGE_SERVICE_HXX
