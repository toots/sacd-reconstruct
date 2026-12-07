#!/bin/sh
# Builds a copy of the module whose __LINE__ values match the original
# build, then compares code, data and relocations with the original.
# Usage: verify.sh <original.ko> <work-dir>
set -eu
original=$1
work=$2
here=$(cd "$(dirname "$0")" && pwd)
cross=${CROSS:-arm-none-linux-gnueabi-}

mkdir -p "$work"
cp "$here/sacd_read.h" "$here/mt8560_kernel.h" "$here/sacd_read_mod.c" "$here/Makefile" "$work/"
awk -v lines="157 172 181 191 197 203 219 254" '
    BEGIN { split(lines, original_line, " ") }
    /__LINE__/ { printf "#line %d\n", original_line[++seen] }
    { print }
    END { if (seen != 8) { print "expected 8 __LINE__ uses, found " seen > "/dev/stderr"; exit 1 } }
' "$here/sacd_read.c" > "$work/sacd_read.c"

make -C "$work" CROSS="$cross" > "$work/build.log" 2>&1 || { cat "$work/build.log"; exit 1; }

dump() {
    "${cross}objdump" -d -r -j .text -j .init.text -j .exit.text "$1" | sed 1,3d
    "${cross}objdump" -s -r -j .rodata -j .rodata.str1.1 -j .data -j .modinfo \
        -j __param -j .gnu.linkonce.this_module "$1" | sed 1,3d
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
