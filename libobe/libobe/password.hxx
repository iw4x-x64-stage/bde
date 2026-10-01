// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_PASSWORD_HXX
#define LIBOBE_PASSWORD_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Password hashing.
  //
  // Passwords are hashed with Argon2id (RFC 9106) and kept in the PHC
  // string format, which records the parameters along with the salt and
  // the hash (both in base64 without the padding), so that the parameters
  // can be raised over time without invalidating the existing hashes:
  //
  // $argon2id$v=19$m=<memory>,t=<passes>,p=<lanes>$<salt>$<hash>
  //
  // Throw crypto_error (see crypto.hxx) if the cryptography library fails.

  // The cost of hashing a password: the memory in KiB, the number of passes
  // over it, and the number of lanes (degree of parallelism, although the
  // lanes are always computed in a single thread).
  //
  // The default is the minimum that the OWASP Password Storage Cheat Sheet
  // recommends (19 MiB, 2 passes, 1 lane), which takes in the order of 50
  // milliseconds.
  //
  struct password_cost
  {
    uint32_t memory = 19456;
    uint32_t passes = 2;
    uint32_t lanes  = 1;
  };

  const size_t password_salt_size = 16;
  const size_t password_hash_size = 32;

  // The passwords are between these many characters (Unicode code points in
  // UTF-8) long, which follows NIST SP 800-63B: no composition rules, but a
  // reasonable minimum and a maximum that is generous for passphrases yet
  // bounds the hashing work.
  //
  const size_t min_password_length = 10;
  const size_t max_password_length = 256;

  // Return the reason the password is unacceptable (for example, "password
  // must be at least 10 characters long") or nullopt if it is acceptable.
  //
  LIBOBE_SYMEXPORT optional<string>
  password_problem (string_view);

  // Hash the password with a random salt.
  //
  LIBOBE_SYMEXPORT string
  hash_password (string_view, const password_cost& = password_cost ());

  // Hash the password with the specified salt, which must be between 8 and
  // 64 bytes long. Normally only useful for testing.
  //
  LIBOBE_SYMEXPORT string
  hash_password (string_view,
                 const password_cost&,
                 const uint8_t* salt, size_t salt_size);

  // Return true if the password matches the hash, comparing them in
  // constant time. Throw invalid_argument if the hash is not in the format
  // above or its parameters are outside the sane limits (for example, more
  // than 1 GiB of memory).
  //
  LIBOBE_SYMEXPORT bool
  verify_password (string_view password, string_view hash);

  // Return true if the hash was made with a cost other than the specified
  // one (and so should be remade when the password is next verified).
  // Throw invalid_argument as above.
  //
  LIBOBE_SYMEXPORT bool
  password_rehash (string_view hash, const password_cost& = password_cost ());
}

#endif // LIBOBE_PASSWORD_HXX
