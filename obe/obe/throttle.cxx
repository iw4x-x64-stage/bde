// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/throttle.hxx>

using namespace std;

namespace obe
{
  int64_t
  throttle (throttle_table& t, const string& k, const throttle_policy& p,
            int64_t now)
  {
    LIBOBE_PRE (p.max != 0 && p.window > 0);

    throttle_window& w (t[k]);

    if (w.until <= now)
      w = throttle_window {0, now + p.window};

    if (w.count >= p.max)
      return w.until - now;

    ++w.count;
    return 0;
  }

  void
  unthrottle (throttle_table& t, const string& k)
  {
    auto i (t.find (k));

    if (i != t.end () && i->second.count != 0 && --i->second.count == 0)
      t.erase (i);
  }

  void
  prune_throttles (throttle_table& t, int64_t now)
  {
    for (auto i (t.begin ()); i != t.end (); )
    {
      if (i->second.until <= now)
        i = t.erase (i);
      else
        ++i;
    }
  }
}
