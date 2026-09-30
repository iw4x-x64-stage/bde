// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

// Check contracts at the audit level so that every kind can be violated.
//
#define LIBOBE_CONTRACT 2

#include <sys/wait.h>     // waitpid(), WIF*(), WTERMSIG()
#include <sys/resource.h> // setrlimit()
#include <unistd.h>       // fork(), _exit()

#include <csignal>   // SIGABRT
#include <cstring>   // strcmp(), strncmp()
#include <iostream>
#include <stdexcept> // runtime_error

#include <libobe/contract.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

// Thrown by the handler to leave the violated check.
//
struct violation {};

static void
handler (const contract_violation& v)
{
  cout << contract_kind_name (v.kind) << ": " << v.expression;

  if (v.message != nullptr)
    cout << " (" << v.message << ')';

  cout << endl;
  throw violation ();
}

static int
positive (int n)
{
  LIBOBE_PRE (n > 0);
  return n;
}

static int
positive_message (int n)
{
  LIBOBE_PRE_MSG (n > 0, "n must be positive");
  return n;
}

static int
even (int n)
{
  LIBOBE_ASSERT (n % 2 == 0);
  return n;
}

static int
sign (int n)
{
  switch (n)
  {
  case -1: return -1;
  case 1:  return 1;
  }

  LIBOBE_UNREACHABLE ();
}

// Return the doubled value but compute the wrong one, violating the
// postcondition.
//
static int
twice (int n)
{
  int r (0);
  LIBOBE_POST (r == n * 2);

  r = n * 3;
  return r;
}

// Leave with an exception without ever establishing the postcondition,
// which must then not be checked.
//
static int
fail (int n)
{
  int r (0);
  LIBOBE_POST (r == n);

  throw runtime_error ("failed");
}

struct counter
{
  int value;
  int limit;

  void
  add (int n)
  {
    LIBOBE_INVARIANT (value <= limit);
    value += n;
  }
};

struct check
{
  const char* name;
  void (*function) ();
};

static const check checks[] = {
  {"pre",             [] () {positive (0);}},
  {"pre-message",     [] () {positive_message (0);}},
  {"assert",          [] () {even (1);}},
  {"unreachable",     [] () {sign (0);}},
  {"post",            [] () {twice (1);}},
  {"post-unwind",     [] ()
                      {
                        try
                        {
                          fail (1);
                        }
                        catch (const runtime_error&)
                        {
                          cout << "unwound" << endl;
                        }
                      }},
  {"invariant-entry", [] () {counter c {3, 2}; c.add (0);}},
  {"invariant-exit",  [] () {counter c {0, 2}; c.add (3);}}};

// Usage: argv[0] [default-]<check>
//
// Violate the specified contract check (see checks above). A handler is
// installed that prints the violation to stdout and throws, which returns
// control to the driver.
//
// With the default- prefix no handler is installed. The check is then
// violated in a child process, which the default reporter is expected to
// terminate with SIGABRT after printing the diagnostics to stderr.
//
int
main (int argc, char* argv[])
{
  assert (argc == 2);

  const char* n (argv[1]);
  bool def (strncmp (n, "default-", 8) == 0);

  if (def)
    n += 8;

  const check* c (nullptr);
  for (const check& i: checks)
  {
    if (strcmp (i.name, n) == 0)
    {
      c = &i;
      break;
    }
  }

  assert (c != nullptr);

  if (!def)
  {
    set_contract_handler (&handler);

    try
    {
      c->function ();
    }
    catch (const violation&)
    {
    }

    return 0;
  }

  // Keep a failed check from dumping core.
  //
  rlimit l {0, 0};
  setrlimit (RLIMIT_CORE, &l);

  cout.flush ();

  pid_t p (fork ());
  assert (p != -1);

  if (p == 0)
  {
    c->function ();
    _exit (0);
  }

  int s;
  assert (waitpid (p, &s, 0) == p);

  return WIFSIGNALED (s) && WTERMSIG (s) == SIGABRT ? 0 : 1;
}
