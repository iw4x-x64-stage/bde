// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/account.hxx>

#include <odb/transaction.hxx>

#include <libobe/crypto.hxx>
#include <libobe/storage.hxx>
#include <libobe/storage-odb.hxx>

using namespace std;

namespace obe
{
  using odb::transaction;

  using account_query = odb::query<account>;
  using session_query = odb::query<account_session>;
  using code_query    = odb::query<email_code>;

  // See email_code::purpose.
  //
  enum class code_purpose: uint8_t
  {
    signup = 1,
    reset  = 2
  };

  // The size of the session token in bytes (it is twice as many hex
  // digits), and how often the use of a session is recorded at most.
  //
  const size_t  token_size = 32;
  const int64_t touch_interval = 86400;

  static string
  lower (string_view s)
  {
    string r (s);
    for (char& c: r)
    {
      if (c >= 'A' && c <= 'Z')
        c = static_cast<char> (c - 'A' + 'a');
    }

    return r;
  }

  static string
  hex (const uint8_t* d, size_t n)
  {
    static const char digits[] = "0123456789abcdef";

    string r;
    r.reserve (n * 2);

    for (size_t i (0); i != n; ++i)
    {
      r += digits[d[i] >> 4];
      r += digits[d[i] & 0x0f];
    }

    return r;
  }

  static string
  sha256_hex (string_view s)
  {
    sha256_digest h (sha256 (reinterpret_cast<const uint8_t*> (s.data ()),
                             s.size ()));
    return hex (h.data (), h.size ());
  }

  // Compare the strings in time that only depends on their size.
  //
  static bool
  equal (const string& x, const string& y)
  {
    if (x.size () != y.size ())
      return false;

    unsigned char d (0);
    for (size_t i (0); i != x.size (); ++i)
      d |= static_cast<unsigned char> (x[i] ^ y[i]);

    return d == 0;
  }

  optional<string>
  username_problem (string_view n)
  {
    if (n.size () < min_username_length)
      return "username must be at least " + to_string (min_username_length) +
             " characters long";

    if (n.size () > max_username_length)
      return "username must be at most " + to_string (max_username_length) +
             " characters long";

    auto alnum = [] (char c)
    {
      return (c >= 'a' && c <= 'z') ||
             (c >= 'A' && c <= 'Z') ||
             (c >= '0' && c <= '9');
    };

    if (!alnum (n.front ()))
      return "username must start with a letter or digit";

    for (char c: n)
    {
      if (!alnum (c) && c != '_' && c != '-' && c != '.')
        return "username may only contain letters, digits, '_', '-', "
               "and '.'";
    }

    string l (lower (n));

    static const char* const reserved[] = {
      "admin", "administrator", "iw4x", "mod", "moderator", "obe", "owner",
      "root", "staff", "support", "system"};

    for (const char* r: reserved)
    {
      if (l == r)
        return "username is reserved";
    }

    if (l.compare (0, 5, "iw4x-") == 0)
      return "username is reserved";

    return nullopt;
  }

  string
  generate_code ()
  {
    // Draw a 32-bit number below the largest multiple of a million, for
    // the digits to be uniform.
    //
    const uint32_t limit (4294000000U);

    for (;;)
    {
      uint8_t b[4];
      random_bytes (b, sizeof (b));

      uint32_t v (static_cast<uint32_t> (b[0])       |
                  static_cast<uint32_t> (b[1]) <<  8 |
                  static_cast<uint32_t> (b[2]) << 16 |
                  static_cast<uint32_t> (b[3]) << 24);

      if (v < limit)
      {
        string r (to_string (v % 1000000));
        return string (6 - r.size (), '0') + r;
      }
    }
  }

  template <typename T, typename I>
  static optional<T>
  find (database& db, const I& id)
  {
    T r;
    if (db.find<T> (id, r))
      return r;

    return nullopt;
  }

  template <typename T>
  static optional<T>
  find_one (database& db, const odb::query<T>& q)
  {
    T r;
    if (db.query_one<T> (q, r))
      return r;

    return nullopt;
  }

  static optional<email_code>
  find_code (database& db, const string& email, code_purpose p)
  {
    return find_one<email_code> (
      db,
      code_query::email == email &&
      code_query::purpose == static_cast<uint8_t> (p));
  }

  static account_info
  info (const account& a)
  {
    return account_info {a.user_id, a.email, a.username, a.created};
  }

  // Note: the functions below must be called in a transaction.

  // Return a new user id for an account, one that no account or user (say,
  // from before the accounts) has.
  //
  static uint64_t
  new_user_id (database& db)
  {
    for (;;)
    {
      uint8_t b[6];
      random_bytes (b, sizeof (b));

      uint64_t id (account_id_tag);
      for (size_t i (0); i != sizeof (b); ++i)
        id |= static_cast<uint64_t> (b[i]) << (8 * i);

      if (id != account_id_tag &&
          !find<account> (db, id) &&
          !find<known_user> (db, id))
        return id;
    }
  }

  static session_token
  start_session (database& db,
                 uint64_t user_id,
                 const string& address,
                 const string& agent,
                 int64_t now,
                 const account_policy& p)
  {
    array<uint8_t, token_size> b;
    random_bytes (b.data (), b.size ());

    session_token r {hex (b.data (), b.size ()), now + p.session_lifetime};

    account_session s;
    s.token_hash = sha256_hex (r.token);
    s.user_id = user_id;
    s.created = now;
    s.used = now;
    s.expires = r.expires;
    s.address = address;
    s.agent = agent;

    db.persist (s);
    return r;
  }

  // Return the current code with the purpose for the address, if any,
  // erasing the one that has ended.
  //
  static optional<email_code>
  current_code (database& db,
                const string& email,
                code_purpose pp,
                int64_t now,
                const account_policy& p)
  {
    optional<email_code> c (find_code (db, email, pp));

    if (c && (now >= c->expires || c->attempts >= p.max_code_attempts))
    {
      db.erase (*c);
      c = nullopt;
    }

    return c;
  }

  // Check the code against the current one, counting a wrong code as an
  // attempt. Return the status and, if accepted, the code record.
  //
  static pair<code_status, optional<email_code>>
  check_code (database& db,
              const string& email,
              const string& code,
              code_purpose pp,
              int64_t now,
              const account_policy& p)
  {
    optional<email_code> c (current_code (db, email, pp, now, p));

    if (!c)
      return make_pair (code_status::none, nullopt);

    if (!equal (sha256_hex (code), c->code_hash))
    {
      ++c->attempts;
      db.update (*c);
      return make_pair (code_status::invalid, nullopt);
    }

    return make_pair (code_status::accepted, move (c));
  }

  // Store the code, replacing the previous one with the purpose.
  //
  static void
  store_code (database& db, email_code c)
  {
    if (optional<email_code> o = find_code (
          db, c.email, static_cast<code_purpose> (c.purpose)))
      db.erase (*o);

    db.persist (c);
  }

  signup_status
  start_signup (database& db,
                const string& email,
                const string& username,
                const string& hash,
                const string& code,
                int64_t now,
                const account_policy& p)
  {
    transaction t (db.begin ());

    if (find_one<account> (db, account_query::email == email))
      return signup_status::email_registered;

    if (find_one<account> (db, account_query::username == username))
      return signup_status::username_taken;

    // Another address's sign-up holding the name.
    //
    for (const email_code& c:
           db.query<email_code> (
             code_query::username == username &&
             code_query::purpose ==
               static_cast<uint8_t> (code_purpose::signup) &&
             code_query::expires > now &&
             code_query::attempts < p.max_code_attempts))
    {
      if (lower (c.email) != lower (email))
        return signup_status::username_taken;
    }

    email_code c;
    c.purpose = static_cast<uint8_t> (code_purpose::signup);
    c.email = email;
    c.code_hash = sha256_hex (code);
    c.username = username;
    c.password = hash;
    c.created = now;
    c.expires = now + p.code_lifetime;
    c.attempts = 0;

    store_code (db, move (c));

    t.commit ();
    return signup_status::pending;
  }

  confirm_result
  confirm_signup (database& db,
                  const string& email,
                  const string& code,
                  const string& address,
                  const string& agent,
                  int64_t now,
                  const account_policy& p)
  {
    confirm_result r {code_status::none, {}, {}};

    transaction t (db.begin ());

    auto [s, c] (check_code (db, email, code, code_purpose::signup, now, p));
    r.status = s;

    if (s == code_status::accepted)
    {
      db.erase (*c);

      if (find_one<account> (db, account_query::email == c->email) ||
          find_one<account> (db, account_query::username == c->username))
        r.status = code_status::conflict;
      else
      {
        account a;
        a.user_id = new_user_id (db);
        a.email = c->email;
        a.username = c->username;
        a.password = c->password;
        a.created = now;
        a.password_changed = now;
        a.last_login = now;

        db.persist (a);

        r.account = info (a);
        r.session = start_session (db, a.user_id, address, agent, now, p);
      }
    }

    t.commit ();
    return r;
  }

  optional<account_credentials>
  find_account (database& db, const string& id)
  {
    transaction t (db.begin ());

    optional<account> a (
      find_one<account> (db,
                         id.find ('@') != string::npos
                         ? account_query::email == id
                         : account_query::username == id));
    t.commit ();

    if (!a)
      return nullopt;

    return account_credentials {info (*a), a->password};
  }

  optional<session_token>
  sign_in (database& db,
           uint64_t user_id,
           const string& checked,
           const optional<string>& rehash,
           const string& address,
           const string& agent,
           int64_t now,
           const account_policy& p)
  {
    transaction t (db.begin ());

    optional<account> a (find<account> (db, user_id));
    if (!a || a->password != checked)
      return nullopt;

    if (rehash)
      a->password = *rehash;

    a->last_login = now;
    db.update (*a);

    session_token r (start_session (db, user_id, address, agent, now, p));

    t.commit ();
    return r;
  }

  optional<account_info>
  authenticate_account (database& db,
                        string_view token,
                        int64_t now,
                        const account_policy& p)
  {
    if (token.size () != token_size * 2)
      return nullopt;

    for (char c: token)
    {
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
        return nullopt;
    }

    transaction t (db.begin ());

    optional<account_session> s (
      find<account_session> (db, sha256_hex (token)));

    if (!s)
      return nullopt;

    optional<account> a;

    if (now >= s->expires ||
        now >= s->used + p.session_idle ||
        !(a = find<account> (db, s->user_id)))
    {
      db.erase (*s);
      t.commit ();
      return nullopt;
    }

    if (now - s->used >= touch_interval)
    {
      s->used = now;
      db.update (*s);
    }

    t.commit ();
    return info (*a);
  }

  bool
  sign_out (database& db, string_view token)
  {
    transaction t (db.begin ());

    bool r (db.erase_query<account_session> (
              session_query::token_hash == sha256_hex (token)) != 0);

    t.commit ();
    return r;
  }

  bool
  start_reset (database& db,
               const string& email,
               const string& code,
               int64_t now,
               const account_policy& p)
  {
    transaction t (db.begin ());

    optional<account> a (
      find_one<account> (db, account_query::email == email));
    if (!a)
      return false;

    email_code c;
    c.purpose = static_cast<uint8_t> (code_purpose::reset);
    c.email = a->email;
    c.code_hash = sha256_hex (code);
    c.created = now;
    c.expires = now + p.code_lifetime;
    c.attempts = 0;

    store_code (db, move (c));

    t.commit ();
    return true;
  }

  code_status
  check_reset (database& db,
               const string& email,
               const string& code,
               int64_t now,
               const account_policy& p)
  {
    transaction t (db.begin ());

    code_status r (
      check_code (db, email, code, code_purpose::reset, now, p).first);

    t.commit ();
    return r;
  }

  confirm_result
  reset_password (database& db,
                  const string& email,
                  const string& code,
                  const string& hash,
                  const string& address,
                  const string& agent,
                  int64_t now,
                  const account_policy& p)
  {
    confirm_result r {code_status::none, {}, {}};

    transaction t (db.begin ());

    auto [s, c] (check_code (db, email, code, code_purpose::reset, now, p));
    r.status = s;

    if (s == code_status::accepted)
    {
      db.erase (*c);

      if (optional<account> a = find_one<account> (
            db, account_query::email == c->email))
      {
        a->password = hash;
        a->password_changed = now;
        a->last_login = now;
        db.update (*a);

        db.erase_query<account_session> (
          session_query::user_id == a->user_id);

        r.account = info (*a);
        r.session = start_session (db, a->user_id, address, agent, now, p);
      }
      else
        r.status = code_status::none;
    }

    t.commit ();
    return r;
  }

  bool
  change_password (database& db,
                   uint64_t user_id,
                   const string& checked,
                   const string& hash,
                   string_view token,
                   int64_t now)
  {
    transaction t (db.begin ());

    optional<account> a (find<account> (db, user_id));
    if (!a || a->password != checked)
      return false;

    a->password = hash;
    a->password_changed = now;
    db.update (*a);

    db.erase_query<account_session> (
      session_query::user_id == user_id &&
      session_query::token_hash != sha256_hex (token));

    t.commit ();
    return true;
  }

  void
  prune_accounts (database& db, int64_t now, const account_policy& p)
  {
    transaction t (db.begin ());

    db.erase_query<account_session> (
      session_query::expires <= now ||
      session_query::used <= now - p.session_idle);

    db.erase_query<email_code> (
      code_query::expires <= now ||
      code_query::attempts >= p.max_code_attempts);

    t.commit ();
  }
}
