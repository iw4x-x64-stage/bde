// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/dns.hxx>

#include <netinet/in.h>  // Required by resolv.h.
#include <arpa/nameser.h>
#include <resolv.h>      // res_n*()
#include <netdb.h>       // HOST_NOT_FOUND, NO_DATA

#include <algorithm> // stable_sort()

using namespace std;

namespace obe
{
  // DNS messages (RFC 1035, section 4).
  //
  const uint16_t type_a    = 1;
  const uint16_t type_mx   = 15;
  const uint16_t type_aaaa = 28;
  const uint16_t class_in  = 1;

  static inline uint16_t
  u16 (const uint8_t* p) noexcept
  {
    return static_cast<uint16_t> (p[0] << 8 | p[1]);
  }

  // Read the (possibly compressed) domain name at the position in the
  // message, appending it to the result in lower case and with the labels
  // separated by dots, and advance the position past it (that is, past the
  // first pointer, if any). Return false if the name is malformed.
  //
  static bool
  read_name (const uint8_t* m, size_t n, size_t& pos, string& r)
  {
    size_t p (pos);
    bool jumped (false);

    // Guard against the pointer loops: each pointer must go back.
    //
    size_t limit (p);

    for (size_t total (0);;)
    {
      if (p >= n)
        return false;

      uint8_t l (m[p]);

      if ((l & 0xc0) == 0xc0)
      {
        if (p + 1 >= n)
          return false;

        size_t t (static_cast<size_t> (l & 0x3f) << 8 | m[p + 1]);

        if (!jumped)
        {
          pos = p + 2;
          jumped = true;
        }

        if (t >= limit)
          return false;

        limit = t;
        p = t;
        continue;
      }

      if ((l & 0xc0) != 0)
        return false; // Reserved label types.

      ++p;

      if (l == 0)
        break;

      if (p + l > n || (total += l + 1) > 255)
        return false;

      if (!r.empty ())
        r += '.';

      for (size_t i (0); i != l; ++i)
      {
        char c (static_cast<char> (m[p + i]));
        r += (c >= 'A' && c <= 'Z') ? static_cast<char> (c - 'A' + 'a') : c;
      }

      p += l;
    }

    if (!jumped)
      pos = p;

    return true;
  }

  optional<strings>
  parse_mx_response (const uint8_t* m, size_t n)
  {
    LIBOBE_PRE (m != nullptr || n == 0);

    if (n < 12)
      return nullopt;

    uint16_t qd (u16 (m + 4));
    uint16_t an (u16 (m + 6));

    size_t p (12);

    // Skip the questions.
    //
    for (uint16_t i (0); i != qd; ++i)
    {
      string s;
      if (!read_name (m, n, p, s) || p + 4 > n)
        return nullopt;

      p += 4;
    }

    vector<pair<uint16_t, string>> rs;

    for (uint16_t i (0); i != an; ++i)
    {
      string owner;
      if (!read_name (m, n, p, owner) || p + 10 > n)
        return nullopt;

      uint16_t type (u16 (m + p));
      uint16_t cls (u16 (m + p + 2));
      uint16_t len (u16 (m + p + 8));

      p += 10;

      if (p + len > n)
        return nullopt;

      size_t end (p + len);

      if (type == type_mx && cls == class_in)
      {
        if (len < 3)
          return nullopt;

        uint16_t pref (u16 (m + p));
        size_t q (p + 2);

        string h;
        if (!read_name (m, n, q, h) || q > end)
          return nullopt;

        rs.emplace_back (pref, move (h));
      }

      p = end;
    }

    stable_sort (rs.begin (), rs.end (),
                 [] (const auto& x, const auto& y) {return x.first < y.first;});

    strings r;
    for (auto& x: rs)
      r.push_back (move (x.second));

    return r;
  }

  // Query the records of the type, returning the response size, or -1 with
  // the status (no_domain, no_data, or failure).
  //
  static int
  query (res_state rs,
         const string& d,
         uint16_t type,
         uint8_t* b, size_t bn,
         dns_status& s)
  {
    int r (res_nquery (rs, d.c_str (), class_in, type, b,
                       static_cast<int> (bn)));

    if (r < 0)
    {
      switch (rs->res_h_errno)
      {
      case HOST_NOT_FOUND: s = dns_status::no_domain; break;
      case NO_DATA:        s = dns_status::no_data; break;
      default:             s = dns_status::failure; break;
      }
    }

    return r;
  }

  mx_lookup
  lookup_mx (const string& d)
  {
    mx_lookup r {dns_status::failure, {}};

    // The resolver state of this call, which makes it thread-safe.
    //
    struct __res_state rs {};
    if (res_ninit (&rs) != 0)
      return r;

    // Look the domain up as is, without the search domains.
    //
    string fq (d + '.');

    uint8_t b[NS_MAXMSG];
    int n (query (&rs, fq, type_mx, b, sizeof (b), r.status));

    if (n >= 0)
    {
      optional<strings> hs (parse_mx_response (b, static_cast<size_t> (n)));

      if (!hs)
        r.status = dns_status::failure;
      else if (hs->empty ())
        r.status = dns_status::no_data;
      else
      {
        r.status = dns_status::found;
        r.hosts = move (*hs);
      }
    }

    // The implicit MX.
    //
    if (r.status == dns_status::no_data)
    {
      for (uint16_t t: {type_a, type_aaaa})
      {
        dns_status s;
        if (query (&rs, fq, t, b, sizeof (b), s) > 0)
        {
          r.status = dns_status::found;
          r.hosts.push_back (d);
          break;
        }
      }
    }

    res_nclose (&rs);
    return r;
  }
}
