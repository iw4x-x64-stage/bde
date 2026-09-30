// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/http-service.hxx>

using namespace std;

namespace obe
{
  http_response
  handle_request (const http_request&)
  {
    http_response r;
    r.status = http::status::not_found;
    r.content_type = "text/plain";
    r.body = "not found\n";
    return r;
  }
}
