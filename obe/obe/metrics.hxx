// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_METRICS_HXX
#define OBE_METRICS_HXX

#include <map>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

namespace obe
{
  // The metrics history.
  //
  // The server samples its metrics every status period (see status_period)
  // and records them in the database (see metric_sample and playlist_sample)
  // once per metrics period, for the dashboard to show how they change over
  // time. The periods are aligned to the Unix time (so, for example, the
  // one-minute periods start on the minute) and identified by when they
  // start.
  //
  // The samples older than the retention are forgotten as the new ones are
  // recorded.

  // A sample of the metrics, taken over the last status period.
  //
  struct metrics
  {
    uint32_t players = 0;
    uint32_t connections = 0;
    uint32_t playing = 0;       // In the advertised sessions.
    uint32_t sessions = 0;      // Advertised.

    std::chrono::nanoseconds loop_busy {0};
    std::chrono::nanoseconds loop_max {0};
    std::chrono::nanoseconds handler_max {0};

    std::map<uint32_t, uint32_t> playlists; // Players by playlist.
  };

  class metrics_recorder
  {
  public:
    // The retention of zero keeps the samples forever.
    //
    metrics_recorder (std::chrono::seconds period,
                      std::chrono::seconds retention);

    // Add the sample taken at the specified time, first recording the
    // previous period if this sample is in the next one.
    //
    // Note that if the database fails, the period is not recorded (since
    // retrying could only stall the server longer) and odb::exception is
    // thrown for the caller to report.
    //
    void
    sample (database&, const metrics&, timestamp now);

    // Record the current (partial) period, if any, for example, when the
    // server stops.
    //
    void
    flush (database&);

  private:
    // A period and the metrics accumulated over it: the most of everything
    // except the event loop busy time, which is summed up to be averaged.
    //
    struct period
    {
      int64_t                  start;
      size_t                   count = 0;
      metrics                  peak;
      std::chrono::nanoseconds busy {0};
    };

    static void
    add (period&, const metrics&);

    void
    record (database&, const period&);

  private:
    std::chrono::seconds period_;
    std::chrono::seconds retention_;

    optional<period> current_;
  };
}

#endif // OBE_METRICS_HXX
