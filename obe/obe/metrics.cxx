// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/metrics.hxx>

#include <algorithm> // max()

#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>

using namespace std;

namespace obe
{
  using std::chrono::seconds;
  using std::chrono::microseconds;
  using std::chrono::duration_cast;

  metrics_recorder::
  metrics_recorder (seconds period, seconds retention)
      : period_ (period), retention_ (retention)
  {
    LIBOBE_PRE (period.count () > 0);
    LIBOBE_PRE (retention.count () >= 0);
  }

  void metrics_recorder::
  sample (database& db, const metrics& m, timestamp now)
  {
    int64_t t (duration_cast<seconds> (now.time_since_epoch ()).count ());
    int64_t s (t - t % period_.count ());

    if (current_ && current_->start != s)
    {
      // Start the next period before recording this one, so that it starts
      // even if the recording fails.
      //
      period p (move (*current_));

      current_ = period {s};
      add (*current_, m);

      record (db, p);
      return;
    }

    if (!current_)
      current_ = period {s};

    add (*current_, m);
  }

  void metrics_recorder::
  flush (database& db)
  {
    if (current_)
    {
      period p (move (*current_));
      current_ = nullopt;

      record (db, p);
    }
  }

  void metrics_recorder::
  add (period& p, const metrics& m)
  {
    p.count++;
    p.busy += m.loop_busy;

    metrics& x (p.peak);
    x.players = max (x.players, m.players);
    x.connections = max (x.connections, m.connections);
    x.playing = max (x.playing, m.playing);
    x.sessions = max (x.sessions, m.sessions);
    x.loop_max = max (x.loop_max, m.loop_max);
    x.handler_max = max (x.handler_max, m.handler_max);

    for (const auto& l: m.playlists)
    {
      uint32_t& v (x.playlists[l.first]);
      v = max (v, l.second);
    }
  }

  void metrics_recorder::
  record (database& db, const period& p)
  {
    LIBOBE_PRE (p.count != 0);

    auto us = [] (std::chrono::nanoseconds d)
    {
      return duration_cast<microseconds> (d).count ();
    };

    const metrics& m (p.peak);

    metric_sample s {p.start,
                     m.players,
                     m.connections,
                     m.playing,
                     m.sessions,
                     us (p.busy / static_cast<int64_t> (p.count)),
                     us (m.loop_max),
                     us (m.handler_max)};

    odb::transaction t (db.begin ());

    // The period may already be recorded if the server has restarted within
    // it, in which case combine the two.
    //
    if (unique_ptr<metric_sample> x {db.find<metric_sample> (s.time)})
    {
      s.players = max (s.players, x->players);
      s.connections = max (s.connections, x->connections);
      s.playing = max (s.playing, x->playing);
      s.sessions = max (s.sessions, x->sessions);
      s.loop_busy = max (s.loop_busy, x->loop_busy);
      s.loop_max = max (s.loop_max, x->loop_max);
      s.handler_max = max (s.handler_max, x->handler_max);

      db.update (s);
    }
    else
      db.persist (s);

    for (const auto& l: m.playlists)
    {
      if (l.second != 0)
      {
        playlist_sample x {0, s.time, l.first, l.second};
        db.persist (x);
      }
    }

    if (retention_.count () != 0)
    {
      int64_t before (s.time - retention_.count ());

      db.erase_query<metric_sample> (
        odb::query<metric_sample>::time < before);
      db.erase_query<playlist_sample> (
        odb::query<playlist_sample>::time < before);
    }

    t.commit ();
  }
}
