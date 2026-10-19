// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <obe/recording-service.hxx>

#include <fcntl.h>       // open(), O_*
#include <unistd.h>      // write(), close(), unlink()
#include <sys/statvfs.h> // statvfs()

#include <cerrno>
#include <cstdio>   // snprintf(), rename()
#include <cstring>  // strerror()
#include <charconv> // from_chars()
#include <iostream>

#include <zstd.h>

#include <odb/exception.hxx>
#include <odb/transaction.hxx>

#include <libobe/auto-fd.hxx>
#include <libobe/crypto.hxx>
#include <libobe/storage-odb.hxx>

using namespace std;

namespace obe
{
  namespace fs = std::filesystem;

  // The largest zstd window accepted when decompressing the start of the
  // recording to verify its magic. The client compresses with a smaller
  // one and this caps the memory an upload can make us allocate.
  //
  static const int max_window_log = 24;

  static http_response
  plain (http::status s, string b)
  {
    http_response r;
    r.status = s;
    r.content_type = "text/plain";
    r.body = move (b);
    r.body += '\n';
    return r;
  }

  // Keep only the characters that are safe in a file name (and more), up to
  // 64 of them.
  //
  static string
  sanitize (string_view s)
  {
    string r;
    for (char c: s)
    {
      if (r.size () == 64)
        break;

      if ((c >= '0' && c <= '9') ||
          (c >= 'a' && c <= 'z') ||
          (c >= 'A' && c <= 'Z') ||
          c == '_' || c == '.')
        r += c;
    }

    return r;
  }

  template <typename T>
  static optional<T>
  parse_number (string_view s)
  {
    T r;
    const char* e (s.data () + s.size ());
    from_chars_result x (from_chars (s.data (), e, r));

    if (s.empty () || x.ec != errc () || x.ptr != e)
      return nullopt;

    return r;
  }

  static string_view
  field (const http_request_header& h, string_view n)
  {
    auto i (h.find (n));
    return i != h.end ()
      ? string_view (i->value ().data (), i->value ().size ())
      : string_view ();
  }

  namespace
  {
    // Verify that the zstd-compressed data starts with the recording magic,
    // decompressing no more than that.
    //
    class magic_check
    {
    public:
      magic_check ()
          : ctx_ (ZSTD_createDCtx ())
      {
        if (ctx_ == nullptr)
          throw bad_alloc ();

        ZSTD_DCtx_setParameter (ctx_, ZSTD_d_windowLogMax, max_window_log);
      }

      ~magic_check () {release ();}

      magic_check (const magic_check&) = delete;
      magic_check& operator= (const magic_check&) = delete;

      bool
      complete () const noexcept {return n_ == recording_magic.size ();}

      // Return false if the data is not what it should be.
      //
      bool
      feed (const uint8_t* d, size_t n)
      {
        ZSTD_inBuffer i {d, n, 0};

        while (!complete () && i.pos != i.size)
        {
          ZSTD_outBuffer o {b_ + n_, recording_magic.size () - n_, 0};
          size_t p (i.pos);

          if (ZSTD_isError (ZSTD_decompressStream (ctx_, &o, &i)))
            return false;

          n_ += o.pos;

          if (recording_magic.substr (0, n_) !=
              string_view (reinterpret_cast<const char*> (b_), n_))
            return false;

          // Consumed nothing and produced nothing, so it needs more.
          //
          if (i.pos == p && o.pos == 0)
            break;
        }

        // Once verified, the decompressor (and its window) is not needed.
        //
        if (complete ())
          release ();

        return true;
      }

    private:
      void
      release () noexcept
      {
        ZSTD_freeDCtx (ctx_);
        ctx_ = nullptr;
      }

      ZSTD_DCtx* ctx_;
      uint8_t    b_[recording_magic.size ()];
      size_t     n_ = 0;
    };

    // Write the recording to the .part file, cataloguing it and renaming it
    // into place once complete, and removing it otherwise.
    //
    // Note that the recording is catalogued before it is renamed, so that a
    // stored recording is always catalogued (and the client tries again if
    // it cannot be).
    //
    class recording_sink: public http_body_sink
    {
    public:
      recording_sink (database& db,
                      recording r,
                      path file,
                      path part,
                      auto_fd fd,
                      uint64_t& reserved,
                      uint64_t size)
          : db_ (db),
            recording_ (move (r)),
            file_ (move (file)),
            part_ (move (part)),
            fd_ (move (fd)),
            reserved_ (reserved),
            size_ (size)
      {
        reserved_ += size_;
      }

      // Whether the recording was stored or not, its room is no longer
      // spoken for: what was written is now in the filesystem's own count
      // and the rest is given up.
      //
      ~recording_sink () override
      {
        reserved_ -= size_;

        if (!done_)
        {
          fd_.reset ();
          unlink (part_.c_str ());
        }
      }

      optional<http_response>
      write (const uint8_t* d, size_t n) override
      {
        if (!check_.complete () && !check_.feed (d, n))
          return plain (http::status::unprocessable_entity,
                        "not a zstd-compressed recording");

        while (n != 0)
        {
          ssize_t r (::write (fd_.get (), d, n));

          if (r == -1)
          {
            if (errno == EINTR)
              continue;

            return failure (errno);
          }

          d += r;
          n -= static_cast<size_t> (r);
          recording_.size += static_cast<uint64_t> (r);
        }

        return nullopt;
      }

      http_response
      finish () override
      {
        if (!check_.complete ())
          return plain (http::status::unprocessable_entity,
                        "not a zstd-compressed recording");

        if (close (fd_.release ()) == -1 && errno != EINTR)
          return failure (errno);

        recording_.created_at =
          std::chrono::duration_cast<std::chrono::seconds> (
            system_clock::now ().time_since_epoch ()).count ();

        try
        {
          odb::transaction t (db_.begin ());
          db_.persist (recording_);
          t.commit ();
        }
        catch (const odb::exception& e)
        {
          return failure (e.what ());
        }

        if (rename (part_.c_str (), file_.c_str ()) == -1)
        {
          int e (errno);

          try
          {
            odb::transaction t (db_.begin ());
            db_.erase<recording> (recording_.id);
            t.commit ();
          }
          catch (const odb::exception& x)
          {
            cerr << "error: unable to uncatalogue recording "
                 << file_.string () << ": " << x.what () << endl;
          }

          return failure (strerror (e));
        }

        done_ = true;

        http_response r;
        r.status = http::status::created;
        return r;
      }

    private:
      http_response
      failure (int e)
      {
        return failure (strerror (e));
      }

      http_response
      failure (const char* m)
      {
        cerr << "error: unable to store recording " << file_.string ()
             << ": " << m << endl;

        return plain (http::status::internal_server_error,
                      "unable to store recording");
      }

      database&   db_;
      recording   recording_;
      path        file_;
      path        part_;
      auto_fd     fd_;
      uint64_t&   reserved_;
      uint64_t    size_;
      magic_check check_;
      bool        done_ = false;
    };
  }

  http_body_handling
  start_recording (const path& dir,
                   database& db,
                   uint64_t& reserved,
                   const http_request_header& h)
  {
    string map (sanitize (field (h, "X-IW4x-Map")));
    string gametype (sanitize (field (h, "X-IW4x-Gametype")));

    optional<uint64_t> xuid (
      parse_number<uint64_t> (field (h, "X-IW4x-Xuid")));
    optional<int64_t> started (
      parse_number<int64_t> (field (h, "X-IW4x-Started")));

    if (map.empty () || gametype.empty () || !xuid || !started)
      return plain (http::status::bad_request,
                    "missing or malformed recording headers");

    if (field (h, http::to_string (http::field::content_encoding)) != "zstd")
      return plain (http::status::unsupported_media_type,
                    "recording must be zstd-compressed");

    // Note that the length is also required (see http_body_handling).
    //
    optional<uint64_t> size (
      parse_number<uint64_t> (
        field (h, http::to_string (http::field::content_length))));

    if (size && *size > max_recording_size)
      return plain (http::status::payload_too_large, "recording too large");

    error_code ec;
    fs::create_directories (dir, ec);

    if (ec)
    {
      cerr << "error: unable to create recordings directory "
           << dir.string () << ": " << ec.message () << endl;

      return plain (http::status::internal_server_error,
                    "unable to store recording");
    }

    // Leave some room on the filesystem for everything else, counting the
    // recordings still coming in as though they were already there: they
    // all passed this check, and together they would fill it.
    //
    {
      struct statvfs v;
      if (statvfs (dir.c_str (), &v) == 0)
      {
        uint64_t a (static_cast<uint64_t> (v.f_bavail) * v.f_frsize);

        if (a < min_recording_free_space + reserved + size.value_or (0))
          return plain (http::status::insufficient_storage,
                        "not enough room for recording");
      }
    }

    uint32_t nonce;
    random_bytes (reinterpret_cast<uint8_t*> (&nonce), sizeof (nonce));

    char n[16];
    snprintf (n, sizeof (n), "%08x", nonce);

    path file (dir / (to_string (*xuid) + '-' + to_string (*started) + '-' +
                      map + '-' + gametype + '-' + n + ".iw4rec.zst"));
    path part (file.string () + ".part");

    auto_fd fd (open (part.c_str (),
                      O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                      0644));

    if (!fd)
    {
      cerr << "error: unable to create " << part.string () << ": "
           << strerror (errno) << endl;

      return plain (http::status::internal_server_error,
                    "unable to store recording");
    }

    recording r;
    r.id = 0;
    r.user_id = *xuid;
    r.map = map;
    r.gametype = gametype;
    r.started = *started;
    r.client = sanitize (field (h, "X-IW4x-Client"));
    r.size = 0;
    r.file = file.filename ().string ();
    r.created_at = 0;

    return make_unique<recording_sink> (db,
                                        move (r),
                                        move (file),
                                        move (part),
                                        move (fd),
                                        reserved,
                                        size.value_or (0));
  }
}
