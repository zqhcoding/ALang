# Third-Party Component Inventory

Third-party source is staged at build time from pinned upstream releases and
is not committed to this repository. This directory records the components
used by ALang, their pinned versions and licenses, and how each enters the
distributed runtime output.

## Compiled into native modules

### PCRE2 10.42

- Used by: `modules/re/` (regular-expression module, linked statically into
  `libre`).
- Upstream: https://github.com/PCRE2Project/pcre2 (tag `pcre2-10.42`).
- License: BSD-3-Clause; full text in `BSD-3-Clause-PCRE2.txt`.
- Staging: `modules/re/CMakeLists.txt` fetches the pinned tag into
  `modules/re/pcre2-src/` on first build (gitignored, reused offline).

### cJSON 1.7.18

- Used by: `modules/json/` (JSON module, compiled into `libjson`).
- Upstream: https://github.com/DaveGamble/cJSON (tag `v1.7.18`).
- License: MIT; full text in `MIT-cJSON.txt`.
- Staging: `modules/json/CMakeLists.txt` fetches the pinned tag into
  `modules/json/cjson-src/` on first build (gitignored, reused offline).

### pybind11

- Used by: `py/` (optional Python extension; header-only, compiled in).
- Upstream: https://github.com/pybind/pybind11 (pinned commit
  `58c382a8e3d7081364d2f5c62e7f429f0412743b`).
- License: BSD-3-Clause; full text in `BSD-3-Clause-pybind11.txt`.
- Staging: `py/CMakeLists.txt` fetches the pinned commit into
  `py/pybind11-src/` on first build (gitignored, reused offline).

## Bundled shared libraries

### libhv 1.3.4

- Used by: `modules/http/` (HTTP module); shipped as `libhv` next to the
  interpreter.
- Upstream: https://github.com/ithewei/libhv (tag `v1.3.4`).
- License: BSD-3-Clause; full text in `BSD-3-Clause-libhv.txt`.
- Staging: `modules/http/CMakeLists.txt` fetches the pinned tag into
  `modules/http/libhv-src/` on first build (gitignored, reused offline).

### OpenSSL 3.x

- Used by: libhv (TLS for the HTTP module); the build copies the host
  `libssl`/`libcrypto` shared libraries next to the interpreter.
- Upstream: https://github.com/openssl/openssl.
- License: Apache-2.0 (OpenSSL 3.x); the canonical text is the project
  `LICENSE` file.

## Generated character data

### Unicode Character Database 16.0.0

- Used by: `lang/common/eaw_tables.h` and `lang/common/xid_tables.h`
  (identifier character classes and display width).
- Source: https://www.unicode.org/Public/16.0.0/ucd/
  (`DerivedCoreProperties.txt`, `EastAsianWidth.txt`).
- License: Unicode License v3; full text in `Unicode-3.0.txt`.
- The UCD files are downloaded input and are not committed; the generated
  tables are committed and carry a notice pointing here.

### GB 18030 mapping data

- Used by: `modules/codec/gb18030_tables.h` (GB18030 codec tables).
- Provenance: decoded from a host-authority dump of the GB18030 codec. Only
  standard-defined code-point mapping values are reproduced; no third-party
  source code is included. The generator documents the bootstrap procedure.

## Runtime and platform dependencies (system interfaces, not redistributed)

- POSIX termios / pty and Windows console APIs: terminal handling.
- Apple CoreServices, Linux inotify, Win32 file-watching APIs: the language
  server watcher.
- Python runtime (PSF-2.0): hosts the optional Python extension; not bundled.
