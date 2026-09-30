// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_FRAME_HXX
#define LIBOBE_FRAME_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/crypto.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Lobby connection framing.
  //
  // Everything sent over a lobby connection, in either direction, is a
  // frame that starts with its size (not counting the size itself) as a
  // little-endian uint32. The client sends three kinds of frames:
  //
  // The first frame of a connection is the buffer space notice: the
  // special size 180 followed by the free space in the client's receive
  // buffer as uint32 (rather than 180 bytes of message).
  //
  // A frame of zero size is a keepalive, which the client sends after 90
  // seconds of not sending anything. The server should echo it since the
  // client drops the connection after 180 seconds of not receiving
  // anything.
  //
  // Any other frame is a message, which starts with a byte that is 1 if
  // the message is encrypted and 0 otherwise. An unencrypted message
  // continues with the payload. An encrypted one continues with the IV seed
  // as uint32 followed by the encrypted HMAC as uint32, payload, and
  // padding (see crypto.hxx). The HMAC covers everything that follows the
  // first byte of the payload, including the padding.
  //
  // The server sends messages framed the same way except that an encrypted
  // message has the 0xdeadbeef signature in place of the HMAC.
  //
  const uint32_t buffer_space_notice = 180;

  // The client's send and receive buffers are 0xffff bytes with 10 bytes
  // reserved. So the largest frame (not counting the size) that the client
  // sends is an encrypted message with 0xffff - 10 bytes of payload, which
  // is 65541 bytes, and the largest frame that it accepts is 0xffff - 10
  // bytes.
  //
  const size_t max_client_frame_size = 65541;
  const size_t max_server_frame_size = 0xffff - 10;

  // Thrown if a frame is invalid, for example, too large or failing the
  // HMAC check, after which the connection cannot be trusted and should be
  // closed.
  //
  struct LIBOBE_SYMEXPORT frame_error: runtime_error
  {
    using runtime_error::runtime_error;
  };

  enum class frame_type: uint8_t
  {
    buffer_space,
    keepalive,
    message
  };

  struct frame
  {
    frame_type type;

    // The number of bytes occupied by the frame, including its size.
    //
    size_t size;

    // The free space in the client's receive buffer if this is a buffer
    // space notice.
    //
    uint32_t buffer_space = 0;
  };

  // Parse the frame at the beginning of the data received so far, which is
  // the first frame of the connection if first is true. Return nullopt if
  // the frame is not yet complete and throw frame_error if it is invalid.
  //
  // If the frame is a message, then its body (everything after the size)
  // is the rest of the frame, which can be passed to open_message().
  //
  LIBOBE_SYMEXPORT optional<frame>
  parse_frame (const uint8_t* data, size_t size, bool first);

  struct message_payload
  {
    uint8_t* data;
    size_t   size;
    bool     encrypted;
  };

  // Open the message body, decrypting it in place with the session key if
  // the message is encrypted, and return its payload. Throw frame_error if
  // the message is invalid or encrypted without a session key.
  //
  // Note that the payload of an encrypted message includes the padding.
  //
  LIBOBE_SYMEXPORT message_payload
  open_message (uint8_t* data, size_t size, const session_key*);

  // Append an unencrypted message with the specified payload.
  //
  // Throw frame_error if the resulting frame is larger than the client
  // accepts.
  //
  LIBOBE_SYMEXPORT void
  append_message (vector<uint8_t>&, const uint8_t* data, size_t size);

  // Append a message with the specified payload encrypted with the session
  // key and the IV derived from the seed (normally random_iv_seed()).
  //
  LIBOBE_SYMEXPORT void
  append_message (vector<uint8_t>&, const uint8_t* data, size_t size,
                  const session_key&,
                  uint32_t seed);

  LIBOBE_SYMEXPORT void
  append_keepalive (vector<uint8_t>&);
}

#endif // LIBOBE_FRAME_HXX
