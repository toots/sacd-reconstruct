/**
 * The takeover: on players whose players.conf section says "takeover on", the
 * daemon replaces the player's own interface.
 *
 * player_prepare() calls takeover_prepare() before the rip server starts, and
 * player_start() calls takeover_start() once the servers listen. Its thread
 * freezes bdpprog, turns off the monitor that would reset the player, shows
 * the daemon's screens and opens the tray, then follows the remote through
 * the driver's IR key queue: PLAY or EJECT closes an open tray, PLAY rips the
 * loaded disc to the stick, EJECT opens the tray, STOP ends a rip, POWER
 * ends any rip and powers the player off. The rip server only serves while
 * bdpprog is frozen.
 *
 * Once bdpprog is frozen, the thread also calls http_start(): a web page on
 * port 80 (8080 if taken) shows the screen's text, /disc.iso downloads the
 * disc image, and a POST to /key/play, /key/stop, /key/eject or /key/power
 * acts as that key. Its handlers call takeover_status() for the page, takeover_press() for
 * a key, then takeover_begin_download() and, when that succeeds,
 * takeover_download().
 */

#ifndef TAKEOVER_H_INCLUDED
#define TAKEOVER_H_INCLUDED

#include <stddef.h>

/* Claims the drive until bdpprog is frozen: reading the disc while it runs
 * hangs the player. */
void takeover_prepare(void);
void takeover_start(void);
void http_start(void);
/* The port of the web page, or 0 while it does not listen. */
int http_listening_port(void);
/* Returns what can start now, as CAN_ flags; POWER always can. */
enum { CAN_DOWNLOAD = 1, CAN_PLAY = 2, CAN_STOP = 4, CAN_EJECT = 8 };
int takeover_status(char *heading, size_t size, char lines[5][96],
                    int *percent);
/* Acts as the remote's "play", "stop", "eject" or "power" key would. */
void takeover_press(const char *name);
/* Claims the drive and returns NULL, or returns why no rip can start. */
const char *takeover_begin_download(char *name, size_t size,
                                    unsigned long long *bytes);
/* Rips to the socket, then releases the drive. */
void takeover_download(int socket);

#endif /* TAKEOVER_H_INCLUDED */
