// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_TOTP_HXX
#define LIBOBE_TOTP_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Time-based one-time passwords (RFC 6238), as the authenticator apps
  // generate them: HMAC-SHA1, 6 digits, and a 30-second period, which are
  // the parameters that every app supports.
  //
  // Throw crypto_error (see crypto.hxx) if the cryptography library fails.

  // The size of the secrets we generate (160 bits, as RFC 4226 recommends).
  //
  const size_t  totp_secret_size = 20;
  const int64_t totp_period = 30;
  const size_t  totp_digits = 6;

  // Return the HOTP value (RFC 4226) of the counter, truncated to the
  // number of digits (between 6 and 9).
  //
  LIBOBE_SYMEXPORT uint32_t
  hotp (const uint8_t* key, size_t key_size,
        uint64_t counter,
        size_t digits = totp_digits);

  // Return the time step (the RFC 6238 T value) of the Unix time.
  //
  inline int64_t
  totp_step (int64_t now)
  {
    return now / totp_period;
  }

  // Return the time step the code is for if it is valid for one of the
  // steps within the window around the current one (to allow for the clock
  // drift and the time it takes to type the code in) and is for a later
  // step than the last one used, and nullopt otherwise. The latter makes
  // each code single-use. The spaces in the code (which some apps show in
  // the middle) are ignored.
  //
  LIBOBE_SYMEXPORT optional<int64_t>
  verify_totp (const uint8_t* key, size_t key_size,
               string_view code,
               int64_t now,
               int64_t last_step,
               int64_t window = 1);

  // Return the key URI (otpauth://totp/...) for the authenticator apps,
  // which they take from a QR code, with the issuer and the account to
  // label the key with (see the Google Authenticator "Key Uri Format").
  //
  LIBOBE_SYMEXPORT string
  totp_uri (string_view issuer,
            string_view account,
            const uint8_t* key, size_t key_size);
}

#endif // LIBOBE_TOTP_HXX
