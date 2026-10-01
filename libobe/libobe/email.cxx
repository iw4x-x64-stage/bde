// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/email.hxx>

#include <string>

using namespace std;

namespace obe
{
  static inline bool
  alpha (char c) noexcept
  {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
  }

  static inline bool
  digit (char c) noexcept
  {
    return c >= '0' && c <= '9';
  }

  // The RFC 5322 atext characters.
  //
  static inline bool
  atext (char c) noexcept
  {
    if (alpha (c) || digit (c))
      return true;

    for (char x: string_view ("!#$%&'*+-/=?^_`{|}~"))
    {
      if (c == x)
        return true;
    }

    return false;
  }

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

  // Return true if the (lower case) domain is a valid host name of at least
  // two labels (see parse_email()).
  //
  static bool
  valid_domain (string_view d)
  {
    if (d.empty () || d.size () > 253)
      return false;

    size_t labels (0);
    bool numeric (true); // Whether the last label is all digits.

    for (size_t b (0); b <= d.size (); )
    {
      size_t e (d.find ('.', b));
      if (e == string_view::npos)
        e = d.size ();

      string_view l (d.substr (b, e - b));

      if (l.empty () || l.size () > 63 || l.front () == '-' || l.back () == '-')
        return false;

      numeric = true;
      for (char c: l)
      {
        if (!(alpha (c) || digit (c) || c == '-'))
          return false;

        if (!digit (c))
          numeric = false;
      }

      ++labels;
      b = e + 1;
    }

    return labels >= 2 && !numeric;
  }

  optional<email_address>
  parse_email (string_view s)
  {
    if (s.size () > 254)
      return nullopt;

    size_t a (s.rfind ('@'));
    if (a == string_view::npos)
      return nullopt;

    string_view l (s.substr (0, a));
    string_view d (s.substr (a + 1));

    // The local part: dot-separated atoms.
    //
    if (l.empty () || l.size () > 64 || l.front () == '.' || l.back () == '.')
      return nullopt;

    for (size_t i (0); i != l.size (); ++i)
    {
      char c (l[i]);

      if (c == '.' ? l[i + 1] == '.' : !atext (c))
        return nullopt;
    }

    string ld (lower (d));
    if (!valid_domain (ld))
      return nullopt;

    return email_address {string (l), move (ld)};
  }

  string
  format_email (const email_address& e)
  {
    return e.local + '@' + e.domain;
  }

  domain_set
  read_domains (istream& is, const string& name)
  {
    domain_set r;

    string l;
    for (size_t n (1); getline (is, l); ++n)
    {
      // Trim the whitespace (including CR).
      //
      size_t b (l.find_first_not_of (" \t\r"));
      if (b == string::npos || l[b] == '#')
        continue;

      size_t e (l.find_last_not_of (" \t\r"));
      string d (lower (string_view (l).substr (b, e - b + 1)));

      if (d.back () == '.')
        d.pop_back ();

      if (!valid_domain (d))
        throw invalid_argument (name + ':' + to_string (n) +
                                ": invalid domain '" + d + '\'');

      r.insert (move (d));
    }

    if (is.bad ())
      throw io_error ("unable to read " + name);

    return r;
  }

  bool
  match_domain (const domain_set& s, string_view d)
  {
    if (s.empty ())
      return false;

    string ld (lower (d));
    if (!ld.empty () && ld.back () == '.')
      ld.pop_back ();

    // Try the domain and then each parent domain.
    //
    for (string_view x (ld); !x.empty (); )
    {
      if (s.find (string (x)) != s.end ())
        return true;

      size_t p (x.find ('.'));
      if (p == string_view::npos)
        break;

      x.remove_prefix (p + 1);
    }

    return false;
  }

  mail_verdict
  check_mail_domain (const disposable_mail& m, string_view d)
  {
    if (match_domain (m.allowed, d))
      return mail_verdict::deliverable;

    return match_domain (m.domains, d)
      ? mail_verdict::disposable_domain
      : mail_verdict::deliverable;
  }

  mail_verdict
  check_mail_hosts (const disposable_mail& m,
                    string_view d,
                    const strings& hs)
  {
    mail_verdict r (check_mail_domain (m, d));

    if (r != mail_verdict::deliverable || match_domain (m.allowed, d))
      return r;

    bool any (false);
    for (const string& h: hs)
    {
      if (h.empty () || h == ".")
        continue; // Null MX.

      any = true;

      if (match_domain (m.hosts, h))
        return mail_verdict::disposable_host;
    }

    return any ? mail_verdict::deliverable : mail_verdict::undeliverable;
  }
}
