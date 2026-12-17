---
title: Development
layout: default
---

# Development

## Layout

`src/` C++ (library, scanners, SSH/SFTP, stream server, queue, playlists, lyrics), `qml/` Silica pages,
`tests/` unit tests (fixtures are generated at test time), `3rdparty/` the libssh2 build script,
`rpm/` the spec, `translations/` Qt catalogs, `docs/` this site.

## Build

Qt 5.6 and Silica, built with qmake on a Sailfish OS device or in the SDK:

```sh
tools/install-hooks.sh
mkdir build && cd build
qmake ../harbour-shellbeat.pro && make
```

libssh2 1.11.1 is fetched, verified against a pinned SHA-256 and linked statically.

## Checks and releases

The pre-commit hook runs `tools/check.sh --staged` (hygiene, secret scan, syntax). Releases are made by
tagging `vX.Y.Z`, with the tag equal to the Version in `rpm/harbour-shellbeat.spec`. RPMs must pass the
Harbour validator. Changes are listed in
[CHANGELOG.md](https://github.com/jussirantala/harbour-shellbeat/blob/main/CHANGELOG.md).

## License

PolyForm Noncommercial 1.0.0; see `LICENSE.md` and `THIRD-PARTY-NOTICES.md`.
