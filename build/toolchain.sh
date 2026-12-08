#!/bin/sh
# Runs while the image is built. Produces under /opt/sacd:
#   toolchain/  binutils 2.19.1 and GCC 4.4.1 (C only) for arm-none-linux-gnueabi
#   gcc-4.5.1/, gcc-linaro-4.8/  compilers alone, for the kernel modules
#               built with them; they use the binutils of toolchain/
#   hosttools/  GNU make 3.81, which glibc 2.9 requires
#   sysroot/    glibc 2.9 built with that compiler
set -eu
P=/opt/sacd
TARGET=arm-none-linux-gnueabi
J=$(nproc)
mkdir -p $P/src $P/build $P/logs $P/bootstrap $P/sysroot

step() {
    name=$1; shift
    echo "== $name"
    "$@" > $P/logs/$name.log 2>&1 || { tail -n 60 $P/logs/$name.log; exit 1; }
}

cd $P/src
for archive in binutils-2.19.1a gcc-core-4.4.1 gcc-core-4.5.1 glibc-2.9 glibc-ports-2.9 make-3.81; do
    tar xjf $P/dl/$archive.tar.bz2
done
tar xJf $P/dl/gcc-linaro-4.8-2013.10.tar.xz
mv glibc-ports-2.9 glibc-2.9/ports
# The 2009 config.guess and config.sub do not know aarch64 build hosts.
find . -name config.guess -exec cp /usr/share/misc/config.guess {} \;
find . -name config.sub -exec cp /usr/share/misc/config.sub {} \;

# GCC needs a C library to link libgcc_s.so against before it can build
# glibc; Ubuntu 9.04 shipped glibc 2.9 for ARM.
for deb in libc6 libc6-dev; do dpkg-deb -x $P/dl/${deb}_2.9-4ubuntu6_armel.deb $P/bootstrap; done
dpkg-deb -x $P/dl/linux-libc-dev_2.6.28-11.42_armel.deb $P/bootstrap
dpkg-deb -x $P/dl/linux-libc-dev_2.6.28-11.42_armel.deb $P/sysroot
find $P/bootstrap -type l | while read -r link; do
    target=$(readlink "$link")
    case "$target" in /*) ln -sfn "$P/bootstrap$target" "$link" ;; esac
done

mkdir -p $P/build/make && cd $P/build/make
step make-configure $P/src/make-3.81/configure --prefix=$P/hosttools
step make-build make -j$J
step make-install make install

mkdir -p $P/build/binutils && cd $P/build/binutils
step binutils-configure $P/src/binutils-2.19.1/configure --target=$TARGET \
    --prefix=$P/toolchain --with-sysroot=$P/bootstrap --disable-nls --disable-werror
step binutils-build make -j$J MAKEINFO=true
step binutils-install make install MAKEINFO=true

mkdir -p $P/build/gcc && cd $P/build/gcc
step gcc-configure $P/src/gcc-4.4.1/configure --target=$TARGET \
    --prefix=$P/toolchain --with-sysroot=$P/bootstrap \
    --with-arch=armv6z --with-float=soft --enable-languages=c --enable-shared \
    --enable-threads=posix --disable-nls --disable-multilib --disable-bootstrap \
    --disable-werror --disable-libmudflap --disable-libssp --disable-libgomp
step gcc-build make -j$J MAKEINFO=true
step gcc-install make install MAKEINFO=true

# A kernel module needs no C library, so these two stop at the compiler.
module_compiler() {
    name=$1
    mkdir -p $P/build/$name && cd $P/build/$name
    step $name-configure $P/src/$name/configure --target=$TARGET \
        --prefix=$P/$name --without-headers --enable-languages=c \
        --with-as=$P/toolchain/bin/$TARGET-as --with-ld=$P/toolchain/bin/$TARGET-ld \
        --disable-shared --disable-threads --disable-nls --disable-multilib \
        --disable-bootstrap --disable-werror --disable-libmudflap \
        --disable-libssp --disable-libgomp
    step $name-build make -j$J all-gcc MAKEINFO=true
    step $name-install make install-gcc MAKEINFO=true
}
module_compiler gcc-4.5.1
mv $P/src/gcc-linaro-4.8-2013.10 $P/src/gcc-linaro-4.8
module_compiler gcc-linaro-4.8

mkdir -p $P/build/glibc && cd $P/build/glibc
step glibc-configure env BUILD_CC=gcc CC=$TARGET-gcc AR=$TARGET-ar \
    RANLIB=$TARGET-ranlib CFLAGS="-g -O2" \
    libc_cv_forced_unwind=yes libc_cv_c_cleanup=yes \
    $P/src/glibc-2.9/configure --prefix=/usr --host=$TARGET \
    --build=$(sh $P/src/glibc-2.9/scripts/config.guess) \
    --with-headers=$P/sysroot/usr/include --enable-add-ons=ports,nptl \
    --enable-kernel=2.6.16 --disable-profile --without-gd --without-cvs \
    --with-tls --with-__thread
step glibc-build make -j$J
step glibc-install make install install_root=$P/sysroot

rm -rf $P/src $P/build
