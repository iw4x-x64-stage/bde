// file      : libobe/web/server/mime-url-encoding.cxx -*- C++ -*-
// license   : MIT; see accompanying LEGAL file

#include <libobe/web/server/mime-url-encoding.hxx>

#include <string>
#include <stdexcept>   // invalid_argument
#include <string_view>

#include <boost/url/encode.hpp>
#include <boost/url/rfc/unreserved_chars.hpp>
#include <boost/url/pct_string_view.hpp>

using namespace std;

namespace urls = boost::urls;

namespace web
{
  // Encode the space character as plus in the query part and percent-encode
  // it otherwise.
  //
  static inline urls::encoding_opts
  encoding (bool query)
  {
    urls::encoding_opts r;
    r.space_as_plus = query;
    return r;
  }

  string
  mime_url_encode (const char* v, bool query)
  {
    return urls::encode (v, urls::unreserved_chars, encoding (query));
  }

  string
  mime_url_encode (const string& v, bool query)
  {
    return urls::encode (v, urls::unreserved_chars, encoding (query));
  }

  string
  mime_url_decode (const char* b, const char* e, bool trim, bool query)
  {
    if (trim)
    {
      for (; b != e && *b == ' '; ++b) ;

      if (b == e)
        return string ();

      while (*--e == ' ');
      ++e;
    }

    auto r (urls::make_pct_string_view (
              string_view (b, static_cast<size_t> (e - b))));

    if (!r)
      throw invalid_argument ("invalid URL encoding");

    return r->decode (encoding (query));
  }
}
