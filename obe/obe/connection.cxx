// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/connection.hxx>

#include <sys/socket.h> // recv(), send(), MSG_*

#include <cerrno>

using namespace std;

namespace obe
{
  // How much to receive at once. Large enough for most messages and small
  // enough not to hog the loop.
  //
  static const size_t receive_size = 16 * 1024;

  receive_result
  receive (connection& c, steady_clock::time_point now)
  {
    // Drop what has been consumed before growing the buffer.
    //
    if (c.in_begin != 0)
    {
      c.in.erase (c.in.begin (),
                  c.in.begin () + static_cast<ptrdiff_t> (c.in_begin));
      c.in_begin = 0;
    }

    size_t n (c.in.size ());
    c.in.resize (n + receive_size);

    ssize_t r;
    do
      r = recv (c.fd.get (), c.in.data () + n, receive_size, 0);
    while (r == -1 && errno == EINTR);

    if (r > 0)
    {
      // What arrives once the connection is closing is ignored (see
      // connection::closing), so there is no keeping it. Nor does it count
      // as activity: a peer that keeps talking without reading the reply
      // that closes would otherwise hold its slot, and grow this buffer,
      // for as long as it pleased; this way the idle sweep ends it.
      //
      if (c.closing)
        c.in.resize (n);
      else
      {
        c.in.resize (n + static_cast<size_t> (r));
        c.active = now;
      }

      return receive_result::data;
    }

    c.in.resize (n);

    if (r == -1 && (errno == EAGAIN || errno == EWOULDBLOCK))
      return receive_result::none;

    return receive_result::closed;
  }

  optional<message_payload>
  next_message (connection& c)
  {
    for (;;)
    {
      uint8_t* d (c.in.data () + c.in_begin);
      size_t n (c.in.size () - c.in_begin);

      optional<frame> f (parse_frame (d, n, c.first));

      if (!f)
        return nullopt;

      c.in_begin += f->size;
      c.first = false;

      switch (f->type)
      {
      case frame_type::buffer_space:
        {
          c.buffer_space = f->buffer_space;
          break;
        }
      case frame_type::keepalive:
        {
          append_keepalive (c.out);
          break;
        }
      case frame_type::message:
        {
          return open_message (d + 4,
                               f->size - 4,
                               c.session ? &c.session->key : nullptr);
        }
      }
    }
  }

  bool
  send (connection& c)
  {
    while (sending (c))
    {
      ssize_t r (::send (c.fd.get (),
                         c.out.data () + c.out_begin,
                         c.out.size () - c.out_begin,
                         MSG_NOSIGNAL));

      if (r == -1)
      {
        if (errno == EINTR)
          continue;

        return errno == EAGAIN || errno == EWOULDBLOCK;
      }

      c.out_begin += static_cast<size_t> (r);
    }

    // All sent, so start over at the beginning of the buffer (keeping its
    // capacity).
    //
    c.out.clear ();
    c.out_begin = 0;
    return true;
  }
}
