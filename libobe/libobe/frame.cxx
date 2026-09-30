// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/frame.hxx>

using namespace std;

namespace obe
{
  static inline uint32_t
  load_uint32 (const uint8_t* p) noexcept
  {
    return static_cast<uint32_t> (p[0])       |
           static_cast<uint32_t> (p[1]) <<  8 |
           static_cast<uint32_t> (p[2]) << 16 |
           static_cast<uint32_t> (p[3]) << 24;
  }

  static inline void
  append_uint32 (vector<uint8_t>& o, uint32_t v)
  {
    o.push_back (static_cast<uint8_t> (v));
    o.push_back (static_cast<uint8_t> (v >> 8));
    o.push_back (static_cast<uint8_t> (v >> 16));
    o.push_back (static_cast<uint8_t> (v >> 24));
  }

  // The signature of the encrypted server messages.
  //
  static const uint32_t message_signature = 0xdeadbeef;

  optional<frame>
  parse_frame (const uint8_t* d, size_t n, bool first)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    if (n < 4)
      return nullopt;

    uint32_t s (load_uint32 (d));

    if (s == 0)
      return frame {frame_type::keepalive, 4};

    // The client sends the notice right after connecting and never again,
    // so after the first frame 180 is the size of a message.
    //
    if (first && s == buffer_space_notice)
    {
      if (n < 8)
        return nullopt;

      return frame {frame_type::buffer_space, 8, load_uint32 (d + 4)};
    }

    if (s > max_client_frame_size)
      throw frame_error ("frame of " + to_string (s) + " bytes exceeds " +
                         to_string (max_client_frame_size) + " bytes limit");

    if (n - 4 < s)
      return nullopt;

    return frame {frame_type::message, 4 + static_cast<size_t> (s)};
  }

  message_payload
  open_message (uint8_t* d, size_t n, const session_key* k)
  {
    LIBOBE_PRE (d != nullptr && n != 0);

    switch (d[0])
    {
    case 0:
      return message_payload {d + 1, n - 1, false};

    case 1:
      {
        if (k == nullptr)
          throw frame_error ("encrypted message before key exchange");

        // The flag and seed followed by at least one block (which then
        // contains the HMAC and the first payload byte).
        //
        if (n < 5 + 8 || (n - 5) % 8 != 0)
          throw frame_error ("encrypted message of invalid size " +
                             to_string (n));

        message_iv iv (message_iv_from_seed (load_uint32 (d + 1)));
        decrypt_message (d + 5, n - 5, *k, iv);

        uint32_t a (load_uint32 (d + 5));
        uint32_t e (message_hmac (d + 10, n - 10, *k));

        if (a != e)
          throw frame_error ("message HMAC mismatch");

        return message_payload {d + 9, n - 9, true};
      }

    default:
      throw frame_error ("invalid message encryption flag " +
                         to_string (static_cast<unsigned> (d[0])));
    }
  }

  void
  append_message (vector<uint8_t>& o, const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    size_t s (1 + n);

    if (s > max_server_frame_size)
      throw frame_error ("message of " + to_string (n) + " bytes is too "
                         "large for client");

    append_uint32 (o, static_cast<uint32_t> (s));
    o.push_back (0);
    o.insert (o.end (), d, d + n);
  }

  void
  append_message (vector<uint8_t>& o, const uint8_t* d, size_t n,
                  const session_key& k,
                  uint32_t seed)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    // The signature and payload padded to whole blocks.
    //
    size_t c ((4 + n + 7) / 8 * 8);
    size_t s (1 + 4 + c);

    if (s > max_server_frame_size)
      throw frame_error ("message of " + to_string (n) + " bytes is too "
                         "large for client");

    vector<uint8_t> p;
    p.reserve (c);
    append_uint32 (p, message_signature);
    p.insert (p.end (), d, d + n);

    encrypt_message (p, k, message_iv_from_seed (seed));

    LIBOBE_ASSERT (p.size () == c);

    append_uint32 (o, static_cast<uint32_t> (s));
    o.push_back (1);
    append_uint32 (o, seed);
    o.insert (o.end (), p.begin (), p.end ());
  }

  void
  append_keepalive (vector<uint8_t>& o)
  {
    append_uint32 (o, 0);
  }
}
