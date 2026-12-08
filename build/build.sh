#!/bin/sh
# Builds everything from source: downloads the pinned archives, builds the
# image holding the 2009 toolchain, then builds the module and the daemon
# into out/. ENGINE selects the container command; REUSE_IMAGE=1 keeps an
# existing sacd-build image instead of building it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
engine=${ENGINE:-$(command -v podman || command -v docker)}

"$here/fetch.sh"
if [ -z "${REUSE_IMAGE:-}" ] || ! $engine image inspect sacd-build >/dev/null 2>&1; then
    $engine build -t sacd-build -f "$here/Containerfile" "$here"
fi
version=${VERSION:-$(git -C "$here/.." describe --tags --always --dirty 2>/dev/null || echo unknown)}
$engine run --rm --security-opt label=disable -v "$here/..:/src" -e VERSION="$version" ${KO:+-e KO="$KO"} ${PARITY:+-e PARITY="$PARITY"} \
    sacd-build sh /src/build/in-container.sh
