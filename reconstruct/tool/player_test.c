/* Checks the parsing of players.conf and the exec and write requests; run from
 * reconstruct/:
 *   cc -o /tmp/player_test tool/player_test.c -lpthread && /tmp/player_test
 */
#include <assert.h>

#include "player.c"

static int cases;

void takeover_prepare(void)
{
}

void takeover_start(void)
{
}

/* "takeover on" applies to its section only. */
static void check_takeover(const char *machine, int expected)
{
    char text[] = "[2.6.35]\ntakeover on\n[2.6.35 armv6l]\nafter k\n";

    parse_config(text, "2.6.35", machine, "MSB01");
    assert(takeover_wanted == expected);
    cases++;
}

/* Expects the section with that header to be chosen, by its first "after"
 * step and its module, "" for none. */
static void check(const char *kernel, const char *machine, const char *model,
                  const char *after0, const char *module, int allowed)
{
    char text[] = "[2.6.35]\nbefore insmod /x.ko\nafter k\n"
                  "# comment\n[2.6.35 armv6l]\nmodule m/v6.ko\nafter k-v6\n"
                  "[2.6.35 * MSB01]\nafter k-model\n"
                  "[2.6.35 armv6l MSB01]\nmodule m/s390.ko\nafter k-v6-model\n"
                  "[3.10.26]\r\n  after   t  \r\n";
    char with_commands[sizeof(text) + 16] = "commands on\n";

    step_count[BEFORE] = step_count[AFTER] = commands_allowed = 0;
    snprintf(stick_dir, sizeof(stick_dir), "/s");
    if (allowed) {
        strcat(with_commands, text);
        parse_config(with_commands, kernel, machine, model);
    } else
        parse_config(text, kernel, machine, model);
    assert(step_count[AFTER] == (after0 != NULL));
    assert(!after0 || strcmp(steps[AFTER][0], after0) == 0);
    assert(strcmp(module_file, module) == 0);
    assert(commands_allowed == allowed);
    cases++;
}

static void check_exec(const char *program, const char *expected)
{
    char command[64], out[64];
    int pair[2];
    ssize_t n;

    snprintf(command, sizeof(command), "%s", program);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    exec_program(pair[0], command);
    close(pair[0]);
    n = read(pair[1], out, sizeof(out) - 1);
    close(pair[1]);
    out[n > 0 ? n : 0] = 0;
    assert(strcmp(out, expected) == 0);
    cases++;
}

/* Sends data, then reads the reply after receive_file() stored it. */
static void check_write(void)
{
    char path[] = "/tmp/player_test.XXXXXX", reply[64], stored[16];
    int pair[2], fd = mkstemp(path);
    ssize_t n;

    assert(fd >= 0);
    close(fd);
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    assert(write(pair[1], "payload", 7) == 7);
    shutdown(pair[1], SHUT_WR);
    receive_file(pair[0], path);
    close(pair[0]);
    n = read(pair[1], reply, sizeof(reply) - 1);
    close(pair[1]);
    reply[n > 0 ? n : 0] = 0;
    assert(strcmp(reply, "wrote 7 bytes\n") == 0);
    fd = open(path, O_RDONLY);
    n = read(fd, stored, sizeof(stored));
    close(fd);
    unlink(path);
    assert(n == 7 && memcmp(stored, "payload", 7) == 0);
    cases++;
}

int main(void)
{
    check("2.6.35", "armv7l", "XYZ", "k", "", 0);
    check("2.6.35", "armv6l", "XYZ", "k-v6", "/s/m/v6.ko", 0);
    check("2.6.35", "armv7l", "MSB01", "k-model", "", 0);
    check("2.6.35", "armv6l", "MSB01", "k-v6-model", "/s/m/s390.ko", 0);
    check("3.10.26", "armv7l", "unknown", "t", "", 1);
    check("4.0", "armv6l", "MSB01", NULL, "", 0);
    {
        char text[] = "files off\n";

        assert(files_allowed);
        parse_config(text, "2.6.35", "armv6l", "MSB01");
        assert(!files_allowed);
        cases++;
    }
    check_exec("echo hi", "hi\nexit 0\n");
    check_exec("false", "exit 1\n");
    check_write();
    check_takeover("armv7l", 1);
    check_takeover("armv6l", 0);
    printf("player_test: %d cases passed\n", cases);
    return cases == 12 ? 0 : 1;
}
