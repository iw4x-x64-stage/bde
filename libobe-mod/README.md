# libobe-mod - Status dashboard module for IW4x.

The `libobe-mod` package provides `mod_obe`, the Apache 2.4 module that
serves the operational status of the `obe` server (its version, uptime, and
the number of players online) to the status dashboard, along with the
dashboard itself. The module reads the status file that `obe` publishes.

Building `libobe-mod` requires the Apache 2.4, APR, and libapreq2
development files, which come from the system package manager.

## Usage

To build and install the module and the dashboard with `bpkg`:

```
bpkg create -d obe-gcc cc config.cxx=g++
bpkg build -d obe-gcc libobe-mod@https://github.com/iw4x-x64/obe.git#main \
  ?sys:libapr1 ?sys:libapreq2
bpkg install -d obe-gcc config.install.root=/usr/local \
  config.bin.rpath=/usr/local/lib config.install.sudo=sudo libobe-mod
```

The `rpath` lets Apache find the libraries the module depends on without
them being in the dynamic linker search path.

The module is installed as `libexec/libobe-mod/mod_obe.so`, the dashboard
into `share/libobe-mod/www/`, and a sample Apache configuration, which serves
the dashboard at `/obe/` and the status report at `/obe/status`, as
`share/libobe-mod/etc/obe-apache2.conf`.
