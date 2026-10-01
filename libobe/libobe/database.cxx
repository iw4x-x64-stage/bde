// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/database.hxx>

#include <odb/transaction.hxx>
#include <odb/schema-catalog.hxx>

#include <odb/sqlite/connection.hxx>
#include <odb/sqlite/connection-factory.hxx>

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
