// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_STATUS_HXX
#define LIBOBE_STATUS_HXX

#include <atomic>
#include <type_traits> // is_standard_layout_v

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/auto-fd.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // Operational status of the obe server.
  //
  // The server publishes its status in a small file that it maps into memory
  // and updates in place. Other processes, such as the Apache module that
  // feeds the dashboard, map the same file read-only and take a consistent
  // snapshot of it at any time, without any system calls or locking. The file
  // is normally placed on a memory-backed filesystem (for example,
  // /run/obe/status), so that updating it never involves the disk.
  //
  // The status snapshot.
  //
  struct status
  {
    // The server version, at most status_version_size characters.
    //
    string version;

    // When the server started and when it last published its status. The
    // server publishes its status every second, so a stale update time means
    // it is gone without having had a chance to say so (see pid below).
    //
    timestamp started;
    timestamp updated;

    // The server process id, or 0 if it has stopped.
    //
    uint32_t pid = 0;

    // The number of players online and the number of connections (which
    // includes the players as well as the clients that are yet to log in).
    //
    uint32_t players = 0;
    uint32_t connections = 0;

    // The server event loop load over the last status period: the time
    // spent handling events (rather than waiting for them), the longest
    // time spent handling a batch of events (which is the longest an event
    // could have waited to be handled), and the longest time spent handling
    // a single event.
    //
    std::chrono::nanoseconds loop_busy {0};
    std::chrono::nanoseconds loop_max {0};
    std::chrono::nanoseconds handler_max {0};
  };

  // The status publication period. The server publishes its status this often,
  // which is the heartbeat by which the readers tell that it is running.
  //
  constexpr std::chrono::seconds status_period (1);

  // The status block, as laid out in the status file.
  //
  // The block is a seqlock: the single writer makes sequence odd before it
  // changes the fields and even again afterwards, and a reader retries until
  // it has copied the fields between two identical, even, sequence values.
  // Every field is a lock-free atomic so that concurrent access from multiple
  // processes is well-defined, and all the accesses except those to sequence
  // are relaxed (see status.cxx for the fences).
  //
  // The layout is shared between processes that may run different versions
  // of this library. So any change to it must increment status_layout, while
  // the header (magic, layout, and sequence) must stay as it is in every
  // layout, since that is how an incompatible block is recognized.
  //
  constexpr uint64_t status_magic       = 0x5441545345424f00; // "\0OBESTAT"
  constexpr uint32_t status_layout      = 2;
  constexpr size_t   status_version_size = 64;

  struct status_block
  {
    std::atomic<uint64_t> magic;
    std::atomic<uint32_t> layout;
    std::atomic<uint32_t> sequence;

    // The version string, NUL-padded, in the native byte order.
    //
    std::atomic<uint64_t> version[status_version_size / 8];

    // Nanoseconds since the UNIX epoch.
    //
    std::atomic<int64_t> started;
    std::atomic<int64_t> updated;

    // Nanoseconds.
    //
    std::atomic<int64_t> loop_busy;
    std::atomic<int64_t> loop_max;
    std::atomic<int64_t> handler_max;

    std::atomic<uint32_t> pid;
    std::atomic<uint32_t> players;
    std::atomic<uint32_t> connections;
    std::atomic<uint32_t> reserved; // Zero, for alignment.
  };

  static_assert (std::is_standard_layout_v<status_block>);
  static_assert (sizeof (status_block) == 136);
  static_assert (std::atomic<uint32_t>::is_always_lock_free &&
                 std::atomic<uint64_t>::is_always_lock_free &&
                 std::atomic<int64_t>::is_always_lock_free);

  // An open status file with its block mapped into memory.
  //
  class LIBOBE_SYMEXPORT status_file
  {
  public:
    status_file (status_file&&) noexcept;
    status_file& operator= (status_file&&) noexcept;

    status_file (const status_file&) = delete;
    status_file& operator= (const status_file&) = delete;

    ~status_file ();

    // Return true if this file was opened for publishing.
    //
    bool
    writable () const noexcept {return writable_;}

    // Implementation details.
    //
  public:
    status_file (auto_fd, status_block*, bool writable) noexcept;

    auto_fd       fd_;
    status_block* block_ = nullptr;
    bool          writable_ = false;
  };

  // Open the status file for publishing, creating it if it does not exist.
  //
  // Only one process at a time may publish to a file, which is enforced with
  // an advisory lock held while the file is open. If the file already
  // contains a block of this layout (for example, from the previous run of
  // the server), then it is reused so that its readers may keep their
  // mapping. Otherwise, the block is (re)initialized.
  //
  // Throw std::system_error if unable to open, lock, or map the file. In
  // particular, throw with EWOULDBLOCK if another process publishes to it.
  //
  LIBOBE_SYMEXPORT status_file
  create_status_file (const path&);

  // Open the status file for reading.
  //
  // Throw std::system_error if unable to open or map the file or with EPROTO
  // if the file is too small to contain the status block (which may happen,
  // for example, while it is being created).
  //
  LIBOBE_SYMEXPORT status_file
  open_status_file (const path&);

  // Publish the status snapshot. Note that there is a single writer per file
  // and so this function must not be called concurrently for the same file.
  //
  LIBOBE_SYMEXPORT void
  publish_status (status_file&, const status&) noexcept;

  // Take the status snapshot.
  //
  // Return nullopt if the file does not contain a status block of this
  // layout or if the status is being updated for too long (for example,
  // because the server died in the middle of an update).
  //
  LIBOBE_SYMEXPORT optional<status>
  read_status (const status_file&);
}

#endif // LIBOBE_STATUS_HXX
