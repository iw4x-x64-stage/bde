// Copyright (c) the IW4x authors (see the AUTHORS file).
// SPDX-License-Identifier: AGPL-3.0-only

#include <libobe/auto-fd.hxx>

#include <unistd.h> // close()

namespace obe
{
  void auto_fd::
  reset (int fd) noexcept
  {
    if (fd_ != -1)
      ::close (fd_);

    fd_ = fd;
  }
}
