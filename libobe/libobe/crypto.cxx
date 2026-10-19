// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/crypto.hxx>

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <climits>   // INT_MAX
#include <algorithm> // copy()

#include <libobe/tiger.hxx>

using namespace std;

namespace obe
{
  // Throw crypto_error describing what failed and, if known, why.
  //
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

  void
  random_bytes (uint8_t* b, size_t n)
  {
    LIBOBE_PRE (b != nullptr || n == 0);
    LIBOBE_PRE (n <= INT_MAX);

    if (n != 0 && RAND_bytes (b, static_cast<int> (n)) != 1)
      throw_crypto_error ("unable to generate random bytes");
  }

  sha256_digest
  sha256 (const uint8_t* d, size_t n)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    sha256_digest r;
    unsigned int rn;

    if (EVP_Digest (d, n, r.data (), &rn, EVP_sha256 (), nullptr) != 1)
      throw_crypto_error ("unable to calculate SHA-256 digest");

    LIBOBE_ASSERT (rn == r.size ());
    return r;
  }

  uint32_t
  random_iv_seed ()
  {
    uint8_t b[4];
    random_bytes (b, sizeof (b));

    return static_cast<uint32_t> (b[0])       |
           static_cast<uint32_t> (b[1]) <<  8 |
           static_cast<uint32_t> (b[2]) << 16 |
           static_cast<uint32_t> (b[3]) << 24;
  }

  message_iv
  message_iv_from_seed (uint32_t s) noexcept
  {
    uint8_t b[4] = {static_cast<uint8_t> (s),
                    static_cast<uint8_t> (s >> 8),
                    static_cast<uint8_t> (s >> 16),
                    static_cast<uint8_t> (s >> 24)};

    tiger_digest d (tiger (b, sizeof (b)));

    message_iv r;
    copy (d.begin (), d.begin () + r.size (), r.begin ());
    return r;
  }

  struct cipher_deleter
  {
    void
    operator() (EVP_CIPHER* c) const noexcept {EVP_CIPHER_free (c);}
  };

  struct context_deleter
  {
    void
    operator() (EVP_CIPHER_CTX* x) const noexcept {EVP_CIPHER_CTX_free (x);}
  };

  using cipher_ptr  = unique_ptr<EVP_CIPHER, cipher_deleter>;
  using context_ptr = unique_ptr<EVP_CIPHER_CTX, context_deleter>;

  // Fetch the cipher by name.
  //
  // Fetching explicitly (and only once) rather than using, say,
  // EVP_des_ede3_cbc() saves OpenSSL from looking the algorithm up for
  // every message.
  //
  static cipher_ptr
  fetch_cipher (const char* n)
  {
    cipher_ptr r (EVP_CIPHER_fetch (nullptr, n, nullptr));

    if (r == nullptr)
      throw_crypto_error (string ("unable to fetch ") + n + " cipher");

    return r;
  }

  static context_ptr
  make_context ()
  {
    context_ptr r (EVP_CIPHER_CTX_new ());

    if (r == nullptr)
      throw_crypto_error ("unable to create cipher context");

    return r;
  }

  static const EVP_CIPHER&
  des_ede3_cbc ()
  {
    static const cipher_ptr r (fetch_cipher ("DES-EDE3-CBC"));
    return *r;
  }

  static const EVP_CIPHER&
  aes_256_gcm ()
  {
    static const cipher_ptr r (fetch_cipher ("AES-256-GCM"));
    return *r;
  }

  void
  check_ciphers ()
  {
    // Note that a static whose initialization threw is initialized again on
    // the next call, so a failure here is not sticky.
    //
    des_ede3_cbc ();
    aes_256_gcm ();
  }

  // Encrypt or decrypt the whole number of blocks in place without padding.
  //
  static void
  cbc_crypt (const EVP_CIPHER& c,
             bool encrypt,
             const uint8_t* key,
             const uint8_t* iv,
             uint8_t* d, size_t n)
  {
    LIBOBE_PRE (n % static_cast<size_t> (EVP_CIPHER_get_block_size (&c)) == 0);
    LIBOBE_PRE (n <= INT_MAX);

    context_ptr x (make_context ());

    if (EVP_CipherInit_ex2 (
          x.get (), &c, key, iv, encrypt ? 1 : 0, nullptr) != 1 ||
        EVP_CIPHER_CTX_set_padding (x.get (), 0) != 1)
      throw_crypto_error ("unable to initialize cipher");

    // Note that OpenSSL allows the input and output to be the same buffer.
    //
    int m (0), f (0);

    if (EVP_CipherUpdate (x.get (), d, &m, d, static_cast<int> (n)) != 1 ||
        EVP_CipherFinal_ex (x.get (), d + m, &f) != 1)
      throw_crypto_error (encrypt ? "unable to encrypt" : "unable to decrypt");

    LIBOBE_ASSERT (static_cast<size_t> (m + f) == n);
  }

  void
  encrypt_message (vector<uint8_t>& m,
                   const session_key& k,
                   const message_iv& iv)
  {
    m.resize ((m.size () + 7) / 8 * 8, 0);

    cbc_crypt (des_ede3_cbc (), true,
               k.data (), iv.data (),
               m.data (), m.size ());
  }

  void
  decrypt_message (uint8_t* d, size_t n,
                   const session_key& k,
                   const message_iv& iv)
  {
    LIBOBE_PRE (d != nullptr || n == 0);
    LIBOBE_PRE (n % 8 == 0);

    cbc_crypt (des_ede3_cbc (), false,
               k.data (), iv.data (),
               d, n);
  }

  uint32_t
  message_hmac (const uint8_t* d, size_t n, const session_key& k)
  {
    LIBOBE_PRE (d != nullptr || n == 0);

    uint8_t h[EVP_MAX_MD_SIZE];
    unsigned int hn;

    if (HMAC (EVP_sha1 (),
              k.data (), static_cast<int> (k.size ()),
              d, n,
              h, &hn) == nullptr)
      throw_crypto_error ("unable to calculate HMAC");

    LIBOBE_ASSERT (hn >= 4);

    return static_cast<uint32_t> (h[0])       |
           static_cast<uint32_t> (h[1]) <<  8 |
           static_cast<uint32_t> (h[2]) << 16 |
           static_cast<uint32_t> (h[3]) << 24;
  }

  // Initialize the GCM context and feed it the additional data.
  //
  static context_ptr
  gcm_context (bool encrypt,
               const aead_key& k,
               const aead_nonce& iv,
               const uint8_t* ad, size_t an)
  {
    LIBOBE_PRE (ad != nullptr || an == 0);
    LIBOBE_PRE (an <= INT_MAX);

    context_ptr x (make_context ());

    // Note that 12 bytes is the default GCM IV length.
    //
    if (EVP_CipherInit_ex2 (x.get (),
                            &aes_256_gcm (),
                            k.data (), iv.data (),
                            encrypt ? 1 : 0,
                            nullptr) != 1)
      throw_crypto_error ("unable to initialize cipher");

    int m;
    if (an != 0 &&
        EVP_CipherUpdate (
          x.get (), nullptr, &m, ad, static_cast<int> (an)) != 1)
      throw_crypto_error ("unable to authenticate additional data");

    return x;
  }

  aead_tag
  aead_seal (uint8_t* d, size_t n,
             const uint8_t* ad, size_t an,
             const aead_key& k,
             const aead_nonce& iv)
  {
    LIBOBE_PRE (d != nullptr || n == 0);
    LIBOBE_PRE (n <= INT_MAX);

    context_ptr x (gcm_context (true, k, iv, ad, an));

    int m (0), f (0);
    aead_tag r;

    if ((n != 0 &&
         EVP_EncryptUpdate (x.get (), d, &m, d, static_cast<int> (n)) != 1) ||
        EVP_EncryptFinal_ex (x.get (), d + m, &f) != 1 ||
        EVP_CIPHER_CTX_ctrl (x.get (),
                             EVP_CTRL_AEAD_GET_TAG,
                             static_cast<int> (r.size ()),
                             r.data ()) != 1)
      throw_crypto_error ("unable to encrypt");

    LIBOBE_ASSERT (static_cast<size_t> (m + f) == n);
    return r;
  }

  bool
  aead_open (uint8_t* d, size_t n,
             const uint8_t* ad, size_t an,
             const aead_key& k,
             const aead_nonce& iv,
             const aead_tag& t)
  {
    LIBOBE_PRE (d != nullptr || n == 0);
    LIBOBE_PRE (n <= INT_MAX);

    context_ptr x (gcm_context (false, k, iv, ad, an));

    // OpenSSL wants a non-const tag even though it only copies it.
    //
    aead_tag c (t);

    int m (0);

    if ((n != 0 &&
         EVP_DecryptUpdate (x.get (), d, &m, d, static_cast<int> (n)) != 1) ||
        EVP_CIPHER_CTX_ctrl (x.get (),
                             EVP_CTRL_AEAD_SET_TAG,
                             static_cast<int> (c.size ()),
                             c.data ()) != 1)
      throw_crypto_error ("unable to decrypt");

    // Failing the final step means the data is not authentic rather than
    // an error.
    //
    int f (0);
    if (EVP_DecryptFinal_ex (x.get (), d + m, &f) != 1)
    {
      ERR_clear_error ();
      return false;
    }

    LIBOBE_ASSERT (static_cast<size_t> (m + f) == n);
    return true;
  }
}
