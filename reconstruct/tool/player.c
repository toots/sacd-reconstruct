#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

#include "player.h"
#include "takeover.h"

#define CONTROL_PORT 2003
#define DRVCLI_IOC_COMMAND 0xc0045102
#define SETTINGS_FILE "/mnt/ubi_boot/acfg/config_file.txt"
#define SETTING_KEY_SIZE 32
#define STICK_PATTERN "/mnt/*/AutoScript"
#define CONFIG_NAME "players.conf"
#define MAX_STEPS 16
#define STEP_SIZE 128
#define EXEC_TIMEOUT 30
#define EXEC_MAX_ARGS 16

__asm__(".section .rodata\n"
        "builtin_config:\n"
        ".incbin \"tool/players.conf\"\n"
        ".byte 0\n"
        ".previous\n");
extern const char builtin_config[];

enum phase { BEFORE, AFTER };

static char steps[2][MAX_STEPS][STEP_SIZE];
static int step_count[2];
static int commands_allowed, takeover_wanted;
static int files_allowed = 1;
static char stick_dir[256], module_file[512], section_name[64];
static char report[4096];
static pthread_mutex_t report_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *const stage_names[STAGES] = {
    "", "waiting for the client", "drive read", "decryption", "other",
    "encoding", "sending"
};
static double stage_seconds[STAGES], last_mark;
static long long sectors_read, reads;

void player_note(const char *format, ...)
{
    size_t used;
    va_list args;

    pthread_mutex_lock(&report_lock);
    used = strlen(report);
    va_start(args, format);
    vsnprintf(report + used, sizeof(report) - used, format, args);
    va_end(args);
    pthread_mutex_unlock(&report_lock);
}

int player_command(const char *command)
{
    char buf[256];
    int fd, ret;

    memset(buf, 0, sizeof(buf));
    strncpy(buf, command, sizeof(buf) - 1);
    fd = open("/dev/drvcli", O_RDWR);
    if (fd < 0)
        return -errno;
    ret = ioctl(fd, DRVCLI_IOC_COMMAND, buf) < 0 ? -errno : 0;
    close(fd);
    return ret;
}

int player_insmod(const char *file, const char *parameter)
{
    int status;
    pid_t pid = fork();

    if (pid == 0) {
        execlp("insmod", "insmod", file, parameter, (char *)NULL);
        _exit(127);
    }
    if (pid < 0 || waitpid(pid, &status, 0) < 0)
        return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void run_step(const char *step, char *result, size_t size)
{
    struct stat st;
    int ret;

    if (strncmp(step, "insmod ", 7) == 0) {
        if (stat(step + 7, &st) < 0)
            snprintf(result, size, "absent");
        else
            snprintf(result, size, "exit %d", player_insmod(step + 7, NULL));
    } else if (strcmp(step, "sync") == 0) {
        sync();
        snprintf(result, size, "ok");
    } else if (strncmp(step, "sleep ", 6) == 0) {
        sleep(atoi(step + 6));
        snprintf(result, size, "ok");
    } else {
        ret = player_command(step);
        snprintf(result, size, "%s", ret ? strerror(-ret) : "ok");
    }
}

static void run_steps(enum phase phase)
{
    char result[128];
    int i;

    for (i = 0; i < step_count[phase]; i++) {
        run_step(steps[phase][i], result, sizeof(result));
        player_note("  %s: %s\n", steps[phase][i], result);
    }
}

/* Settings are fixed-size records: a key padded to SETTING_KEY_SIZE, a
 * 16-bit flag, a 16-bit little-endian length, then the value. */
static void read_setting(const char *key, char *value, size_t size)
{
    static char *settings;
    static long length = -1;
    const unsigned char *record;
    size_t value_length;
    long i;

    if (length < 0) {
        FILE *file = fopen(SETTINGS_FILE, "rb");

        length = 0;
        if (file) {
            settings = malloc(256 * 1024);
            if (settings)
                length = fread(settings, 1, 256 * 1024, file);
            fclose(file);
        }
    }
    snprintf(value, size, "unknown");
    for (i = 0; i + SETTING_KEY_SIZE + 4 < length; i++) {
        if (memcmp(settings + i, key, strlen(key) + 1) != 0)
            continue;
        record = (const unsigned char *)settings + i + SETTING_KEY_SIZE;
        value_length = record[2] | record[3] << 8;
        if (value_length >= size)
            value_length = size - 1;
        if (i + SETTING_KEY_SIZE + 4 + (long)value_length > length)
            return;
        memcpy(value, record + 4, value_length);
        value[value_length] = 0;
        return;
    }
}

/* The stick is the first folder matching STICK_PATTERN; players.conf there
 * replaces the built-in one, and module paths are relative to it. */
static char *load_config(char *source, size_t size)
{
    char path[300];
    glob_t found;
    FILE *file;
    char *text;
    long length;

    snprintf(source, size, "built in");
    if (glob(STICK_PATTERN, GLOB_ONLYDIR, NULL, &found) == 0) {
        snprintf(stick_dir, sizeof(stick_dir), "%s", found.gl_pathv[0]);
        globfree(&found);
    }
    snprintf(path, sizeof(path), "%s/%s", stick_dir, CONFIG_NAME);
    file = *stick_dir ? fopen(path, "r") : NULL;
    if (!file)
        return strdup(builtin_config);
    text = malloc(64 * 1024);
    if (!text) {
        fclose(file);
        return strdup(builtin_config);
    }
    length = fread(text, 1, 64 * 1024 - 1, file);
    text[length] = 0;
    fclose(file);
    snprintf(source, size, "%s", path);
    return text;
}

static char *trim(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        *--end = 0;
    return s;
}

/* A header is [kernel], [kernel machine] or [kernel machine model], "*"
 * standing for any machine. The score counts what it names: 0 when it does
 * not apply. */
static int section_score(const char *header, const char *kernel,
                         const char *machine, const char *model)
{
    char copy[64], *field[3] = { 0 }, *close;
    int count = 0, score;

    snprintf(copy, sizeof(copy), "%s", header + 1);
    close = strchr(copy, ']');
    if (!close)
        return 0;
    *close = 0;
    for (field[0] = strtok(copy, " \t"); field[count] && count < 2;)
        field[++count] = strtok(NULL, " \t");
    if (!field[0] || strcmp(field[0], kernel) != 0)
        return 0;
    score = 1;
    if (field[1] && strcmp(field[1], "*") != 0) {
        if (strcmp(field[1], machine) != 0)
            return 0;
        score++;
    }
    if (field[2]) {
        if (strcmp(field[2], model) != 0)
            return 0;
        score += 2;
    }
    return score;
}

static void add_step(enum phase phase, const char *step)
{
    if (step_count[phase] < MAX_STEPS)
        snprintf(steps[phase][step_count[phase]++], STEP_SIZE, "%s", step);
}

static void parse_config(char *text, const char *kernel, const char *machine,
                         const char *model)
{
    char *line, *next;
    int best = 0, score, collecting = 0;

    *section_name = *module_file = 0;
    for (line = text; line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        line = trim(line);
        if (*line == '#' || *line == 0)
            continue;
        if (*line == '[') {
            score = section_score(line, kernel, machine, model);
            collecting = score > best;
            if (collecting) {
                best = score;
                snprintf(section_name, sizeof(section_name), "%s", line);
                step_count[BEFORE] = step_count[AFTER] = 0;
                *module_file = 0;
                takeover_wanted = 0;
            }
        } else if (strcmp(line, "commands on") == 0)
            commands_allowed = 1;
        else if (strcmp(line, "files off") == 0)
            files_allowed = 0;
        else if (collecting && strcmp(line, "takeover on") == 0)
            takeover_wanted = 1;
        else if (collecting && strncmp(line, "module ", 7) == 0)
            snprintf(module_file, sizeof(module_file), "%s/%s", stick_dir,
                     trim(line + 7));
        else if (collecting && strncmp(line, "before ", 7) == 0)
            add_step(BEFORE, trim(line + 7));
        else if (collecting && strncmp(line, "after ", 6) == 0)
            add_step(AFTER, trim(line + 6));
    }
    player_note("section %s\n", *section_name ? section_name : "none");
}

const char *player_module(void)
{
    struct stat st;

    return *module_file && stat(module_file, &st) == 0 ? module_file : NULL;
}

void player_note_module(const char *source, int status)
{
    player_note("module %s: %s %d\n", source, status < 0 ? "error" : "exit",
                status);
}

const char *player_stick_dir(void)
{
    return stick_dir;
}

static pthread_mutex_t drive_lock = PTHREAD_MUTEX_INITIALIZER;
static int drive_claimed;

int player_claim_drive(void)
{
    int claimed;

    pthread_mutex_lock(&drive_lock);
    claimed = !drive_claimed;
    drive_claimed = 1;
    pthread_mutex_unlock(&drive_lock);
    return claimed;
}

void player_release_drive(void)
{
    pthread_mutex_lock(&drive_lock);
    drive_claimed = 0;
    pthread_mutex_unlock(&drive_lock);
}

long long player_sectors(void)
{
    return sectors_read;
}

static double now(void)
{
    struct timeval tv;

    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec / 1e6;
}

void player_mark(enum stage stage)
{
    double t = now();

    if (stage == STAGE_NONE) {
        memset(stage_seconds, 0, sizeof(stage_seconds));
        sectors_read = reads = 0;
    } else
        stage_seconds[stage] += t - last_mark;
    last_mark = t;
}

void player_count(int sectors)
{
    if (sectors > 0) {
        sectors_read += sectors;
        reads++;
    }
}

static void send_timing(int client)
{
    double total = 0;
    int i;

    for (i = STAGE_WAIT; i < STAGES; i++)
        total += stage_seconds[i];
    dprintf(client, "rip timing: %lld reads, %lld sectors, %.1f MB in %.1f s",
            reads, sectors_read, sectors_read * 2048 / 1e6, total);
    if (total > 0)
        dprintf(client, ", %.2f MB/s", sectors_read * 2048 / 1e6 / total);
    dprintf(client, "\n");
    for (i = STAGE_WAIT; i < STAGES; i++)
        dprintf(client, "  %-22s %8.1f s %5.1f%%\n", stage_names[i],
                stage_seconds[i], total > 0 ? 100 * stage_seconds[i] / total : 0);
}

void player_detach(void)
{
    int null;

    /* Without a child, closing the standard streams still lets the
     * AutoScript line return. */
    if (fork() > 0)
        _exit(0);
    setsid();
    null = open("/dev/null", O_RDWR);
    dup2(null, 0);
    dup2(null, 1);
    dup2(null, 2);
    if (null > 2)
        close(null);
}

void player_prepare(void)
{
    struct utsname u;
    char model[64], software[64], source[256];
    char *config;

    /* A client closing early must not kill the server. */
    signal(SIGPIPE, SIG_IGN);
    uname(&u);
    read_setting("IDX_SYSTEM_INFO_MODEL_ID", model, sizeof(model));
    read_setting("IDX_SYSTEM_INFO_SOFTVER", software, sizeof(software));
    player_note("version %s\nmodel %s\nsoftware %s\nkernel %s %s %s\n",
                DAEMON_VERSION, model, software, u.release, u.version,
                u.machine);
    config = load_config(source, sizeof(source));
    player_note("players.conf %s\n", source);
    if (config) {
        parse_config(config, u.release, u.machine, model);
        free(config);
    }
    if (takeover_wanted)
        takeover_prepare();
    player_note("commands %s\nfiles %s\nbefore the server:\n",
                commands_allowed ? "on" : "off", files_allowed ? "on" : "off");
    run_steps(BEFORE);
}

static void send_listing(int client, const char *path, DIR *dir)
{
    char full[512];
    struct dirent *entry;
    struct stat st;

    while ((entry = readdir(dir))) {
        snprintf(full, sizeof(full), "%s/%s", path, entry->d_name);
        if (lstat(full, &st) < 0)
            memset(&st, 0, sizeof(st));
        dprintf(client, "%06o %10lld %s\n", (unsigned)st.st_mode,
                (long long)st.st_size, entry->d_name);
    }
}

/* O_NONBLOCK ends a read of a file that never does, such as /proc/kmsg. */
static void send_path(int client, const char *path)
{
    char buf[4096];
    ssize_t n;
    DIR *dir = opendir(path);
    int fd;

    if (dir) {
        send_listing(client, path, dir);
        closedir(dir);
        return;
    }
    fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        dprintf(client, "error: %s\n", strerror(errno));
        return;
    }
    while ((n = read(fd, buf, sizeof(buf))) > 0)
        if (write(client, buf, n) != n)
            break;
    close(fd);
}

/* Runs a program without a shell, its output going to the client, and kills
 * it after EXEC_TIMEOUT seconds. */
static void exec_program(int client, char *command)
{
    char *argv[EXEC_MAX_ARGS + 1];
    int argc = 0, status, waited;
    pid_t pid;

    for (argv[0] = strtok(command, " \t"); argv[argc] && argc < EXEC_MAX_ARGS;)
        argv[++argc] = strtok(NULL, " \t");
    argv[argc] = NULL;
    if (argc == 0) {
        dprintf(client, "usage: exec <program> [arguments]\n");
        return;
    }
    pid = fork();
    if (pid == 0) {
        dup2(client, 1);
        dup2(client, 2);
        execvp(argv[0], argv);
        dprintf(client, "error: %s\n", strerror(errno));
        _exit(127);
    }
    if (pid < 0) {
        dprintf(client, "error: %s\n", strerror(errno));
        return;
    }
    for (waited = 0; waitpid(pid, &status, WNOHANG) == 0; waited++) {
        if (waited == EXEC_TIMEOUT * 10) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            dprintf(client, "killed after %d s\n", EXEC_TIMEOUT);
            return;
        }
        usleep(100000);
    }
    if (WIFEXITED(status))
        dprintf(client, "exit %d\n", WEXITSTATUS(status));
    else
        dprintf(client, "killed by signal %d\n", WTERMSIG(status));
}

/* The upload ends when the client shuts down its side of the connection; a
 * file cut short by an error is removed. */
static void receive_file(int client, const char *path)
{
    char buf[4096];
    long long total = 0;
    ssize_t n;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);

    if (fd < 0) {
        dprintf(client, "error: %s\n", strerror(errno));
        return;
    }
    while ((n = read(client, buf, sizeof(buf))) > 0) {
        if (write(fd, buf, n) != n) {
            n = -1;
            break;
        }
        total += n;
    }
    if (n < 0) {
        dprintf(client, "error after %lld bytes: %s\n", total, strerror(errno));
        close(fd);
        unlink(path);
        return;
    }
    close(fd);
    dprintf(client, "wrote %lld bytes\n", total);
}

static void answer(int client)
{
    char request[512], result[128];
    struct timeval timeout = { 10, 0 };
    size_t len = 0;

    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    while (len < sizeof(request) - 1 && read(client, request + len, 1) == 1 &&
           request[len] != '\n')
        len++;
    request[len] = 0;

    if (strcmp(trim(request), "info") == 0) {
        pthread_mutex_lock(&report_lock);
        write(client, report, strlen(report));
        pthread_mutex_unlock(&report_lock);
        send_timing(client);
    } else if (strncmp(trim(request), "run ", 4) == 0) {
        if (!commands_allowed) {
            dprintf(client, "commands are off in players.conf\n");
            return;
        }
        run_step(trim(trim(request) + 4), result, sizeof(result));
        player_note("run %s: %s\n", trim(trim(request) + 4), result);
        dprintf(client, "%s\n", result);
    } else if (strncmp(trim(request), "exec ", 5) == 0) {
        if (!commands_allowed) {
            dprintf(client, "commands are off in players.conf\n");
            return;
        }
        player_note("exec %s\n", trim(trim(request) + 5));
        exec_program(client, trim(trim(request) + 5));
    } else if (strncmp(trim(request), "write ", 6) == 0) {
        if (!commands_allowed) {
            dprintf(client, "commands are off in players.conf\n");
            return;
        }
        player_note("write %s\n", trim(trim(request) + 6));
        receive_file(client, trim(trim(request) + 6));
    } else if (strncmp(trim(request), "read ", 5) == 0) {
        if (!files_allowed) {
            dprintf(client, "files are off in players.conf\n");
            return;
        }
        send_path(client, trim(trim(request) + 5));
    } else
        dprintf(client, "requests: info, read <path>, run <step>, "
                "exec <program>, write <path>\n");
}

static void *control_thread(void *unused)
{
    struct sockaddr_in sa;
    int one = 1, server, client;

    (void)unused;
    server = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(CONTROL_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(server, (struct sockaddr *)&sa, sizeof(sa)) < 0 ||
        listen(server, 4) < 0) {
        player_note("control port %d: %s\n", CONTROL_PORT, strerror(errno));
        return 0;
    }
    for (;;) {
        client = accept(server, NULL, NULL);
        if (client < 0)
            continue;
        answer(client);
        close(client);
    }
}

void player_start(void)
{
    pthread_t thread;

    pthread_create(&thread, NULL, control_thread, NULL);
    player_note("after the server:\n");
    run_steps(AFTER);
    if (takeover_wanted)
        takeover_start();
}
