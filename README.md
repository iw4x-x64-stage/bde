# obe - Demonware emulator for IW4x.

`obe` emulates the Demonware online services that the IW4x client uses: the
HTTP authentication, the lobby service (matchmaking, messaging, storage,
performance, and bandwidth testing), and the IW4x platform endpoints, such as
the population count. The services run in one server process, and an Apache
module publishes its operational status to a web dashboard.

`obe` implements only what IW4x uses. It is not a general-purpose Demonware
emulator, and it is not meant to replace any official service.

Documentation: https://iw4x.io/projects/obe/doc/

## Usage

`obe` runs on Linux, behind an Apache 2.4 web server that serves its
dashboard. The IW4x client connects to the host it is deployed on. How to
build and deploy it is described in the package [`README.md`](obe/README.md)
file.

## Development

The repository holds four packages:

- [`obe`](obe/README.md): the server.
- [`libobe`](libobe/README.md): the Demonware protocol library.
- [`libobe-web`](libobe-web/README.md): the web server handler interface.
- [`libobe-mod`](libobe-mod/README.md): the Apache module and the dashboard.

Building `libobe-web` and `libobe-mod` requires the Apache 2.4, APR, and
libapreq2 development files, which come from the system package manager. On
Fedora:

```
sudo dnf install httpd-devel apr-devel libapreq2-devel
```

On Debian and Ubuntu:

```
sudo apt install apache2-dev libapr1-dev libapreq2-dev
```

The development setup uses the standard `bdep`-based workflow, with APR and
libapreq2 configured as system packages. The development build also needs
the `cli` compiler, which is built in a separate host configuration. For
example:

```
git clone https://github.com/iw4x-x64/obe.git
cd obe

bdep init --create-host-config -C @gcc cc config.cxx=g++ -- \
  ?sys:libapr1 ?sys:libapreq2
bdep update
bdep test
```

To also maintain a compilation database for language servers and other
tools, which expect it as `compile_commands.json` in the repository root,
configure every package to share one, keeping a single entry for each source
file (see the compilation database section of the build2 build system manual
for details):

```
bdep init --create-host-config -C @gcc cc config.cxx=g++ -- \
  ?sys:libapr1 ?sys:libapreq2 config.cc.compiledb=./          \
  "config.cc.compiledb.filter.output=obje obja"
```

## Contributing

See [CONTRIBUTING.md](.github/CONTRIBUTING.md).

## License

obe is licensed under the GNU Affero General Public License, version 3
(AGPL-3.0-only). Files copied from brep remain under the MIT license.

See LICENSE.md, AUTHORS, and LEGAL.
