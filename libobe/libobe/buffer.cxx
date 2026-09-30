// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/buffer.hxx>

#include <bit>     // endian, byteswap()
#include <cstring> // memcpy(), memchr()

using namespace std;

namespace obe
{
  // Return the value of the little-endian integer.
  //
  static inline uint64_t
  load_little (uint64_t v) noexcept
  {
    if constexpr (endian::native == endian::big)
      return byteswap (v);
    else
      return v;
  }

  static inline uint64_t
  low_bits (size_t n) noexcept
  {
    return n == 64
           ? ~static_cast<uint64_t> (0)
           : (static_cast<uint64_t> (1) << n) - 1;
  }

  [[noreturn]] static void
  premature_end ()
  {
    throw buffer_error ("message ends prematurely");
  }

  // buffer_reader
  //
  buffer_reader::
  buffer_reader (const uint8_t* d, size_t n) noexcept
      : data_ (d), size_ (n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);
  }

  void buffer_reader::
  bit_mode (bool v) noexcept
  {
    if (bit_mode_ && !v)
      position_ = (position_ + 7) / 8 * 8;

    bit_mode_ = v;
  }

  void buffer_reader::
  read_type_checked ()
  {
    LIBOBE_PRE (bit_mode_);

    type_checked_ = read_bits (1) != 0;
  }

  uint64_t buffer_reader::
  read_bits (size_t n)
  {
    LIBOBE_PRE (bit_mode_ && n <= 64);

    if (n > remaining_bits ())
      premature_end ();

    if (n == 0)
      return 0;

    size_t b (position_ / 8);                // First byte.
    size_t s (position_ % 8);                // Bits of it already read.
    size_t e ((position_ + n + 7) / 8 - b);  // Bytes touched, at most 9.

    // Load the (up to) first 8 bytes in one go if they are all there, which
    // is the case except near the end of the message.
    //
    uint64_t v (0);

    if (b + 8 <= size_)
    {
      memcpy (&v, data_ + b, 8);
      v = load_little (v);
    }
    else
    {
      for (size_t i (0), m (min<size_t> (e, 8)); i != m; ++i)
        v |= static_cast<uint64_t> (data_[b + i]) << (i * 8);
    }

    v >>= s;

    if (e == 9)
      v |= static_cast<uint64_t> (data_[b + 8]) << (64 - s);

    position_ += n;
    return v & low_bits (n);
  }

  void buffer_reader::
  read_bytes (uint8_t* r, size_t n)
  {
    LIBOBE_PRE (r != nullptr || n == 0);

    if (bit_mode_)
    {
      // In the bit mode the bytes are only aligned if we are lucky.
      //
      if (position_ % 8 != 0)
      {
        for (size_t i (0); i != n; ++i)
          r[i] = static_cast<uint8_t> (read_bits (8));

        return;
      }
    }
    else
      position_ = (position_ + 7) / 8 * 8;

    if (n > remaining_bytes ())
      premature_end ();

    memcpy (r, data_ + position_ / 8, n);
    position_ += n * 8;
  }

  uint8_t buffer_reader::
  read_type ()
  {
    if (bit_mode_)
      return static_cast<uint8_t> (read_bits (5));

    uint8_t r;
    read_bytes (&r, 1);
    return r;
  }

  void buffer_reader::
  expect (data_type t)
  {
    if (!type_checked_)
      return;

    uint8_t a (read_type ());

    if (a != static_cast<uint8_t> (t))
      throw buffer_error ("expected value of type " +
                          to_string (static_cast<unsigned> (t)) +
                          ", got " + to_string (static_cast<unsigned> (a)));
  }

  uint64_t buffer_reader::
  read_integer (data_type t, size_t n)
  {
    LIBOBE_PRE (n <= 8);

    expect (t);

    if (bit_mode_)
      return read_bits (n * 8);

    uint8_t b[8];
    read_bytes (b, n);

    uint64_t v (0);
    for (size_t i (0); i != n; ++i)
      v |= static_cast<uint64_t> (b[i]) << (i * 8);

    return v;
  }

  bool buffer_reader::
  read_bool ()
  {
    expect (data_type::boolean);

    if (bit_mode_)
      return read_bits (1) != 0;

    uint8_t r;
    read_bytes (&r, 1);
    return r != 0;
  }

  int8_t buffer_reader::
  read_int8 ()
  {
    return static_cast<int8_t> (read_integer (data_type::int8, 1));
  }

  uint8_t buffer_reader::
  read_uint8 ()
  {
    return static_cast<uint8_t> (read_integer (data_type::uint8, 1));
  }

  int16_t buffer_reader::
  read_int16 ()
  {
    return static_cast<int16_t> (read_integer (data_type::int16, 2));
  }

  uint16_t buffer_reader::
  read_uint16 ()
  {
    return static_cast<uint16_t> (read_integer (data_type::uint16, 2));
  }

  int32_t buffer_reader::
  read_int32 ()
  {
    return static_cast<int32_t> (read_integer (data_type::int32, 4));
  }

  uint32_t buffer_reader::
  read_uint32 ()
  {
    return static_cast<uint32_t> (read_integer (data_type::uint32, 4));
  }

  int64_t buffer_reader::
  read_int64 ()
  {
    return static_cast<int64_t> (read_integer (data_type::int64, 8));
  }

  uint64_t buffer_reader::
  read_uint64 ()
  {
    return static_cast<uint64_t> (read_integer (data_type::uint64, 8));
  }

  string buffer_reader::
  read_string ()
  {
    expect (data_type::string);

    string r;

    if (bit_mode_)
    {
      for (char c; (c = static_cast<char> (read_bits (8))) != '\0'; )
        r += c;

      return r;
    }

    position_ = (position_ + 7) / 8 * 8;

    const uint8_t* b (data_ + position_ / 8);
    const void* e (memchr (b, 0, remaining_bytes ()));

    if (e == nullptr)
      throw buffer_error ("unterminated string");

    size_t n (static_cast<size_t> (static_cast<const uint8_t*> (e) - b));

    r.assign (reinterpret_cast<const char*> (b), n);
    position_ += (n + 1) * 8;
    return r;
  }

  vector<uint8_t> buffer_reader::
  read_blob ()
  {
    expect (data_type::blob);

    uint32_t n (read_uint32 ());

    // Validate the size before allocating so that a malicious size cannot
    // make us allocate more than the message contains.
    //
    if (n > remaining_bits () / 8)
      premature_end ();

    vector<uint8_t> r (n);
    read_bytes (r.data (), n);
    return r;
  }

  bool buffer_reader::
  next_is (data_type t)
  {
    if (!type_checked_ || remaining_bits () < (bit_mode_ ? 5 : 8))
      return false;

    size_t p (position_);
    uint8_t a (read_type ());
    position_ = p;

    return a == static_cast<uint8_t> (t);
  }

  // buffer_writer
  //
  buffer_writer::
  buffer_writer (vector<uint8_t>& o) noexcept
      : out_ (o)
  {
  }

  void buffer_writer::
  bit_mode (bool v)
  {
    if (bit_mode_ && !v)
      flush ();

    bit_mode_ = v;
  }

  void buffer_writer::
  flush ()
  {
    LIBOBE_ASSERT (pending_size_ < 8);
    LIBOBE_POST (pending_size_ == 0);

    if (pending_size_ != 0)
    {
      out_.push_back (static_cast<uint8_t> (pending_));
      pending_ = 0;
      pending_size_ = 0;
    }
  }

  void buffer_writer::
  write_bits (uint64_t v, size_t n)
  {
    LIBOBE_PRE (bit_mode_ && n <= 64);

    // With less than 8 bits pending, 56 more always fit into the
    // accumulator. So write wider values in two steps.
    //
    if (n > 56)
    {
      write_bits (v & low_bits (32), 32);
      write_bits (v >> 32, n - 32);
      return;
    }

    pending_ |= (v & low_bits (n)) << pending_size_;
    pending_size_ += n;

    for (; pending_size_ >= 8; pending_size_ -= 8, pending_ >>= 8)
      out_.push_back (static_cast<uint8_t> (pending_));
  }

  void buffer_writer::
  write_bytes (const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    if (bit_mode_ && pending_size_ != 0)
    {
      for (size_t i (0); i != n; ++i)
        write_bits (d[i], 8);
    }
    else
      out_.insert (out_.end (), d, d + n);
  }

  void buffer_writer::
  write_type (data_type t)
  {
    if (!type_checked_)
      return;

    uint8_t v (static_cast<uint8_t> (t));

    if (bit_mode_)
      write_bits (v, 5);
    else
      out_.push_back (v);
  }

  void buffer_writer::
  write_type_checked ()
  {
    LIBOBE_PRE (bit_mode_);

    write_bits (type_checked_ ? 1 : 0, 1);
  }

  void buffer_writer::
  write_integer (data_type t, uint64_t v, size_t n)
  {
    LIBOBE_PRE (n <= 8);

    write_type (t);

    if (bit_mode_)
      write_bits (v, n * 8);
    else
    {
      for (size_t i (0); i != n; ++i)
        out_.push_back (static_cast<uint8_t> (v >> (i * 8)));
    }
  }

  void buffer_writer::
  write_bool (bool v)
  {
    write_type (data_type::boolean);

    if (bit_mode_)
      write_bits (v ? 1 : 0, 1);
    else
      out_.push_back (v ? 1 : 0);
  }

  void buffer_writer::
  write_int8 (int8_t v)
  {
    write_integer (data_type::int8, static_cast<uint8_t> (v), 1);
  }

  void buffer_writer::
  write_uint8 (uint8_t v)
  {
    write_integer (data_type::uint8, v, 1);
  }

  void buffer_writer::
  write_int16 (int16_t v)
  {
    write_integer (data_type::int16, static_cast<uint16_t> (v), 2);
  }

  void buffer_writer::
  write_uint16 (uint16_t v)
  {
    write_integer (data_type::uint16, v, 2);
  }

  void buffer_writer::
  write_int32 (int32_t v)
  {
    write_integer (data_type::int32, static_cast<uint32_t> (v), 4);
  }

  void buffer_writer::
  write_uint32 (uint32_t v)
  {
    write_integer (data_type::uint32, v, 4);
  }

  void buffer_writer::
  write_int64 (int64_t v)
  {
    write_integer (data_type::int64, static_cast<uint64_t> (v), 8);
  }

  void buffer_writer::
  write_uint64 (uint64_t v)
  {
    write_integer (data_type::uint64, v, 8);
  }

  void buffer_writer::
  write_string (string_view s)
  {
    LIBOBE_PRE (s.find ('\0') == string_view::npos);

    write_type (data_type::string);

    write_bytes (reinterpret_cast<const uint8_t*> (s.data ()), s.size ());

    uint8_t z (0);
    write_bytes (&z, 1);
  }

  void buffer_writer::
  write_blob (const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (n <= UINT32_MAX);

    write_type (data_type::blob);
    write_uint32 (static_cast<uint32_t> (n));
    write_bytes (d, n);
  }
}
