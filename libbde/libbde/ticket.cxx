// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: GPL-3.0-only WITH AdditionRef-IW4x-Exception-1.1

#include <libbde/ticket.hxx>

#include <limits>   // numeric_limits
#include <cstring>  // memcpy(), memchr()
#include <concepts> // unsigned_integral

#include <libopenssl-cxx/types.hxx>
#include <libopenssl-cxx/cipher.hxx>
#include <libopenssl-cxx/random.hxx>

using namespace std;

namespace bde
{
  using std::ranges::copy;

  // Little-endian packing of the ticket fields.
  //
  // The packer appends to a fixed-size buffer and the unpacker reads from
  // one. Both treat running past the end as a programming error since the
  // layouts are fixed and fit by construction.
  //
  namespace
  {
    class packer
    {
    public:
      explicit
      packer (span<uint8_t> d): data_ (d), position_ (0) {}

      void
      next (std::unsigned_integral auto v)
      {
        LIBBDE_PRE (position_ + sizeof (v) <= data_.size ());

        for (size_t i (0); i != sizeof (v); ++i)
          data_[position_++] = static_cast<uint8_t> (v >> (i * 8));
      }

      void
      next (span<const uint8_t> d)
      {
        LIBBDE_PRE (position_ + d.size () <= data_.size ());

        memcpy (data_.data () + position_, d.data (), d.size ());
        position_ += d.size ();
      }

    private:
      span<uint8_t> data_;
      size_t        position_;
    };

    class unpacker
    {
    public:
      explicit
      unpacker (span<const uint8_t> d): data_ (d), position_ (0) {}

      template <std::unsigned_integral T>
      T
      next ()
      {
        LIBBDE_PRE (position_ + sizeof (T) <= data_.size ());

        T r (0);
        for (size_t i (0); i != sizeof (T); ++i)
          r |= static_cast<T> (static_cast<T> (data_[position_++]) << (i * 8));
        return r;
      }

      span<const uint8_t>
      next (size_t n)
      {
        LIBBDE_PRE (position_ + n <= data_.size ());

        span<const uint8_t> r (data_.subspan (position_, n));
        position_ += n;
        return r;
      }

    private:
      span<const uint8_t> data_;
      size_t              position_;
    };
  }

  // Convert between timestamps and the uint32 seconds on the wire.
  //
  static inline bool
  representable (timestamp t) noexcept
  {
    const auto s (
      chrono::duration_cast<chrono::seconds> (t.time_since_epoch ()).count ());

    return s >= 0 && s <= numeric_limits<uint32_t>::max ();
  }

  static inline uint32_t
  to_seconds (timestamp t) noexcept
  {
    LIBBDE_PRE (representable (t));

    return static_cast<uint32_t> (
      chrono::duration_cast<chrono::seconds> (t.time_since_epoch ()).count ());
  }

  static inline timestamp
  from_seconds (uint32_t s) noexcept
  {
    return timestamp (chrono::seconds (s));
  }

  // client_ticket
  //
  client_ticket::
  client_ticket (uint8_t t,
                 title_id ti,
                 timestamp is,
                 timestamp ex,
                 license_id l,
                 user_id u,
                 string n,
                 const session_key& k)
    : type (t),
      title (ti),
      issued (is),
      expires (ex),
      license (l),
      user (u),
      user_name (move (n)),
      key (k)
  {
    LIBBDE_PRE (user_name.size () <= max_user_name);
    LIBBDE_PRE (!user_name.contains ('\0'));
    LIBBDE_PRE (representable (issued) && representable (expires));
  }

  client_ticket::
  client_ticket (span<const uint8_t, ticket_size> d)
  {
    unpacker u (d);

    if (u.next<uint32_t> () != magic)
      throw invalid_input ("invalid client ticket magic");

    type    = u.next<uint8_t> ();
    title   = title_id {u.next<uint32_t> ()};
    issued  = from_seconds (u.next<uint32_t> ());
    expires = from_seconds (u.next<uint32_t> ());
    license = license_id {u.next<uint64_t> ()};
    user    = user_id {u.next<uint64_t> ()};

    {
      const span<const uint8_t> n (u.next (max_user_name + 1));
      const void* e (memchr (n.data (), '\0', n.size ()));

      if (e == nullptr)
        throw invalid_input ("unterminated client ticket user name");

      user_name.assign (reinterpret_cast<const char*> (n.data ()),
                        static_cast<const uint8_t*> (e) - n.data ());
    }

    {
      const span<const uint8_t> k (u.next (key.size ()));
      copy (k, key.begin ());
    }
  }

  ticket_data client_ticket::
  binary () const
  {
    ticket_data r {}; // Zero padding.
    packer p (r);

    p.next (magic);
    p.next (type);
    p.next (to_underlying (title));
    p.next (to_seconds (issued));
    p.next (to_seconds (expires));
    p.next (to_underlying (license));
    p.next (to_underlying (user));

    {
      array<uint8_t, max_user_name + 1> n {};
      memcpy (n.data (), user_name.data (), user_name.size ());
      p.next (n);
    }

    p.next (key);
    return r;
  }

  session_key
  generate_session_key ()
  {
    session_key r;
    openssl::private_random_bytes (as_writable_chars (r));
    return r;
  }

  ticket_key
  generate_ticket_key ()
  {
    ticket_key r;
    openssl::private_random_bytes (as_writable_chars (r));
    return r;
  }

  // ticket_sealer
  //
  // The sealed ticket is the nonce, the ciphertext, and the tag, which leaves
  // 100 bytes for the plaintext.
  //
  static const size_t nonce_size (12);
  static const size_t tag_size (16);
  static const size_t plain_size (ticket_size - nonce_size - tag_size);

  static const uint8_t server_ticket_version (1);

  // Return the ticket cipher, which we fetch once.
  //
  static const openssl::cipher_algorithm&
  aes ()
  {
    static const openssl::cipher_algorithm r ("AES-256-GCM");
    return r;
  }

  ticket_data ticket_sealer::
  seal (const server_ticket& t) const
  {
    LIBBDE_PRE (representable (t.issued) && representable (t.expires));

    // Serialize the plaintext.
    //
    array<uint8_t, plain_size> pt {}; // Zero padding.
    {
      packer p (pt);

      p.next (server_ticket_version);
      p.next (to_underlying (t.title));
      p.next (to_seconds (t.issued));
      p.next (to_seconds (t.expires));
      p.next (to_underlying (t.license));
      p.next (to_underlying (t.user));
      p.next (t.key);
    }

    // Encrypt it into the ticket after a random nonce. The sealed data is
    // the ciphertext followed by the tag, which is what the ticket keeps
    // after the nonce.
    //
    ticket_data r;
    const span<uint8_t> nonce (r.data (), nonce_size);

    openssl::random_bytes (as_writable_chars (nonce));

    const string s (openssl::seal (aes (),
                                   as_chars (key_),
                                   as_chars (nonce),
                                   string_view () /* aad */,
                                   as_chars (pt),
                                   tag_size));

    LIBBDE_ASSERT (s.size () == plain_size + tag_size);
    memcpy (r.data () + nonce_size, s.data (), s.size ());
    return r;
  }

  server_ticket ticket_sealer::
  open (span<const uint8_t, ticket_size> d) const
  {
    // Decrypt and authenticate the plaintext. We report a ticket that fails
    // authentication in our terms, since the library's description doesn't
    // say what it was.
    //
    string pt;
    try
    {
      pt = openssl::open (aes (),
                          as_chars (key_),
                          as_chars (d.first (nonce_size)),
                          string_view () /* aad */,
                          as_chars (d.subspan (nonce_size)),
                          tag_size);
    }
    catch (const openssl::invalid_data&)
    {
      throw invalid_input ("server ticket authentication failed");
    }

    LIBBDE_ASSERT (pt.size () == plain_size);

    // Parse the plaintext.
    //
    unpacker u (as_uint8s (pt));

    if (u.next<uint8_t> () != server_ticket_version)
      throw invalid_input ("unknown server ticket version");

    server_ticket r;
    r.title   = title_id {u.next<uint32_t> ()};
    r.issued  = from_seconds (u.next<uint32_t> ());
    r.expires = from_seconds (u.next<uint32_t> ());
    r.license = license_id {u.next<uint64_t> ()};
    r.user    = user_id {u.next<uint64_t> ()};

    const span<const uint8_t> k (u.next (r.key.size ()));
    copy (k, r.key.begin ());

    return r;
  }
}
