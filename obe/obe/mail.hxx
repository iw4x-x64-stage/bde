// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef OBE_MAIL_HXX
#define OBE_MAIL_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>

namespace obe
{
  struct service_state;

  // The mail the server sends (for example, the account codes, see
  // account-service.hxx).
  //
  // The mail is queued in the database (see outgoing_mail), so that it is
  // not lost if the server stops, and handed over to the system's mail
  // transfer agent (Postfix, msmtp, and so on) through its sendmail
  // interface, off the loop (see worker.hxx). If that fails, then it is
  // tried again later, backing off from a minute to an hour, and given up
  // on after a day.

  struct mail_config
  {
    // The sendmail program and the sender address (which may come with a
    // display name, for example, IW4x <noreply@example.org>).
    //
    string sendmail = "/usr/sbin/sendmail";
    string from;

    // How long sendmail may take to take a message, in seconds, after which
    // it is killed (and the message tried again later).
    //
    int timeout = 60;
  };

  // Queue the mail to the (valid, see parse_email()) recipient.
  //
  // Note that it must be called in a transaction.
  //
  void
  queue_mail (database&,
              const string& recipient,
              const string& subject,
              const string& body,
              int64_t now);

  // Return the message (RFC 5322) with the headers and the body, the lines
  // ending with LF (which sendmail converts). The subject and the body are
  // UTF-8, the former encoded as RFC 2047 requires if it is not ASCII.
  //
  // Throw invalid_argument if a header value contains a line break.
  //
  string
  format_mail (const mail_config&,
               const string& recipient,
               const string& subject,
               const string& body,
               timestamp now);

  // Hand the message over to sendmail for the recipient, waiting for it to
  // take it. Return the reason if it has failed (for example, "sendmail
  // exited with code 75").
  //
  optional<string>
  send_mail (const mail_config&,
             const string& recipient,
             const string& message);

  // The state of the mail delivery, owned by the loop.
  //
  struct mail_state
  {
    mail_config config;
    bool        sending = false; // A job is handing the mail over.
  };

  // Hand the mail that is due over for delivery, unless that is already in
  // progress. Call it as the mail is queued and periodically (for the mail
  // to be tried again).
  //
  void
  deliver_mail (service_state&, int64_t now);
}

#endif // OBE_MAIL_HXX
