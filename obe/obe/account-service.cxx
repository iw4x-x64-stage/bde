// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/account-service.hxx>

#include <cstdio>   // snprintf()
#include <iostream>

#include <boost/json/parse.hpp>
#include <boost/json/value.hpp>
#include <boost/json/serialize.hpp>

#include <odb/transaction.hxx>

#include <libobe/dns.hxx>
#include <libobe/crypto.hxx>
#include <libobe/password.hxx>

#include <obe/mail.hxx>
#include <obe/state.hxx>
#include <obe/deferral.hxx>

using namespace std;

namespace json = boost::json;

namespace obe
{
  // The throttling policies: the mail sent (sign-ups and password resets)
  // to an address and from a client, the failed sign-ins for a login from
  // a client, for a login from anywhere, and from a client for any login,
  // the codes tried from a client (each code also allows only a few
  // attempts, see account_policy), and the tickets issued to a client.
  //
  // The failed sign-ins for a login are counted per client first: the
  // logins are public (they are the names seen in the game), so counting
  // them for the login alone would let anyone lock a player out with a
  // few wrong passwords. The count for the login alone is looser, enough
  // to bound the guessing spread over many clients.
  //
  const throttle_policy mail_address_policy   {3,  3600};
  const throttle_policy mail_client_policy    {10, 3600};
  const throttle_policy signin_guess_policy   {5,  900};
  const throttle_policy signin_login_policy   {50, 900};
  const throttle_policy signin_client_policy  {20, 900};
  const throttle_policy code_client_policy    {20, 900};
  const throttle_policy ticket_client_policy  {10, 60};

  // The size of the tickets in bytes (twice as many hex digits).
  //
  const size_t ticket_size = 32;

  // The mail the service sends, with {code} and {username} substituted.
  //
  struct mail_template
  {
    const char* subject;
    const char* body;
  };

  const mail_template signup_mail {
    "Your IW4x verification code: {code}",
    "Your IW4x verification code is:\n"
    "\n"
    "    {code}\n"
    "\n"
    "Enter it in the game to finish creating your account {username}. The\n"
    "code expires in 15 minutes.\n"
    "\n"
    "If you did not sign up for IW4x, you can ignore this email.\n"};

  const mail_template registered_mail {
    "Your IW4x account",
    "Someone (hopefully you) tried to create an IW4x account with this\n"
    "email address, which already has one.\n"
    "\n"
    "If it was you, sign in instead, or reset your password if you have\n"
    "forgotten it.\n"
    "\n"
    "If it was not you, you can ignore this email.\n"};

  const mail_template reset_mail {
    "Your IW4x password reset code: {code}",
    "Your IW4x password reset code is:\n"
    "\n"
    "    {code}\n"
    "\n"
    "Enter it in the game to choose a new password. The code expires in 15\n"
    "minutes.\n"
    "\n"
    "If you did not ask to reset your password, you can ignore this email.\n"
    "Your password has not changed.\n"};

  static string
  substitute (string s, const string& code, const string& username)
  {
    for (const auto& [k, v]: {pair<const char*, const string&> {"{code}", code},
                              pair<const char*, const string&> {"{username}",
                                                                username}})
    {
      for (size_t p; (p = s.find (k)) != string::npos; )
        s.replace (p, string_view (k).size (), v);
    }

    return s;
  }

  static void
  send (service_state& st,
        const string& to,
        const mail_template& t,
        const string& code,
        const string& username,
        int64_t now)
  {
    {
      odb::transaction tr (st.db->begin ());
      queue_mail (*st.db, to,
                  substitute (t.subject, code, username),
                  substitute (t.body, code, username),
                  now);
      tr.commit ();
    }

    deliver_mail (st, now);
  }

  // Responses.
  //

  static http_response
  respond (http::status s, const json::object& o)
  {
    http_response r;
    r.status = s;
    r.content_type = "application/json";
    r.body = json::serialize (o);
    r.fields.emplace_back ("Cache-Control", "no-store");
    return r;
  }

  static http_response
  error (http::status s, const char* code, const string& m)
  {
    json::object o;
    o["code"] = code;
    o["error"] = m;
    return respond (s, o);
  }

  static http_response
  throttled (int64_t retry_after)
  {
    http_response r (error (http::status::too_many_requests, "throttled",
                            "too many requests, try again later"));
    r.fields.emplace_back ("Retry-After", to_string (retry_after));
    return r;
  }

  static http_response
  invalid_request (const string& m)
  {
    return error (http::status::bad_request, "invalid_request", m);
  }

  static http_response
  unauthorized ()
  {
    return error (http::status::unauthorized, "unauthorized",
                  "not signed in");
  }

  static string
  hex16 (uint64_t v)
  {
    char b[17];
    snprintf (b, sizeof (b), "%016llx", static_cast<unsigned long long> (v));
    return b;
  }

  static json::object
  account_json (const account_info& a)
  {
    json::object o;
    o["id"] = to_string (a.user_id);
    o["xuid"] = hex16 (a.user_id);
    o["username"] = a.username;
    o["email"] = a.email;
    o["created"] = a.created;
    return o;
  }

  static json::object
  session_json (const account_info& a, const session_token& s)
  {
    json::object o;
    o["account"] = account_json (a);
    o["token"] = s.token;
    o["expires"] = s.expires;
    return o;
  }

  // Requests.
  //

  struct request_info
  {
    string  address; // The client's.
    string  agent;
    int64_t now;
  };

  static request_info
  info (const connection& c, const http_request& rq, timestamp now)
  {
    request_info r;
    r.address = client_address (c, rq);
    r.now = std::chrono::duration_cast<std::chrono::seconds> (
      now.time_since_epoch ()).count ();

    auto i (rq.find (http::field::user_agent));
    if (i != rq.end ())
      r.agent = string (i->value ().data (),
                        min<size_t> (i->value ().size (), 256));

    return r;
  }

  // Return the request body as a JSON object or nullopt if it is not one.
  //
  static optional<json::object>
  body (const http_request& rq)
  {
    boost::system::error_code ec;
    json::value v (json::parse (rq.body (), ec));

    if (ec || !v.is_object ())
      return nullopt;

    return move (v.as_object ());
  }

  // Return the string field or nullopt if it is missing (or not a string).
  //
  static optional<string>
  field (const json::object& o, const char* n)
  {
    auto i (o.find (n));
    if (i == o.end () || !i->value ().is_string ())
      return nullopt;

    return string (i->value ().as_string ());
  }

  // Return the session token from the Authorization header, if any.
  //
  static optional<string>
  bearer (const http_request& rq)
  {
    auto i (rq.find (http::field::authorization));
    if (i == rq.end ())
      return nullopt;

    string_view v (i->value ().data (), i->value ().size ());
    if (v.substr (0, 7) != "Bearer ")
      return nullopt;

    return string (v.substr (7));
  }

  static string
  sha256_hex (string_view s)
  {
    sha256_digest h (sha256 (reinterpret_cast<const uint8_t*> (s.data ()),
                             s.size ()));

    static const char d[] = "0123456789abcdef";

    string r;
    for (uint8_t b: h)
    {
      r += d[b >> 4];
      r += d[b & 0x0f];
    }

    return r;
  }

  static string
  key (const char* kind, const string& v)
  {
    string r (kind);
    r += ':';

    for (char c: v)
      r += (c >= 'A' && c <= 'Z') ? static_cast<char> (c - 'A' + 'a') : c;

    return r;
  }

  // Services.
  //

  static optional<http_response>
  signup (service_state& st,
          connection& c,
          const http_request& rq,
          const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<json::object> o (body (rq));
    optional<string> e, u, p;

    if (!o ||
        !(e = field (*o, "email")) ||
        !(u = field (*o, "username")) ||
        !(p = field (*o, "password")))
      return invalid_request ("email, username, and password are required");

    optional<email_address> ea (parse_email (*e));
    if (!ea)
      return error (http::status::unprocessable_entity, "invalid_email",
                    "invalid email address");

    if (optional<string> x = username_problem (*u))
      return error (http::status::unprocessable_entity, "invalid_username",
                    *x);

    if (optional<string> x = password_problem (*p))
      return error (http::status::unprocessable_entity, "invalid_password",
                    *x);

    if (check_mail_domain (as.disposable, ea->domain) !=
        mail_verdict::deliverable)
      return error (http::status::unprocessable_entity, "disposable_email",
                    "disposable email addresses are not accepted");

    string email (format_email (*ea));

    if (int64_t r = throttle (as.throttles, key ("signup-client", ri.address),
                              mail_client_policy, ri.now))
      return throttled (r);

    if (int64_t r = throttle (as.throttles, key ("mail", email),
                              mail_address_policy, ri.now))
      return throttled (r);

    // Look up the domain's mail hosts and hash the password off the loop.
    //
    return defer (
      st, c, rq.keep_alive (),
      [lookup = as.lookup_mail_hosts,
       email, domain = ea->domain, username = *u, password = *p, ri] ()
      -> http_continuation
      {
        mx_lookup mx (lookup (domain));
        string hash (hash_password (password));

        return [email, domain, username, hash, mx, ri] (service_state& st)
        {
          account_state& as (st.accounts);

          // Don't refuse the address if the lookup fails, since that may
          // well be our problem.
          //
          if (mx.status == dns_status::no_domain ||
              mx.status == dns_status::no_data)
            return error (http::status::unprocessable_entity,
                          "undeliverable_email",
                          "email domain does not receive mail");

          if (mx.status == dns_status::found)
          {
            switch (check_mail_hosts (as.disposable, domain, mx.hosts))
            {
            case mail_verdict::deliverable:
              break;
            case mail_verdict::undeliverable:
              return error (http::status::unprocessable_entity,
                            "undeliverable_email",
                            "email domain does not receive mail");
            case mail_verdict::disposable_domain:
            case mail_verdict::disposable_host:
              return error (http::status::unprocessable_entity,
                            "disposable_email",
                            "disposable email addresses are not accepted");
            }
          }

          string code (generate_code ());

          switch (start_signup (*st.db, email, username, hash, code, ri.now,
                                as.policy))
          {
          case signup_status::username_taken:
            return error (http::status::conflict, "username_taken",
                          "username is taken");
          case signup_status::email_registered:
            send (st, email, registered_mail, code, username, ri.now);
            break;
          case signup_status::pending:
            send (st, email, signup_mail, code, username, ri.now);
            break;
          }

          return respond (http::status::accepted, json::object ());
        };
      });
  }

  static http_response
  code_failure (code_status s)
  {
    if (s == code_status::conflict)
      return error (http::status::conflict, "email_taken",
                    "email address or username has been taken since");

    return error (http::status::bad_request, "invalid_code",
                  "code is wrong or has expired");
  }

  static optional<http_response>
  verify (service_state& st, const http_request& rq, const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<json::object> o (body (rq));
    optional<string> e, k;

    if (!o || !(e = field (*o, "email")) || !(k = field (*o, "code")))
      return invalid_request ("email and code are required");

    optional<email_address> ea (parse_email (*e));
    if (!ea)
      return error (http::status::bad_request, "invalid_code",
                    "code is wrong or has expired");

    if (int64_t r = throttle (as.throttles, key ("code-client", ri.address),
                              code_client_policy, ri.now))
      return throttled (r);

    confirm_result r (confirm_signup (*st.db, format_email (*ea), *k,
                                      ri.address, ri.agent, ri.now,
                                      as.policy));

    if (r.status != code_status::accepted)
      return code_failure (r.status);

    unthrottle (as.throttles, key ("code-client", ri.address));
    return respond (http::status::created, session_json (r.account,
                                                         r.session));
  }

  static optional<http_response>
  signin (service_state& st,
          connection& c,
          const http_request& rq,
          const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<json::object> o (body (rq));
    optional<string> l, p;

    if (!o || !(l = field (*o, "login")) || !(p = field (*o, "password")))
      return invalid_request ("login and password are required");

    string gk (key ("signin", *l + '@' + ri.address));
    string lk (key ("signin", *l));
    string ck (key ("signin-client", ri.address));

    // Count the attempt as a failure until it turns out right, so that the
    // concurrent attempts cannot get around the throttling.
    //
    if (int64_t r = throttle (as.throttles, gk, signin_guess_policy, ri.now))
      return throttled (r);

    if (int64_t r = throttle (as.throttles, lk, signin_login_policy, ri.now))
    {
      unthrottle (as.throttles, gk);
      return throttled (r);
    }

    if (int64_t r = throttle (as.throttles, ck, signin_client_policy, ri.now))
    {
      unthrottle (as.throttles, gk);
      unthrottle (as.throttles, lk);
      return throttled (r);
    }

    optional<account_credentials> a (find_account (*st.db, *l));

    return defer (
      st, c, rq.keep_alive (),
      [a, password = *p, gk, lk, ck, ri] () -> http_continuation
      {
        // If there is no such account, then hash the password instead,
        // which takes as long, so that the time does not tell.
        //
        bool ok (false);
        optional<string> rehash;

        if (a)
        {
          ok = verify_password (password, a->password);

          if (ok && password_rehash (a->password))
            rehash = hash_password (password);
        }
        else
          hash_password (password);

        return [a, ok, rehash, gk, lk, ck, ri] (service_state& st)
        {
          account_state& as (st.accounts);

          optional<session_token> s;
          if (ok)
            s = sign_in (*st.db, a->info.user_id, a->password, rehash,
                         ri.address, ri.agent, ri.now, as.policy);

          if (!s)
            return error (http::status::unauthorized, "invalid_credentials",
                          "invalid login or password");

          unthrottle (as.throttles, gk);
          unthrottle (as.throttles, lk);
          unthrottle (as.throttles, ck);

          return respond (http::status::ok, session_json (a->info, *s));
        };
      });
  }

  static optional<http_response>
  signout (service_state& st, const http_request& rq)
  {
    optional<string> t (bearer (rq));
    if (!t || !sign_out (*st.db, *t))
      return unauthorized ();

    http_response r;
    r.status = http::status::no_content;
    r.fields.emplace_back ("Cache-Control", "no-store");
    return r;
  }

  static optional<account_info>
  session (service_state& st, const http_request& rq, const request_info& ri)
  {
    optional<string> t (bearer (rq));
    if (!t)
      return nullopt;

    return authenticate_account (*st.db, *t, ri.now, st.accounts.policy);
  }

  static optional<http_response>
  show (service_state& st, const http_request& rq, const request_info& ri)
  {
    optional<account_info> a (session (st, rq, ri));
    if (!a)
      return unauthorized ();

    return respond (http::status::ok, account_json (*a));
  }

  static optional<http_response>
  ticket (service_state& st, const http_request& rq, const request_info& ri)
  {
    optional<account_info> a (session (st, rq, ri));
    if (!a)
      return unauthorized ();

    // The tickets are kept in memory until they expire, so hold a client to
    // a few a minute: the game asks for one per sign-in.
    //
    if (int64_t r = throttle (st.accounts.throttles,
                              key ("ticket-client", ri.address),
                              ticket_client_policy,
                              ri.now))
      return throttled (r);

    array<uint8_t, ticket_size> b;
    random_bytes (b.data (), b.size ());

    string t;
    for (uint8_t x: b)
    {
      static const char d[] = "0123456789abcdef";
      t += d[x >> 4];
      t += d[x & 0x0f];
    }

    int64_t exp (ri.now + ticket_lifetime);
    st.accounts.tickets[sha256_hex (t)] =
      account_ticket {a->user_id, a->username, exp};

    json::object o;
    o["ticket"] = t;
    o["expires"] = exp;
    return respond (http::status::ok, o);
  }

  static optional<http_response>
  forgot (service_state& st, const http_request& rq, const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<json::object> o (body (rq));
    optional<string> e;

    if (!o || !(e = field (*o, "email")))
      return invalid_request ("email is required");

    optional<email_address> ea (parse_email (*e));
    if (!ea)
      return error (http::status::unprocessable_entity, "invalid_email",
                    "invalid email address");

    string email (format_email (*ea));

    if (int64_t r = throttle (as.throttles, key ("reset-client", ri.address),
                              mail_client_policy, ri.now))
      return throttled (r);

    if (int64_t r = throttle (as.throttles, key ("mail", email),
                              mail_address_policy, ri.now))
      return throttled (r);

    string code (generate_code ());

    if (start_reset (*st.db, email, code, ri.now, as.policy))
      send (st, email, reset_mail, code, string (), ri.now);

    return respond (http::status::accepted, json::object ());
  }

  static optional<http_response>
  reset (service_state& st,
         connection& c,
         const http_request& rq,
         const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<json::object> o (body (rq));
    optional<string> e, k, p;

    if (!o ||
        !(e = field (*o, "email")) ||
        !(k = field (*o, "code")) ||
        !(p = field (*o, "password")))
      return invalid_request ("email, code, and password are required");

    optional<email_address> ea (parse_email (*e));
    if (!ea)
      return code_failure (code_status::none);

    if (optional<string> x = password_problem (*p))
      return error (http::status::unprocessable_entity, "invalid_password",
                    *x);

    if (int64_t r = throttle (as.throttles, key ("code-client", ri.address),
                              code_client_policy, ri.now))
      return throttled (r);

    string email (format_email (*ea));

    // Check the code before hashing the new password, and then again (and
    // use it up) once it is hashed.
    //
    code_status s (check_reset (*st.db, email, *k, ri.now, as.policy));
    if (s != code_status::accepted)
      return code_failure (s);

    return defer (
      st, c, rq.keep_alive (),
      [email, code = *k, password = *p, ri] () -> http_continuation
      {
        string hash (hash_password (password));

        return [email, code, hash, ri] (service_state& st)
        {
          account_state& as (st.accounts);

          confirm_result r (reset_password (*st.db, email, code, hash,
                                            ri.address, ri.agent, ri.now,
                                            as.policy));
          if (r.status != code_status::accepted)
            return code_failure (r.status);

          unthrottle (as.throttles, key ("code-client", ri.address));
          return respond (http::status::ok, session_json (r.account,
                                                          r.session));
        };
      });
  }

  static optional<http_response>
  password (service_state& st,
            connection& c,
            const http_request& rq,
            const request_info& ri)
  {
    account_state& as (st.accounts);

    optional<string> t (bearer (rq));
    optional<account_info> a;

    if (!t || !(a = authenticate_account (*st.db, *t, ri.now, as.policy)))
      return unauthorized ();

    optional<json::object> o (body (rq));
    optional<string> p, n;

    if (!o ||
        !(p = field (*o, "password")) ||
        !(n = field (*o, "new_password")))
      return invalid_request ("password and new_password are required");

    if (optional<string> x = password_problem (*n))
      return error (http::status::unprocessable_entity, "invalid_password",
                    *x);

    // The current password counts as a sign-in attempt (from this client;
    // the caller holds a session, so this is nobody else's lockout).
    //
    string lk (key ("signin", a->email + '@' + ri.address));

    if (int64_t r = throttle (as.throttles, lk, signin_guess_policy, ri.now))
      return throttled (r);

    optional<account_credentials> cr (find_account (*st.db, a->email));
    if (!cr)
      return unauthorized ();

    return defer (
      st, c, rq.keep_alive (),
      [cr, current = *p, next = *n, token = *t, lk, ri] ()
      -> http_continuation
      {
        bool ok (verify_password (current, cr->password));
        string hash (ok ? hash_password (next) : string ());

        return [cr, ok, hash, token, lk, ri] (service_state& st)
        {
          if (!ok || !change_password (*st.db, cr->info.user_id,
                                       cr->password, hash, token, ri.now))
            return error (http::status::unauthorized, "invalid_credentials",
                          "invalid password");

          unthrottle (st.accounts.throttles, lk);

          http_response r;
          r.status = http::status::no_content;
          r.fields.emplace_back ("Cache-Control", "no-store");
          return r;
        };
      });
  }

  // Routing.
  //

  using service = optional<http_response> (*) (service_state&,
                                               connection&,
                                               const http_request&,
                                               const request_info&);

  struct route
  {
    const char* path;
    http::verb  method;
    service     handle;
  };

  static const route routes[] = {
    {"/v1/account", http::verb::get,
     [] (service_state& st, connection&, const http_request& rq,
         const request_info& ri) {return show (st, rq, ri);}},
    {"/v1/account/signup", http::verb::post, &signup},
    {"/v1/account/verify", http::verb::post,
     [] (service_state& st, connection&, const http_request& rq,
         const request_info& ri) {return verify (st, rq, ri);}},
    {"/v1/account/signin", http::verb::post, &signin},
    {"/v1/account/signout", http::verb::post,
     [] (service_state& st, connection&, const http_request& rq,
         const request_info&) {return signout (st, rq);}},
    {"/v1/account/ticket", http::verb::post,
     [] (service_state& st, connection&, const http_request& rq,
         const request_info& ri) {return ticket (st, rq, ri);}},
    {"/v1/account/password", http::verb::post, &password},
    {"/v1/account/password/forgot", http::verb::post,
     [] (service_state& st, connection&, const http_request& rq,
         const request_info& ri) {return forgot (st, rq, ri);}},
    {"/v1/account/password/reset", http::verb::post, &reset}};

  optional<http_response>
  handle_account_request (service_state& st,
                          connection& c,
                          const http_request& rq,
                          timestamp now)
  {
    string_view t (rq.target ().data (), rq.target ().size ());
    t = t.substr (0, t.find ('?'));

    for (const route& r: routes)
    {
      if (t != r.path)
        continue;

      if (rq.method () != r.method)
      {
        http_response x (error (http::status::method_not_allowed,
                                "method_not_allowed", "method not allowed"));
        x.fields.emplace_back ("Allow", r.method == http::verb::get ? "GET"
                                                                     : "POST");
        return x;
      }

      return r.handle (st, c, rq, info (c, rq, now));
    }

    return error (http::status::not_found, "not_found", "no such service");
  }

  optional<account_ticket>
  redeem_ticket (account_state& as, string_view t, int64_t now)
  {
    if (t.size () != ticket_size * 2)
      return nullopt;

    auto i (as.tickets.find (sha256_hex (t)));
    if (i == as.tickets.end ())
      return nullopt;

    account_ticket r (move (i->second));
    as.tickets.erase (i);

    if (now >= r.expires)
      return nullopt;

    return r;
  }

  void
  prune_account_state (service_state& st, int64_t now)
  {
    account_state& as (st.accounts);

    prune_throttles (as.throttles, now);

    for (auto i (as.tickets.begin ()); i != as.tickets.end (); )
    {
      if (now >= i->second.expires)
        i = as.tickets.erase (i);
      else
        ++i;
    }

    try
    {
      prune_accounts (*st.db, now, as.policy);
    }
    catch (const odb::exception& e)
    {
      cerr << "warning: unable to prune accounts: " << e.what () << endl;
    }
  }
}
