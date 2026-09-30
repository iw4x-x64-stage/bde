#pragma once

#include <iosfwd>
#include <string>

#include <libobe/web/export.hxx>

namespace obe_web
{
  // Print a greeting for the specified name into the specified
  // stream. Throw std::invalid_argument if the name is empty.
  //
  LIBOBE_WEB_SYMEXPORT void
  say_hello (std::ostream&, const std::string& name);
}
