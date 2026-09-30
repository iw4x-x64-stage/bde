// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_DATABASE_HXX
#define OBE_DATABASE_HXX

#include <odb/sqlite/database.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

namespace obe
{
  // The database, which is an SQLite file with the persistent data (see
  // storage.hxx).
  //
  // The database is only used from the server loop, over a single
  // connection, with the transactions kept short. Note that SQLite writes
  // are synchronous and so each one briefly blocks the loop; see
  // storage-service.hxx for the sizes involved.
  //
  using database = odb::sqlite::database;

  // Open the database file, creating it if it does not exist, and bring its
  // schema up to date, creating or migrating it as necessary.
  //
  // Throw odb::exception if unable to.
  //
  unique_ptr<database>
  open_database (const path&);

  // Escape the LIKE pattern special characters (%, _, and \\) with
  // backslashes, for the pattern to be matched with ESCAPE '\\'.
  //
  string
  escape_like (const string&);
}

#endif // OBE_DATABASE_HXX
