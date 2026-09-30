# libobe-web - Web server handler interface for IW4x projects.

The `libobe-web` C++ library provides a web server independent interface for
request handlers (the request, the response, and the handler itself) along
with its implementation for the Apache 2.4 HTTP server. It is based on the
web server interface of brep, the build2 package repository web interface.

Building `libobe-web` requires the Apache 2.4, APR, and libapreq2 development
files, which come from the system package manager.

## Usage

To start using `libobe-web` in your project, add the following `depends`
value to your `manifest`, adjusting the version constraint as appropriate:

```
depends: libobe-web ^0.1.0
```

Then import the library in your `buildfile`:

```
import libs = libobe-web%lib{obe-web}
```
