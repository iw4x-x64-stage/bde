// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <poll.h> // poll()

#include <fstream>
#include <sstream>
#include <iostream>
#include <filesystem>
#include <stdexcept> // invalid_argument

#include <odb/transaction.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/database.hxx>
#include <libobe/storage.hxx>
#include <libobe/storage-odb.hxx>

#include <obe/mail.hxx>
#include <obe/state.hxx>
#include <obe/worker.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace fs = std::filesystem;

// Write the shell script as an executable file.
//
static void
script (const path& p, const string& body)
{
  {
    ofstream f (p);
    f << "#!/bin/sh\n" << body;
  }

  fs::permissions (p, fs::perms::owner_all);
}

static string
read_file (const path& p)
{
  ifstream f (p);
  ostringstream s;
  s << f.rdbuf ();
  return s.str ();
}

static vector<outgoing_mail>
outbox (database& db)
{
  vector<outgoing_mail> r;

  odb::transaction t (db.begin ());
  for (outgoing_mail& m: db.query<outgoing_mail> ())
    r.push_back (move (m));
  t.commit ();

  return r;
}

// Run the mail delivery until it completes.
//
static void
deliver (service_state& st, worker_pool& p, int64_t now)
{
  deliver_mail (st, now);

  while (st.mail.sending)
  {
    pollfd f {p.event.get (), POLLIN, 0};
    assert (poll (&f, 1, 10000) == 1);

    for (job_continuation& k: take_completions (p))
      k (st);
  }
}

int
main ()
{
  fs::path d (fs::temp_directory_path () / ("obe-mail-test-" +
                                            to_string (getpid ())));
  fs::create_directory (d);

  mail_config c;
  c.from = "IW4x <noreply@example.org>";

  // Format.
  //
  {
    timestamp t {chrono::seconds (1790000000)};

    string m (format_mail (c, "alice@example.org", "Your code", "123456",
                           t));
    assert (m ==
            "From: IW4x <noreply@example.org>\n"
            "To: alice@example.org\n"
            "Subject: Your code\n"
            "Date: Mon, 21 Sep 2026 14:13:20 +0000\n"
            "MIME-Version: 1.0\n"
            "Content-Type: text/plain; charset=UTF-8\n"
            "Content-Transfer-Encoding: 8bit\n"
            "Auto-Submitted: auto-generated\n"
            "\n"
            "123456\n");

    // Encode the non-ASCII subject.
    //
    m = format_mail (c, "alice@example.org", "Caf\xc3\xa9 code", "", t);
    assert (m.find ("Subject: =?UTF-8?Q?Caf=C3=A9_code?=\n") != string::npos);

    // Refuse a line break in a header.
    //
    try
    {
      format_mail (c, "alice@example.org\nBcc: eve@example.org", "x", "", t);
      assert (false);
    }
    catch (const invalid_argument&) {}
  }

  // Send: take the recipient from the command line and the message from
  // stdin.
  //
  {
    path out (d / "out");
    c.sendmail = (d / "sendmail-ok").string ();
    script (c.sendmail, "echo \"$@\" >" + out.string () + "\ncat >>" +
                        out.string () + "\n");

    assert (!send_mail (c, "alice@example.org", "Subject: x\n\nbody\n"));
    assert (read_file (out) ==
            "-i -- alice@example.org\nSubject: x\n\nbody\n");
  }

  // Report a failure with what sendmail says.
  //
  {
    c.sendmail = (d / "sendmail-fail").string ();
    script (c.sendmail, "cat >/dev/null\necho 'no relay' >&2\nexit 75\n");

    optional<string> e (send_mail (c, "alice@example.org", "x\n"));
    assert (e && *e == c.sendmail + " exited with code 75: no relay");
  }

  // Report sendmail that does not read the message (or exist).
  //
  {
    c.sendmail = (d / "sendmail-quit").string ();
    script (c.sendmail, "exit 1\n");

    assert (send_mail (c, "alice@example.org", string (1 << 20, 'x')));

    c.sendmail = (d / "missing").string ();
    optional<string> e (send_mail (c, "alice@example.org", "x\n"));
    assert (e && e->find ("unable to run") == 0);
  }

  // Kill sendmail that takes too long.
  //
  {
    c.sendmail = (d / "sendmail-hang").string ();
    c.timeout = 1;
    script (c.sendmail, "exec sleep 30\n");

    optional<string> e (send_mail (c, "alice@example.org", "x\n"));
    assert (e && *e == c.sendmail + " timed out");

    c.timeout = 60;
  }

  // Deliver the queued mail, keeping the failed one for later.
  //
  {
    unique_ptr<database> db (open_database (":memory:"));

    worker_pool p;
    start_workers (p, 1, 4);

    service_state st;
    st.db = db.get ();
    st.workers = &p;

    path out (d / "out");
    fs::remove (out);

    st.mail.config = c;
    st.mail.config.sendmail = (d / "sendmail-some").string ();
    script (st.mail.config.sendmail,
            "cat >/dev/null\n"
            "case \"$3\" in bob@*) exit 75;; esac\n"
            "echo \"$3\" >>" + out.string () + "\n");

    {
      odb::transaction t (db->begin ());
      queue_mail (*db, "alice@example.org", "a", "a", 100);
      queue_mail (*db, "bob@example.org", "b", "b", 100);
      queue_mail (*db, "carol@example.org", "c", "c", 200);
      t.commit ();
    }

    // Only what is due.
    //
    deliver (st, p, 150);
    assert (read_file (out) == "alice@example.org\n");

    vector<outgoing_mail> ms (outbox (*db));
    assert (ms.size () == 2);
    assert (ms[0].recipient == "bob@example.org");
    assert (ms[0].attempts == 1);
    assert (ms[0].next_attempt == 150 + 60);

    // Bob's is not due again for a minute, and then backs off for two.
    //
    deliver (st, p, 200);
    assert (read_file (out) == "alice@example.org\ncarol@example.org\n");

    ms = outbox (*db);
    assert (ms.size () == 1 && ms[0].attempts == 1);

    deliver (st, p, 210);

    ms = outbox (*db);
    assert (ms.size () == 1);
    assert (ms[0].attempts == 2 && ms[0].next_attempt == 210 + 120);

    // Give up on it after a day.
    //
    deliver (st, p, 100 + 86400);
    assert (outbox (*db).empty ());
  }

  fs::remove_all (d);
}
