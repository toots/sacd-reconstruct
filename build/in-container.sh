#!/bin/sh
# Runs inside the build image with the repository mounted at /src.
# Builds the module and the daemon for each target, then assembles one USB
# stick folder per directory of build/players in /src/out/<codename>.
# KO=<file> embeds that module in the armv6 daemon instead of the one built
# here; PARITY=1 builds the daemon without the corrections, for comparison.
set -eu
work=/tmp/work
out=/src/out
mkdir -p $work $out

# The original was built in /root/sacd-ripper/libs and its assertion
# messages carry that path.
mkdir -p /root/sacd-ripper
cp -r /src/reconstruct /root/sacd-ripper/libs

build_target() {
    target=$1 vermagic=$2
    cp -r /src/module $work/module-$target
    make -C $work/module-$target TARGET=$target > $out/module-$target.log 2>&1 ||
        { tail -n 40 $out/module-$target.log; exit 1; }
    module=$work/module-$target/sacd_read.ko
    built=$(strings $module | sed -n 's/^vermagic=//p')
    [ "$built" = "$vermagic" ] || { echo "unexpected vermagic: $built"; exit 1; }
    [ "$target" = armv6 ] && module=${KO:-$module}

    cd /root/sacd-ripper/libs
    make clean > /dev/null
    cp "$module" sacd_read.ko
    make CROSS=arm-none-linux-gnueabi- SYSROOT=/opt/sacd/sysroot PARITY="${PARITY:-}" > $out/daemon-$target.log 2>&1 ||
        { tail -n 40 $out/daemon-$target.log; exit 1; }
    file sacd_extract_160 | grep -q 'ELF 32-bit LSB executable, ARM' || { file sacd_extract_160; exit 1; }
    cp sacd_extract_160 $work/daemon-$target
}

build_target armv6     "2.6.35 preempt mod_unload ARMv6 "
build_target armv7-smp "2.6.35 SMP preempt mod_unload ARMv7 "

for player in /src/build/players/*/; do
    codename=$(basename "$player")
    read -r target < "$player/target"
    rm -rf "$out/$codename"
    mkdir -p "$out/$codename/AutoScript"
    cp "$player"/AutoScript* "$out/$codename/AutoScript/"
    cp "$work/daemon-$target" "$out/$codename/AutoScript/sacd_extract"
done

cd $out
sha256sum */AutoScript/*
