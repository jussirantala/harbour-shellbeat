#!/bin/sh
# Fetches, verifies and builds libssh2 as a static library against system OpenSSL (1.1 or 3) and zlib.
# Output: 3rdparty/prefix/{include,lib}. Usage: sh 3rdparty/build-libssh2.sh
set -eu
VERSION=1.11.1
SHA256=d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7
URL=https://libssh2.org/download/libssh2-$VERSION.tar.gz

here=$(cd "$(dirname "$0")" && pwd)
prefix=$here/prefix
if [ -f "$prefix/lib/libssh2.a" ]; then exit 0; fi
work=$here/work
rm -rf "$work"
mkdir -p "$work" "$here/download"
tarball=$here/download/libssh2-$VERSION.tar.gz
if [ ! -f "$tarball" ]; then
    curl -fsSL -o "$tarball.part" "$URL"
    mv "$tarball.part" "$tarball"
fi
echo "$SHA256  $tarball" | sha256sum -c - >/dev/null || { echo "libssh2 checksum mismatch" >&2; rm -f "$tarball"; exit 1; }
tar -xzf "$tarball" -C "$work"
cd "$work/libssh2-$VERSION"
./configure --prefix="$prefix" --with-crypto=openssl --with-libz --disable-shared --enable-static \
    --disable-examples-build --disable-docker-tests --with-pic --disable-dependency-tracking >"$work/configure.log" 2>&1
make -j4 >"$work/make.log" 2>&1
make install >"$work/install.log" 2>&1
mkdir -p "$here/license"
cp COPYING "$here/license/libssh2-COPYING"
rm -rf "$work"
