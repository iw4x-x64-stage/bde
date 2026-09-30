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
