// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_BUFFER_HXX
#define LIBOBE_BUFFER_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Demonware message buffers.
  //
  // A message is a sequence of values, each optionally preceded by its type
  // (a type-checked buffer). A buffer is read and written in one of two
  // modes. In the byte mode values occupy whole little-endian bytes and a
  // type occupies a byte. In the bit mode everything is packed into a
  // stream of bits, least significant first, with a type occupying 5 bits
  // and a boolean a single bit. Messages start in the byte mode and most of
  // them switch to the bit mode after their header.
  //
  // Only the types that IW4x exchanges are supported.
  //
  enum class data_type: uint8_t
  {
    boolean = 0x01,
    int8    = 0x02,
    uint8   = 0x03,
    int16   = 0x05,
    uint16  = 0x06,
    int32   = 0x07,
    uint32  = 0x08,
    int64   = 0x09,
    uint64  = 0x0a,
    string  = 0x10,
    blob    = 0x13
  };

  // Thrown if a message is malformed, for example, if it ends prematurely
  // or contains a value of a type other than the one expected.
  //
  struct LIBOBE_SYMEXPORT buffer_error: runtime_error
  {
    using runtime_error::runtime_error;
  };

  // Read values from a message.
  //
  // The reader references the message data rather than copying it, so the
  // data must outlive the reader.
  //
  class LIBOBE_SYMEXPORT buffer_reader
  {
  public:
    buffer_reader (const uint8_t* data, size_t size) noexcept;

    // Note that switching from the bit mode to the byte mode skips the rest
    // of a partially read byte.
    //
    bool
    bit_mode () const noexcept {return bit_mode_;}

    void
    bit_mode (bool) noexcept;

    bool
    type_checked () const noexcept {return type_checked_;}

    void
    type_checked (bool v) noexcept {type_checked_ = v;}

    // Read the flag (a single bit) that says whether the rest of the
    // message is type-checked, which starts the bit mode part of a
    // message, and set the type checking accordingly.
    //
    void
    read_type_checked ();

    bool
    read_bool ();

    int8_t
    read_int8 ();

    uint8_t
    read_uint8 ();

    int16_t
    read_int16 ();

    uint16_t
    read_uint16 ();

    int32_t
    read_int32 ();

    uint32_t
    read_uint32 ();

    int64_t
    read_int64 ();

    uint64_t
    read_uint64 ();

    // A NUL-terminated string.
    //
    string
    read_string ();

    // A blob, that is, its size as uint32 followed by its bytes.
    //
    vector<uint8_t>
    read_blob ();

    // Read the specified number (at most 64) of untyped bits in the bit
    // mode, returning them as an integer whose least significant bit is the
    // first one read.
    //
    uint64_t
    read_bits (size_t);

    // Read the specified number of untyped bytes.
    //
    void
    read_bytes (uint8_t*, size_t);

    // Return true if the next value is of the specified type, which is
    // never the case in a buffer that is not type-checked.
    //
    bool
    next_is (data_type);

    // Return the number of bits or whole bytes left to read.
    //
    size_t
    remaining_bits () const noexcept {return size_ * 8 - position_;}

    size_t
    remaining_bytes () const noexcept {return size_ - (position_ + 7) / 8;}

  private:
    uint8_t
    read_type ();

    void
    expect (data_type);

    // Read an integer of the specified type and size in bytes.
    //
    uint64_t
    read_integer (data_type, size_t);

  private:
    const uint8_t* data_;
    size_t         size_;
    size_t         position_ = 0; // In bits.
    bool           bit_mode_ = false;
    bool           type_checked_ = false;
  };

  // Write values into a message.
  //
  // The writer appends to the specified buffer. In the bit mode the last
  // byte is only appended once it is complete or the writer is flushed,
  // which happens implicitly when switching to the byte mode.
  //
  class LIBOBE_SYMEXPORT buffer_writer
  {
  public:
    explicit
    buffer_writer (vector<uint8_t>&) noexcept;

    bool
    bit_mode () const noexcept {return bit_mode_;}

    void
    bit_mode (bool);

    bool
    type_checked () const noexcept {return type_checked_;}

    void
    type_checked (bool v) noexcept {type_checked_ = v;}

    // Write the type-checked flag (see buffer_reader::read_type_checked())
    // according to the current type checking.
    //
    void
    write_type_checked ();

    void
    write_bool (bool);

    void
    write_int8 (int8_t);

    void
    write_uint8 (uint8_t);

    void
    write_int16 (int16_t);

    void
    write_uint16 (uint16_t);

    void
    write_int32 (int32_t);

    void
    write_uint32 (uint32_t);

    void
    write_int64 (int64_t);

    void
    write_uint64 (uint64_t);

    // Write a NUL-terminated string, which must not itself contain NUL.
    //
    void
    write_string (string_view);

    void
    write_blob (const uint8_t*, size_t);

    // Write the specified number (at most 64) of least significant bits of
    // the value in the bit mode, the least significant one first.
    //
    void
    write_bits (uint64_t, size_t);

    void
    write_bytes (const uint8_t*, size_t);

    // Append the partially written last byte, if any, padding it with zero
    // bits.
    //
    void
    flush ();

  private:
    void
    write_type (data_type);

    // Write the specified number of least significant bytes of the value as
    // an integer of the specified type.
    //
    void
    write_integer (data_type, uint64_t, size_t);

  private:
    vector<uint8_t>& out_;
    uint64_t         pending_ = 0;       // Bits not yet appended.
    size_t           pending_size_ = 0;  // Always less than 8 between calls.
    bool             bit_mode_ = false;
    bool             type_checked_ = false;
  };
}

#endif // LIBOBE_BUFFER_HXX
