// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/presence.hxx>

#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>

using namespace std;

namespace obe
{
  void
  record_online (database& db, uint64_t u, timestamp since)
  {
    online_user o {
      u,
      std::chrono::duration_cast<std::chrono::seconds> (
        since.time_since_epoch ()).count ()};

    odb::transaction t (db.begin ());
    db.persist (o);
    t.commit ();
  }

  void
  record_offline (database& db, uint64_t u)
  {
    using query = odb::query<online_user>;

    // Note that the user may not be recorded (for example, if they logged
    // in before the record was forgotten), which is fine.
    //
    odb::transaction t (db.begin ());
    db.erase_query<online_user> (query::user_id == u);
    t.commit ();
  }

  void
  forget_online (database& db)
  {
    odb::transaction t (db.begin ());
    db.erase_query<online_user> ();
    t.commit ();
  }
}
