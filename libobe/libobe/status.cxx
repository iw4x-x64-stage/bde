// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/status.hxx>

#include <fcntl.h>    // open(), O_*
#include <sys/file.h> // flock()
#include <sys/mman.h> // mmap(), munmap()
#include <sys/stat.h> // fstat()
#include <unistd.h>   // ftruncate()

#include <cerrno>
#include <cstring>    // memcpy(), strnlen()

#if defined(__x86_64__) || defined(__i386__)
#  include <immintrin.h> // _mm_pause()
#endif

using namespace std;

namespace obe
{
  // The number of attempts to take a consistent snapshot. An update only
  // takes a few nanoseconds, so running out of attempts (which takes a few
  // milliseconds) means that the writer is stuck in the middle of one, most
  // likely because it has died there.
  //
  static const size_t read_attempts (1 << 16);

  // Tell the CPU that we are spinning, to save power and to let a sibling
  // hardware thread (possibly the writer) make progress.
  //
  static inline void
  relax () noexcept
  {
#if defined(__x86_64__) || defined(__i386__)
    _mm_pause ();
#elif defined(__aarch64__)
    asm volatile ("yield");
#endif
  }

  static inline int64_t
  nanoseconds (timestamp t) noexcept
  {
    return chrono::duration_cast<chrono::nanoseconds> (
      t.time_since_epoch ()).count ();
  }

  static inline timestamp
  from_nanoseconds (int64_t n) noexcept
  {
    return timestamp (
      chrono::duration_cast<duration> (chrono::nanoseconds (n)));
  }

  // status_file
  //
  status_file::
  status_file (auto_fd fd, status_block* b, bool w) noexcept
      : fd_ (move (fd)), block_ (b), writable_ (w)
  {
    LIBOBE_PRE (fd_ && block_ != nullptr);
  }

  status_file::
  status_file (status_file&& x) noexcept
      : fd_ (move (x.fd_)), block_ (x.block_), writable_ (x.writable_)
  {
    x.block_ = nullptr;
  }

  status_file& status_file::
  operator= (status_file&& x) noexcept
  {
    if (this != &x)
    {
      if (block_ != nullptr)
        munmap (block_, sizeof (status_block));

      fd_ = move (x.fd_);
      block_ = x.block_;
      writable_ = x.writable_;

      x.block_ = nullptr;
    }

    return *this;
  }

  status_file::
  ~status_file ()
  {
    // Note that unmapping the block does not release the lock, closing the
    // descriptor (which happens next) does.
    //
    if (block_ != nullptr)
      munmap (block_, sizeof (status_block));
  }

  status_file
  create_status_file (const path& p)
  {
    const string& n (p.native ());

    auto_fd fd (::open (n.c_str (), O_RDWR | O_CREAT | O_CLOEXEC, 0644));

    if (!fd)
      throw_generic_error (errno, "unable to open " + n);

    if (flock (fd.get (), LOCK_EX | LOCK_NB) == -1)
      throw_generic_error (errno, "unable to lock " + n);

    // Note that the extended part of the file reads as zeros, which leaves
    // the block with an invalid magic value.
    //
    if (ftruncate (fd.get (), sizeof (status_block)) == -1)
      throw_generic_error (errno, "unable to resize " + n);

    void* m (mmap (nullptr,
                   sizeof (status_block),
                   PROT_READ | PROT_WRITE,
                   MAP_SHARED,
                   fd.get (),
                   0));

    if (m == MAP_FAILED)
      throw_generic_error (errno, "unable to map " + n);

    status_block& b (*static_cast<status_block*> (m));

    // (Re)initialize the block unless it already has our layout and is not
    // left in the middle of an update by a writer that has died there.
    //
    // We do it as an update so that the readers never observe a partially
    // initialized block. Note also that the header (magic, layout, and
    // sequence) is at the same offset in every layout, which makes this work
    // regardless of what the block contained before.
    //
    uint32_t s (b.sequence.load (memory_order_relaxed));

    if (b.magic.load (memory_order_relaxed) != status_magic   ||
        b.layout.load (memory_order_relaxed) != status_layout ||
        s % 2 != 0)
    {
      s += s % 2 == 0 ? 1 : 2; // Next odd value.

      b.sequence.store (s, memory_order_relaxed);
      atomic_thread_fence (memory_order_release);

      b.magic.store (status_magic, memory_order_relaxed);
      b.layout.store (status_layout, memory_order_relaxed);

      for (auto& v: b.version)
        v.store (0, memory_order_relaxed);

      b.started.store (0, memory_order_relaxed);
      b.updated.store (0, memory_order_relaxed);
      b.loop_busy.store (0, memory_order_relaxed);
      b.loop_max.store (0, memory_order_relaxed);
      b.handler_max.store (0, memory_order_relaxed);
      b.pid.store (0, memory_order_relaxed);
      b.players.store (0, memory_order_relaxed);
      b.connections.store (0, memory_order_relaxed);
      b.reserved.store (0, memory_order_relaxed);

      b.sequence.store (s + 1, memory_order_release);
    }

    return status_file (move (fd), &b, true /* writable */);
  }

  status_file
  open_status_file (const path& p)
  {
    const string& n (p.native ());

    auto_fd fd (::open (n.c_str (), O_RDONLY | O_CLOEXEC));

    if (!fd)
      throw_generic_error (errno, "unable to open " + n);

    struct stat st;
    if (fstat (fd.get (), &st) == -1)
      throw_generic_error (errno, "unable to stat " + n);

    if (st.st_size < static_cast<off_t> (sizeof (status_block)))
      throw_generic_error (EPROTO, "invalid status file " + n);

    void* m (mmap (nullptr,
                   sizeof (status_block),
                   PROT_READ,
                   MAP_SHARED,
                   fd.get (),
                   0));

    if (m == MAP_FAILED)
      throw_generic_error (errno, "unable to map " + n);

    return status_file (move (fd),
                        static_cast<status_block*> (m),
                        false /* writable */);
  }

  void
  publish_status (status_file& f, const status& s) noexcept
  {
    LIBOBE_PRE (f.writable ());
    LIBOBE_PRE (s.version.size () <= status_version_size);

    status_block& b (*f.block_);

    uint32_t q (b.sequence.load (memory_order_relaxed));

    // We are the only writer and never leave an update unfinished.
    //
    LIBOBE_ASSERT (q % 2 == 0);
    LIBOBE_POST (b.sequence.load (memory_order_relaxed) == q + 2);

    // Pack the version into words outside of the update, keeping the latter
    // as short as possible.
    //
    uint64_t v[status_version_size / 8] {};
    memcpy (v, s.version.data (), s.version.size ());

    b.sequence.store (q + 1, memory_order_relaxed);
    atomic_thread_fence (memory_order_release);

    for (size_t i (0); i != status_version_size / 8; ++i)
      b.version[i].store (v[i], memory_order_relaxed);

    b.started.store (nanoseconds (s.started), memory_order_relaxed);
    b.updated.store (nanoseconds (s.updated), memory_order_relaxed);
    b.loop_busy.store (s.loop_busy.count (), memory_order_relaxed);
    b.loop_max.store (s.loop_max.count (), memory_order_relaxed);
    b.handler_max.store (s.handler_max.count (), memory_order_relaxed);
    b.pid.store (s.pid, memory_order_relaxed);
    b.players.store (s.players, memory_order_relaxed);
    b.connections.store (s.connections, memory_order_relaxed);

    b.sequence.store (q + 2, memory_order_release);
  }

  optional<status>
  read_status (const status_file& f)
  {
    const status_block& b (*f.block_);

    for (size_t i (0); i != read_attempts; ++i, relax ())
    {
      uint32_t q (b.sequence.load (memory_order_acquire));

      if (q % 2 != 0)
        continue; // Being updated.

      uint64_t m (b.magic.load (memory_order_relaxed));
      uint32_t l (b.layout.load (memory_order_relaxed));

      uint64_t v[status_version_size / 8];
      for (size_t j (0); j != status_version_size / 8; ++j)
        v[j] = b.version[j].load (memory_order_relaxed);

      int64_t  started     (b.started.load (memory_order_relaxed));
      int64_t  updated     (b.updated.load (memory_order_relaxed));
      int64_t  loop_busy   (b.loop_busy.load (memory_order_relaxed));
      int64_t  loop_max    (b.loop_max.load (memory_order_relaxed));
      int64_t  handler_max (b.handler_max.load (memory_order_relaxed));
      uint32_t pid         (b.pid.load (memory_order_relaxed));
      uint32_t players     (b.players.load (memory_order_relaxed));
      uint32_t connections (b.connections.load (memory_order_relaxed));

      atomic_thread_fence (memory_order_acquire);

      if (b.sequence.load (memory_order_relaxed) != q)
        continue; // Updated while we were copying.

      // We have a consistent copy, but not necessarily of a block with our
      // layout.
      //
      if (m != status_magic || l != status_layout)
        return nullopt;

      const char* c (reinterpret_cast<const char*> (v));

      status r;
      r.version.assign (c, strnlen (c, status_version_size));
      r.started = from_nanoseconds (started);
      r.updated = from_nanoseconds (updated);
      r.pid = pid;
      r.players = players;
      r.connections = connections;
      r.loop_busy = chrono::nanoseconds (loop_busy);
      r.loop_max = chrono::nanoseconds (loop_max);
      r.handler_max = chrono::nanoseconds (handler_max);
      return r;
    }

    return nullopt;
  }
}
