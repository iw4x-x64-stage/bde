# obe - Demonware emulator for IW4x.

The `obe` executable emulates the Demonware online services that the IW4x
client uses: the HTTP authentication, the lobby service (matchmaking,
messaging, storage, performance, and bandwidth testing), and the IW4x
platform endpoints. It implements only what IW4x uses and is not a
general-purpose Demonware emulator.

## Usage

`obe` runs on Linux. To build and install it with `bpkg`:

```
bpkg create -d obe-gcc cc config.cxx=g++
bpkg build -d obe-gcc obe@https://github.com/iw4x-x64/obe.git#main
bpkg install -d obe-gcc config.install.root=/usr/local \
  config.bin.rpath=/usr/local/lib config.install.sudo=sudo obe
```

The `rpath` lets `obe` find the libraries it depends on without them being
in the dynamic linker search path.

The disposable email data is installed into `share/obe/`.

### Player accounts

With `--account-port`, `obe` also serves the account service, with which the
players sign up (confirming their email address with a mailed code), sign
in, and reset their password, and the game then authenticates with the
account. The service carries passwords, so it listens on the loopback
address and must be reached over TLS through a reverse proxy on the same
machine. The mail is handed over to the system's mail transfer agent
through `sendmail`. For example:

```
obe --account-port 8180 --mail-from 'IW4x <noreply@example.org>'
```

With Apache, add the following to the HTTPS `<VirtualHost>` (which requires
`mod_proxy` and `mod_proxy_http`). Note that Apache appends the client's
address to the `X-Forwarded-For` header, the last entry of which `obe` takes
as the client's address:

```
ProxyPass        "/v1/account" "http://127.0.0.1:8180/v1/account"
ProxyPassReverse "/v1/account" "http://127.0.0.1:8180/v1/account"
```

See `obe --help` (the ACCOUNTS section) for details.
