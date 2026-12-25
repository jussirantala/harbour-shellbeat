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

## Building on an x86_64 host with the Sailfish SDK Docker image

RPMs for both architectures can be built on a Linux x86_64 machine with Docker, using the community
Sailfish OS SDK images (`coderus/sailfishos-platform-sdk-armv7hl`, `-aarch64` and `-i486`, tag = Sailfish OS
version; releases are built with `5.1.0.11`; about 3 GB each to pull). The image contains `mb2`, the build
targets and the Harbour validator (`rpmvalidation`).

```sh
tools/build-docker.sh armv7hl     # or aarch64 or i486; builds the committed HEAD
# result: build/docker-armv7hl/RPMS/harbour-shellbeat-<version>.armv7hl.rpm
```

The script copies `git archive HEAD` into a work directory, makes it a git repository (mb2 needs one),
gives it to the SDK user (uid 100000) and runs `mb2 -t SailfishOS-<version>-<arch> build` with the work
directory mounted under `/home/mersdk` so that the sb2 sandbox can see it. The spec is unchanged: the
bundled libssh2 is configured and built by `3rdparty/build-libssh2.sh` inside the target sandbox, so it is
compiled for the target architecture and linked statically. Validate the result in the same image:

```sh
docker run --rm -v "$PWD/build/docker-armv7hl:/home/mersdk/out" \
  coderus/sailfishos-platform-sdk-armv7hl:5.1.0.11 \
  rpmvalidation -t SailfishOS-5.1.0.11-armv7hl /home/mersdk/out/RPMS/harbour-shellbeat-<version>.armv7hl.rpm
```

`rpmlint` messages about the changelog, the description length and the license name come from the SDK and
are not validator failures. The armv7hl and i486 packages have been validator-checked but not yet run on a device.

The SDK version decides which system libraries the package links to: with 5.1.0.11 these are Qt 5.6
and OpenSSL 3 (`libcrypto.so.3`). OpenSSL 1.1, which the 4.6.0.13 SDK links, is deprecated in Sailfish OS 5.1 and no
longer maintained upstream. The packages need Sailfish OS 5.1 or newer.

## Checks and releases

The pre-commit hook runs `tools/check.sh --staged` (hygiene, secret scan, syntax). Releases are made by
tagging `vX.Y.Z`, with the tag equal to the Version in `rpm/harbour-shellbeat.spec`. RPMs must pass the
Harbour validator. Changes are listed in
[CHANGELOG.md](https://github.com/jussirantala/harbour-shellbeat/blob/main/CHANGELOG.md).

## License

PolyForm Noncommercial 1.0.0; see `LICENSE.md` and `THIRD-PARTY-NOTICES.md`.
