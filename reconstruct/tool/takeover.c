#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>

#include <sacd_read.h>
#include <sacd_reader.h>
#include <scarletbook.h>
#include <scarletbook_read.h>

#include "font.h"
#include "player.h"
#include "takeover.h"

/* bdpprog draws at 960x540 and the OSD scales it to the panel; the daemon's
 * region does the same over the start of the /dev/fb0 memory. */
#define SCREEN_WIDTH 960
#define SCREEN_HEIGHT 540
#define SCREEN_ROW (SCREEN_WIDTH * 4)
#define FB_ADDRESS 0xe688000
#define FB_PITCH 7680
#define FOOTER_MARGIN 24
#define FOOTER_Y (SCREEN_HEIGHT - 44)
#define PROGRESS_BAR_WIDTH 520
#define PROGRESS_BAR_HEIGHT 14

#define KEY_PLAY 0x9f000
#define KEY_STOP 0x9f002
#define KEY_EJECT 0xaf000
#define KEY_POWER 0x8f000
#define KEY_REPEAT_SECONDS 2
#define ERROR_SECONDS 8

#define LOAD_DELAY 10
#define LOAD_RETRY 5
#define LOAD_TRIES 12

/* The largest whole number of sectors below the FAT32 file size limit. */
#define PART_SECTORS 2097151

enum state { TRAY_OPEN, LOADING, LOADED, RIPPING };

static unsigned char frame[SCREEN_HEIGHT * SCREEN_ROW];
static unsigned char on_panel[SCREEN_HEIGHT * SCREEN_ROW];
static unsigned char *panel;
static char shown[512];

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static enum state state;
static char album[64], artist[64], message[96];
static int message_is_error;
static time_t message_expires;
static uint32_t total_sectors;
static volatile uint32_t rip_sectors;
static volatile int rip_cancelled;
static int rip_to_network;
static volatile int web_key = -1;
static time_t rip_started;

static void set_state(enum state next, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

/* Takes the lock that guards everything refresh() shows. */
static void set_state(enum state next, const char *format, ...)
{
    va_list args;

    pthread_mutex_lock(&lock);
    state = next;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    message_is_error = 0;
    pthread_mutex_unlock(&lock);
}

/* Called with the lock held; the error clears after ERROR_SECONDS. */
static void show_error(const char *text)
{
    snprintf(message, sizeof(message), "Error: %s", text);
    message_is_error = 1;
    message_expires = time(NULL) + ERROR_SECONDS;
}

/* Drains /proc/kmsg, keeping the oldest text that fits; the firmware's
 * commands answer there. */
static void read_kernel_log(char *buf, size_t size)
{
    char rest[512];
    size_t used = 0;
    ssize_t n;
    int fd = open("/proc/kmsg", O_RDONLY | O_NONBLOCK);

    if (fd >= 0) {
        do {
            if (used + 1 < size) {
                n = read(fd, buf + used, size - 1 - used);
                used += n > 0 ? n : 0;
            } else
                n = read(fd, rest, sizeof(rest));
        } while (n > 0);
        close(fd);
    }
    buf[used] = 0;
}

static void command_output(const char *command, char *log, size_t size)
{
    read_kernel_log(log, size);
    player_command(command);
    read_kernel_log(log, size);
}

/* drv.osd.l.ls prints a line per list; a free one holds no region. */
static int free_list(char *log)
{
    char *line, *next;
    int id;

    for (line = log; line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        if (strstr(line, "h[-001]") && strstr(line, "fg(0x0001)") &&
            sscanf(line, "<%*d> %d", &id) == 1)
            return id;
    }
    return -1;
}

/* Writing through /dev/fb0 or flipping lists blanks the plane for a moment,
 * and a mapping of /dev/fb0 is cached: the daemon maps the memory the OSD
 * reads uncached, through /dev/mem. */
static int map_panel(void)
{
    int fd;

    mknod("/dev/mem", S_IFCHR | 0600, makedev(1, 1));
    fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0)
        return -1;
    panel = mmap(NULL, SCREEN_HEIGHT * FB_PITCH, PROT_READ | PROT_WRITE,
                 MAP_SHARED, fd, FB_ADDRESS);
    close(fd);
    if (panel == MAP_FAILED) {
        panel = NULL;
        return -1;
    }
    return 0;
}

static int screen_setup(void)
{
    static const char *const settings[] = {
        "step_v 4096", "src_w 960", "src_h 540", "disp_w 960", "disp_h 540",
        "out_w 960", "out_h 540"
    };
    static char log[16384];
    char command[128];
    const char *p;
    int region = -1, list;
    size_t i;

    if (map_panel() < 0) {
        player_note("takeover: /dev/mem: %s\n", strerror(errno));
        return -1;
    }
    snprintf(command, sizeof(command), "drv.osd.region.new 1920 1080 0x%x 14 "
             "%d 0 0 1920 1080", FB_ADDRESS, FB_PITCH);
    command_output(command, log, sizeof(log));
    if ((p = strstr(log, "REGION(")))
        region = atoi(p + 7);
    player_command("drv.osd.l.cr");
    command_output("drv.osd.l.ls", log, sizeof(log));
    list = free_list(log);
    player_note("takeover: region %d, list %d\n", region, list);
    if (region < 0 || list < 0)
        return -1;
    snprintf(command, sizeof(command), "drv.osd.r.ins %d %d", region, list);
    player_command(command);
    for (i = 0; i < sizeof(settings) / sizeof(*settings); i++) {
        snprintf(command, sizeof(command), "drv.osd.r.rset %d %s", region,
                 settings[i]);
        player_command(command);
    }
    snprintf(command, sizeof(command), "drv.osd.p.flp 2 %d", list);
    player_command(command);
    player_command("drv.osd.p.en 2 1");
    return 0;
}

/* A dithered gradient with a glow behind the heading; pixels are B, G, R, A
 * in memory. */
static void draw_background(void)
{
    static const unsigned char bayer[4][4] = {
        { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
    };
    static const float top[3] = { 74, 36, 22 }, bottom[3] = { 18, 8, 6 };
    static const float glow[3] = { 120, 70, 40 };
    unsigned char *p = frame;
    float t, dx, dy, g, v;
    int x, y, c;

    for (y = 0; y < SCREEN_HEIGHT; y++)
        for (x = 0; x < SCREEN_WIDTH; x++, p += 4) {
            t = (float)y / SCREEN_HEIGHT;
            dx = (x - SCREEN_WIDTH / 2) / 520.0f;
            dy = (y - 140) / 260.0f;
            g = 1 / (1 + 4 * (dx * dx + dy * dy));
            g *= g;
            for (c = 0; c < 3; c++) {
                v = top[c] + (bottom[c] - top[c]) * t + glow[c] * g +
                    bayer[y & 3][x & 3] / 16.0f;
                p[c] = v > 255 ? 255 : (unsigned char)v;
            }
            p[3] = 0xff;
        }
}

static unsigned char coverage(const struct font_glyph *glyph, int x, int y)
{
    int i;

    y -= glyph->top;
    if (x < 0 || x >= glyph->width || y < 0 || y >= glyph->height)
        return 0;
    i = y * glyph->width + x;
    return font_data[glyph->offset + i / 2] >> (i & 1 ? 0 : 4) & 15;
}

static const struct font_glyph *glyph_of(char c)
{
    return &font_glyphs[(c < 32 || c > 126 ? '?' : c) - 32];
}

/* Text is drawn at the font's size divided by scale, each pixel averaging
 * scale by scale pixels of the glyph. */
static void draw_text(int x, int y, int scale, const char *text,
                      const unsigned char color[4])
{
    const struct font_glyph *glyph;
    unsigned char *p;
    int gx, gy, alpha, c, sx, sy;

    for (; *text; text++) {
        glyph = glyph_of(*text);
        if (x + glyph->width / scale > SCREEN_WIDTH)
            return;
        for (gy = 0; gy < FONT_HEIGHT / scale; gy++)
            for (gx = 0; gx < glyph->width / scale; gx++) {
                alpha = 0;
                for (sy = 0; sy < scale; sy++)
                    for (sx = 0; sx < scale; sx++)
                        alpha += coverage(glyph, scale * gx + sx,
                                          scale * gy + sy);
                alpha = alpha * 17 / (scale * scale);
                if (!alpha || y + gy < 0 || y + gy >= SCREEN_HEIGHT)
                    continue;
                p = frame + (y + gy) * SCREEN_ROW + (x + gx) * 4;
                for (c = 0; c < 3; c++)
                    p[c] += (color[c] - p[c]) * alpha / 255;
            }
        x += glyph->width / scale;
    }
}

static int text_width(int scale, const char *text)
{
    int width = 0;

    for (; *text; text++)
        width += glyph_of(*text)->width / scale;
    return width;
}

static void draw_shadowed(int x, int y, int scale, const char *text,
                          const unsigned char color[4])
{
    static const unsigned char shadow[4] = { 0, 0, 0, 0xff };

    if (x < 0)
        x = 0;
    draw_text(x + 2, y + 2, scale, text, shadow);
    draw_text(x, y, scale, text, color);
}

static void draw_centered(int y, int scale, const char *text,
                          const unsigned char color[4])
{
    draw_shadowed((SCREEN_WIDTH - text_width(scale, text)) / 2, y, scale,
                  text, color);
}

/* Only the pixels that differ from what the panel shows are written. */
static void update_panel(void)
{
    int y, first, last;
    const unsigned char *now, *before;

    for (y = 0; y < SCREEN_HEIGHT; y++) {
        now = frame + y * SCREEN_ROW;
        before = on_panel + y * SCREEN_ROW;
        for (first = 0; first < SCREEN_ROW && now[first] == before[first];
             first++)
            ;
        if (first == SCREEN_ROW)
            continue;
        for (last = SCREEN_ROW; now[last - 1] == before[last - 1]; last--)
            ;
        memcpy(panel + y * FB_PITCH + first, now + first, last - first);
        memcpy(on_panel + y * SCREEN_ROW + first, now + first, last - first);
    }
}

/* What the screen and the web page show; percent is -1 without a rip. */
struct status {
    const char *heading, *lines[5];
    char size[48], progress[64];
    int percent;
};

static void fill_rect(int x, int y, int width, int height,
                      const unsigned char color[4])
{
    int row, column;

    for (row = y; row < y + height; row++)
        for (column = x; column < x + width; column++)
            memcpy(frame + row * SCREEN_ROW + column * 4, color, 4);
}

static void draw_progress_bar(int y, int percent)
{
    static const unsigned char track[4] = { 0x40, 0x28, 0x20, 0xff };
    static const unsigned char done[4] = { 0x40, 0xc8, 0xff, 0xff };
    int width = PROGRESS_BAR_WIDTH * percent / 100;

    fill_rect((SCREEN_WIDTH - PROGRESS_BAR_WIDTH) / 2, y, PROGRESS_BAR_WIDTH,
              PROGRESS_BAR_HEIGHT, track);
    fill_rect((SCREEN_WIDTH - PROGRESS_BAR_WIDTH) / 2, y, width,
              PROGRESS_BAR_HEIGHT, done);
}

/* Drawn only when the text changes; a rip's progress bar takes the place of
 * the fourth line. */
static void screen_show(const struct status *status, const char *address)
{
    const char *heading = status->heading;
    const char *const *lines = status->lines;
    static const unsigned char error[4] = { 0x50, 0x50, 0xff, 0xff };
    static const unsigned char accent[4] = { 0x40, 0xc8, 0xff, 0xff };
    static const unsigned char text[4] = { 0xf0, 0xf0, 0xf0, 0xff };
    static const unsigned char faint[4] = { 0xb0, 0xa0, 0x90, 0xff };
    static unsigned char background[sizeof(frame)];
    char key[sizeof(shown)], corner[96];
    int i;

    snprintf(key, sizeof(key), "%s|%s|%s|%s|%s|%s|%d|%s|%d", heading,
             lines[0], lines[1], lines[2], lines[3], lines[4],
             message_is_error, address, status->percent);
    if (strcmp(key, shown) == 0)
        return;
    memcpy(shown, key, sizeof(shown));
    if (!background[3]) {
        draw_background();
        memcpy(background, frame, sizeof(frame));
    }
    memcpy(frame, background, sizeof(frame));
    draw_centered(100, 1, heading, accent);
    for (i = 0; i < 5; i++)
        draw_centered(230 + i * 48, 2, lines[i],
                      lines[i] == message && message_is_error ? error : text);
    if (status->percent >= 0)
        draw_progress_bar(230 + 3 * 48 + 12, status->percent);
    if (*address) {
        snprintf(corner, sizeof(corner), "Web server: %s", address);
        draw_shadowed(FOOTER_MARGIN, FOOTER_Y, 3, corner, faint);
    }
    draw_shadowed(SCREEN_WIDTH - FOOTER_MARGIN -
                  text_width(3, "Version: " DAEMON_VERSION), FOOTER_Y, 3,
                  "Version: " DAEMON_VERSION, faint);
    update_panel();
}

static void signal_bdpprog(int signal)
{
    DIR *proc = opendir("/proc");
    struct dirent *entry;
    char path[64], stat[128];
    FILE *file;

    while (proc && (entry = readdir(proc))) {
        if (!isdigit((unsigned char)entry->d_name[0]))
            continue;
        snprintf(path, sizeof(path), "/proc/%s/stat", entry->d_name);
        file = fopen(path, "r");
        if (!file)
            continue;
        if (fgets(stat, sizeof(stat), file) && strstr(stat, "(bdpprog)")) {
            kill(atoi(entry->d_name), signal);
            player_note("takeover: bdpprog %s %s\n", entry->d_name,
                        signal == SIGSTOP ? "frozen" : "resumed");
        }
        fclose(file);
    }
    if (proc)
        closedir(proc);
}

/* Turning it off must follow the freeze: a running bdpprog turns it back on. */
static void set_monitor(int off)
{
    int ret = monitor_sacd(off);

    player_note("takeover: monitor %s: %s\n", off ? "off" : "on",
                ret ? strerror(errno) : "ok");
}

/* Returns the next remote key, or -1 when the queue is empty. */
static int poll_key(void)
{
    char log[4096];
    const char *p;
    unsigned int key;

    command_output("drv.ir.rx.mtk.poll", log, sizeof(log));
    p = strstr(log, "get key value:");
    if (!p || sscanf(p + 14, "%x", &key) != 1)
        return -1;
    return key == KEY_PLAY || key == KEY_STOP || key == KEY_EJECT ||
                   key == KEY_POWER ? (int)key : -1;
}

static void copy_text(char *to, size_t size, const char *from)
{
    snprintf(to, size, "%s", from ? from : "");
}

/* Returns 1 for a SACD, 0 for none, -1 while a rip holds the drive. */
static int read_disc_info(void)
{
    sacd_reader_t *reader;
    scarletbook_handle_t *handle;
    int found = 0;

    if (!player_claim_drive())
        return -1;
    reader = sacd_open("/dev/sr0");
    if (reader) {
        handle = scarletbook_open(reader, 0);
        if (handle) {
            pthread_mutex_lock(&lock);
            copy_text(album, sizeof(album), handle->master_text.album_title ?
                      handle->master_text.album_title :
                      handle->master_text.disc_title);
            copy_text(artist, sizeof(artist),
                      handle->master_text.album_artist ?
                      handle->master_text.album_artist :
                      handle->master_text.disc_artist);
            total_sectors = scarletbook_total_sectors(handle);
            pthread_mutex_unlock(&lock);
            found = 1;
            scarletbook_close(handle);
        }
        sacd_close(reader);
    }
    player_release_drive();
    return found;
}

/* Blocks stop at the edges of the encrypted areas, as the rip server's do. */
static uint32_t block_length(uint32_t lsn, const uint32_t edges[4])
{
    uint32_t length = MAX_PROCESSING_BLOCK_SIZE;
    int i;

    for (i = 0; i < 4; i++)
        if (edges[i] > lsn && edges[i] - lsn < length)
            length = edges[i] - lsn;
    if (total_sectors - lsn < length)
        length = total_sectors - lsn;
    return length;
}

static void file_name(char *path, size_t size, const char *base, int part,
                      int parts)
{
    if (parts > 1)
        snprintf(path, size, "%s.iso.%03d", base, part);
    else
        snprintf(path, size, "%s.iso", base);
}

/* The album's title, made safe as a file name. */
static void disc_name(char *name, size_t size)
{
    int i;

    copy_text(name, size, *album ? album : "SACD");
    for (i = 0; name[i]; i++)
        if (!isalnum((unsigned char)name[i]) && !strchr(" -_.,()&'", name[i]))
            name[i] = '_';
}

/* <stick>/SACD/<album>, numbered when a rip of that name exists. */
static void output_base(char *base, size_t size, char *folder,
                        size_t folder_size)
{
    char name[64], path[600];
    struct stat st;
    char *slash;
    int n;

    copy_text(folder, folder_size, player_stick_dir());
    slash = strrchr(folder, '/');
    if (slash)
        *slash = 0;
    strncat(folder, "/SACD", folder_size - strlen(folder) - 1);
    mkdir(folder, 0755);
    disc_name(name, sizeof(name));
    for (n = 1;; n++) {
        if (n == 1)
            snprintf(base, size, "%s/%s", folder, name);
        else
            snprintf(base, size, "%s/%s %d", folder, name, n);
        file_name(path, sizeof(path), base, 0, 1);
        if (stat(path, &st) == 0)
            continue;
        file_name(path, sizeof(path), base, 0, 2);
        if (stat(path, &st) != 0)
            return;
    }
}

static void remove_parts(const char *base, int written, int parts)
{
    char path[600];
    int i;

    for (i = 0; i < written; i++) {
        file_name(path, sizeof(path), base, i, parts);
        unlink(path);
    }
}

/* Where a rip goes: open_part returns the descriptor for each part of
 * part_sectors, and closes the previous one when there are several. */
struct sink {
    uint32_t part_sectors;
    int (*open_part)(struct sink *sink, int part);
    const char *write_failure, *base;
    int parts, fd;
};

/* Writes the disc as the rip server would send it. */
static const char *copy_disc(sacd_reader_t *reader, const uint32_t edges[4],
                             struct sink *sink)
{
    static unsigned char
        buffer[MAX_PROCESSING_BLOCK_SIZE * SACD_RAW_SECTOR_SIZE];
    uint32_t lsn, length, part_end = 0;
    int fd = -1;

    rip_started = time(NULL);
    for (lsn = 0; lsn < total_sectors; lsn += length) {
        if (rip_cancelled)
            return "cancelled";
        if (lsn == part_end) {
            fd = sink->open_part(sink, lsn / sink->part_sectors);
            if (fd < 0)
                return "cannot create the file";
            part_end = total_sectors - lsn > sink->part_sectors ?
                       lsn + sink->part_sectors : total_sectors;
        }
        length = block_length(lsn, edges);
        if (part_end - lsn < length)
            length = part_end - lsn;
        if (sacd_read_block_raw64(reader, lsn, length, buffer) !=
            (int)length)
            return "read error";
        sacd_decrypt(reader, buffer, length);
        if (write(fd, buffer, length * SACD_LSN_SIZE) !=
            (ssize_t)(length * SACD_LSN_SIZE))
            return sink->write_failure;
        rip_sectors = lsn + length;
    }
    return NULL;
}

static int open_file_part(struct sink *sink, int part)
{
    char path[600];

    if (sink->fd >= 0)
        close(sink->fd);
    file_name(path, sizeof(path), sink->base, part, sink->parts);
    sink->fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    return sink->fd;
}

static int open_socket(struct sink *sink, int part)
{
    (void)part;
    return sink->fd;
}

/* Reads the disc's areas and authenticates, as a rip needs. */
static const char *rip_disc(struct sink *sink)
{
    sacd_reader_t *reader;
    scarletbook_handle_t *handle = NULL;
    uint32_t edges[4] = { 0, 0, 0, 0 };
    const char *error = "cannot open the disc";
    int i;

    reader = sacd_open("/dev/sr0");
    if (reader)
        handle = scarletbook_open(reader, 0);
    if (handle) {
        for (i = 0; i < 2; i++)
            if (handle->area[i].area_toc) {
                edges[2 * i] = handle->area[i].area_toc->track_start;
                edges[2 * i + 1] = handle->area[i].area_toc->track_end + 1;
            }
        if (sacd_authenticate(reader) < 0)
            error = "disc authentication failed";
        else
            error = copy_disc(reader, edges, sink);
        scarletbook_close(handle);
    }
    if (reader)
        sacd_close(reader);
    return error;
}

/* Releases the drive the rip claimed; a finished rip opens the tray. */
static void end_rip(const char *error, const char *done)
{
    player_release_drive();
    player_note("takeover: rip: %s\n", error ? error : "done");
    pthread_mutex_lock(&lock);
    if (rip_cancelled) {
        state = LOADED;
        copy_text(message, sizeof(message), "Rip cancelled");
        message_is_error = 0;
    } else if (error) {
        state = LOADED;
        show_error(error);
    } else {
        player_command("drv.sacd.tray 1");
        state = TRAY_OPEN;
        copy_text(message, sizeof(message), done);
        message_is_error = 0;
    }
    pthread_mutex_unlock(&lock);
}

static void *stick_rip_thread(void *unused)
{
    char base[512], folder[512], done[600];
    struct sink sink = { PART_SECTORS, open_file_part,
                         "write error, is the USB stick full?", base, 1, -1 };
    struct statfs fs;
    const char *error;

    (void)unused;
    output_base(base, sizeof(base), folder, sizeof(folder));
    sink.parts = (total_sectors + PART_SECTORS - 1) / PART_SECTORS;
    if (statfs(folder, &fs) < 0)
        error = "cannot write to the USB stick";
    else if ((unsigned long long)fs.f_bavail * fs.f_bsize <
             (unsigned long long)total_sectors * SACD_LSN_SIZE)
        error = "not enough space on the USB stick";
    else {
        error = rip_disc(&sink);
        if (sink.fd >= 0)
            close(sink.fd);
        if (error)
            remove_parts(base, sink.parts, sink.parts);
    }
    snprintf(done, sizeof(done), "Saved to SACD/%s", strrchr(base, '/') + 1);
    end_rip(error, done);
    return NULL;
}

/* Called with the lock held; a rip needs a loaded disc and the drive. */
static const char *begin_rip(int to_network)
{
    if (state == RIPPING)
        return "a rip is running";
    if (state != LOADED || !total_sectors)
        return "no disc to rip";
    if (!player_claim_drive())
        return "a rip is running";
    rip_sectors = 0;
    rip_cancelled = 0;
    rip_to_network = to_network;
    *message = 0;
    message_is_error = 0;
    state = RIPPING;
    return NULL;
}

/* Called with the lock held. */
static void start_stick_rip(void)
{
    pthread_t thread;
    const char *error = begin_rip(0);

    if (error) {
        show_error(error);
        return;
    }
    if (pthread_create(&thread, NULL, stick_rip_thread, NULL) != 0) {
        player_release_drive();
        state = LOADED;
        return;
    }
    pthread_detach(thread);
}

const char *takeover_begin_download(char *name, size_t size,
                                    unsigned long long *bytes)
{
    const char *error;
    char disc[64];

    pthread_mutex_lock(&lock);
    error = begin_rip(1);
    *bytes = (unsigned long long)total_sectors * SACD_LSN_SIZE;
    disc_name(disc, sizeof(disc));
    pthread_mutex_unlock(&lock);
    snprintf(name, size, "%s.iso", disc);
    return error;
}

void takeover_download(int socket)
{
    struct sink sink = { 0xffffffff, open_socket,
                         "the download was interrupted", NULL, 1, socket };

    end_rip(rip_disc(&sink), "Download complete");
}

/* Called with the lock held: whether key does anything now. */
static int key_acts(int key)
{
    switch (state) {
    case TRAY_OPEN:
        return key == KEY_PLAY || key == KEY_EJECT;
    case LOADED:
        if (is_client_connected())
            return key == KEY_STOP;
        return key == KEY_EJECT || (key == KEY_PLAY && total_sectors);
    case RIPPING:
        return key == KEY_STOP;
    default:
        return 0;
    }
}

static void handle_key(int key, time_t *load_started)
{
    pthread_mutex_lock(&lock);
    if (!key_acts(key)) {
        pthread_mutex_unlock(&lock);
        return;
    }
    switch (state) {
    case TRAY_OPEN:
        if (key == KEY_PLAY || key == KEY_EJECT) {
            player_command("drv.sacd.tray 0");
            *album = *artist = *message = 0;
            message_is_error = 0;
            total_sectors = 0;
            *load_started = time(NULL);
            state = LOADING;
        }
        break;
    case LOADED:
        if (key == KEY_STOP)
            stop_client();
        else if (key == KEY_PLAY)
            start_stick_rip();
        else if (key == KEY_EJECT) {
            player_command("drv.sacd.tray 1");
            *message = 0;
            message_is_error = 0;
            state = TRAY_OPEN;
        }
        break;
    case RIPPING:
        if (key == KEY_STOP)
            rip_cancelled = 1;
        break;
    case LOADING:
        break;
    }
    pthread_mutex_unlock(&lock);
}

static void try_loading(time_t load_started, time_t *last_try, int *tries)
{
    time_t t = time(NULL);
    int found;

    if (t - load_started < LOAD_DELAY || t - *last_try < LOAD_RETRY)
        return;
    *last_try = t;
    found = read_disc_info();
    if (found > 0) {
        set_state(LOADED, "%s", "");
        *tries = 0;
    } else if (found == 0 && ++*tries >= LOAD_TRIES) {
        set_state(LOADED, "No SACD found, press EJECT");
        *tries = 0;
    }
}

static void format_progress(char *text, size_t size, long long done)
{
    time_t elapsed = time(NULL) - rip_started;
    double rate = elapsed > 0 ? done * SACD_LSN_SIZE / 1e6 / elapsed : 0;
    long left = rate > 0 ? (long)((total_sectors - done) * SACD_LSN_SIZE /
                                  1e6 / rate) : 0;

    snprintf(text, size, "%lld%%   %.1f MB/s   %ld:%02ld left",
             total_sectors ? done * 100 / total_sectors : 0, rate, left / 60,
             left % 60);
}

/* Called with the lock held. */
static void describe(struct status *status)
{
    const char **lines = status->lines;
    int i;

    for (i = 0; i < 5; i++)
        lines[i] = "";
    status->percent = -1;
    if (message_is_error && time(NULL) >= message_expires) {
        *message = 0;
        message_is_error = 0;
    }
    snprintf(status->size, sizeof(status->size), "%.2f GB",
             total_sectors * (double)SACD_LSN_SIZE / 1e9);
    switch (state) {
    case TRAY_OPEN:
        status->heading = "Please insert SACD";
        lines[0] = "Then press PLAY on the remote";
        lines[2] = message;
        break;
    case LOADING:
        status->heading = "Reading the disc";
        break;
    case LOADED:
        lines[0] = album;
        lines[1] = artist;
        lines[2] = total_sectors ? status->size : "";
        lines[4] = message;
        if (is_client_connected()) {
            status->percent = total_sectors ?
                              player_sectors() * 100 / total_sectors : 0;
            snprintf(status->progress, sizeof(status->progress),
                     "%d%%   %s", status->percent, status->size);
            lines[2] = status->progress;
            status->heading = "Ripping over the network";
        } else if (total_sectors) {
            lines[3] = "PLAY: rip to USB stick   EJECT: open";
            status->heading = "Waiting for a rip";
        } else {
            lines[3] = "EJECT: open the tray";
            status->heading = "No disc";
        }
        break;
    case RIPPING:
        format_progress(status->progress, sizeof(status->progress),
                        rip_sectors);
        lines[0] = album;
        lines[1] = artist;
        lines[2] = status->progress;
        lines[4] = "STOP: cancel";
        status->percent = total_sectors ?
                          (long long)rip_sectors * 100 / total_sectors : 0;
        status->heading = rip_to_network ? "Ripping over the network"
                                         : "Ripping to USB stick";
        break;
    }
}

/* The first IPv4 address that is not the loopback's. */
static void web_address(char *text, size_t size)
{
    struct ifaddrs *list, *entry;
    struct sockaddr_in *address;
    int port = http_listening_port();

    *text = 0;
    if (!port || getifaddrs(&list) < 0)
        return;
    for (entry = list; entry; entry = entry->ifa_next) {
        address = (struct sockaddr_in *)entry->ifa_addr;
        if (address && address->sin_family == AF_INET &&
            !(entry->ifa_flags & IFF_LOOPBACK)) {
            snprintf(text, size, port == 80 ? "http://%s" : "http://%s:%d",
                     inet_ntoa(address->sin_addr), port);
            break;
        }
    }
    freeifaddrs(list);
}

static void refresh(void)
{
    struct status status;
    char address[64];

    web_address(address, sizeof(address));
    pthread_mutex_lock(&lock);
    describe(&status);
    screen_show(&status, address);
    pthread_mutex_unlock(&lock);
}

int takeover_status(char *heading, size_t size, char lines[5][96],
                    int *percent)
{
    struct status status;
    int i, can;

    pthread_mutex_lock(&lock);
    describe(&status);
    *percent = status.percent;
    snprintf(heading, size, "%s", status.heading);
    for (i = 0; i < 5; i++)
        snprintf(lines[i], 96, "%s", status.lines[i]);
    can = (key_acts(KEY_PLAY) ? CAN_PLAY : 0) |
          (key_acts(KEY_STOP) ? CAN_STOP : 0) |
          (key_acts(KEY_EJECT) ? CAN_EJECT : 0);
    if (state == LOADED && (can & CAN_PLAY))
        can |= CAN_DOWNLOAD;
    pthread_mutex_unlock(&lock);
    return can;
}

/* POWER ends any rip, gives bdpprog the player back and passes it the key,
 * so that it powers off as usual. The drive stays claimed, since reading the
 * disc while bdpprog runs hangs the player. */
static void power_off(void)
{
    rip_cancelled = 1;
    stop_client();
    while (!player_claim_drive())
        usleep(100000);
    sync();
    player_command("drv.osd.p.en 2 0");
    signal_bdpprog(SIGCONT);
    set_monitor(0);
    sleep(2);
    player_command("drv.ir.rx.sq 0x8f000");
    player_note("takeover: handed back, power off sent\n");
}

void takeover_press(const char *name)
{
    static const struct {
        const char *name;
        int key;
    } keys[] = { { "play", KEY_PLAY }, { "stop", KEY_STOP },
                 { "eject", KEY_EJECT }, { "power", KEY_POWER } };
    size_t i;

    for (i = 0; i < sizeof(keys) / sizeof(*keys); i++)
        if (!strcmp(name, keys[i].name))
            web_key = keys[i].key;
}

/* A key from the web page, or else from the remote's queue. */
static int next_key(int *from_web)
{
    int key = web_key;

    *from_web = key >= 0;
    if (*from_web) {
        web_key = -1;
        return key;
    }
    return poll_key();
}

static void *takeover_thread(void *unused)
{
    time_t load_started = 0, last_try = 0, last_key = 0, started = time(NULL);
    int tries = 0, key, last = -1, from_web;

    (void)unused;
    /* Freezing bdpprog first sends the remote's keys to the driver's queue
     * while the screen is set up. */
    signal_bdpprog(SIGSTOP);
    set_monitor(1);
    if (screen_setup() < 0) {
        signal_bdpprog(SIGCONT);
        set_monitor(0);
        return NULL;
    }
    state = TRAY_OPEN;
    refresh();
    player_command("drv.sacd.tray 1");
    player_release_drive();
    http_start();
    player_note("takeover: ready after %ld s\n", (long)(time(NULL) - started));
    for (;;) {
        key = next_key(&from_web);
        if (key == KEY_POWER)
            break;
        /* A held key repeats in the queue. */
        if (key >= 0 && (from_web || key != last ||
                         time(NULL) - last_key >= KEY_REPEAT_SECONDS)) {
            handle_key(key, &load_started);
            last = key;
            last_key = time(NULL);
        }
        if (state == LOADING)
            try_loading(load_started, &last_try, &tries);
        refresh();
        usleep(500000);
    }
    power_off();
    return NULL;
}

void takeover_prepare(void)
{
    player_claim_drive();
}

void takeover_start(void)
{
    pthread_t thread;

    player_note("takeover on\n");
    if (pthread_create(&thread, NULL, takeover_thread, NULL) == 0)
        pthread_detach(thread);
}
