// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/throttle.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

int
main ()
{
  const throttle_policy p {3, 100};

  // Refuse the events beyond the limit until the window ends.
  //
  {
    throttle_table t;

    assert (throttle (t, "a", p, 1000) == 0);
    assert (throttle (t, "a", p, 1010) == 0);
    assert (throttle (t, "a", p, 1020) == 0);
    assert (throttle (t, "a", p, 1030) == 70);
    assert (throttle (t, "a", p, 1099) == 1);
    assert (throttle (t, "a", p, 1100) == 0); // A new window.

    // The keys are independent.
    //
    assert (throttle (t, "b", p, 1030) == 0);
  }

  // Uncount the events.
  //
  {
    throttle_table t;

    assert (throttle (t, "a", p, 1000) == 0);
    assert (throttle (t, "a", p, 1000) == 0);
    assert (throttle (t, "a", p, 1000) == 0);
    unthrottle (t, "a");
    assert (throttle (t, "a", p, 1000) == 0);
    assert (throttle (t, "a", p, 1000) == 100);

    unthrottle (t, "a");
    unthrottle (t, "a");
    unthrottle (t, "a");
    assert (t.empty ());

    unthrottle (t, "a"); // No window.
    assert (t.empty ());
  }

  // Forget the windows that have ended.
  //
  {
    throttle_table t;

    assert (throttle (t, "a", p, 1000) == 0);
    assert (throttle (t, "b", p, 1050) == 0);

    prune_throttles (t, 1100);
    assert (t.size () == 1 && t.count ("b") == 1);

    prune_throttles (t, 1150);
    assert (t.empty ());
  }
}
