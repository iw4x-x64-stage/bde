# libobe - Demonware protocol library for IW4x projects.

The `libobe` C++ library implements the parts of the Demonware protocol that
the IW4x client uses: message framing and encryption, the typed bit and byte
buffers, and the lobby service tasks. It is the protocol layer of the `obe`
server. It also holds the persistent data that the server and its dashboard
module share, including the dashboard access control: the administrators,
their password hashes (Argon2id), their second factors (TOTP and recovery
codes), and their login sessions.

## Usage

To start using `libobe` in your project, add the following `depends` value
to your `manifest`, adjusting the version constraint as appropriate:

```
depends: libobe ^0.1.0
```

Then import the library in your `buildfile`:

```
import libs = libobe%lib{obe}
```
