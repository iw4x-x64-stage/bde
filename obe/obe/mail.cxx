// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/mail.hxx>

#include <poll.h>         // poll()
#include <spawn.h>        // posix_spawn*()
#include <fcntl.h>        // open()
#include <signal.h>       // kill()
#include <unistd.h>       // pipe2(), close(), read()
#include <sys/wait.h>     // waitpid()
#include <sys/socket.h>   // socketpair(), send()

#include <ctime>     // gmtime_r(), strftime()
#include <cerrno>
#include <cstring>   // strerror()
#include <iostream>

#include <odb/transaction.hxx>

#include <libobe/storage.hxx>
#include <libobe/storage-odb.hxx>

#include <obe/state.hxx>
#include <obe/worker.hxx>

extern char** environ;

using namespace std;

namespace obe
{
  // How many messages are handed over at once, how long to back off at
  // first and at most, and how long to keep trying.
  //
  const size_t  mail_batch = 16;
  const int64_t mail_backoff = 60;
  const int64_t max_mail_backoff = 3600;
  const int64_t mail_lifetime = 86400;

  void
  queue_mail (database& db,
              const string& recipient,
              const string& subject,
              const string& body,
              int64_t now)
  {
    outgoing_mail m;
    m.recipient = recipient;
    m.subject = subject;
    m.body = body;
    m.created = now;
    m.attempts = 0;
    m.next_attempt = now;

    db.persist (m);
  }

  static void
  check_header (const string& v)
  {
    if (v.find_first_of ("\r\n") != string::npos)
      throw invalid_argument ("line break in mail header '" + v + '\'');
  }

  // Encode the header text as an RFC 2047 encoded word if it is not ASCII.
  //
  static string
  encode_header (const string& v)
  {
    bool ascii (true);
    for (char c: v)
    {
      if (static_cast<unsigned char> (c) >= 0x80)
        ascii = false;
    }

    if (ascii)
      return v;

    static const char hex[] = "0123456789ABCDEF";

    string r ("=?UTF-8?Q?");
    for (char c: v)
    {
      unsigned char u (static_cast<unsigned char> (c));

      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9'))
        r += c;
      else if (c == ' ')
        r += '_';
      else
      {
        r += '=';
        r += hex[u >> 4];
        r += hex[u & 0x0f];
      }
    }

    r += "?=";
    return r;
  }

  string
  format_mail (const mail_config& c,
               const string& recipient,
               const string& subject,
               const string& body,
               timestamp now)
  {
    check_header (c.from);
    check_header (recipient);
    check_header (subject);

    time_t t (system_clock::to_time_t (now));
    tm u;
    gmtime_r (&t, &u);

    // Note that the C locale is assumed.
    //
    char date[64];
    strftime (date, sizeof (date), "%a, %d %b %Y %H:%M:%S +0000", &u);

    string r;
    r += "From: " + c.from + '\n';
    r += "To: " + recipient + '\n';
    r += "Subject: " + encode_header (subject) + '\n';
    r += string ("Date: ") + date + '\n';
    r += "MIME-Version: 1.0\n";
    r += "Content-Type: text/plain; charset=UTF-8\n";
    r += "Content-Transfer-Encoding: 8bit\n";
    r += "Auto-Submitted: auto-generated\n";
    r += '\n';
    r += body;

    if (!body.empty () && body.back () != '\n')
      r += '\n';

    return r;
  }

  optional<string>
  send_mail (const mail_config& c,
             const string& recipient,
             const string& message)
  {
    // The message goes to sendmail's stdin through a socket rather than a
    // pipe, so that writing to it never raises SIGPIPE (see send() below).
    //
    int in[2];
    if (socketpair (AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, in) == -1)
      return "unable to create socket: " + string (strerror (errno));

    auto_fd ip (in[0]), ic (in[1]);

    int err[2];
    if (pipe2 (err, O_CLOEXEC) == -1)
      return "unable to create pipe: " + string (strerror (errno));

    auto_fd ep (err[0]), ec (err[1]);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init (&fa);
    posix_spawn_file_actions_adddup2 (&fa, ic.get (), 0);
    posix_spawn_file_actions_addopen (&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_adddup2 (&fa, ec.get (), 2);

    // Ignore the dots alone on a line (-i) and take the recipient from the
    // command line rather than the headers, so that nothing in the message
    // can add a recipient.
    //
    const char* args[] = {
      c.sendmail.c_str (), "-i", "--", recipient.c_str (), nullptr};

    pid_t pid;
    int e (posix_spawn (&pid,
                        c.sendmail.c_str (),
                        &fa,
                        nullptr,
                        const_cast<char**> (args),
                        environ));

    posix_spawn_file_actions_destroy (&fa);

    if (e != 0)
      return "unable to run " + c.sendmail + ": " + strerror (e);

    ic.reset ();
    ec.reset ();

    optional<string> r;

    for (size_t i (0); i != message.size (); )
    {
      ssize_t n (send (ip.get (), message.data () + i, message.size () - i,
                       MSG_NOSIGNAL));

      if (n == -1)
      {
        if (errno == EINTR)
          continue;

        r = "unable to write to " + c.sendmail + ": " + strerror (errno);
        break;
      }

      i += static_cast<size_t> (n);
    }

    ip.reset (); // End of the message.

    // Collect what it says (the first of it) until it exits or runs out of
    // time.
    //
    string diag;
    bool timed_out (false);
    {
      timespec start;
      clock_gettime (CLOCK_MONOTONIC, &start);

      for (;;)
      {
        timespec now;
        clock_gettime (CLOCK_MONOTONIC, &now);

        int left (c.timeout * 1000 -
                  static_cast<int> ((now.tv_sec - start.tv_sec) * 1000 +
                                    (now.tv_nsec - start.tv_nsec) / 1000000));
        if (left <= 0)
        {
          timed_out = true;
          break;
        }

        pollfd p {ep.get (), POLLIN, 0};
        int x (poll (&p, 1, left));

        if (x == -1 && errno == EINTR)
          continue;

        if (x <= 0)
        {
          timed_out = x == 0;
          break;
        }

        char b[512];
        ssize_t n (read (ep.get (), b, sizeof (b)));

        if (n == -1 && errno == EINTR)
          continue;

        if (n <= 0)
          break; // EOF: it is done (or has closed stderr).

        if (diag.size () < 1024)
          diag.append (b, static_cast<size_t> (n));
      }
    }

    if (timed_out)
      kill (pid, SIGKILL);

    int st;
    while (waitpid (pid, &st, 0) == -1 && errno == EINTR) ;

    if (r)
      return r;

    // The first line of the diagnostics, if any.
    //
    string d (diag.substr (0, diag.find ('\n')));
    if (!d.empty ())
      d = ": " + d;

    if (timed_out)
      return c.sendmail + " timed out" + d;

    if (WIFEXITED (st) && WEXITSTATUS (st) == 0)
      return nullopt;

    if (WIFEXITED (st))
      return c.sendmail + " exited with code " +
             to_string (WEXITSTATUS (st)) + d;

    return c.sendmail + " terminated abnormally" + d;
  }

  void
  deliver_mail (service_state& st, int64_t now)
  {
    mail_state& ms (st.mail);

    if (ms.sending)
      return;

    using query = odb::query<outgoing_mail>;

    vector<outgoing_mail> due;
    {
      odb::transaction t (st.db->begin ());

      for (outgoing_mail& m:
             st.db->query<outgoing_mail> (
               (query::next_attempt <= now) +
               "ORDER BY" + query::next_attempt +
               "LIMIT" + query::_val (mail_batch)))
        due.push_back (move (m));

      t.commit ();
    }

    if (due.empty ())
      return;

    // Format the messages here, while we have the configuration, and hand
    // them over there.
    //
    struct item
    {
      uint64_t         id;
      string           recipient;
      string           message;
      optional<string> error;
    };

    vector<item> items;
    timestamp tnow {std::chrono::seconds (now)};

    for (const outgoing_mail& m: due)
    {
      item i {m.id, m.recipient, string (), nullopt};

      try
      {
        i.message = format_mail (ms.config, m.recipient, m.subject, m.body,
                                 tnow);
      }
      catch (const invalid_argument& e)
      {
        i.error = e.what ();
      }

      items.push_back (move (i));
    }

    mail_config c (ms.config);

    bool ok (submit (
      *st.workers,
      [c, now, items = move (items)] () mutable -> job_continuation
      {
        for (item& i: items)
        {
          if (!i.error)
            i.error = send_mail (c, i.recipient, i.message);
        }

        // Note that the outcome is reckoned as of when the delivery
        // started, which is near enough.
        //
        return [now, items = move (items)] (service_state& st)
        {
          st.mail.sending = false;

          odb::transaction t (st.db->begin ());

          for (const item& i: items)
          {
            outgoing_mail m;
            if (!st.db->find<outgoing_mail> (i.id, m))
              continue;

            if (!i.error)
            {
              st.db->erase (m);
              continue;
            }

            if (now - m.created >= mail_lifetime)
            {
              cerr << "error: unable to send mail to " << m.recipient
                   << ", giving up: " << *i.error << endl;

              st.db->erase (m);
              continue;
            }

            cerr << "warning: unable to send mail to " << m.recipient
                 << ": " << *i.error << endl;

            int64_t b (mail_backoff);
            for (uint32_t k (0); k != m.attempts && b < max_mail_backoff; ++k)
              b *= 2;

            m.attempts++;
            m.next_attempt = now + min (b, max_mail_backoff);
            st.db->update (m);
          }

          t.commit ();

          // There may be more due.
          //
          deliver_mail (st, now);
        };
      }));

    // If the workers are busy, then try again later.
    //
    if (ok)
      ms.sending = true;
  }
}
