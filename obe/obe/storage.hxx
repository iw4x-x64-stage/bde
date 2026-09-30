// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_STORAGE_HXX
#define OBE_STORAGE_HXX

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
  // A file a user stores (see storage-service.hxx).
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
}

#endif // OBE_STORAGE_HXX
