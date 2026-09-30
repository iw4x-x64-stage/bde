// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#ifndef LIBOBE_AUTO_FD_HXX
#define LIBOBE_AUTO_FD_HXX

#include <libobe/types.hxx>
#include <libobe/utility.hxx>

#include <libobe/export.hxx>

namespace obe
{
  // An owned file descriptor, closed on destruction.
  //
  class LIBOBE_SYMEXPORT auto_fd
  {
  public:
    auto_fd () = default;

    explicit
    auto_fd (int fd) noexcept: fd_ (fd) {}

    auto_fd (auto_fd&& x) noexcept: fd_ (x.release ()) {}

    auto_fd&
    operator= (auto_fd&& x) noexcept
    {
      reset (x.release ());
      return *this;
    }

    ~auto_fd () {reset ();}

    auto_fd (const auto_fd&) = delete;
    auto_fd& operator= (const auto_fd&) = delete;

    int
    get () const noexcept {return fd_;}

    explicit operator bool () const noexcept {return fd_ != -1;}

    // Give up the ownership without closing the descriptor.
    //
    int
    release () noexcept
    {
      int r (fd_);
      fd_ = -1;
      return r;
    }

    // Close the owned descriptor, if any, and take the ownership of the
    // specified one. Note that close errors are ignored since there is
    // nothing sensible to do about them at this point (for Linux the
    // descriptor is released regardless).
    //
    void
    reset (int fd = -1) noexcept;

  private:
    int fd_ = -1;
  };
}

#endif // LIBOBE_AUTO_FD_HXX
