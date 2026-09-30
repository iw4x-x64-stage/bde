// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// Turn contract checking off.
//
#define LIBOBE_CONTRACT 0

#include <iostream>

#include <libobe/contract.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Print that the contract expression was evaluated and fail it.
//
// Note that with checking off the contract macros don't reference their
// expressions, which leaves this function unused.
//
[[maybe_unused]] static bool
evaluate (const char* what)
{
  cout << what << " evaluated" << endl;
  return false;
}

static void
pre ()
{
  LIBOBE_PRE (evaluate ("precondition"));
  LIBOBE_PRE_MSG (evaluate ("precondition"), "unused");
}

static void
post ()
{
  LIBOBE_POST (evaluate ("postcondition"));
}

static void
invariant ()
{
  LIBOBE_INVARIANT (evaluate ("invariant"));
}

// Usage: argv[0] pre|post|invariant
//
// Call a function whose contract of the specified kind does not hold. With
// checking off, its expression is neither evaluated nor reported and so the
// driver prints nothing.
//
int
main (int argc, char* argv[])
{
  assert (argc == 2);

  string k (argv[1]);

  if (k == "pre")
    pre ();
  else if (k == "post")
    post ();
  else if (k == "invariant")
    invariant ();
  else
    assert (false);
}
