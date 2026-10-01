// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_DATABASE_HXX
#define LIBOBE_DATABASE_HXX

#include <odb/sqlite/database.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // The database, which is an SQLite file with the persistent data (see
  // storage.hxx).
  //
  // The server writes it from its loop, over a single connection, with the
  // transactions kept short. Note that SQLite writes are synchronous and so
  // each one briefly blocks the loop; see obe/storage-service.hxx for the
  // sizes involved. Others (such as the dashboard module) only read it,
  // which in the write-ahead log mode neither blocks nor waits for the
  // server.
  //
  using database = odb::sqlite::database;

  // Open the database file for the server, creating it if it does not
  // exist, and bring its schema up to date, creating or migrating it as
  // necessary.
  //
  // Throw odb::exception if unable to.
  //
  LIBOBE_SYMEXPORT unique_ptr<database>
  open_database (const path&);

  // Open the database file for reading only, possibly from several threads
  // at once (for example, by the dashboard module, see mod_obe), while the
  // server writes it.
  //
  // Note that in the write-ahead log mode the reader needs to be able to
  // read (but not write) the -wal and -shm files next to the database, which
  // the server keeps while it runs.
  //
  // Throw odb::exception if unable to and std::runtime_error if the schema
  // version of the database is not the one of this library (for example,
  // because the server has been upgraded and has migrated it).
  //
  LIBOBE_SYMEXPORT shared_ptr<database>
  open_database_readonly (const path&);

  // Open the access control database file (see access.hxx), possibly from
  // several threads and processes at once (for example, by the dashboard
  // module, which writes it as administrators log in), creating it if it
  // does not exist and bringing its schema up to date.
  //
  // The file holds the password hashes and so it is created readable and
  // writable by its owner only (and SQLite gives the -wal and -shm files
  // next to it the same permissions). Note that this means it should be
  // created by the user the web server runs as.
  //
  // Throw odb::exception if unable to open or migrate the database and
  // std::system_error if unable to create the file.
  //
  LIBOBE_SYMEXPORT shared_ptr<database>
  open_access_database (const path&);

  // Escape the LIKE pattern special characters (%, _, and \\) with
  // backslashes, for the pattern to be matched with ESCAPE '\\'.
  //
  LIBOBE_SYMEXPORT string
  escape_like (const string&);
}

#endif // LIBOBE_DATABASE_HXX
