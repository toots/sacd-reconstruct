/**
 * SACD Ripper - http://code.google.com/p/sacd-ripper/
 *
 * Copyright (c) 2010-2011 by respective authors.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */

/* Reconstructed community port ("sacd_extract_160") of sacd-ripper v0.3.7
 * for Sony Mediatek Blu-ray players. Deltas vs. the v0.3.7 trunk are
 * documented in ../../DELTA.md.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <wchar.h>
#include <locale.h>
#include <time.h>
#ifndef __APPLE__
#include <malloc.h>
#endif
#ifdef _WIN32
#include <io.h>
#endif

#include <pthread.h>

#include <charset.h>
#include <logging.h>
#include <yarn.h>
#include <socket.h>

#include <pb.h>
#include <pb_encode.h>
#include <pb_decode.h>
#include <sacd_pb_stream.h>
#include <sacd_ripper.pb.h>

#include "getopt.h"

#include <sacd_reader.h>
#include <sacd_read.h>
#include <scarletbook.h>
#include <scarletbook_read.h>
#include <scarletbook_output.h>
#include <scarletbook_print.h>

#ifdef ENABLE_HUD
#include "hud_state.h"
#include "hud.h"
#endif
#include <scarletbook_helpers.h>
#include <scarletbook_id3.h>
#include <cuesheet.h>
#include <endianess.h>
#include <fileutils.h>
#include <utils.h>

#include "install.h"
#ifndef SACD_PARITY
#include "player.h"
#else
#define player_mark(stage)
#define player_count(sectors)
#define player_claim_drive() 1
#define player_release_drive()
#endif

static struct opts_s
{
    int            two_channel;
    int            multi_channel;
    int            output_dsf;
    int            output_dsdiff_em;
    int            output_dsdiff;
    int            output_iso;
    int            convert_dst;
    int            export_cue_sheet;
    int            print;
    char          *input_device; /* Access method driver should use for control */
    char           output_file[512];
    int            select_tracks;
    char           selected_tracks[256]; /* scarletbook is limited to 256 tracks */
    int            server_mode;
#ifdef ENABLE_HUD
    int            hud_mode;      /* HUD_NONE / HUD_CONSOLE / HUD_PANEL */
#endif
} opts;

scarletbook_handle_t *handle;
scarletbook_output_t *output;

static int client_connected = 0;
static int exit_requested = 0;

int is_client_connected(void)
{
    return client_connected;
}

#ifndef SACD_PARITY
/* The lock keeps stop_client from shutting down a descriptor number that
   the client thread has closed and another thread has reused. */
static pthread_mutex_t client_lock = PTHREAD_MUTEX_INITIALIZER;
static int client_socket = -1;

static void set_client_socket(int fd)
{
    pthread_mutex_lock(&client_lock);
    client_socket = fd;
    pthread_mutex_unlock(&client_lock);
}

/* Ends the connected client's session; its thread then cleans up. */
void stop_client(void)
{
    pthread_mutex_lock(&client_lock);
    if (client_socket >= 0)
        shutdown(client_socket, SHUT_RDWR);
    pthread_mutex_unlock(&client_lock);
}
#endif

int user_requested_exit(void)
{
    return exit_requested;
}

void requested_for_exit(int status)
{
    exit_requested = status;
}

static void *client_thread(void *userdata)
{
    p_socket client = (p_socket) userdata;
    ServerRequest request;
    ServerResponse response;
    uint8_t zero = 0;
    uint8_t *output_buf = (uint8_t *) malloc(MAX_PROCESSING_BLOCK_SIZE * SACD_LSN_SIZE + 1024);
    pb_istream_t input = pb_istream_from_socket(client);
    pb_ostream_t output;
    sacd_reader_t   *sacd_reader = 0;
    scarletbook_handle_t *handle = 0;
    int non_encrypted_disc = 0;
    int checked_for_non_encrypted_disc = 0;
    uint32_t encrypted_start_1 = 0;
    uint32_t encrypted_start_2 = 0;
    uint32_t encrypted_end_1 = 0;
    uint32_t encrypted_end_2 = 0;
    uint32_t block_size = 0;
    uint32_t end_lsn = 0;

    client_connected = 1;
#ifdef ENABLE_HUD
    {
        hud_state_t hs;
        memset(&hs, 0, sizeof hs);
        hud_state_copy(&hs);
        hs.client_connected = 1;
        hud_state_event(&hs, "CLIENT CONNECT");
        hud_state_publish(&hs);
    }
#endif

    response.data.bytes = (uint8_t *) malloc(MAX_PROCESSING_BLOCK_SIZE * SACD_RAW_SECTOR_SIZE);
    player_mark(STAGE_NONE);

    for (;;)
    {
        if (!pb_decode(&input, ServerRequest_fields, &request))
        {
            break;
        }
        player_mark(STAGE_WAIT);

        response.has_data = false;
        response.data.size = 0;
        response.result = -1;

        switch(request.type)
        {
        case ServerRequest_Type_DISC_READ:
            {
                response.type = ServerResponse_Type_DISC_READ;
                if (handle && sacd_reader)
                {
                    int encrypted = 0;
                    end_lsn = request.sector_offset + request.sector_count;

                    // check what block ranges are encrypted..
                    if (request.sector_offset < encrypted_start_1)
                    {
                        block_size = min(encrypted_start_1 - request.sector_offset, MAX_PROCESSING_BLOCK_SIZE);
                        encrypted = 0;
                    }
                    else if (request.sector_offset >= encrypted_start_1 && request.sector_offset <= encrypted_end_1)
                    {
                        block_size = min(encrypted_end_1 + 1 - request.sector_offset, MAX_PROCESSING_BLOCK_SIZE);
                        encrypted = 1;
                    }
                    else if (request.sector_offset > encrypted_end_1 && request.sector_offset < encrypted_start_2)
                    {
                        block_size = min(encrypted_start_2 - request.sector_offset, MAX_PROCESSING_BLOCK_SIZE);
                        encrypted = 0;
                    }
                    else if (request.sector_offset >= encrypted_start_2 && request.sector_offset <= encrypted_end_2)
                    {
                        block_size = min(encrypted_end_2 + 1 - request.sector_offset, MAX_PROCESSING_BLOCK_SIZE);
                        encrypted = 1;
                    }
#ifndef SACD_PARITY
                    /* Without this, a read past the last area reuses the
                       block size of the previous request. */
                    else
                    {
                        block_size = MAX_PROCESSING_BLOCK_SIZE;
                        encrypted = 0;
                    }
#endif
                    block_size = min(end_lsn - request.sector_offset, block_size);

                    response.result = sacd_read_block_raw64(sacd_reader, request.sector_offset, block_size, response.data.bytes);
                    response.has_data = response.result > 0;
                    response.data.size = response.result * SACD_LSN_SIZE;
                    player_mark(STAGE_READ);
                    player_count(response.result);

                    sacd_decrypt(sacd_reader, response.data.bytes, block_size);
                    player_mark(STAGE_DECRYPT);

#ifdef ENABLE_HUD
                    if (response.result > 0)
                    {
                        hud_state_t hs;
                        memset(&hs, 0, sizeof hs);
                        hud_state_copy(&hs);
                        hs.reads_served    += 1;
                        hs.sectors_served  += (uint64_t)response.result;
                        if (encrypted)
                            hs.encrypted_sectors += (uint64_t)response.result;
                        hs.last_lsn   = request.sector_offset;
                        hs.last_count = block_size;
                        if (request.sector_offset + response.result > hs.max_lsn_served)
                            hs.max_lsn_served = request.sector_offset + response.result;
                        hs.disc_loaded = 1;
                        hs.is_encrypted = hs.encrypted_sectors > 0 || encrypted;
                        hs.total_sectors = sacd_get_total_sectors(sacd_reader);
                        hud_state_publish(&hs);
                    }
#endif
                }
            }
            break;
        case ServerRequest_Type_DISC_OPEN:
            response.type = ServerResponse_Type_DISC_OPENED;
            sacd_reader = sacd_open("/dev/sr0");
            if (sacd_reader)
            {
                handle = scarletbook_open(sacd_reader, 0);
                checked_for_non_encrypted_disc = 0;
                non_encrypted_disc = 0;

                if (handle)
                {
                    // set the encryption range
                    if (handle->area[0].area_toc != 0)
                    {
                        encrypted_start_1 = handle->area[0].area_toc->track_start;
                        encrypted_end_1 = handle->area[0].area_toc->track_end;
                    }
                    if (handle->area[1].area_toc != 0)
                    {
                        encrypted_start_2 = handle->area[1].area_toc->track_start;
                        encrypted_end_2 = handle->area[1].area_toc->track_end;
                    }

                    response.result = sacd_authenticate(sacd_reader);
#ifdef ENABLE_HUD
                    /* publish the parsed TOC for the disc console scene: the
                       handle already carries everything the layout shows */
                    {
                        hud_state_t hs;
                        int ai, ti;
                        memset(&hs, 0, sizeof hs);
                        hud_state_copy(&hs);
                        hs.disc_loaded = 1;
                        hs.toc_valid = 1;
                        hs.nareas = (uint8_t)handle->area_count;
                        hs.is_sacd = 1;
                        if (handle->master_toc)
                        {
                            const char *cat = handle->master_toc->album_catalog_number;
                            int ci;
                            for (ci = 0; ci < 15 && cat[ci] == ' '; ci++) ;
                            snprintf(hs.disc_cat, sizeof hs.disc_cat, "%s", cat + ci);
                            hs.disc_year  = handle->master_toc->disc_date_year;
                            hs.disc_month = handle->master_toc->disc_date_month;
                            hs.disc_day   = handle->master_toc->disc_date_day;
                        }
                        if (handle->master_text.album_title)
                            snprintf(hs.album, sizeof hs.album, "%s", handle->master_text.album_title);
                        if (handle->master_text.album_artist)
                            snprintf(hs.artist, sizeof hs.artist, "%s", handle->master_text.album_artist);
                        for (ai = 0; ai < 2; ai++)
                        {
                            scarletbook_area_t *ar = &handle->area[ai];
                            hud_area_t *ha = &hs.area[ai];
                            if (!ar->area_toc) continue;
                            ha->present     = 1;
                            ha->channels    = ar->area_toc->channel_count;
                            ha->track_count = ar->area_toc->track_count;
                            ha->lsn_start   = ar->area_toc->track_start;
                            ha->lsn_end     = ar->area_toc->track_end;
                            for (ti = 0; ti < ar->area_toc->track_count && ti < HUD_TOC_TRACKS; ti++)
                            {
                                hud_track_t *ht = &ha->track[ti];
                                if (ar->area_tracklist_offset)
                                {
                                    ht->lsn = ar->area_tracklist_offset->track_start_lsn[ti];
                                    ht->len = ar->area_tracklist_offset->track_length_lsn[ti];
                                }
                                if (ar->area_tracklist_time)
                                {
                                    ht->sm = ar->area_tracklist_time->start[ti].minutes;
                                    ht->ss = ar->area_tracklist_time->start[ti].seconds;
                                    ht->sf = ar->area_tracklist_time->start[ti].frames;
                                    ht->dm = ar->area_tracklist_time->duration[ti].minutes;
                                    ht->ds = ar->area_tracklist_time->duration[ti].seconds;
                                    ht->df = ar->area_tracklist_time->duration[ti].frames;
                                }
                            }
                        }
                        hud_state_event(&hs, "DISC OPEN");
                        hud_state_publish(&hs);
                    }
#endif
                }
                else
                {
#ifdef ENABLE_HUD
                    {
                        hud_state_t hs;
                        memset(&hs, 0, sizeof hs);
                        hud_state_copy(&hs);
                        hs.toc_valid = 0;
                        hud_state_event(&hs, "DISC OPEN FAILED");
                        hud_state_publish(&hs);
                    }
#endif
                }
            }
            break;
        case ServerRequest_Type_DISC_CLOSE:
            {
                response.type = ServerResponse_Type_DISC_CLOSED;
#ifdef ENABLE_HUD
                {
                    hud_state_t hs;
                    memset(&hs, 0, sizeof hs);
                    hud_state_copy(&hs);
                    hs.toc_valid = 0;
                    hud_state_event(&hs, "DISC CLOSE");
                    hud_state_publish(&hs);
                }
#endif
                if (handle)
                {
                    scarletbook_close(handle);
                    handle = 0;
                }
                if (sacd_reader)
                {
                    sacd_close(sacd_reader);
                    sacd_reader = 0;
                }
                response.result = 0;
            }
            break;
        case ServerRequest_Type_DISC_SIZE:
            response.type = ServerResponse_Type_DISC_SIZE;
#ifndef SACD_PARITY
            if (handle)
            {
                response.result = scarletbook_total_sectors(handle);
#else
            if (sacd_reader)
            {
                response.result = sacd_get_total_sectors(sacd_reader);
#endif
#ifdef ENABLE_HUD
                {
                    hud_state_t hs;
                    memset(&hs, 0, sizeof hs);
                    hud_state_copy(&hs);
                    hs.disc_loaded = 1;
                    hs.total_sectors = (uint32_t)response.result;
                    hud_state_publish(&hs);
                }
#endif
            }
            break;
        }

        player_mark(STAGE_OTHER);

        // reset output stream
        output = pb_ostream_from_buffer(output_buf, MAX_PROCESSING_BLOCK_SIZE * SACD_LSN_SIZE + 1024);

        if (!pb_encode(&output, ServerResponse_fields, &response))
        {
            break;
        }

        /* We signal the end of a request with a 0 tag. */
        pb_write(&output, &zero, 1);
        player_mark(STAGE_ENCODE);

        // write the output buffer to the opened socket
        {
            bool ret;
            size_t written;
            ret = (socket_send(client, (char *) output_buf, output.bytes_written, &written, 0, 0) == IO_DONE && written == output.bytes_written);

            if (!ret)
                break;
        }
        player_mark(STAGE_SEND);

        if (request.type == ServerRequest_Type_DISC_CLOSE)
        {
            break;
        }
    }

    if (handle)
        scarletbook_close(handle);

    if (sacd_reader)
        sacd_close(sacd_reader);

    free(response.data.bytes);
    free(output_buf);

#ifndef SACD_PARITY
    set_client_socket(-1);
#endif
    close(*client);
    client_connected = 0;
    player_release_drive();
#ifdef ENABLE_HUD
    {
        hud_state_t hs;
        memset(&hs, 0, sizeof hs);
        hud_state_copy(&hs);          /* keep rip counters; drop the client */
        hs.client_connected = 0;
        hs.client_peer[0] = '\0';
        hud_state_event(&hs, "CLIENT DISCONNECT");
        hud_state_publish(&hs);
    }
#endif

    pthread_exit(0);
}

#ifndef SACD_PARITY
/* A client that vanishes without closing would otherwise keep every later
   connection refused until the daemon restarts. */
static void detect_dead_peer(int fd)
{
    int on = 1, idle = 60, interval = 10, probes = 3;
    struct timeval send_timeout = { 60, 0 };

    /* Keepalive does not probe while sent data waits for an
       acknowledgement, so a stalled send needs its own timeout. */
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout,
               sizeof(send_timeout));
    setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &on, sizeof(on));
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &interval, sizeof(interval));
    setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &probes, sizeof(probes));
}
#endif

void *listener_thread(void *unused)
{
    pthread_t id;
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));

    sa.sin_family = AF_INET;
    sa.sin_port = htons(2002);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);

    int list_s = socket(PF_INET, SOCK_STREAM, IPPROTO_TCP);

    // only 1 socket connection is allowed at once
    if(bind(list_s, (struct sockaddr *)&sa, sizeof(sa)) == -1 || listen(list_s, 1) == -1)
    {
        pthread_exit(0);
    }

    int conn_s;

    while (!user_requested_exit())
    {
#ifdef SACD_PARITY
        if((conn_s = accept(list_s, NULL, NULL)) > 0)
        {
            pthread_create(&id, 0, client_thread, &conn_s);
        }
#else
        int new_s = accept(list_s, NULL, NULL);

        if (new_s <= 0)
            continue;

        /* client_thread reads its socket through &conn_s, so conn_s must
           not change while a client is being served. */
        if (is_client_connected() || !player_claim_drive())
        {
            close(new_s);
            continue;
        }

        conn_s = new_s;
        set_client_socket(new_s);
        detect_dead_peer(conn_s);
        client_connected = 1;
        if (pthread_create(&id, 0, client_thread, &conn_s) != 0)
        {
            set_client_socket(-1);
            close(conn_s);
            client_connected = 0;
            player_release_drive();
        }
#endif
    }

    close(list_s);

    pthread_exit(0);
}

/* Parse all options. */
static int parse_options(int argc, char *argv[])
{
    int opt; /* used for argument parsing */
    char *program_name = NULL;

    static const char help_text[] =
        "Usage: %s [options] [outfile]\n"
        "  -2, --2ch-tracks                : Export two channel tracks (default)\n"
        "  -m, --mch-tracks                : Export multi-channel tracks\n"
        "  -e, --output-dsdiff-em          : output as Philips DSDIFF (Edit Master) file\n"
        "  -p, --output-dsdiff             : output as Philips DSDIFF file\n"
        "  -s, --output-dsf                : output as Sony DSF file\n"
        "  -t, --select-track              : only output selected track(s) (ex. -t 1,5,13)\n"
        "  -I, --output-iso                : output as RAW ISO\n"
        "  -c, --convert-dst               : convert DST to DSD\n"
        "  -C, --export-cue                : Export a CUE Sheet\n"
        "  -i, --input[=FILE]              : set source and determine if \"iso\" image, \n"
        "                                    device or server (ex. -i 192.0.2.11:2002)\n"
        "  -P, --print                     : display disc and track information\n"
        "  -S, --server-mode               : start in a server mode\n"
        "\n"
        "Help options:\n"
        "  -?, --help                      : Show this help message\n"
        "  --usage                         : Display brief usage message\n";

    static const char usage_text[] =
        "Usage: %s [-2|--2ch-tracks] [-m|--mch-tracks] [-p|--output-dsdiff]\n"
        "        [-e|--output-dsdiff-em] [-s|--output-dsf] [-I|--output-iso]\n"
        "        [-c|--convert-dst] [-C|--export-cue] [-i|--input FILE] [-P|--print]\n"
        "        [-S|--server-mode]\n"
        "        [-?|--help] [--usage]\n";

    static const char options_string[] = "2mepsSIcCi:t:P?";
    static const struct option options_table[] = {
        {"2ch-tracks", no_argument, NULL, '2' },
        {"mch-tracks", no_argument, NULL, 'm' },
        {"output-dsdiff-em", no_argument, NULL, 'e'},
        {"output-dsdiff", no_argument, NULL, 'p'},
        {"output-dsf", no_argument, NULL, 's'},
        {"output-iso", no_argument, NULL, 'I'},
        {"convert-dst", no_argument, NULL, 'c'},
        {"export-cue", no_argument, NULL, 'C'},
        {"input", required_argument, NULL, 'i' },
        {"print", no_argument, NULL, 'P' },
        {"server-mode", no_argument, NULL, 'S' },
#ifdef ENABLE_HUD
        {"hud", required_argument, NULL, 700 },   /* --hud=console|panel: the ONE HUD, in-daemon */
#endif

        {"help", no_argument, NULL, '?' },
        {"usage", no_argument, NULL, 'u' },
        { NULL, 0, NULL, 0 }
    };

    program_name = strrchr(argv[0],'/');
    program_name = program_name ? strdup(program_name+1) : strdup(argv[0]);

    while ((opt = getopt_long(argc, argv, options_string, options_table, NULL)) >= 0) {
        switch (opt) {
        case '2':
            opts.two_channel = 1;
            break;
        case 'm':
            opts.multi_channel = 1;
            break;
        case 'e':
            opts.output_dsdiff_em = 1;
            opts.output_dsdiff = 0;
            opts.output_dsf = 0;
            opts.output_iso = 0;
            opts.export_cue_sheet = 1;
            break;
        case 'p':
            opts.output_dsdiff_em = 0;
            opts.output_dsdiff = 1;
            opts.output_dsf = 0;
            opts.output_iso = 0;
            break;
        case 's':
            opts.output_dsdiff_em = 0;
            opts.output_dsdiff = 0;
            opts.output_dsf = 1;
            opts.output_iso = 0;
            break;
        case 't':
            {
                int track_nr, count = 0;
                char *track = strtok(optarg, " ,");
                while (track != 0)
                {
                    track_nr = atoi(track);
                    track = strtok(0, " ,");
                    if (!track_nr)
                        continue;
                    track_nr = (track_nr - 1) & 0xff;
                    opts.selected_tracks[track_nr] = 1;
                    count++;
                }
                opts.select_tracks = count != 0;
            }
            break;
        case 'I':
            opts.output_dsdiff_em = 0;
            opts.output_dsdiff = 0;
            opts.output_dsf = 0;
            opts.output_iso = 1;
            break;
        case 'c': opts.convert_dst = 1; break;
        case 'C': opts.export_cue_sheet = 1; break;
        case 'i': opts.input_device = strdup(optarg); break;
        case 'P': opts.print = 1; break;
        case 'S': opts.server_mode = 1; break;
#ifdef ENABLE_HUD
        case 700:
            opts.hud_mode = strcmp(optarg, "panel") == 0 ? HUD_PANEL : HUD_CONSOLE;
            break;
#endif

        case '?':
            fprintf(stdout, help_text, program_name);
            free(program_name);
            return 0;
            break;

        case 'u':
            fprintf(stderr, usage_text, program_name);
            free(program_name);
            return 0;
            break;
        }
    }

    if (optind < argc) {
        const char *remaining_arg = argv[optind++];
        strcpy(opts.output_file, remaining_arg);
    }

    return 1;
}

static lock *g_fwprintf_lock = 0;

static int safe_fwprintf(FILE *stream, const wchar_t *format, ...)
{
    int retval;
    va_list arglist;

    possess(g_fwprintf_lock);

    va_start(arglist, format);
    retval = vfwprintf(stream, format, arglist);
    va_end(arglist);

    fflush(stream);

    release(g_fwprintf_lock);

    return retval;
}

static void handle_sigint(int sig_no)
{
    safe_fwprintf(stdout, L"\rUser interrupted..                                                      \n");
    if (output)
        scarletbook_output_interrupt(output);
    requested_for_exit(1);
}

static void handle_status_update_track_callback(char *filename, int current_track, int total_tracks)
{
#ifdef _WIN32
    wchar_t *wide_filename = (wchar_t *) charset_convert(filename, strlen(filename), "UTF-8", sizeof(wchar_t) == 2 ? "UCS-2-INTERNAL" : "UCS-4-INTERNAL");
#else
    wchar_t *wide_filename = (wchar_t *) charset_convert(filename, strlen(filename), "UTF-8", "WCHAR_T");
#endif
    safe_fwprintf(stdout, L"\rProcessing [%ls] (%d/%d)..\n", wide_filename, current_track, total_tracks);
    free(wide_filename);
}

static time_t started_processing;

static void handle_status_update_progress_callback(uint32_t stats_total_sectors, uint32_t stats_total_sectors_processed,
                                 uint32_t stats_current_file_total_sectors, uint32_t stats_current_file_sectors_processed)
{
    safe_fwprintf(stdout, L"\rCompleted: %d%% (%.1fMB), Total: %d%% (%.1fMB) at %.2fMB/sec", (stats_current_file_sectors_processed*100/stats_current_file_total_sectors),
                                             ((float)((double) stats_current_file_sectors_processed * SACD_LSN_SIZE / 1048576.00)),
                                             (stats_total_sectors_processed * 100 / stats_total_sectors),
                                             ((float)((double) stats_current_file_total_sectors * SACD_LSN_SIZE / 1048576.00)),
                                             (float)((double) stats_total_sectors_processed * SACD_LSN_SIZE / 1048576.00) / (float)(time(0) - started_processing)
                                             );
}

/* Initialize global variables. */
static void init(void)
{
    /* Default option values. */
    opts.two_channel        = 0;
    opts.multi_channel      = 0;
    opts.output_dsf         = 0;
    opts.output_iso         = 0;
    opts.output_dsdiff      = 0;
    opts.output_dsdiff_em   = 0;
    opts.convert_dst        = 0;
    opts.export_cue_sheet   = 0;
    opts.print              = 0;
    opts.input_device       = "/dev/sr0";

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = &handle_sigint;
    sigaction(SIGINT, &sa, NULL);

    init_logging();
    g_fwprintf_lock = new_lock(0);
}

void main_loop(void)
{
    char *albumdir = 0, *musicfilename, *file_path = 0;
    int i, area_idx;
    sacd_reader_t *sacd_reader;

    // default to 2 channel
    if (opts.two_channel == 0 && opts.multi_channel == 0)
    {
        opts.two_channel = 1;
    }

    sacd_reader = sacd_open(opts.input_device);
    if (sacd_reader)
    {
        handle = scarletbook_open(sacd_reader, 0);
        if (handle)
        {
            int authenticate_result = sacd_authenticate(sacd_reader);
            if (authenticate_result)
            {
                LOG(lm_main, LOG_ERROR, ("authentication failed: %x", authenticate_result));
            }

            if (opts.print)
            {
                scarletbook_print(handle);
            }

            if (opts.output_dsf || opts.output_iso || opts.output_dsdiff || opts.output_dsdiff_em || opts.export_cue_sheet)
            {
                output = scarletbook_output_create(handle, handle_status_update_track_callback, handle_status_update_progress_callback, safe_fwprintf);

                // select the channel area
                area_idx = ((has_multi_channel(handle) && opts.multi_channel) || !has_two_channel(handle)) ? handle->mulch_area_idx : handle->twoch_area_idx;

                albumdir = (strlen(opts.output_file) > 0 ? strdup(opts.output_file) : get_album_dir(handle));

                if (opts.output_iso)
                {
#ifndef SACD_PARITY
                    uint32_t total_sectors = scarletbook_total_sectors(handle);
#else
                    uint32_t total_sectors = sacd_get_total_sectors(sacd_reader);
#endif
                    {
                        get_unique_filename(&albumdir, "iso");
                        file_path = make_filename(0, 0, albumdir, "iso");
                        scarletbook_output_enqueue_raw_sectors(output, 0, total_sectors, file_path, "iso");
                    }
                }
                else if (opts.output_dsdiff_em)
                {
                    get_unique_filename(&albumdir, "dff");
                    file_path = make_filename(0, 0, albumdir, "dff");

                    scarletbook_output_enqueue_track(output, area_idx, 0, file_path, "dsdiff_edit_master",
                        (opts.convert_dst ? 1 : handle->area[area_idx].area_toc->frame_format != FRAME_FORMAT_DST));
                }
                else if (opts.output_dsf || opts.output_dsdiff)
                {
                    // create the output folder
                    get_unique_dir(0, &albumdir);
                    recursive_mkdir(albumdir, 0774);

                    // fill the queue with items to rip
                    for (i = 0; i < handle->area[area_idx].area_toc->track_count; i++)
                    {
                        if (opts.select_tracks && opts.selected_tracks[i] == 0)
                            continue;

                        musicfilename = get_music_filename(handle, area_idx, i, opts.output_file);
                        if (opts.output_dsf)
                        {
                            file_path = make_filename(0, albumdir, musicfilename, "dsf");
                            scarletbook_output_enqueue_track(output, area_idx, i, file_path, "dsf",
                                1 /* always decode to DSD */);
                        }
                        else if (opts.output_dsdiff)
                        {
                            file_path = make_filename(0, albumdir, musicfilename, "dff");
                            scarletbook_output_enqueue_track(output, area_idx, i, file_path, "dsdiff",
                                (opts.convert_dst ? 1 : handle->area[area_idx].area_toc->frame_format != FRAME_FORMAT_DST));
                        }

                        free(musicfilename);
                        free(file_path);
                        file_path = 0;
                    }
                }

                if (opts.export_cue_sheet)
                {
                    char *cue_file_path = make_filename(0, 0, albumdir, "cue");
#ifdef _WIN32
                    wchar_t *wide_filename = (wchar_t *) charset_convert(cue_file_path, strlen(cue_file_path), "UTF-8", sizeof(wchar_t) == 2 ? "UCS-2-INTERNAL" : "UCS-4-INTERNAL");
#else
                    wchar_t *wide_filename = (wchar_t *) charset_convert(cue_file_path, strlen(cue_file_path), "UTF-8", "WCHAR_T");
#endif
                    fwprintf(stdout, L"Exporting CUE sheet [%ls]\n", wide_filename);
                    if (!file_path)
                        file_path = make_filename(0, 0, albumdir, "dff");
                    write_cue_sheet(handle, file_path, area_idx, cue_file_path);
                    free(cue_file_path);
                    free(wide_filename);
                }

                free(file_path);

                started_processing = time(0);
                scarletbook_output_start(output);
                scarletbook_output_destroy(output);

                fprintf(stdout, "\rWe are done..                                                          \n");
            }
            scarletbook_close(handle);

            free(albumdir);
        }
    }

    sacd_close(sacd_reader);
}

static int validate_stdin(void)
{
    int result = tcgetpgrp(0);
    if (result != -1)
    {
        if (getpgrp() == result)
            result = 0;
        else
            result = -1;
    }
    return result;
}

void server_loop(void)
{
    int has_disc;
    int is_sacd;
    int have_console = validate_stdin();
    if (have_console == 0)
    {
        set_log_file("/dev/null");
    }
    while (!user_requested_exit())
    {
        if (have_console != 0)
        {
            has_disc = (disc_sacd() == 0);
            if (has_disc)
                is_sacd = !(sacd_sacd() < 0);
            safe_fwprintf(stdout, L"\rSACD Daemon %ls active. Client %ls. %ls.              ",
                          L"0.37",
                          is_client_connected() ? L"connected" : L"none",
                          !has_disc ? L"Tray is empty" : (is_sacd ? L"SACD disc inserted" : L"Disc inserted"));
        }
#ifdef ENABLE_HUD
        {
            hud_state_t hs;
            memset(&hs, 0, sizeof hs);
            hud_state_copy(&hs);
            hs.disc_loaded = has_disc;
            hs.is_sacd = is_sacd;
            hs.client_connected = is_client_connected() ? 1 : 0;
            hud_state_tick(&hs);
            hud_state_publish(&hs);
        }
#endif
        sleep(1);
    }
}

int main(int argc, char* argv[])
{
#ifdef PTW32_STATIC_LIB
    pthread_win32_process_attach_np();
    pthread_win32_thread_attach_np();
#endif

    init();
    if (parse_options(argc, argv))
    {
#ifndef SACD_PARITY
        if (opts.server_mode)
        {
            player_detach();
            player_prepare();
        }
#endif
        if (install_modules() >= 0)
        {
            setlocale(LC_ALL, "");
            if (fwide(stdout, 1) < 0)
            {
                fprintf(stderr, "ERROR: Output not set to wide.\n");
            }

            if (opts.server_mode)
            {
                pthread_t thread;
#ifdef ENABLE_HUD
                if (opts.hud_mode != 0)
                    hud_start(opts.hud_mode);
#endif
                int rc = pthread_create(&thread, NULL, listener_thread, NULL);
                if (rc != 0)
                {
                    LOG(lm_main, LOG_ERROR, ("return code from listener thread creation is %d\n", rc));
                }
                else
                {
#ifndef SACD_PARITY
                    player_start();
#endif
                    server_loop();
                }
            }
            else
            {
                main_loop();
            }

loops_done:


#ifndef _WIN32
            freopen(0, "w", stdout);
#endif
            if (fwide(stdout, -1) >= 0)
            {
                fprintf(stderr, "ERROR: Output not set to byte oriented.\n");
            }

            remove_modules();
        }
        else
        {
            LOG(lm_main, LOG_ERROR, ("Can not install modules"));
        }
    }

    free_lock(g_fwprintf_lock);
    destroy_logging();

#ifdef PTW32_STATIC_LIB
    pthread_win32_process_detach_np();
    pthread_win32_thread_detach_np();
#endif

    putchar('\n');
    return 0;
}
