// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <iostream>

#include <odb/transaction.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/storage-odb.hxx>

#include <obe/metrics.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

using std::chrono::seconds;
using std::chrono::microseconds;

// A minute boundary.
//
static const int64_t t0 (1699999980);

static timestamp
at (int64_t s)
{
  return timestamp (seconds (s));
}

static metrics
sample (uint32_t players,
        int64_t busy_us,
        int64_t max_us,
        map<uint32_t, uint32_t> playlists = {})
{
  metrics m;
  m.players = players;
  m.connections = players + 1;
  m.playing = players / 2;
  m.sessions = 1;
  m.loop_busy = microseconds (busy_us);
  m.loop_max = microseconds (max_us);
  m.handler_max = microseconds (max_us / 2);
  m.playlists = move (playlists);
  return m;
}

static vector<metric_sample>
samples (database& db)
{
  vector<metric_sample> r;

  odb::transaction t (db.begin ());
  for (const metric_sample& s:
         db.query<metric_sample> ("ORDER BY" +
                                  odb::query<metric_sample>::time))
    r.push_back (s);
  t.commit ();

  return r;
}

static vector<playlist_sample>
playlist_samples (database& db)
{
  vector<playlist_sample> r;

  odb::transaction t (db.begin ());
  for (const playlist_sample& s:
         db.query<playlist_sample> ("ORDER BY" +
                                    odb::query<playlist_sample>::time + "," +
                                    odb::query<playlist_sample>::playlist))
    r.push_back (s);
  t.commit ();

  return r;
}

int
main ()
{
  unique_ptr<database> db (open_database (":memory:"));

  // Test recording a period once the next one starts: the most of
  // everything and the average busy time.
  //
  {
    metrics_recorder r (seconds (60), seconds (0));

    r.sample (*db, sample (3, 100, 500, {{5, 2}}), at (t0));
    r.sample (*db, sample (7, 300, 200, {{5, 4}, {6, 1}}), at (t0 + 30));
    r.sample (*db, sample (5, 200, 900, {{5, 1}}), at (t0 + 59));

    assert (samples (*db).empty ());

    r.sample (*db, sample (1, 0, 0), at (t0 + 60));

    vector<metric_sample> ss (samples (*db));
    assert (ss.size () == 1);

    const metric_sample& s (ss[0]);
    assert (s.time == t0);
    assert (s.players == 7 && s.connections == 8);
    assert (s.playing == 3 && s.sessions == 1);
    assert (s.loop_busy == 200);
    assert (s.loop_max == 900 && s.handler_max == 450);

    vector<playlist_sample> ps (playlist_samples (*db));
    assert (ps.size () == 2);
    assert (ps[0].time == t0 && ps[0].playlist == 5 && ps[0].players == 4);
    assert (ps[1].playlist == 6 && ps[1].players == 1);

    // The partial period when stopping.
    //
    r.flush (*db);
    assert (samples (*db).size () == 2 && samples (*db)[1].time == t0 + 60);

    // Nothing more to flush.
    //
    r.flush (*db);
    assert (samples (*db).size () == 2);
  }

  // Test combining the period recorded before a restart.
  //
  {
    metrics_recorder r (seconds (60), seconds (0));

    r.sample (*db, sample (4, 50, 1000), at (t0 + 70));
    r.flush (*db);

    vector<metric_sample> ss (samples (*db));
    assert (ss.size () == 2);
    assert (ss[1].time == t0 + 60);
    assert (ss[1].players == 4 && ss[1].loop_max == 1000);
  }

  // Test forgetting the samples older than the retention.
  //
  {
    metrics_recorder r (seconds (60), seconds (120));

    r.sample (*db, sample (2, 0, 0, {{5, 1}}), at (t0 + 600));
    r.flush (*db);

    vector<metric_sample> ss (samples (*db));
    assert (ss.size () == 1 && ss[0].time == t0 + 600);

    vector<playlist_sample> ps (playlist_samples (*db));
    assert (ps.size () == 1 && ps[0].time == t0 + 600);
  }
}
