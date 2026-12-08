#!/bin/sh
# Compares a build with an original sacd_extract_160, which is not
# distributed here. Usage: verify.sh <original sacd_extract_160>
# Needs build.sh to have run, plus python3, llvm-objdump and llvm-readelf.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/.." && pwd)
original=$1
mkdir -p "$repo/out/verify"

dd if="$original" of="$repo/out/verify/original.ko" bs=1 skip=192476 count=97805 2>/dev/null
KO=/src/out/verify/original.ko PARITY=1 "$here/build.sh" > "$repo/out/verify/build.log" 2>&1 ||
    { tail -n 40 "$repo/out/verify/build.log"; exit 1; }
cp "$repo/out/sacd_extract" "$repo/out/verify/sacd_extract_160"
"$here/build.sh" > /dev/null
export OBJDUMP=${OBJDUMP:-llvm-objdump} READELF=${READELF:-llvm-readelf}
python3 "$repo/tools/fn_diff.py" "$original" "$repo/out/verify/sacd_extract_160" || true
python3 "$repo/tools/pool_audit.py" "$original" "$repo/out/verify/sacd_extract_160"
