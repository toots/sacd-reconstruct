# Building from source

`build/build.sh` produces ready-to-use `AutoScript` folders from nothing but
this repository and public source archives, one per bundle:

```sh
build/build.sh
ls out/koto/AutoScript   # AutoScript  AutoScript.TSS  sacd_extract
```

Copy the `AutoScript` folder of your player's bundle to the root of a FAT32
USB stick.

| Bundle | Players | Module target |
|---|---|---|
| `koto` | Sony BDP-S390, S490, S590, S4100, S5100; Pioneer BDP-80FD, 160, 170; Yamaha BD-S677 | `armv6` |
| `biwa` | Sony BDP-S790; Denon DBT-3313UD; Marantz UD7007 | `armv7-smp` |
| `taiko` | Sony BDP-S6200, BX620, S7200 | `armv7-smp` |
| `sho` | Oppo BDP-103, 105; Cambridge Azur 752BD, CXU | `armv7-smp` |

The names are arbitrary, so that none reads as the name of one player. A
bundle is a directory of `build/players`: the launch scripts, and a `target`
file naming the module target. The scripts and the player lists are those of
the
[HiFi Haven thread](https://hifihaven.org/index.php?threads/rip-sacd-with-a-blu-ray-player.3652/)
on ripping with these players, with the daemon renamed to `sacd_extract` in
all of them. Only `koto` has run on a player.

It needs `podman` or `docker` (set `ENGINE` to choose), `curl`, and about
3 GB of disk. The first run takes a few minutes, most of it compiling the
toolchain into the image; later runs reuse the image.

## What it does

1. `fetch.sh` downloads the archives listed in `sources.txt` into `build/dl`
   and checks each against its pinned SHA-256.
2. The image (`Containerfile`) is a Debian 8 userland in which
   `toolchain.sh` builds binutils 2.19.1, GCC 4.4.1 and glibc 2.9 for
   `arm-none-linux-gnueabi` (ARMv6, soft float), the versions the original
   daemon was built with.
3. `in-container.sh` builds [`module/`](../module/README.md), which needs
   nothing but that compiler, builds `reconstruct/` with the module
   embedded, and writes the two script files that make the player start the
   daemon.

The toolchain is plain FSF GCC, so the `fsflibgcc` objects that
`reconstruct/Makefile` links under `CODESOURCERY=1` are not needed.

GCC is first linked against the glibc 2.9 packages of Ubuntu 9.04, because
building `libgcc_s.so` needs a C library before glibc itself can be compiled.
The daemon is compiled and linked against the glibc built here.

## Corrections to the original behaviour

The daemon corrects a few things the original gets wrong. `make PARITY=1` in
`reconstruct/` leaves the corrections out and gives the reconstruction
proper, the one that is compared with the original.

- **One client at a time.** The original hands every client thread a pointer
  to the same socket variable, so a second connection, even a port probe,
  redirects a running rip to the new socket and stalls it. With the
  correction, a connection arriving while a client is served is closed at
  once. TCP keepalive is enabled on the client socket so that a client that
  disappears without closing frees the daemon after about 90 seconds.
- **Temporary module file.** The original names it with `tmpnam` and creates
  it without a file mode; the correction uses `mkstemp`, and removes the file
  when writing it fails.
- **Disc size.** The original reports the capacity the drive gives the
  kernel. On an SACD that is sometimes the real size and sometimes the
  nominal 4.7 GB of a single-layer disc, and the drive returns zeros for the
  sectors in between, so a rip can end with hundreds of megabytes of padding.
  The correction takes the size from the master TOC: the end of the last
  area's second TOC, rounded up to a 16-sector ECC block. When the drive is
  right, its figure is one sector more than this.
- **Reads past the last area.** The server leaves the block size of such a
  request at whatever the previous request set, zero on a new connection.
- **Failed reads while ripping.** The original loops forever on a read that
  returns nothing. The correction retries with half the sector count, down to
  one sector, then stops and names the sector.
- **Failed writes while ripping an image.** The original ignores them. The
  correction stops at the first short write, and when the image is finished
  checks that the file has the expected size.

## Checking against the original

With a copy of the original `sacd_extract_160` (SHA-256 `0fdcefdb…`), and
`python3`, `llvm-objdump` and `llvm-readelf` on the host:

```sh
build/verify.sh /path/to/original/sacd_extract_160
```

It carves the original module out of that file, runs
[`module/verify.sh`](../module/README.md), then rebuilds the daemon with the
original module embedded and without the corrections, and runs `tools/fn_diff.py` and
`tools/pool_audit.py` on it. Expected:

- module: `IDENTICAL: 873 lines of code, data and relocations compared`;
- `fn_diff`: 388 of 390 functions identical, the two others being
  `call_gmon_start` and the deliberate `recursive_mkdir` change;
- `pool_audit`: 384 of 384.

## Continuous integration

`.github/workflows/build.yml` runs `build/build.sh` on every pull request and
on every push to `public`, and uploads the `AutoScript` folders as an artifact. A
push to `public` also moves the `latest` tag and replaces one zip per
bundle in the release of that name. The toolchain image is cached, so only the first
run after a toolchain change builds GCC and glibc. It cannot run the comparison, since the original
binary is not in the repository.
