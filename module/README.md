# sacd_read.ko from source

Source for the kernel module that `sacd_extract_160` embeds and loads at
start-up. It was written from the disassembly of the module carved out of the
original daemon (97,805 bytes, SHA-256 `b3d7a383…0246dfa`) and compiles to the
same code and data.

The module is a thin bridge: it registers the misc device `/dev/sacd_read` and
forwards seven ioctls to functions of the player firmware (`bdpdrv.ko`), which
it resolves by name with `kallsyms_lookup_name` when it loads.

| ioctl | firmware functions | purpose |
|---|---|---|
| `SACD_IOC_INIT` | `i4CPSA_Inst_Connect`, `i4CPSA_Inst_CPSMode_Ctrl` | route the drive to the decryption unit |
| `SACD_IOC_AUTH` | `i4CPSA_Inst_SetSACDControl`, `_SACDCLI_TestPhy`, `vSacdDecryptEnable` | authenticate the disc |
| `SACD_IOC_READ` | `_IDECLI_OddRead` | read raw 2064-byte sectors |
| `SACD_IOC_DECRYPT` | `_i4CPSA_Inst_Decrypt` | decrypt raw sectors to 2048-byte sectors |
| `SACD_IOC_UNINIT` | `i4CPSA_Inst_CPSMode_Ctrl`, `i4CPSA_Inst_Disconnect` | undo `INIT` |
| `SACD_IOC_DISC` | `_IDECLI_OddTestUnitReadyLoop` | is a disc ready |
| `SACD_IOC_SACD` | `_IDECLI_OddGetProfile` | is the disc an SACD |

Module parameters: `minor` (misc device minor, the daemon passes 201) and
`compid` (decryption unit to use, 0 to 3).

## Licence

GPL-2.0, unlike the rest of this repository: the original module declares
`MODULE_LICENSE("GPL")` and this source builds against the kernel's headers.

## Building

```sh
make CROSS=arm-none-linux-gnueabi-                    # single-core ARMv6 players
make CROSS=arm-none-linux-gnueabi- TARGET=armv7-smp   # multi-core ARMv7 players
```

| `TARGET` | version string | original daemon |
|---|---|---|
| `armv6` (default) | `2.6.35 preempt mod_unload ARMv6` | `sacd_extract_160` (Sony BDP-S390, S490, S590, S5100, Pioneer) |
| `armv7-smp` | `2.6.35 SMP preempt mod_unload ARMv7` | `sacd_extract_6200` (Sony BDP-S6200, S7200, S790), `sacd_extract` (Oppo BDP-103/105, Cambridge) |

A player refuses a module whose version string is not its own. The two
targets share the source; they differ in the instruction set, in the size of
`struct kmem_cache` and in the layout of `struct module`. The players on
kernels 2.6.27 and 3.10.26 use another module, which this source does not
cover.

The only requirement is GCC 4.4.1 for ARM; [`build/`](../build/README.md)
builds one. No kernel tree is needed: `mt8560_kernel.h` declares the few
kernel functions, structure layouts and inline helpers the module uses.

Those declarations come from the Linux 2.6.35 tree Sony publishes for these
players (`linux-2.6.35.tar.gz` on the
[BDP-S190 page of its open source portal](https://oss.sony.net/Products/Linux/Video/BDP-S190.html),
SHA-256 `5b31b112…dfc0f2`, the same archive for the BDP-S390, S490, S590,
S790 and the S1100/BX510 family), configured for the single-core MT8560
board: `mediatek_defconfig` with `CONFIG_MACH_MT8560=y` and `CONFIG_SMP`
off. An earlier form of this source, which included the kernel's own headers
and was built against that tree, compiled to the same code.

The `armv7-smp` layouts and compiler flags were found by comparison with the
original module. `-mtune=mpcore` is one of two tunings that reproduce it,
`arm1176jzf-s` being the other.

## Checking against the original

`verify.sh` needs a copy of the original module, which is not distributed
here. Carve it out of an original `sacd_extract_160` (SHA-256 `0fdcefdb…`):

```sh
dd if=sacd_extract_160 of=original.ko bs=1 skip=192476 count=97805
```

Then:

```sh
./verify.sh original.ko <work dir>
```

For the other target, the module starts at the same offset of
`sacd_extract_6200` (SHA-256 `a482affb…`) and is 9,816 bytes long:

```sh
dd if=sacd_extract_6200 of=original.ko bs=1 skip=192476 count=9816
TARGET=armv7-smp ./verify.sh original.ko <work dir>
```

The script builds a copy of the source with the eight `__LINE__` values
pinned to those of the original build, then compares the disassembly and
relocations of `.text`, `.init.text` and `.exit.text`, and the contents and
relocations of `.rodata`, `.rodata.str1.1`, `.data`, `.modinfo`, `__param`
and the module descriptor. It prints `IDENTICAL` with the number of lines
compared, or the differences.

The plain build differs from the original only in those eight line numbers,
which appear in error messages.

## Known defects, kept on purpose

The source reproduces the original, including its flaws, so that it can be
checked against it:

- on exit, every command frees the buffer pointer of the request, which only
  the read and decrypt commands replace with kernel memory, so the other
  commands must be called with a null pointer;
- the read and decrypt commands write that kernel pointer back into the
  caller's request;
- the sector count is not bounded before it is multiplied by the sector size.

The daemon is the only caller and always passes a zeroed request.

## Tested on

A Sony BDP-S390: the daemon rebuilt from this repository with this module
embedded opened an SACD and served its table of contents. The `armv7-smp`
build has not run on a player.
