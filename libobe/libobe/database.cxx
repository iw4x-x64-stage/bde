// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/database.hxx>

#include <odb/transaction.hxx>
#include <odb/schema-catalog.hxx>

#include <odb/sqlite/connection.hxx>
#include <odb/sqlite/connection-factory.hxx>

#include <stdexcept> // runtime_error

using namespace std;

namespace obe
{
  unique_ptr<database>
  open_database (const path& p)
  {
    // One connection is all the single-threaded server needs, and it keeps
    // the per-connection settings below in effect.
    //
    unique_ptr<database> r (
      new database (p.string (),
                    SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                    [] (odb::sqlite::connection& c)
                    {
                      // Write ahead so that a reader never waits for a
                      // writer, and only sync at checkpoints, which is
                      // durable enough for what we store.
                      //
                      c.execute ("PRAGMA journal_mode = WAL");
                      c.execute ("PRAGMA synchronous = NORMAL");
                      c.execute ("PRAGMA foreign_keys = ON");

                      // Wait for another process (for example, a backup)
                      // that holds the lock rather than fail right away.
                      //
                      c.busy_timeout (1000);
                    },
                    "",
                    make_unique<odb::sqlite::single_connection_factory> ()));

    odb::transaction t (r->begin ());
    odb::schema_catalog::migrate (*r);
    t.commit ();

    return r;
  }

  shared_ptr<database>
  open_database_readonly (const path& p)
  {
    // A connection per thread that needs one (kept for reuse).
    //
    shared_ptr<database> r (
      make_shared<database> (
        p.string (),
        SQLITE_OPEN_READONLY,
        [] (odb::sqlite::connection& c)
        {
          // In case the read-only open is ever relaxed.
          //
          c.execute ("PRAGMA query_only = ON");

          // Wait for the server's checkpoint rather than fail right away.
          //
          c.busy_timeout (1000);
        },
        "",
        make_unique<odb::sqlite::connection_pool_factory> (0, 1)));

    odb::transaction t (r->begin ());

    odb::schema_version v (r->schema_version ());
    odb::schema_version c (odb::schema_catalog::current_version (*r));

    t.commit ();

    if (v != c)
      throw runtime_error ("database schema version " + to_string (v) +
                           " is not " + to_string (c) +
                           " (server and module versions differ)");

    return r;
  }

  string
  escape_like (const string& s)
  {
    string r;
    for (char c: s)
    {
      if (c == '%' || c == '_' || c == '\\')
        r += '\\';

      r += c;
    }

    return r;
  }
}
