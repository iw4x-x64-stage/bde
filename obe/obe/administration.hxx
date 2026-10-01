// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_ADMINISTRATION_HXX
#define OBE_ADMINISTRATION_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/obe-options.hxx>

namespace obe
{
  // The dashboard administrators management (see the --admin-* options and
  // access-control.hxx).

  // Return true if the options ask to manage the administrators rather than
  // to serve. Throw runtime_error if they ask for more than one action.
  //
  bool
  administration (const options&);

  // Carry out the action that the options ask for, with the administrators
  // in the access database. Read the password, if necessary, from the
  // terminal or, if the standard input is not a terminal, from its first
  // line. Print the diagnostics to stderr and the list to stdout.
  //
  // Throw runtime_error (and the like) if unable to.
  //
  void
  administer (const options&);
}

#endif // OBE_ADMINISTRATION_HXX
