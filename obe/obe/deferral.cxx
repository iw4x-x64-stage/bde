// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/deferral.hxx>

#include <iostream>

#include <odb/exception.hxx>

#include <obe/worker.hxx>

using namespace std;

namespace obe
{
  static http_response
  failure (http::status s, const char* m)
  {
    http_response r;
    r.status = s;
    r.content_type = "text/plain";
    r.body = m;
    r.body += '\n';
    return r;
  }

  optional<http_response>
  defer (service_state& st,
         connection& c,
         bool keep_alive,
         function<http_continuation ()> work)
  {
    LIBOBE_PRE (st.workers != nullptr);
    LIBOBE_PRE (!c.waiting);

    uint64_t id (st.next_reply_id++);

    bool ok (submit (
      *st.workers,
      [id, w = move (work)] () -> job_continuation
      {
        http_continuation k;
        try
        {
          k = w ();
        }
        catch (const std::exception& e)
        {
          cerr << "warning: deferred work failed: " << e.what () << endl;
        }

        return [id, k = move (k)] (service_state& st)
        {
          auto i (st.replies.find (id));
          if (i == st.replies.end ())
            return; // The connection has closed.

          deferred_reply d (i->second);
          st.replies.erase (i);

          http_response r;
          if (!k)
            r = failure (http::status::internal_server_error,
                         "internal server error");
          else
          {
            try
            {
              r = k (st);
            }
            catch (const odb::exception& e)
            {
              cerr << "warning: database failure: " << e.what () << endl;
              r = failure (http::status::internal_server_error,
                           "database failure");
            }
            catch (const std::exception& e)
            {
              cerr << "warning: deferred response failed: " << e.what ()
                   << endl;
              r = failure (http::status::internal_server_error,
                           "internal server error");
            }
          }

          append_response (*d.c, r, d.keep_alive);
          d.c->waiting = false;
          st.woken.push_back (d.c);
        };
      }));

    if (!ok)
    {
      http_response r (failure (http::status::service_unavailable,
                                "server busy"));
      r.fields.emplace_back ("Retry-After", "1");
      return r;
    }

    st.replies.emplace (id, deferred_reply {&c, keep_alive});
    c.waiting = true;
    return nullopt;
  }

  void
  forget_replies (service_state& st, const connection& c)
  {
    for (auto i (st.replies.begin ()); i != st.replies.end (); )
    {
      if (i->second.c == &c)
        i = st.replies.erase (i);
      else
        ++i;
    }
  }
}
