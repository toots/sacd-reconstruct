# sacd_read.ko from source

Source for the kernel module through which the daemon reads and decrypts an
SACD: a misc device whose requests call the player firmware's drive and
decryption functions, found by name. It was written from the disassembly of
the version 3.5.5 modules carved out of `sacd_extract_95` and
`sacd_extract_6700`, the daemons for Linux 2.6.27 and 3.10.26 players, and
compiles to the same code and data as both.

The 2.6.35 builds replace the older module that `sacd_extract_160` embeds,
which serves the same requests through the same functions, and differs in
what it checks:

- `SACD_IOC_READ` and `SACD_IOC_DECRYPT` take at most 128 sectors and work
  through buffers allocated when the module loads, `bufsize` sectors at a
  time;
- the module does not load if the decryption unit `compid` is in use;
- `SACD_IOC_DISC` and `SACD_IOC_SACD` always answer yes;
- `SACD_IOC_MONITOR` (8) turns on or off the `bdpdrv` thread that resets the
  player when `bdpprog` stops answering for about 60 seconds, which the
  daemon's takeover needs once it has frozen `bdpprog`.

Module parameters: `minor`, `compid` (0 on 2.6.35, as for the older module,
else 1), `bufsize` and `printe`.

## Licence

GPL-2.0: the originals declare `Dual BSD/GPL`.

## Building

| `TARGET` | version string | compiler | original daemon |
|---|---|---|---|
| `armv6` | `2.6.35 preempt mod_unload ARMv6` | GCC 4.4.1 | `sacd_extract_160` (Sony BDP-S390 and others) |
| `armv7-smp` | `2.6.35 SMP preempt mod_unload ARMv7` | GCC 4.4.1 | |
| `2.6.27` (default) | `2.6.27 preempt mod_unload ARMv6` | GCC 4.5.1 | `sacd_extract_95` (Oppo BDP-93, 95) |
| `3.10.26` | `3.10.26 SMP preempt mod_unload ARMv7` | Linaro GCC 4.8-2013.10 | `sacd_extract_6700` (Sony BDP-S6500, UBP-X800; Oppo UDP-203, 205) |

```sh
make TARGET=3.10.26
```

`kernel.h` declares the part of the kernel interface the module uses, so no
kernel tree is needed. The compilers are those of the build image, see
[`build/`](../build/README.md).

## Checking against the original

The module sits at offset 192476 of either daemon, 9272 bytes in
`sacd_extract_95` and 9164 in `sacd_extract_6700`:

```sh
dd if=sacd_extract_6700 of=original.ko bs=1 skip=192476 count=9164
TARGET=3.10.26 ./verify.sh original.ko /tmp/verify
```

Expected: `IDENTICAL: 859 lines` for `2.6.27`, `823 lines` for `3.10.26`.
The 2.6.35 builds have no original to compare with; the 2.6.35 layouts in
`kernel.h` are those of the module `sacd_extract_160` embeds.
The two builds differ from the same source in one statement and in the
default of `bufsize` (8 and 128), both under `KERNEL_3_10`.
