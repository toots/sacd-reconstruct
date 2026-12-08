#!/bin/sh
# Downloads the archives listed in sources.txt into dl/ and checks their SHA-256.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$here/dl"
cd "$here/dl"

sha256() {
    if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1
}

while read -r expected name url; do
    if [ ! -f "$name" ]; then
        curl -fL --retry 3 -o "$name.part" "$url"
        mv "$name.part" "$name"
    fi
    actual=$(sha256 "$name")
    [ "$actual" = "$expected" ] || { echo "$name: SHA-256 is $actual, expected $expected"; exit 1; }
done < "$here/sources.txt"
echo "all sources present and verified"
