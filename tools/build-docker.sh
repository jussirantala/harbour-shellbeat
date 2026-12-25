#!/bin/sh
# Builds the RPM for one architecture with the Sailfish SDK Docker image on an x86_64 host.
# Usage: tools/build-docker.sh [armv7hl|aarch64|i486] [version]   (default: armv7hl, 5.1.0.11)
# Output: build/docker-<arch>/RPMS/*.rpm. Needs Docker; the committed HEAD is built (git archive).
set -eu
arch=${1:-armv7hl}
version=${2:-5.1.0.11}
image=coderus/sailfishos-platform-sdk-$arch:$version
target=SailfishOS-$version-$arch
root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/build/docker-$arch

# The SDK user (uid 100000) owns the work directory, so removing it needs the container's root.
mkdir -p "$root/build"
if [ -d "$work" ]; then
    docker run --rm --user root -v "$root/build:/b" "$image" rm -rf "/b/docker-$arch"
fi
mkdir -p "$work"
git -C "$root" archive HEAD | tar -x -C "$work"
# mb2 needs a git repository around the sources.
git -C "$work" init -q
git -C "$work" add -A
git -C "$work" -c user.name=build -c user.email=build@localhost commit -q -m sources
docker run --rm --user root -v "$work:/w" "$image" chown -R 100000:100000 /w
# The sources must sit under the SDK user's home directory for the sb2 sandbox to see them.
docker run --rm -v "$work:/home/mersdk/src" "$image" \
    sh -c "cd /home/mersdk/src && mb2 -t $target build"
ls -l "$work"/RPMS/*.rpm
