/**
 * What differs between the players that run the daemon, as described by
 * players.conf.
 *
 * main() calls player_detach() first in server mode, so that the AutoScript
 * line starting the daemon returns, then player_prepare() before installing
 * the module and player_start() once the server listens. player_start() also
 * opens the control port, where a client sends one request per connection:
 * "info", "read <path>" unless players.conf says "files off", or
 * "run <step>", "exec <program> [arguments]" and "write <path>" when it says
 * "commands on".
 */

#ifndef PLAYER_H_INCLUDED
#define PLAYER_H_INCLUDED

/* The build passes git's description of the sources. */
#ifndef DAEMON_VERSION
#define DAEMON_VERSION "unknown"
#endif

/* player_mark(stage) charges the time since the previous mark to stage;
 * "info" reports the totals of the current or last connection. */
enum stage { STAGE_NONE, STAGE_WAIT, STAGE_READ, STAGE_DECRYPT, STAGE_OTHER,
             STAGE_ENCODE, STAGE_SEND, STAGES };

void player_mark(enum stage stage);
void player_count(int sectors);
/* The module file players.conf names for this player, or NULL to use the
 * built-in one; install_modules() loads it with player_insmod() and reports
 * the outcome with player_note_module(). */
const char *player_module(void);
int player_insmod(const char *file, const char *parameter);
void player_note_module(const char *source, int status);
void player_detach(void);
void player_prepare(void);
void player_start(void);

#endif /* PLAYER_H_INCLUDED */
