// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_HTTP_SERVICE_HXX
#define OBE_HTTP_SERVICE_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>

namespace obe
{
  // Handle the request received on the connection with the service its
  // target maps to. Return nullopt if the response is deferred (see
  // handle_social() for details).
  //
  optional<http_response>
  handle_request (service_state&,
                  connection&,
                  const http_request&,
                  timestamp now);
}

#endif // OBE_HTTP_SERVICE_HXX
