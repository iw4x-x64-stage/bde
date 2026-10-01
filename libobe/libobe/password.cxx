// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/password.hxx>

#include <openssl/err.h>
#include <openssl/kdf.h>
#include <openssl/crypto.h>      // CRYPTO_memcmp()
#include <openssl/params.h>
#include <openssl/core_names.h>

#include <charconv> // from_chars()

#include <libobe/base64.hxx>
#include <libobe/crypto.hxx>

using namespace std;

namespace obe
{
  // The sane limits of the parameters of the hashes we verify, which bound
  // the work a corrupted (or planted) hash can make us do.
  //
  const uint32_t max_memory = 1024 * 1024; // KiB (1 GiB).
  const uint32_t max_passes = 64;
  const uint32_t max_lanes  = 16;

  const size_t min_salt_size = 8,  max_salt_size = 64;
  const size_t min_hash_size = 16, max_hash_size = 64;

  [[noreturn]] static void
  throw_crypto_error (const string& what)
  {
    string m (what);

    if (unsigned long e = ERR_get_error ())
    {
      char b[256];
      ERR_error_string_n (e, b, sizeof (b));

      m += ": ";
      m += b;
    }

    ERR_clear_error ();
    throw crypto_error (m);
  }

  optional<string>
  password_problem (string_view p)
  {
    // Count the code points as the bytes that do not continue one.
    //
    size_t n (0);
    for (char c: p)
    {
      if ((static_cast<unsigned char> (c) & 0xc0) != 0x80)
        ++n;

      if (c == '\0')
        return "password must not contain the NUL character";
    }

    if (n < min_password_length)
      return "password must be at least " + to_string (min_password_length) +
             " characters long";

    if (n > max_password_length)
      return "password must be at most " + to_string (max_password_length) +
             " characters long";

    return nullopt;
  }

  struct kdf_deleter
  {
    void operator() (EVP_KDF* k) const noexcept {EVP_KDF_free (k);}
    void operator() (EVP_KDF_CTX* c) const noexcept {EVP_KDF_CTX_free (c);}
  };

  // Derive the Argon2id hash of the password into the buffer.
  //
  static void
  argon2id (string_view password,
            const password_cost& c,
            const uint8_t* salt, size_t salt_size,
            uint8_t* out, size_t out_size)
  {
    unique_ptr<EVP_KDF, kdf_deleter> k (
      EVP_KDF_fetch (nullptr, "ARGON2ID", nullptr));

    if (k == nullptr)
      throw_crypto_error ("unable to fetch Argon2id implementation");

    unique_ptr<EVP_KDF_CTX, kdf_deleter> x (EVP_KDF_CTX_new (k.get ()));

    if (x == nullptr)
      throw_crypto_error ("unable to create Argon2id context");

    // Note that OSSL_PARAM wants non-const pointers, although it only reads
    // the inputs.
    //
    uint32_t memory (c.memory);
    uint32_t passes (c.passes);
    uint32_t lanes (c.lanes);
    uint32_t threads (1);

    OSSL_PARAM ps[] = {
      OSSL_PARAM_construct_uint32 (OSSL_KDF_PARAM_ITER, &passes),
      OSSL_PARAM_construct_uint32 (OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
      OSSL_PARAM_construct_uint32 (OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
      OSSL_PARAM_construct_uint32 (OSSL_KDF_PARAM_THREADS, &threads),
      OSSL_PARAM_construct_octet_string (
        OSSL_KDF_PARAM_SALT,
        const_cast<uint8_t*> (salt), salt_size),
      OSSL_PARAM_construct_octet_string (
        OSSL_KDF_PARAM_PASSWORD,
        const_cast<char*> (password.data ()), password.size ()),
      OSSL_PARAM_construct_end ()};

    if (EVP_KDF_derive (x.get (), out, out_size, ps) != 1)
      throw_crypto_error ("unable to derive Argon2id hash");
  }

  string
  hash_password (string_view p,
                 const password_cost& c,
                 const uint8_t* salt, size_t salt_size)
  {
    LIBOBE_PRE (salt != nullptr);
    LIBOBE_PRE (salt_size >= min_salt_size && salt_size <= max_salt_size);

    array<uint8_t, password_hash_size> h;
    argon2id (p, c, salt, salt_size, h.data (), h.size ());

    return "$argon2id$v=19$m=" + to_string (c.memory) +
           ",t=" + to_string (c.passes) +
           ",p=" + to_string (c.lanes) +
           '$' + base64_encode (salt, salt_size, false /* pad */) +
           '$' + base64_encode (h.data (), h.size (), false /* pad */);
  }

  string
  hash_password (string_view p, const password_cost& c)
  {
    array<uint8_t, password_salt_size> s;
    random_bytes (s.data (), s.size ());

    return hash_password (p, c, s.data (), s.size ());
  }

  // A hash in the PHC string format, parsed.
  //
  struct parsed_hash
  {
    password_cost   cost;
    vector<uint8_t> salt;
    vector<uint8_t> hash;
  };

  static parsed_hash
  parse_hash (string_view s)
  {
    auto fail = [] () -> invalid_argument
    {
      return invalid_argument ("invalid password hash");
    };

    // Consume the prefix if the string starts with it.
    //
    auto skip = [&s] (string_view p)
    {
      if (s.substr (0, p.size ()) != p)
        return false;

      s.remove_prefix (p.size ());
      return true;
    };

    // Consume the decimal number in the range, without leading zeros.
    //
    auto number = [&s, &fail] (uint32_t min, uint32_t max)
    {
      uint32_t r;
      from_chars_result x (from_chars (s.data (), s.data () + s.size (), r));

      if (x.ec != errc () || (s[0] == '0' && x.ptr != s.data () + 1) ||
          r < min || r > max)
        throw fail ();

      s.remove_prefix (x.ptr - s.data ());
      return r;
    };

    // Consume the base64 field up to the next '$' (or the end).
    //
    auto field = [&s, &fail] (size_t min, size_t max)
    {
      size_t n (s.find ('$'));
      if (n == string_view::npos)
        n = s.size ();

      optional<vector<uint8_t>> r (base64_decode (s.substr (0, n),
                                                  false /* pad */));
      if (!r || r->size () < min || r->size () > max)
        throw fail ();

      s.remove_prefix (n);
      return move (*r);
    };

    parsed_hash r;

    if (!skip ("$argon2id$v=19$m="))
      throw fail ();

    r.cost.memory = number (8, max_memory);

    if (!skip (",t="))
      throw fail ();

    r.cost.passes = number (1, max_passes);

    if (!skip (",p="))
      throw fail ();

    r.cost.lanes = number (1, max_lanes);

    // Argon2 needs at least 8 KiB of memory per lane.
    //
    if (r.cost.memory < 8 * r.cost.lanes)
      throw fail ();

    if (!skip ("$"))
      throw fail ();

    r.salt = field (min_salt_size, max_salt_size);

    if (!skip ("$"))
      throw fail ();

    r.hash = field (min_hash_size, max_hash_size);

    if (!s.empty ())
      throw fail ();

    return r;
  }

  bool
  verify_password (string_view p, string_view h)
  {
    parsed_hash ph (parse_hash (h));

    vector<uint8_t> d (ph.hash.size ());
    argon2id (p, ph.cost,
              ph.salt.data (), ph.salt.size (),
              d.data (), d.size ());

    return CRYPTO_memcmp (d.data (), ph.hash.data (), d.size ()) == 0;
  }

  bool
  password_rehash (string_view h, const password_cost& c)
  {
    parsed_hash ph (parse_hash (h));

    return ph.cost.memory != c.memory ||
           ph.cost.passes != c.passes ||
           ph.cost.lanes  != c.lanes  ||
           ph.salt.size () != password_salt_size ||
           ph.hash.size () != password_hash_size;
  }
}
