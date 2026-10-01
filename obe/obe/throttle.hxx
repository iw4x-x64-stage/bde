// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_THROTTLE_HXX
#define OBE_THROTTLE_HXX

#include <unordered_map>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

namespace obe
{
  // Rate limiting in fixed windows: once there have been as many events
  // with a key (for example, failed sign-ins for an address) as the policy
  // allows within the window, which starts with the first of them, more are
  // refused until the window ends.
  //
  // The windows are kept in memory, which is enough for the single server
  // process (and they are forgotten when it restarts).

  struct throttle_policy
  {
    uint32_t max;
    int64_t  window; // Seconds.
  };

  struct throttle_window
  {
    uint32_t count;
    int64_t  until;
  };

  using throttle_table = std::unordered_map<string, throttle_window>;

  // Count the event with the key, unless it is refused, returning the
  // number of seconds until the events are accepted again if it is, and 0
  // otherwise.
  //
  int64_t
  throttle (throttle_table&, const string& key, const throttle_policy&,
            int64_t now);

  // Uncount an event with the key (say, a sign-in counted as a failure
  // before it turned out right).
  //
  void
  unthrottle (throttle_table&, const string& key);

  // Forget the windows that have ended.
  //
  void
  prune_throttles (throttle_table&, int64_t now);
}

#endif // OBE_THROTTLE_HXX
