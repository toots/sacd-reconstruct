#!/bin/sh
# Runs inside the build image with the repository mounted at /src.
# Builds the module for each kernel into /src/out/modules, and the daemon,
# with the 2.6.35 ARMv6 module embedded, into /src/out/sacd_extract, then
# the stick folder /src/out/AutoScript.
# KO=<file> embeds that module instead of the one built here; PARITY=1
# builds the daemon without the corrections, for comparison.
set -eu
work=/tmp/work
out=/src/out
mkdir -p $work $out/modules

# The original was built in /root/sacd-ripper/libs and its assertion
# messages carry that path.
mkdir -p /root/sacd-ripper
cp -r /src/reconstruct /root/sacd-ripper/libs

build_module() {
    target=$1 vermagic=$2
    cp -r /src/module $work/module-$target
    make -C $work/module-$target TARGET=$target > $out/module-$target.log 2>&1 ||
        { tail -n 40 $out/module-$target.log; exit 1; }
    module=$work/module-$target/sacd_read.ko
    built=$(strings $module | sed -n 's/^vermagic=//p')
    [ "$built" = "$vermagic" ] || { echo "unexpected vermagic: $built"; exit 1; }
    cp $module $out/modules/sacd_read-$target.ko
}

build_module armv6 "2.6.35 preempt mod_unload ARMv6 "
build_module armv7-smp "2.6.35 SMP preempt mod_unload ARMv7 "
build_module 2.6.27 "2.6.27 preempt mod_unload ARMv6 "
build_module 3.10.26 "3.10.26 SMP preempt mod_unload ARMv7 "

cd /root/sacd-ripper/libs
make clean > /dev/null
cp "${KO:-$out/modules/sacd_read-armv6.ko}" sacd_read.ko
make CROSS=arm-none-linux-gnueabi- SYSROOT=/opt/sacd/sysroot PARITY="${PARITY:-}" VERSION="${VERSION:-unknown}" > $out/daemon.log 2>&1 ||
    { tail -n 40 $out/daemon.log; exit 1; }
file sacd_extract_160 | grep -q 'ELF 32-bit LSB executable, ARM' || { file sacd_extract_160; exit 1; }
cp sacd_extract_160 $out/sacd_extract

# The stick folder; the player reads AutoScript.TSS or AutoScript depending
# on the model.
rm -rf $out/AutoScript
mkdir -p $out/AutoScript
cp /src/build/AutoScript $out/AutoScript/AutoScript
cp /src/build/AutoScript $out/AutoScript/AutoScript.TSS
cp /src/reconstruct/tool/players.conf $out/sacd_extract $out/AutoScript/
cp -r $out/modules $out/AutoScript/

cd $out
sha256sum sacd_extract modules/* AutoScript/AutoScript AutoScript/players.conf
