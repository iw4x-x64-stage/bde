# libobe-mod - Dashboard module for IW4x.

The `libobe-mod` package provides `mod_obe`, the Apache 2.4 module that
serves the `obe` server dashboard: the operational status of the server (its
version, uptime, and load), the history of its metrics, and the players it
has seen (with their friends, files, and recordings). The module reads the
status file that `obe` publishes and, for reading only, the database that it
keeps.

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
the dashboard at `/obe/`, the status report at `/obe/status`, the API at
`/obe/api/`, and the authentication at `/obe/api/auth/`, as
`share/libobe-mod/etc/obe-apache2.conf`. It requires `mod_alias` and
`mod_headers`.

The status report and the API are only served to the dashboard
administrators who have logged in, and the dashboard shows its login page
until they have. The login takes two factors: the email address and
password, and then a code from an authenticator app (TOTP) or one of the
recovery codes. The administrators set up their authenticator app when they
first log in, and are then given their recovery codes. The administrators are kept, along with their sessions, in
the access database (see the `obe-access` directive), which the web server
writes and so must own. They are managed with `obe` (see its `--admin-*`
options), running as the web server user. For example, on Fedora:

```
sudo install -d -o apache -g apache -m 700 /var/lib/obe/dashboard
sudo -u apache obe --admin-add alice@example.org
```

The session is kept in a cookie that the browsers only accept over HTTPS
(or from `localhost`), and so the dashboard must be served over HTTPS.
