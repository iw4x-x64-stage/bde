// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_DNS_HXX
#define LIBOBE_DNS_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Looking up the mail exchangers of a domain (see email.hxx).

  enum class dns_status
  {
    found,     // The domain receives mail through the hosts.
    no_domain, // The domain does not exist (NXDOMAIN).
    no_data,   // The domain exists but receives no mail (no MX, A, or
               // AAAA records).
    failure    // The lookup has failed (for example, timed out), so we
               // don't know.
  };

  struct mx_lookup
  {
    dns_status status;

    // If found, the host names, in the order of preference and in lower
    // case, without the trailing dot. The null MX (RFC 7505) is the empty
    // host name.
    //
    strings hosts;
  };

  // Look up the mail exchangers of the domain with the system resolver. If
  // the domain has no MX records but has an address (A or AAAA) record, then
  // it is its own mail exchanger (the implicit MX of RFC 5321).
  //
  // Note that this blocks for as long as the lookup takes (up to the
  // resolver's timeout, normally seconds), but can be called from several
  // threads at once.
  //
  LIBOBE_SYMEXPORT mx_lookup
  lookup_mx (const string& domain);

  // Return the MX records in the answer section of the DNS response (in the
  // order of preference) or nullopt if the response is malformed. The
  // records of other types are skipped.
  //
  LIBOBE_SYMEXPORT optional<strings>
  parse_mx_response (const uint8_t*, size_t);
}

#endif // LIBOBE_DNS_HXX
