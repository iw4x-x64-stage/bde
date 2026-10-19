// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <unistd.h> // getpid()

#include <string>
#include <cstring>  // memcpy()
#include <fstream>
#include <iostream>

#include <odb/transaction.hxx>

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/lobby.hxx>
#include <libobe/buffer.hxx>
#include <libobe/crypto.hxx>

#include <obe/state.hxx>
#include <libobe/database.hxx>
#include <obe/connection.hxx>
#include <obe/lobby-service.hxx>
#include <obe/storage-service.hxx>

#undef NDEBUG
#include <cassert>

using namespace std;
using namespace obe;

namespace fs = std::filesystem;

static const title_id iw4 (title_id::iw4);

static vector<uint8_t>
bytes (const string& s)
{
  return vector<uint8_t> (s.begin (), s.end ());
}

static vector<string>
names (const vector<file_info>& fs)
{
  vector<string> r;
  for (const file_info& f: fs)
    r.push_back (f.name);
  return r;
}

static void
write_file (const path& p, const string& s)
{
  ofstream f (p, ios::binary);
  f << s;
}

// Handle the storage request on the connection and return the reader
// positioned at the results of the (decrypted) task reply, verifying the
// error it carries.
//
struct reply
{
  vector<uint8_t> payload;
  buffer_reader   reader;

  reply (vector<uint8_t> p, uint8_t task, lobby_error e)
      : payload (move (p)), reader (payload.data (), payload.size ())
  {
    assert (reader.read_uint8 () == 1);
    reader.bit_mode (true);
    reader.read_type_checked ();
    reader.read_uint64 ();
    assert (reader.read_uint32 () == static_cast<uint32_t> (e));
    assert (reader.read_uint8 () == task);
  }
};

static vector<uint8_t>
handle (service_state& st, connection& c, const vector<uint8_t>& m)
{
  buffer_reader r (m.data (), m.size ());
  r.bit_mode (true);
  r.type_checked (true);

  c.out.clear ();
  handle_storage (st, c, r, timestamp (std::chrono::seconds (1700000000)));

  uint8_t* d (c.out.data () + 4);
  size_t n (c.out.size () - 4);
  assert (d[0] == 1);

  uint32_t seed;
  memcpy (&seed, d + 1, 4);
  decrypt_message (d + 5, n - 5,
                   c.session->key,
                   message_iv_from_seed (seed));

  return vector<uint8_t> (d + 9, d + n);
}

template <typename F>
static vector<uint8_t>
request (uint8_t task, F&& write)
{
  vector<uint8_t> m;
  buffer_writer w (m);
  w.bit_mode (true);
  w.type_checked (true);
  w.write_uint8 (task);
  w.write_uint8 (0);
  write (w);
  w.flush ();
  return m;
}

// Read the file info the way the client does (see its bdFileInfo
// counterpart).
//
static file_info
read_info (buffer_reader& r)
{
  file_info i;
  i.size = r.read_uint32 ();
  i.id = r.read_uint64 ();
  i.created = r.read_uint32 ();
  i.modified = r.read_uint32 ();
  i.shared = !r.read_bool ();
  assert (!r.read_bool ());
  i.owner = r.read_uint64 ();
  i.name = r.read_string ();
  return i;
}

int
main ()
{
  path tmp (fs::temp_directory_path () /
            ("obe-storage-" + to_string (getpid ())));
  fs::create_directories (tmp / "publisher" / "2010");

  path dbf (tmp / "obe.sqlite");

  {
    unique_ptr<database> db (open_database (dbf));

    // Test storing, overwriting, and updating the user files.
    //
    {
      uint64_t a, b;
      assert (store_user_file (*db, 1, iw4, "stats", bytes ("v1"), 100, a) ==
              lobby_error::no_error);
      assert (store_user_file (*db, 1, iw4, "stats", bytes ("v2"), 200, b) ==
              lobby_error::no_error);
      assert (a == b);

      optional<user_file> f (load_user_file (*db, 1, iw4, a));
      assert (f && f->data == bytes ("v2"));
      assert (f->created == 100 && f->modified == 200 && !f->shared);

      // The same name for another user or title is another file.
      //
      assert (store_user_file (*db, 2, iw4, "stats", bytes ("x"), 100, b) ==
              lobby_error::no_error);
      assert (b != a);

      assert (update_user_file (*db, 1, iw4, a, bytes ("v3"), 300) ==
              lobby_error::no_error);
      assert (load_user_file (*db, 1, iw4, a)->data == bytes ("v3"));

      assert (update_user_file (*db, 2, iw4, a, bytes ("x"), 300) ==
              lobby_error::permission_denied);
      assert (update_user_file (*db, 1, iw4, 999, bytes ("x"), 300) ==
              lobby_error::no_file);

      // Only the owner loads the file.
      //
      assert (!load_user_file (*db, 2, iw4, a));
      assert (!load_user_file (*db, 1, iw4, 999));
    }

    // Test the limits.
    //
    {
      uint64_t id;
      string n (max_file_name_size, 'n');
      vector<uint8_t> d (max_user_file_size, 'd');

      assert (store_user_file (*db, 3, iw4, n, vector<uint8_t> (d), 1, id) ==
              lobby_error::no_error);
      assert (store_user_file (*db, 3, iw4, n + 'n', bytes ("x"), 1, id) ==
              lobby_error::file_name_too_long);

      d.push_back ('d');
      assert (store_user_file (*db, 3, iw4, "big", move (d), 1, id) ==
              lobby_error::file_too_large);

      // So many files per user and title; replacing one is always fine.
      //
      for (size_t i (1); i != max_user_files; ++i)
        assert (store_user_file (*db, 3, iw4, "f" + to_string (i),
                                 bytes ("x"), 1, id) ==
                lobby_error::no_error);

      assert (store_user_file (*db, 3, iw4, "one too many", bytes ("x"), 1,
                               id) ==
              lobby_error::permission_denied);
      assert (store_user_file (*db, 3, iw4, "f1", bytes ("y"), 2, id) ==
              lobby_error::no_error);
      assert (store_user_file (*db, 3, title_id (2011), "f1", bytes ("y"), 2,
                               id) ==
              lobby_error::no_error);
    }

    // Test listing the user files.
    //
    {
      uint64_t id;
      for (const char* n: {"a_1", "ab", "b"})
        store_user_file (*db, 4, iw4, n, bytes (n), 500, id);

      store_user_file (*db, 4, iw4, "old", bytes ("o"), 10, id);

      assert ((names (list_user_files (*db, 4, 4, iw4, 0, 10, nullopt)) ==
               vector<string> {"a_1", "ab", "b", "old"}));

      // Since, maximum, and prefix (where _ and % are not wildcards).
      //
      assert ((names (list_user_files (*db, 4, 4, iw4, 100, 10, nullopt)) ==
               vector<string> {"a_1", "ab", "b"}));
      assert (list_user_files (*db, 4, 4, iw4, 0, 2, nullopt).size () == 2);
      assert ((names (list_user_files (*db, 4, 4, iw4, 0, 10, "a_")) ==
               vector<string> {"a_1"}));
      assert (list_user_files (*db, 4, 4, iw4, 0, 10, "a%").empty ());

      // The other users only see the shared files.
      //
      assert (list_user_files (*db, 5, 4, iw4, 0, 10, nullopt).empty ());

      {
        odb::transaction t (db->begin ());
        db->execute ("UPDATE user_file SET shared = 1 WHERE name = 'b'");
        t.commit ();
      }

      vector<file_info> l (list_user_files (*db, 5, 4, iw4, 0, 10, nullopt));
      assert (l.size () == 1 && l[0].name == "b" && l[0].size == 1);
      assert (l[0].owner == 4 && l[0].shared && l[0].created == 500);
    }

    // Test the publisher files.
    //
    {
      path d (tmp / "publisher");
      path t (d / "2010");

      write_file (t / "motd.txt", "hello");
      write_file (t / "playlists.info", "playlists");
      write_file (t / "big", string (max_publisher_file_size + 1, 'x'));
      fs::create_directory (t / "dir");

      assert (publisher_file_id ("motd.txt") == 0xf5910dbeecf3a433);

      publisher_cache c;
      steady_clock::time_point n (steady_clock::now ());

      auto files = [&c, &d, &n] (int64_t since,
                                 size_t max,
                                 const optional<string>& prefix)
      {
        return names (list_publisher_files (publisher_files_of (c, d, iw4, n),
                                            since, max, prefix));
      };

      auto load = [&c, &d, &n] (const char* f)
      {
        return load_publisher_file (publisher_files_of (c, d, iw4, n),
                                    publisher_file_id (f));
      };

      assert ((files (0, 10, nullopt) ==
               vector<string> {"motd.txt", "playlists.info"}));
      assert ((files (0, 10, "play") == vector<string> {"playlists.info"}));
      assert (files (0, 1, nullopt).size () == 1);

      fs::last_write_time (
        t / "motd.txt",
        std::chrono::clock_cast<fs::file_time_type::clock> (
          system_clock::time_point (std::chrono::seconds (1000))));

      // Not seen until the files are read again.
      //
      assert ((files (2000, 10, nullopt) ==
               vector<string> {"motd.txt", "playlists.info"}));

      n += publisher_refresh;
      assert ((files (2000, 10, nullopt) ==
               vector<string> {"playlists.info"}));

      auto f (load ("motd.txt"));
      assert (f && f->first.name == "motd.txt" && f->first.owner == 0);
      assert (f->first.modified == 1000 && f->second == bytes ("hello"));

      assert (!load ("big"));
      assert (publisher_files_of (c, d, iw4, n).oversized ==
              set<string> {"big"});
      assert (!load ("none"));

      publisher_cache x;
      assert (list_publisher_files (publisher_files_of (x, d / "none", iw4, n),
                                    0, 10, nullopt).empty ());
    }

    // Test the messages.
    //
    {
      service_state st;
      st.db = db.get ();
      st.publisher_files = tmp / "publisher";

      connection c;
      c.session = lobby_session {1, 6, "user", {}};

      // Create a file and get it back.
      //
      reply cr (handle (st, c, request (1, [] (buffer_writer& w)
      {
        w.write_bool (false);
        w.write_string ("mpdata");
        w.write_bool (false);
        vector<uint8_t> d (bytes ("data"));
        w.write_blob (d.data (), d.size ());
      })), 1, lobby_error::no_error);

      uint64_t id (cr.reader.read_uint64 ());

      reply gr (handle (st, c, request (5, [id] (buffer_writer& w)
      {
        w.write_uint64 (id);
      })), 5, lobby_error::no_error);

      file_info i (read_info (gr.reader));
      assert (i.id == id && i.name == "mpdata" && i.size == 4);
      assert (i.owner == 6 && !i.shared && i.created == 1700000000);
      assert (gr.reader.read_blob () == bytes ("data"));

      // List them.
      //
      reply lr (handle (st, c, request (7, [] (buffer_writer& w)
      {
        w.write_uint64 (6);
        w.write_uint32 (0);
        w.write_uint16 (10);
      })), 7, lobby_error::no_error);

      assert (lr.reader.read_uint32 () == 1);
      assert (read_info (lr.reader).name == "mpdata");

      // Get a publisher file by id.
      //
      reply pr (handle (st, c, request (5, [] (buffer_writer& w)
      {
        w.write_uint64 (publisher_file_id ("playlists.info"));
      })), 5, lobby_error::no_error);

      assert (read_info (pr.reader).name == "playlists.info");
      assert (pr.reader.read_blob () == bytes ("playlists"));

      // An empty list of publisher files is an error.
      //
      reply er (handle (st, c, request (8, [] (buffer_writer& w)
      {
        w.write_uint32 (0);
        w.write_uint16 (10);
        w.write_string ("nothing");
      })), 8, lobby_error::no_file);
    }
  }

  // Test that the files survive reopening the database.
  //
  {
    unique_ptr<database> db (open_database (dbf));
    assert (list_user_files (*db, 4, 4, iw4, 0, 10, nullopt).size () == 4);
  }

  {
    unique_ptr<database> db (open_database (tmp / "failing.sqlite"));


    // Test replying and failing if the database fails.
    //
    {
      service_state st;
      st.db = db.get ();

      {
        odb::transaction t (db->begin ());
        db->execute ("DROP TABLE user_file");
        t.commit ();
      }

      connection c;
      c.session = lobby_session {1, 6, "user", {}};

      vector<uint8_t> m (request (5, [] (buffer_writer& w)
      {
        w.write_uint64 (1);
      }));

      buffer_reader r (m.data (), m.size ());
      r.bit_mode (true);
      r.type_checked (true);

      try
      {
        handle_storage (st, c, r, system_clock::now ());
        assert (false);
      }
      catch (const service_failure&) {}

      assert (!c.out.empty ());
    }
  }

  fs::remove_all (tmp);
}
