# libobe - A C++ library

The `libobe` C++ library provides <SUMMARY-OF-FUNCTIONALITY>.


## Usage

To start using `libobe` in your project, add the following `depends`
value to your `manifest`, adjusting the version constraint as appropriate:

```
depends: libobe ^<VERSION>
```

Then import the library in your `buildfile`:

```
import libs = libobe%lib{<TARGET>}
```


## Importable targets

This package provides the following importable targets:

```
lib{<TARGET>}
```

<DESCRIPTION-OF-IMPORTABLE-TARGETS>


## Configuration variables

This package provides the following configuration variables:

```
[bool] config.libobe.<VARIABLE> ?= false
```

<DESCRIPTION-OF-CONFIG-VARIABLES>
