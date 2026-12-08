# Building from source

`build/build.sh` builds, from nothing but this repository and public source
archives, the `AutoScript` folder that makes a player run the daemon:

```sh
build/build.sh
ls out/AutoScript   # AutoScript  AutoScript.TSS  modules  players.conf  sacd_extract
```

Copy it to the root of a FAT32 USB stick, insert the stick in the player and
switch the player on without a disc. The same folder serves every player:
[Using the stick](#using-the-stick) explains how the daemon finds out which
player it runs on.

The folder holds one build of [`module/`](../module/README.md) per player kernel:

| Module | Kernel |
|---|---|
| `sacd_read-armv6.ko` | 2.6.35, ARMv6 |
| `sacd_read-armv7-smp.ko` | 2.6.35 SMP, ARMv7 |
| `sacd_read-2.6.27.ko` | 2.6.27, ARMv6 |
| `sacd_read-3.10.26.ko` | 3.10.26 SMP, ARMv7 |

The daemon also carries the first one, as the original `sacd_extract_160`
does, and loads it when `players.conf` names no module file.

It needs `podman` or `docker` (set `ENGINE` to choose), `curl`, and about
3 GB of disk. The first run takes a few minutes, most of it compiling the
toolchain into the image; later runs reuse the image.

## What it does

1. `fetch.sh` downloads the archives listed in `sources.txt` into `build/dl`
   and checks each against its pinned SHA-256.
2. The image (`Containerfile`) is a Debian 8 userland in which
   `toolchain.sh` builds binutils 2.19.1, GCC 4.4.1 and glibc 2.9 for
   `arm-none-linux-gnueabi` (ARMv6, soft float), the versions the original
   daemon was built with. It also builds the compilers of GCC 4.5.1 and
   Linaro GCC 4.8-2013.10, which the 2.6.27 and 3.10.26 modules were built
   with: a kernel of that time only loads what a compiler of that time emits.
3. `in-container.sh` builds each module, which needs nothing but its
   compiler, then `reconstruct/` with the first module embedded, and
   assembles the `AutoScript` folder from `build/AutoScript`,
   `reconstruct/tool/players.conf`, the daemon and the modules.

The toolchain is plain FSF GCC, so the `fsflibgcc` objects that
`reconstruct/Makefile` links under `CODESOURCERY=1` are not needed.

GCC is first linked against the glibc 2.9 packages of Ubuntu 9.04, because
building `libgcc_s.so` needs a C library before glibc itself can be compiled.
The daemon is compiled and linked against the glibc built here.

## Using the stick

The player runs `AutoScript` (or `AutoScript.TSS`, depending on the model) at
start-up when no disc is in. It copies the daemon out of the stick and starts
it as a server; the daemon then:

1. reads the kernel release, the machine and the player's model code, and
   picks the matching section of `players.conf`, from the stick if it holds
   one, else built into the daemon;
2. loads the module that section names, and runs its `before` steps;
3. serves rips on TCP port 2002, the protocol of `sacd_extract -i <player>:2002`;
4. runs the `after` steps, typically opening the tray, and answers requests on
   TCP port 2003.

A request on port 2003 is one line, and the answer ends with the connection:

```sh
echo info | nc <player> 2003
```

| Request | Answer |
|---|---|
| `info` | the daemon's version, the model, software version and kernel of the player, the section chosen, the outcome of each step, and the timing of the last rip |
| `read <path>` | a file, or the listing of a directory; off when `players.conf` says `files off` |
| `run <step>` | runs a step as `players.conf` writes it, for instance `run drv.sacd.tray 0` to close the tray; off unless `players.conf` says `commands on` |
| `exec <program> [arguments]` | runs a program, without a shell, and returns its output and exit status, killing it after 30 seconds; off unless `players.conf` says `commands on` |
| `write <path>` | stores what the client sends after the request line, until it closes its side, as an executable file, for instance `{ echo write /tmp/tool; cat tool; } \| nc -N <player> 2003`; off unless `players.conf` says `commands on` |

A player that does not start the way it should can be looked at with `info`
and `read`, and its section of `players.conf` changed on the stick, without
rebuilding anything. `commands on` gives anyone on the network control of the
player, and `read` can reach every file of it, its flash memory included:
what is shared from it is the user's responsibility.

The sections of `players.conf` come from the launch scripts of the
[HiFi Haven thread](https://hifihaven.org/index.php?threads/rip-sacd-with-a-blu-ray-player.3652/)
on ripping with these players. Only the Sony BDP-S390 has run this folder.

On that player a rip runs at about 3.3 MB/s over Ethernet, and at 0.5 MB/s
over Wi-Fi, where waiting for the network takes most of the time; `info`
shows where the time goes. The player's one processor core then spends
about half of it decrypting and a third sending, so reading ahead while
sending does not help it.

### The takeover

A section of `players.conf` saying `takeover on` makes the daemon replace the
player's own interface; it is on for the Sony BDP-S390. Once its servers
listen, the daemon stops `bdpprog`, the player's own program, and the
`bdpdrv` thread that would reset the player once `bdpprog` stops answering,
then shows its own screen asking for a disc and opens the tray. Rips are
refused until then, as reading the disc while `bdpprog` runs hangs the player.

The remote, and the buttons of the player, then work as follows:

| Key | Tray open | Disc loaded | Rip running |
|---|---|---|---|
| PLAY | closes the tray | rips the disc to the stick | |
| EJECT | closes the tray | opens the tray | |
| STOP | | | ends the rip, over the network or to the stick |
| POWER | powers the player off | powers the player off | ends the rip, then powers the player off |

Once the tray closes, the screen shows the album, the artist and the size of
the disc, then the progress of a rip, over the network or to the stick; only
one runs at a time. A rip to the stick is written to `SACD/<album>.iso` next
to the `AutoScript` folder, in parts of at most 4 GiB (`<album>.iso.000`,
`.001`…, which `cat` joins) when the disc does not fit in one FAT32 file; it
is refused when the stick lacks the space. To power off, the daemon gives the
player back to `bdpprog` and passes it the POWER key.

The takeover does not need the player's Quick Start setting. With Quick
Start off, POWER switches the player off and the next power on starts the
takeover again; with it on, POWER only puts the player in standby, where the
stick is not read again, and the takeover comes back only after the mains
are unplugged.

The screen shows the address of a web page, `http://<player>/` (port 8080
if 80 is taken), in its lower left corner and the daemon's version in the
lower right. The page shows the same text and progress, the remote's keys
that act at the moment as buttons, and a link that downloads the disc image
as a rip over the network would produce it, `http://<player>/disc.iso`. The
download carries its length, so a client can tell a cut download from a
complete one; STOP or POWER ends it as any rip.

| | TV | Web page |
|---|---|---|
| Tray open | ![](../docs/bdp-s390/screenshots/tray-open.png) | ![](../docs/bdp-s390/screenshots/web-tray-open.png) |
| Disc loaded | ![](../docs/bdp-s390/screenshots/waiting.png) | ![](../docs/bdp-s390/screenshots/web-waiting.png) |
| Rip over the network | ![](../docs/bdp-s390/screenshots/ripping.png) | ![](../docs/bdp-s390/screenshots/web-ripping.png) |
| Rip to the stick | ![](../docs/bdp-s390/screenshots/ripping-stick.png) | ![](../docs/bdp-s390/screenshots/web-ripping-stick.png) |
| Error | ![](../docs/bdp-s390/screenshots/error.png) | |

The TV screenshots are read from the player's memory, as the screen shows
them; the error screen is drawn by the same code on another computer, and the
rip to the stick ran with a build limited to the first 307 MB of the disc.

What was found about the BDP-S390 to make this work, and how, is in
[docs/bdp-s390](../docs/bdp-s390/README.md).

On another player, adding `takeover on` to its section tries it; `commands on`
and `info` then show what fails.

## Corrections to the original behaviour

The daemon corrects a few things the original gets wrong. `make PARITY=1` in
`reconstruct/` leaves the corrections out and gives the reconstruction
proper, the one that is compared with the original.

- **One client at a time.** The original hands every client thread a pointer
  to the same socket variable, so a second connection, even a port probe,
  redirects a running rip to the new socket and stalls it. With the
  correction, a connection arriving while a client is served is closed at
  once. TCP keepalive and a 60-second send timeout on the client socket free
  the daemon from a client that disappears without closing, within about 90
  seconds.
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

It carves the original module out of that file, rebuilds the daemon with it
embedded and without the corrections, and runs `tools/fn_diff.py` and
`tools/pool_audit.py` on it. Expected:

- `fn_diff`: 388 of 390 functions identical, the two others being
  `call_gmon_start` and the deliberate `recursive_mkdir` change;
- `pool_audit`: 384 of 384.

## Continuous integration

`.github/workflows/build.yml` runs `build/build.sh` on every pull request and
on every push to `public`, and uploads the `AutoScript` folder as an
artifact. A push to `public` also moves the `latest` tag and replaces
`AutoScript.zip` in the release of that name. The toolchain image is cached,
so only the first run after a toolchain change builds GCC and glibc. It cannot run the comparison, since the original
binary is not in the repository.
