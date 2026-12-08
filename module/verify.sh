#!/bin/sh
# Builds the module for TARGET and compares code, data and relocations with
# the original.
# Usage: TARGET=2.6.27|3.10.26 verify.sh <original.ko> <work-dir>
set -eu
original=$1
work=$2
here=$(cd "$(dirname "$0")" && pwd)
cross=${CROSS:-arm-none-linux-gnueabi-}

mkdir -p "$work"
cp "$here/sacd_read.c" "$here/kernel.h" "$here/sacd_read_mod.c" "$here/Makefile" "$work/"
make -C "$work" CROSS="$cross" TARGET="${TARGET:-2.6.27}" > "$work/build.log" 2>&1 ||
    { cat "$work/build.log"; exit 1; }

# The two files do not order their sections alike, so each is dumped by name.
dump() {
    "${cross}objdump" -d -r -j .text -j .init.text -j .exit.text "$1" | sed 1,3d
    for section in .rodata .rodata.str1.1 .data .modinfo __param .gnu.linkonce.this_module; do
        "${cross}objdump" -s -r -j $section "$1" | sed 1,3d
    done
}
dump "$original" > "$work/original.dump"
dump "$work/sacd_read.ko" > "$work/rebuilt.dump"

compared=$(grep -c '' "$work/original.dump")
[ "$compared" -gt 700 ] || { echo "original dump too short: $compared lines"; exit 1; }
if diff "$work/original.dump" "$work/rebuilt.dump" > "$work/dump.diff"; then
    echo "IDENTICAL: $compared lines of code, data and relocations compared"
else
    echo "DIFFERENT: $(grep -c '^[<>]' "$work/dump.diff") lines, see $work/dump.diff"
    exit 1
fi
