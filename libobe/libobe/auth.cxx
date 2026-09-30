// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/auth.hxx>

#include <cstring> // memcpy(), memchr()

using namespace std;

namespace obe
{
  using std::chrono::seconds;
  using std::chrono::duration_cast;

  // Write the little-endian integer at the position, advancing it.
  //
  template <typename T>
  static inline void
  put (uint8_t*& p, T v) noexcept
  {
    using U = make_unsigned_t<T>;

    U u (static_cast<U> (v));
    for (size_t i (0); i != sizeof (T); ++i)
      *p++ = static_cast<uint8_t> (u >> (i * 8));
  }

  template <typename T>
  static inline T
  get (const uint8_t*& p) noexcept
  {
    using U = make_unsigned_t<T>;

    U u (0);
    for (size_t i (0); i != sizeof (T); ++i)
      u |= static_cast<U> (static_cast<U> (*p++) << (i * 8));

    return static_cast<T> (u);
  }

  static inline int64_t
  unix_time (timestamp t) noexcept
  {
    return duration_cast<seconds> (t.time_since_epoch ()).count ();
  }

  static inline timestamp
  from_unix_time (int64_t s) noexcept
  {
    return timestamp (duration_cast<duration> (seconds (s)));
  }

  static inline bool
  valid_username (const string& n) noexcept
  {
    return n.size () <= max_username_size &&
           memchr (n.data (), '\0', n.size ()) == nullptr;
  }

  static const uint32_t ticket_magic (0xefbdadde);

  ticket_data
  encode_ticket (const auth_ticket& t)
  {
    LIBOBE_PRE (valid_username (t.username));

    ticket_data r {};
    uint8_t* p (r.data ());

    put (p, ticket_magic);
    put (p, static_cast<uint8_t> (t.type));
    put (p, static_cast<uint32_t> (t.title));

    // The client only has room for 32 bits (which wrap in 2106).
    //
    put (p, static_cast<uint32_t> (unix_time (t.issued)));
    put (p, static_cast<uint32_t> (unix_time (t.expires)));

    put (p, t.license_id);
    put (p, t.user_id);

    memcpy (p, t.username.data (), t.username.size ());
    p += 64;

    memcpy (p, t.key.data (), t.key.size ());
    p += t.key.size ();

    // Followed by 4 bytes of what appears to be an unused hash.
    //
    p += 4;

    LIBOBE_ASSERT (p <= r.data () + r.size ());
    return r;
  }

  // The proof layout: the key slot, nonce, and tag, followed by the sealed
  // data.
  //
  static const size_t proof_slot   = 0;
  static const size_t proof_nonce  = 1;
  static const size_t proof_tag    = proof_nonce + sizeof (aead_nonce);
  static const size_t proof_sealed = proof_tag + sizeof (aead_tag);

  static_assert (proof_sealed + 4 + 8 + 8 + sizeof (session_key) + 1 +
                 max_username_size == sizeof (proof_data));

  static inline bool
  used (const proof_key& k) noexcept
  {
    return k.created != timestamp ();
  }

  proof_data
  seal_proof (proof_keys& ks, const auth_proof& a, timestamp now)
  {
    LIBOBE_PRE (valid_username (a.username));

    // Rotate the keys if the current one is due (or there is none yet).
    //
    {
      proof_key& k (ks.keys[ks.current]);

      if (!used (k) || now - k.created >= proof_key_period)
      {
        if (used (k))
          ks.current = (ks.current + 1) % ks.keys.size ();

        proof_key& n (ks.keys[ks.current]);
        random_bytes (n.key.data (), n.key.size ());
        n.created = now;
      }
    }

    const proof_key& k (ks.keys[ks.current]);

    proof_data r {};
    r[proof_slot] = static_cast<uint8_t> (ks.current);

    aead_nonce nonce;
    random_bytes (nonce.data (), nonce.size ());
    memcpy (r.data () + proof_nonce, nonce.data (), nonce.size ());

    uint8_t* p (r.data () + proof_sealed);

    put (p, static_cast<uint32_t> (a.title));
    put (p, unix_time (a.expires));
    put (p, a.user_id);

    memcpy (p, a.key.data (), a.key.size ());
    p += a.key.size ();

    put (p, static_cast<uint8_t> (a.username.size ()));
    memcpy (p, a.username.data (), a.username.size ());

    // Seal everything after the slot, which is authenticated as the
    // additional data.
    //
    aead_tag t (aead_seal (r.data () + proof_sealed,
                           r.size () - proof_sealed,
                           r.data () + proof_slot, 1,
                           k.key,
                           nonce));

    memcpy (r.data () + proof_tag, t.data (), t.size ());
    return r;
  }

  optional<auth_proof>
  open_proof (const proof_keys& ks, const proof_data& d, timestamp now)
  {
    size_t s (d[proof_slot]);

    if (s >= ks.keys.size ())
      return nullopt;

    // Note that an unused key is all zeros, so trying it would make proofs
    // trivial to forge.
    //
    const proof_key& k (ks.keys[s]);

    if (!used (k) || now - k.created >= proof_key_period + auth_lifetime)
      return nullopt;

    aead_nonce nonce;
    aead_tag   tag;
    memcpy (nonce.data (), d.data () + proof_nonce, nonce.size ());
    memcpy (tag.data (), d.data () + proof_tag, tag.size ());

    proof_data c (d);

    if (!aead_open (c.data () + proof_sealed,
                    c.size () - proof_sealed,
                    c.data () + proof_slot, 1,
                    k.key,
                    nonce,
                    tag))
      return nullopt;

    const uint8_t* p (c.data () + proof_sealed);

    auth_proof r;
    r.title = static_cast<title_id> (get<uint32_t> (p));
    r.expires = from_unix_time (get<int64_t> (p));
    r.user_id = get<uint64_t> (p);

    memcpy (r.key.data (), p, r.key.size ());
    p += r.key.size ();

    // Being authentic, the size must be valid.
    //
    size_t n (get<uint8_t> (p));
    LIBOBE_ASSERT (n <= max_username_size);
    r.username.assign (reinterpret_cast<const char*> (p), n);

    if (now >= r.expires)
      return nullopt;

    return r;
  }
}
