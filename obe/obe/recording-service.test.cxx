// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <unistd.h> // getpid()

#include <string>
#include <fstream>
#include <iterator> // istreambuf_iterator
#include <iostream>

#include <zstd.h>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <obe/http.hxx>
#include <obe/connection.hxx>
#include <odb/transaction.hxx>

#include <libobe/database.hxx>
#include <libobe/storage-odb.hxx>

#include <obe/recording-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace fs = std::filesystem;

static string
compress (const string& s)
{
  string r (ZSTD_compressBound (s.size ()), '\0');
  size_t n (ZSTD_compress (r.data (), r.size (), s.data (), s.size (), 9));
  assert (!ZSTD_isError (n));
  r.resize (n);
  return r;
}

static string
sample_recording ()
{
  string r (recording_magic);
  for (uint32_t i (0); i != 200000; ++i)
    r += static_cast<char> (i % 97);
  return r;
}

static string
upload (const string& body,
        const string& encoding = "zstd",
        const string& extra = string ())
{
  return "POST /v1/recordings HTTP/1.1\r\n"
         "Host: obe\r\n"
         "Content-Type: application/octet-stream\r\n"
         "Content-Encoding: " + encoding + "\r\n"
         "Content-Length: " + to_string (body.size ()) + "\r\n"
         "X-IW4x-Map: mp_rust\r\n"
         "X-IW4x-Gametype: war/../\r\n"
         "X-IW4x-Started: 1700000000\r\n"
         "X-IW4x-Client: 1.0\r\n"
         "X-IW4x-Xuid: 42\r\n" + extra +
         "\r\n" + body;
}

static const string population (
  "GET /v1/population HTTP/1.1\r\nHost: obe\r\n\r\n");

// Receive the data on the connection in pieces of the size, returning the
// requests not streamed.
//
static vector<http_request>
receive (connection& c,
         http_state& s,
         const http_body_router& r,
         const string& d,
         size_t piece = 4096)
{
  vector<http_request> rs;

  for (size_t i (0); i < d.size (); i += piece)
  {
    string_view p (string_view (d).substr (i, piece));
    c.in.insert (c.in.end (), p.begin (), p.end ());

    while (optional<http_request> q = next_request (c, s, r))
      rs.push_back (move (*q));
  }

  return rs;
}

// Return the status codes of the responses sent, clearing the output.
//
static vector<unsigned>
statuses (connection& c)
{
  vector<unsigned> r;
  string o (c.out.begin (), c.out.end ());

  for (size_t p (0); (p = o.find ("HTTP/1.1 ", p)) != string::npos; p += 9)
    r.push_back (static_cast<unsigned> (stoul (o.substr (p + 9, 3))));

  c.out.clear ();
  return r;
}

static vector<path>
files (const path& d)
{
  vector<path> r;
  for (const auto& e: fs::directory_iterator (d))
    r.push_back (e.path ());
  return r;
}

static string
read_file (const path& p)
{
  ifstream f (p, ios::binary);
  return string (istreambuf_iterator<char> (f), istreambuf_iterator<char> ());
}

int
main ()
{
  path dir (fs::temp_directory_path () /
            ("obe-recording-" + to_string (getpid ())));

  unique_ptr<database> db (open_database (":memory:"));

  // Return the catalogued recordings.
  //
  auto catalogue = [&db] ()
  {
    vector<recording> r;

    odb::transaction t (db->begin ());
    for (const recording& x: db->query<recording> ())
      r.push_back (x);
    t.commit ();

    return r;
  };

  uint64_t reserved (0);

  http_body_router route ([&dir, &db, &reserved] (const http_request_header& h)
                          -> http_body_handling
  {
    if (h.target () == "/v1/recordings")
      return start_recording (dir, *db, reserved, h);

    return monostate ();
  });

  string rec (compress (sample_recording ()));

  // Test storing a recording, received in pieces, with a request pipelined
  // after it.
  //
  {
    connection c;
    http_state s;

    vector<http_request> rs (
      receive (c, s, route, upload (rec) + population, 1000));

    assert (statuses (c) == vector<unsigned> {201});
    assert (rs.size () == 1 && rs[0].target () == "/v1/population");
    assert (!c.closing);

    vector<path> fs (files (dir));
    assert (fs.size () == 1);

    string n (fs[0].filename ().string ());
    assert (n.starts_with ("42-1700000000-mp_rust-war..-"));
    assert (n.ends_with (".iw4rec.zst"));
    assert (read_file (fs[0]) == rec);

    // Catalogued.
    //
    vector<recording> cs (catalogue ());
    assert (cs.size () == 1);

    const recording& r (cs[0]);
    assert (r.user_id == 42 && r.started == 1700000000);
    assert (r.map == "mp_rust" && r.gametype == "war..");
    assert (r.client == "1.0" && r.size == rec.size ());
    assert (r.file == n && r.created_at != 0);

    {
      odb::transaction t (db->begin ());
      db->erase<recording> (r.id);
      t.commit ();
    }

    fs::remove (fs[0]);
  }

  // Test refusing the recordings that are not.
  //
  {
    connection c;
    http_state s;

    // Not compressed, compressed but not a recording, and cut short (the
    // body is complete but the recording is not).
    //
    receive (c, s, route, upload (sample_recording ()));
    receive (c, s, route, upload (compress ("NOTAREC\0 and then some")));
    receive (c, s, route, upload (rec.substr (0, 4)));

    assert ((statuses (c) == vector<unsigned> {422, 422, 422}));
    assert (files (dir).empty () && !c.closing);
  }

  // Test refusing the uploads by their headers, discarding their bodies.
  //
  {
    connection c;
    http_state s;

    receive (c, s, route, upload (rec, "gzip"));
    receive (c, s, route,
             "POST /v1/recordings HTTP/1.1\r\n"
             "Content-Encoding: zstd\r\n"
             "Content-Length: 3\r\n"
             "X-IW4x-Map: mp_rust\r\n"
             "\r\nabc");

    vector<http_request> rs (receive (c, s, route, population));

    assert ((statuses (c) == vector<unsigned> {415, 400}));
    assert (rs.size () == 1 && !c.closing);
    assert (files (dir).empty ());
  }

  // Test refusing a recording that is too large.
  //
  {
    connection c;
    http_state s;

    string h (upload (""));
    h.replace (h.find ("Content-Length: 0"),
               17,
               "Content-Length: " + to_string (max_recording_size + 1));

    receive (c, s, route, h);
    assert (statuses (c) == vector<unsigned> {413});
  }

  // Test that a recording being received has its room spoken for until it
  // is done with (here, given up with the connection).
  //
  {
    string u (upload (rec));

    {
      connection c;
      http_state s;

      receive (c, s, route, u.substr (0, u.size () - 1));
      assert (reserved == rec.size ());
      assert (statuses (c).empty ());
    }

    assert (reserved == 0);
    assert (files (dir).empty ());
  }

  // Test refusing a chunked upload.
  //
  {
    connection c;
    http_state s;

    string h (upload (""));
    h.replace (h.find ("Content-Length: 0"),
               17,
               "Transfer-Encoding: chunked");

    receive (c, s, route, h + "3\r\nabc\r\n0\r\n\r\n");
    assert (statuses (c) == vector<unsigned> {411});
    assert (c.closing);
  }

  // Test the go-ahead for the upload that asks for it, and the refusal
  // instead of it.
  //
  {
    connection c;
    http_state s;

    string u (upload (rec, "zstd", "Expect: 100-continue\r\n"));
    string h (u.substr (0, u.find ("\r\n\r\n") + 4));

    receive (c, s, route, h);
    assert (statuses (c) == vector<unsigned> {100});

    receive (c, s, route, rec);
    assert (statuses (c) == vector<unsigned> {201});
    fs::remove (files (dir)[0]);

    assert (catalogue ().size () == 1);
    {
      odb::transaction t (db->begin ());
      db->erase_query<recording> ();
      t.commit ();
    }

    u = upload (rec, "gzip", "Expect: 100-continue\r\n");
    receive (c, s, route, u.substr (0, u.find ("\r\n\r\n") + 4));
    assert (statuses (c) == vector<unsigned> {415});
    assert (c.closing);
  }

  // Test that the recording cut short by the connection closing is
  // removed.
  //
  {
    connection c;
    http_state s;

    string u (upload (rec));
    receive (c, s, route, u.substr (0, u.size () - 1));
    assert (statuses (c).empty ());

    vector<path> fs (files (dir));
    assert (fs.size () == 1 && fs[0].extension () == ".part");

    s.reset ();
    assert (files (dir).empty ());
  }

  // Test that no refused or incomplete recording is catalogued.
  //
  assert (catalogue ().empty ());

  fs::remove_all (dir);
}
