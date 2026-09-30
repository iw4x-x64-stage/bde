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
  // Handle the request with the service its target maps to.
  //
  http_response
  handle_request (service_state&, const http_request&, timestamp now);
}

#endif // OBE_HTTP_SERVICE_HXX
