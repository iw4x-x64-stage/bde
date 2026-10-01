// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_EMAIL_HXX
#define LIBOBE_EMAIL_HXX

#include <unordered_set>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Email addresses of the player accounts and the checks they go through
  // before an account is created for them.

  // An email address, split into its local part and its domain, which is in
  // lower case.
  //
  struct email_address
  {
    string local;
    string domain;
  };

  // Parse the email address, returning nullopt if it is not one we accept.
  //
  // We only accept the common form of the addresses: a local part of the
  // atext characters (RFC 5322) separated by single dots, and a domain name
  // (in ASCII, with the internationalized ones in their xn-- form) of at
  // least two labels of letters, digits, and hyphens, the last of which is
  // not numeric. That is, no quoted local parts, comments, or address
  // literals, which no mail service hands out. The address is at most 254
  // characters long and its local part at most 64 (RFC 5321).
  //
  LIBOBE_SYMEXPORT optional<email_address>
  parse_email (string_view);

  // Return the address as <local>@<domain>.
  //
  LIBOBE_SYMEXPORT string
  format_email (const email_address&);

  // A set of domains (or host names), in lower case, matched with their
  // subdomains (see match_domain()).
  //
  using domain_set = std::unordered_set<string>;

  // Read the domains, one per line, from the stream (named for the
  // diagnostics). The blank lines and the lines starting with # are
  // ignored, the domains are lower-cased, and a trailing dot is dropped.
  //
  // Throw invalid_argument if a domain is invalid, with the description
  // that names the stream and the line (for example, "domains:3: invalid
  // domain 'a..b'"), and io_error if unable to read.
  //
  LIBOBE_SYMEXPORT domain_set
  read_domains (istream&, const string& name);

  // Return true if the domain or one of its parent domains is in the set.
  // For example, mail.example.org matches example.org.
  //
  LIBOBE_SYMEXPORT bool
  match_domain (const domain_set&, string_view domain);

  // The disposable (temporary) email services, which we refuse the sign-ups
  // from, by their domains and by their mail hosts (the latter catching the
  // domains that are not listed yet, see obe's data). The allowed domains
  // are never disposable, whatever the rest says.
  //
  struct disposable_mail
  {
    domain_set domains;
    domain_set hosts;
    domain_set allowed;
  };

  // The verdict on an email domain.
  //
  enum class mail_verdict
  {
    deliverable,       // As far as we can tell.
    disposable_domain, // The domain is disposable.
    disposable_host,   // One of the domain's mail hosts is disposable.
    undeliverable      // The domain does not receive mail.
  };

  // Return the verdict on the domain by itself (that is, deliverable or
  // disposable_domain).
  //
  LIBOBE_SYMEXPORT mail_verdict
  check_mail_domain (const disposable_mail&, string_view domain);

  // Return the verdict on the domain given its mail hosts (its MX records,
  // see dns.hxx): undeliverable if it has none (or, as RFC 7505 has it,
  // only the null one, which is the empty host name), or disposable_host if
  // any of them is disposable. The domain itself is checked first.
  //
  LIBOBE_SYMEXPORT mail_verdict
  check_mail_hosts (const disposable_mail&,
                    string_view domain,
                    const strings& hosts);
}

#endif // LIBOBE_EMAIL_HXX
