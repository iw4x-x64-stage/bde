// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/storage-service.hxx>

#include <fstream>
#include <iostream>
#include <algorithm> // sort()

#include <odb/database.hxx>
#include <odb/transaction.hxx>

#include <libobe/storage-odb.hxx>
#include <obe/lobby-service.hxx>

using namespace std;

namespace obe
{
  namespace fs = std::filesystem;

  enum class storage_task: uint8_t
  {
    create_file         = 1,
    update_file         = 2,
    get_file            = 5,
    list_files          = 7,
    list_publisher_files = 8
  };

  using file_query = odb::query<user_file>;
  using info_query = odb::query<user_file_info>;

  lobby_error
  store_user_file (database& db,
                   uint64_t owner,
                   title_id title,
                   const string& name,
                   vector<uint8_t>&& data,
                   int64_t now,
                   uint64_t& id)
  {
    if (name.size () > max_file_name_size)
      return lobby_error::file_name_too_long;

    if (data.size () > max_user_file_size)
      return lobby_error::file_too_large;

    uint32_t t (static_cast<uint32_t> (title));

    odb::transaction tr (db.begin ());

    unique_ptr<user_file> f (
      db.query_one<user_file> (file_query::owner == owner &&
                               file_query::title == t     &&
                               file_query::name == name));

    if (f != nullptr)
    {
      f->data = move (data);
      f->modified = now;
      db.update (*f);
    }
    else
    {
      // The names are the user's to make up and nothing authenticates the
      // user, so hold each to a few: the game keeps a file or two (the
      // stats). Counted by iterating the infos, of which there are at most
      // that many.
      //
      size_t n (0);
      for (const user_file_info& i:
             db.query<user_file_info> (info_query::owner == owner &&
                                       info_query::title == t))
      {
        (void)i;
        if (++n >= max_user_files)
          return lobby_error::permission_denied;
      }

      f.reset (
        new user_file {0, owner, t, name, now, now, false, move (data)});
      db.persist (*f);
    }

    tr.commit ();

    id = f->id;
    return lobby_error::no_error;
  }

  lobby_error
  update_user_file (database& db,
                    uint64_t user,
                    title_id title,
                    uint64_t id,
                    vector<uint8_t>&& data,
                    int64_t now)
  {
    if (data.size () > max_user_file_size)
      return lobby_error::file_too_large;

    odb::transaction tr (db.begin ());

    unique_ptr<user_file> f (db.find<user_file> (id));

    if (f == nullptr || f->title != static_cast<uint32_t> (title))
      return lobby_error::no_file;

    if (f->owner != user)
      return lobby_error::permission_denied;

    f->data = move (data);
    f->modified = now;
    db.update (*f);

    tr.commit ();
    return lobby_error::no_error;
  }

  optional<user_file>
  load_user_file (database& db, uint64_t user, title_id title, uint64_t id)
  {
    odb::transaction tr (db.begin ());

    unique_ptr<user_file> f (db.find<user_file> (id));

    tr.commit ();

    if (f == nullptr                                 ||
        f->owner != user                             ||
        f->title != static_cast<uint32_t> (title))
      return nullopt;

    return move (*f);
  }

  vector<file_info>
  list_user_files (database& db,
                   uint64_t user,
                   uint64_t owner,
                   title_id title,
                   int64_t since,
                   size_t max,
                   const optional<string>& prefix)
  {
    info_query q (info_query::owner == owner &&
                  info_query::title ==
                    static_cast<uint32_t> (title)         &&
                  info_query::created >= since);

    if (user != owner)
      q = q && info_query::shared;

    if (prefix)
      q = q && info_query::name.like (escape_like (*prefix) + '%',
                                                 "\\");

    q = q + "ORDER BY" + info_query::id +
        "LIMIT" + info_query::_val (static_cast<int64_t> (
                                      min (max, max_listed_files)));

    vector<file_info> r;

    odb::transaction tr (db.begin ());

    for (const user_file_info& i: db.query<user_file_info> (q))
      r.push_back (file_info {i.id,
                              i.owner,
                              i.name,
                              i.created,
                              i.modified,
                              i.shared,
                              i.size});

    tr.commit ();
    return r;
  }

  uint64_t
  publisher_file_id (const string& n) noexcept
  {
    uint64_t h (0xcbf29ce484222325);

    for (char c: n)
    {
      h ^= static_cast<uint8_t> (c);
      h *= 0x100000001b3;
    }

    return h | 0x8000000000000000;
  }

  // Return the title's directory of publisher files.
  //
  static path
  title_directory (const path& d, title_id t)
  {
    return d / to_string (static_cast<uint32_t> (t));
  }

  // Return the info of the publisher file, or nullopt if it is not a
  // regular file (or too large to serve, which is noted in oversized).
  //
  static optional<file_info>
  publisher_file_info (const fs::directory_entry& e, bool& oversized)
  {
    error_code ec;
    oversized = false;

    if (!e.is_regular_file (ec))
      return nullopt;

    uint64_t s (e.file_size (ec));
    if (ec)
      return nullopt;

    if (s > max_publisher_file_size)
    {
      oversized = true;
      return nullopt;
    }

    fs::file_time_type t (e.last_write_time (ec));
    if (ec)
      return nullopt;

    using std::chrono::seconds;
    using std::chrono::duration_cast;
    using std::chrono::clock_cast;

    int64_t m (duration_cast<seconds> (
                 clock_cast<system_clock> (t).time_since_epoch ()).count ());

    string n (e.path ().filename ().string ());
    return file_info {publisher_file_id (n), 0, n, m, m, true, s};
  }

  const publisher_snapshot&
  publisher_files_of (publisher_cache& c,
                      const path& d,
                      title_id title,
                      steady_clock::time_point now)
  {
    auto i (c.find (title));

    if (i != c.end () && now - i->second.read < publisher_refresh)
      return i->second;

    // Read the files anew into a fresh snapshot and only then replace the
    // old one, so that a file that cannot be read (say, one being replaced
    // just now) is left out of this snapshot rather than served partially.
    //
    publisher_snapshot s {now, {}};

    error_code ec;
    for (const fs::directory_entry& e:
           fs::directory_iterator (title_directory (d, title), ec))
    {
      bool oversized;
      optional<file_info> fi (publisher_file_info (e, oversized));

      // A file too large to serve is as good as absent to the client, who
      // keeps waiting for it (the playlists, say), so tell the operator,
      // once per file rather than at every refresh.
      //
      if (oversized)
      {
        string n (e.path ().filename ().string ());

        if (i == c.end () || !i->second.oversized.contains (n))
          cerr << "warning: publisher file " << e.path ().string ()
               << " is larger than " << max_publisher_file_size
               << " bytes and cannot be served" << endl;

        s.oversized.insert (move (n));
        continue;
      }

      if (!fi)
        continue;

      ifstream f (e.path (), ios::binary);
      vector<uint8_t> b (fi->size);

      if (!f.read (reinterpret_cast<char*> (b.data ()),
                   static_cast<streamsize> (b.size ())))
        continue;

      s.files.push_back (publisher_file {move (*fi), move (b)});
    }

    sort (s.files.begin (), s.files.end (),
          [] (const publisher_file& x, const publisher_file& y)
          {
            return x.info.name < y.info.name;
          });

    if (i == c.end ())
      i = c.emplace (title, move (s)).first;
    else
      i->second = move (s);

    return i->second;
  }

  vector<file_info>
  list_publisher_files (const publisher_snapshot& s,
                        int64_t since,
                        size_t max,
                        const optional<string>& prefix)
  {
    vector<file_info> r;

    for (const publisher_file& f: s.files)
    {
      if (f.info.created >= since &&
          (!prefix || f.info.name.starts_with (*prefix)))
        r.push_back (f.info);
    }

    if (r.size () > min (max, max_listed_files))
      r.resize (min (max, max_listed_files));

    return r;
  }

  optional<pair<file_info, vector<uint8_t>>>
  load_publisher_file (const publisher_snapshot& s, uint64_t id)
  {
    for (const publisher_file& f: s.files)
    {
      if (f.info.id == id)
        return make_pair (f.info, f.data);
    }

    return nullopt;
  }

  // Write the file info the way the client reads it (see its bdFileInfo
  // counterpart): the size, id, creation and modification times, whether it
  // is private, a flag that is always false, the owner, and the name.
  //
  static void
  write_file_info (buffer_writer& w, const file_info& i)
  {
    w.write_uint32 (static_cast<uint32_t> (i.size));
    w.write_uint64 (i.id);
    w.write_uint32 (static_cast<uint32_t> (i.created));
    w.write_uint32 (static_cast<uint32_t> (i.modified));
    w.write_bool (!i.shared);
    w.write_bool (false);
    w.write_uint64 (i.owner);
    w.write_string (i.name);
  }

  static file_info
  user_file_info_of (const user_file& f)
  {
    return file_info {f.id,
                      f.owner,
                      f.name,
                      f.created,
                      f.modified,
                      f.shared,
                      f.data.size ()};
  }

  // Read the optional name prefix that ends a list request.
  //
  static optional<string>
  read_prefix (buffer_reader& r)
  {
    if (r.next_is (data_type::string))
      return r.read_string ();

    return nullopt;
  }

  void
  handle_storage (service_state& st,
                  connection& c,
                  buffer_reader& r,
                  timestamp now)
  {
    LIBOBE_PRE (c.session && st.db != nullptr);

    const lobby_session& s (*c.session);
    database& db (*st.db);

    uint8_t t (r.read_uint8 ());
    r.read_uint8 (); // Unknown, normally 0.

    int64_t n (std::chrono::duration_cast<std::chrono::seconds> (
                 now.time_since_epoch ()).count ());

    vector<uint8_t> m;
    buffer_writer w (m);

    // Start the reply with the error or, if none, with the results to
    // follow.
    //
    auto reply = [&st, &w, t] (lobby_error e)
    {
      write_task_reply (w, st.next_transaction_id++, e, t);
    };

    try
    {
      switch (static_cast<storage_task> (t))
      {
      case storage_task::create_file:
        {
          r.read_bool (); // Unknown.
          string name (r.read_string ());
          r.read_bool (); // Unknown.
          vector<uint8_t> data (r.read_blob ());

          uint64_t id;
          lobby_error e (store_user_file (db,
                                          s.user_id, s.title,
                                          name, move (data),
                                          n,
                                          id));

          reply (e);

          if (e == lobby_error::no_error)
            w.write_uint64 (id);

          break;
        }
      case storage_task::update_file:
        {
          uint64_t id (r.read_uint64 ());
          vector<uint8_t> data (r.read_blob ());

          reply (update_user_file (db,
                                   s.user_id, s.title,
                                   id, move (data),
                                   n));
          break;
        }
      case storage_task::get_file:
        {
          // The user's own file or, failing that, a publisher file.
          //
          uint64_t id (r.read_uint64 ());

          optional<user_file> f (load_user_file (db, s.user_id, s.title, id));
          optional<pair<file_info, vector<uint8_t>>> p;

          if (f)
          {
            reply (lobby_error::no_error);
            write_file_info (w, user_file_info_of (*f));
            w.write_blob (f->data.data (), f->data.size ());
          }
          else if ((p = load_publisher_file (
                      publisher_files_of (st.publisher,
                                          st.publisher_files,
                                          s.title,
                                          steady_clock::now ()),
                      id)))
          {
            reply (lobby_error::no_error);
            write_file_info (w, p->first);
            w.write_blob (p->second.data (), p->second.size ());
          }
          else
            reply (lobby_error::no_file);

          break;
        }
      case storage_task::list_files:
        {
          uint64_t owner (r.read_uint64 ());
          uint32_t since (r.read_uint32 ());
          uint16_t max (r.read_uint16 ());
          optional<string> prefix (read_prefix (r));

          vector<file_info> files (list_user_files (db,
                                                    s.user_id, owner,
                                                    s.title,
                                                    since, max, prefix));

          reply (lobby_error::no_error);
          w.write_uint32 (static_cast<uint32_t> (files.size ()));

          for (const file_info& i: files)
            write_file_info (w, i);

          break;
        }
      case storage_task::list_publisher_files:
        {
          uint32_t since (r.read_uint32 ());
          uint16_t max (r.read_uint16 ());
          optional<string> prefix (read_prefix (r));

          vector<file_info> files (
            list_publisher_files (publisher_files_of (st.publisher,
                                                      st.publisher_files,
                                                      s.title,
                                                      steady_clock::now ()),
                                  since, max, prefix));

          // Note that no publisher files is an error, unlike no user files.
          //
          if (files.empty ())
          {
            reply (lobby_error::no_file);
            break;
          }

          reply (lobby_error::no_error);
          w.write_uint32 (static_cast<uint32_t> (files.size ()));

          for (const file_info& i: files)
            write_file_info (w, i);

          break;
        }
      default:
        {
          send_task_error (st, c, lobby_error::service_not_available, t);
          return;
        }
      }
    }
    catch (const odb::exception& e)
    {
      send_task_error (st, c, lobby_error::service_not_available, t);
      throw service_failure (string ("database failure: ") + e.what ());
    }

    w.flush ();
    send_reply (c, m);
  }
}
