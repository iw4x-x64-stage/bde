// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_DEFERRAL_HXX
#define OBE_DEFERRAL_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/state.hxx>

namespace obe
{
  // The HTTP responses that wait for work done off the loop (see
  // worker.hxx).

  // What to respond with once the work is done, worked out on the loop
  // thread, which may use the service state (and the database).
  //
  using http_continuation = std::function<http_response (service_state&)>;

  // Do the work on a worker thread and respond to the request on the
  // connection with what its continuation returns, deferring the response
  // (that is, returning nullopt, see handle_request()). If the workers are
  // too busy, then respond with 503 (Service Unavailable) right away
  // instead.
  //
  // If the work or the continuation throws, then respond with 500 (Internal
  // Server Error). If the connection closes in the meantime, then the
  // continuation is not called (see forget_replies()).
  //
  optional<http_response>
  defer (service_state&,
         connection&,
         bool keep_alive,
         std::function<http_continuation ()> work);

  // Forget the responses deferred for the connection, which is closing.
  //
  void
  forget_replies (service_state&, const connection&);
}

#endif // OBE_DEFERRAL_HXX
