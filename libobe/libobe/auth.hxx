// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_AUTH_HXX
#define LIBOBE_AUTH_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/crypto.hxx>

#include <libobe/export.hxx>

namespace obe
{
  enum class title_id: uint32_t
  {
    iw4 = 2010
  };

  // Authentication.
  //
  // The client authenticates with the auth service over HTTP, which
  // replies with a ticket and a proof. The ticket tells the client its
  // identity and session key. The proof is opaque to the client, which
  // presents it to the lobby service when connecting to prove the same.
  //
  // Both are valid for auth_lifetime, which is only how long the client
  // has to connect: a session outlives them.
  //
  constexpr duration auth_lifetime = std::chrono::minutes (5);

  // The username must fit into both the ticket and the proof.
  //
  const size_t max_username_size = 54;

  enum class ticket_type: uint8_t
  {
    user_to_service = 0,
    host_to_service = 1,
    user_to_host    = 2
  };

  struct auth_ticket
  {
    ticket_type type = ticket_type::user_to_service;
    title_id    title;
    timestamp   issued;
    timestamp   expires;
    uint64_t    license_id;
    uint64_t    user_id;
    string      username;
    session_key key;
  };

  // Encode the ticket as the client expects it: the 0xefbdadde magic
  // number, the type, title, issue and expiration times (as 32-bit Unix
  // times), license and user ids, NUL-padded 64-byte username, and session
  // key, all little-endian and padded with zeros to 128 bytes.
  //
  using ticket_data = array<uint8_t, 128>;

  LIBOBE_SYMEXPORT ticket_data
  encode_ticket (const auth_ticket&);

  struct auth_proof
  {
    title_id    title;
    timestamp   expires;
    uint64_t    user_id;
    string      username;
    session_key key;
  };

  // Proof keys.
  //
  // Proofs are sealed with keys that only live in memory and are rotated
  // every proof_key_period, with the previous keys kept until the proofs
  // sealed with them expire. So a restart invalidates the proofs issued so
  // far, which is harmless since the clients just authenticate again.
  //
  // Note that this is plain data owned by (and only accessed from) the
  // service loop.
  //
  constexpr duration proof_key_period = std::chrono::minutes (5);
  constexpr size_t   proof_key_count = 2;

  // A key is replaced after (proof_key_count - 1) periods of having been
  // current, by when the proofs it sealed must have expired.
  //
  static_assert ((proof_key_count - 1) * proof_key_period >= auth_lifetime);

  struct proof_key
  {
    aead_key  key;
    timestamp created; // Unused if epoch.
  };

  struct proof_keys
  {
    array<proof_key, proof_key_count> keys {};
    size_t                            current = 0;
  };

  // Seal the proof with the current key, first rotating the keys if the
  // current one is due. The resulting 128 bytes are the key slot, nonce,
  // and tag in the clear followed by the sealed title, expiration time
  // (Unix time), user id, session key, and username size and data.
  //
  using proof_data = array<uint8_t, 128>;

  LIBOBE_SYMEXPORT proof_data
  seal_proof (proof_keys&, const auth_proof&, timestamp now);

  // Open the proof, returning nullopt if it is not authentic (that is, not
  // sealed by us with one of the kept keys) or has expired.
  //
  LIBOBE_SYMEXPORT optional<auth_proof>
  open_proof (const proof_keys&, const proof_data&, timestamp now);
}

#endif // LIBOBE_AUTH_HXX
