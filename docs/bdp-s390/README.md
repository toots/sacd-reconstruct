# The Sony BDP-S390, from the inside

What the takeover relies on, as observed on a BDP-S390 (model code `MSB01`) in December 2026, and how it was found, so that the same method can be applied to another player.

## How to look inside

The player runs Linux, and the only door in is the stick: on a cold boot, the firmware runs the `AutoScript` file of a stick, whose `CLI(CLI_<command>)` lines send `<command>` to the firmware's command line. `CLI(CLI_exec <program> &)` starts a program.

A shell script started that way cannot report anything: busybox has no `nc`, `wget` or `telnet`, and files a script writes to the stick never appeared. A static ARM binary works. The first probe was a read-only file server; the daemon now carries the same tools on TCP port 2003 (see [build/README.md](../../build/README.md)), enabled by `commands on` in `players.conf`:

| Need | Request |
|---|---|
| Who is this player | `info` |
| Read a file or list a directory, `/proc` included | `read <path>` |
| Run a firmware command | `run <command>` |
| Read what a firmware command printed | `read /proc/kmsg`, right after `run` |
| Run a program, for instance `ps` or `kill` | `exec <program> [arguments]` |
| Send a test program | `write <path>`, then `exec <path>` |

The firmware itself was read off the player with `read`: `bdpprog`, the program behind the player's interface, the driver `bdpdrv.ko`, and `/proc/kallsyms`. `strings` on them lists the firmware commands and the kernel functions a module can call.

A test usually takes a boot: with Quick Start on, the power button only puts the player in standby, where Linux keeps running and the stick is not read again, so a new `AutoScript` needs the mains unplugged (or Quick Start off), and the stick is a Raspberry Pi Zero 2 W acting as a USB stick, whose files another computer edits between boots.

## The system

- Linux 2.6.35 PREEMPT, ARMv6, MediaTek MT85xx (`mt8530` frame buffer), host name `sony-player`.
- The stick is mounted read-write at `/mnt/sda1` (FAT).
- Settings are a binary key/value file, `/mnt/ubi_boot/acfg/config_file.txt` (`IDX_SYSTEM_INFO_MODEL_ID`, `IDX_SYSTEM_INFO_SOFTVER`…).
- `CLI_exec` waits until the program closes its standard output, and the `AutoScript` lines after it never run while it does: a program that keeps running must fork, start a new session and close descriptors 0 to 2.

## Firmware commands

`CLI(CLI_x)` is `ioctl(open("/dev/drvcli"), 0xc0045102, char[256] = "x")`, which any program can call; `/usr/local/bin/cliprog` does the same for each line of its input, until a line saying `quit`.

- Driver commands need the `drv.` prefix, which their help text leaves out. A command the driver rejects fails with `ECHILD`.
- Commands print to the kernel log, not to the caller.
- `drv.sacd.tray 1` opens the tray, `drv.sacd.tray 0` closes it.
- `drv.ir.rx.sq <code>` queues a remote key, as if pressed.

## The screen

The player draws its interface at 960x540 in its own memory, and the display scales it to the TV. `/dev/fb0` (physical address `0x0e688000`, 7680 bytes per row, pixels in B, G, R, A order) exists but is not shown. The display is built from planes, each showing a list of regions; the hidden commands `drv.osd.r`, `drv.osd.l` and `drv.osd.p` manage them, and `cpt` captures a plane to a file.

To show the frame buffer memory on plane 2:

```
drv.osd.region.new 1920 1080 0xe688000 14 7680 0 0 1920 1080   # prints REGION(<n>)
drv.osd.l.cr                                                   # a new list
drv.osd.l.ls                                                   # the new list holds no region
drv.osd.r.ins <n> <list>
drv.osd.r.rset <n> step_v 4096       # a new region repeats its first row otherwise
drv.osd.r.rset <n> src_w 960         # likewise src_h, disp_w, disp_h, out_w, out_h
drv.osd.p.flp 2 <list>
drv.osd.p.en 2 1
```

- Writing through `/dev/fb0`, or switching between two lists, blanks the plane for a moment: the screen flickers.
- A memory mapping of `/dev/fb0` is cached, and its writes do not reach the screen.
- A mapping of `/dev/mem` opened with `O_SYNC` is not cached: writes there show at once, without flicker. The player has no `/dev/mem` node; `mknod /dev/mem c 1 1` creates it.
- The memory after the first 540 rows is overwritten by something else, so it cannot hold a second frame.
- `drv.osd.l.ls` prints about 8 KB to the kernel log.

## Taking the player over

- Reading the disc while `bdpprog` runs hangs the player.
- `kill -STOP` on `bdpprog` freezes the interface. About 60 seconds later, the `BdpprogMonitor` thread of `bdpdrv.ko` resets the player, as `bdpprog` stops answering it.
- The kernel function `_ifcon_set_bdpprog_monitor_status(1)` turns the monitor off, but only once `bdpprog` is stopped: a running `bdpprog` turns it back on. `sacd_read.ko` calls it for the `SACD_IOC_MONITOR` request.
- With `bdpprog` stopped, the keys of the remote and of the player's front panel stay in the driver's queue. `drv.ir.rx.mtk.poll` takes one, printing `get key value:0x<code>`, or `0xffffffff` when the queue is empty. `/var/lircd` receives nothing.

| Key | Code |
|---|---|
| PLAY | `0x9f000` |
| STOP | `0x9f002` |
| EJECT | `0xaf000` |
| POWER | `0x8f000` |

- `_ifcon_power_off(0)` does nothing visible. What powers the player off is resuming `bdpprog` (`kill -CONT`), then queueing POWER with `drv.ir.rx.sq 0x8f000`: the player switches off about 10 seconds later, and `bdpprog` opens the tray on the way.

## Ripping

- About 3.3 MB/s over Ethernet and 0.5 MB/s over Wi-Fi. The single core spends about half of a rip decrypting and a third sending.
