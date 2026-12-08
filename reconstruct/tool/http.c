#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "player.h"
#include "takeover.h"

#define HTTP_PORT 80
#define HTTP_FALLBACK_PORT 8080
#define SEND_TIMEOUT_SECONDS 30
#define ICON(shapes) \
    "<svg width=\"1em\" height=\"1em\" viewBox=\"0 0 24 24\" " \
    "fill=\"currentColor\">" shapes "</svg>"
#define KEY_BUTTON(key, name, symbol, extra) \
    "<form method=\"post\" action=\"/key/" key "\"" extra "><button " \
    "title=\"" name "\" aria-label=\"" name "\">" symbol "</button></form>"

static volatile int listening_port;

int http_listening_port(void)
{
    return listening_port;
}

static void send_text(int socket, const char *text)
{
    send(socket, text, strlen(text), MSG_NOSIGNAL);
}

static void append_escaped(char *html, size_t size, const char *text)
{
    size_t used = strlen(html);

    for (; *text && used + 7 < size; text++)
        used += snprintf(html + used, size - used, "%s",
                         *text == '<' ? "&lt;" : *text == '>' ? "&gt;" :
                         *text == '&' ? "&amp;" : *text == '"' ? "&quot;" :
                         (char[]){ *text, 0 });
}

static void send_page(int socket)
{
    char heading[96], lines[5][96], html[4096], header[128], bar[96];
    int percent, i;
    int can = takeover_status(heading, sizeof(heading), lines, &percent);

    snprintf(html, sizeof(html), "<!DOCTYPE html><html><head>"
             "<meta charset=\"utf-8\"><meta http-equiv=\"refresh\" "
             "content=\"2\"><title>SACD</title><style>body{font-family:"
             "sans-serif;background:#16243e;color:#eee;text-align:center;"
             "padding-top:3em}h1{color:#ffc840}a,button{display:inline-block;"
             "margin:1em .3em 0;padding:.6em 1.4em;background:#ffc840;color:"
             "#16243e;border:0;border-radius:6px;text-decoration:none;"
             "font:bold 1em sans-serif;cursor:pointer}button{background:"
             "#40507a;color:#eee;font-size:1.6em;width:2.6em;height:1.7em;"
             "padding:0;vertical-align:middle;line-height:1}form{display:inline}p{white-space:pre}progress{width:60%%;"
             "height:1em;accent-color:#ffc840}</style></head><body><h1>");
    append_escaped(html, sizeof(html), heading);
    strncat(html, "</h1>", sizeof(html) - strlen(html) - 1);
    for (i = 0; i < 5; i++)
        if (i == 3 && percent >= 0) {
            snprintf(bar, sizeof(bar), "<progress max=\"100\" value=\"%d\">"
                     "</progress>", percent);
            strncat(html, bar, sizeof(html) - strlen(html) - 1);
        } else if (*lines[i]) {
            strncat(html, "<p>", sizeof(html) - strlen(html) - 1);
            append_escaped(html, sizeof(html), lines[i]);
            strncat(html, "</p>", sizeof(html) - strlen(html) - 1);
        }
    strncat(html, "<div>", sizeof(html) - strlen(html) - 1);
    if (can & CAN_DOWNLOAD)
        strncat(html, "<a href=\"/disc.iso\">Download the ISO</a>",
                sizeof(html) - strlen(html) - 1);
    strncat(html, "</div><div>", sizeof(html) - strlen(html) - 1);
    if (can & CAN_PLAY)
        strncat(html, KEY_BUTTON("play", "Play",
                                 ICON("<path d='M7 4l13 8-13 8z'/>"), ""),
                sizeof(html) - strlen(html) - 1);
    if (can & CAN_STOP)
        strncat(html, KEY_BUTTON("stop", "Stop",
                                 ICON("<rect x='5' y='5' width='14' "
                                      "height='14' rx='1'/>"), ""),
                sizeof(html) - strlen(html) - 1);
    if (can & CAN_EJECT)
        strncat(html, KEY_BUTTON("eject", "Eject",
                                 ICON("<path d='M12 4l8 10H4z'/><rect x='4' "
                                      "y='16' width='16' height='3'/>"), ""),
                sizeof(html) - strlen(html) - 1);
    strncat(html, KEY_BUTTON("power", "Power off",
                             ICON("<path d='M12 3v9M6.3 6.3a8 8 0 1 0 11.4 0' "
                                  "fill='none' stroke='currentColor' "
                                  "stroke-width='2.6' stroke-linecap='round'/>"),
                             " onsubmit=\"return confirm('Power the player "
                             "off?')\"") "</div>",
            sizeof(html) - strlen(html) - 1);
    strncat(html, "<p style=\"margin-top:3em;font-size:small;opacity:.6\">"
            "Version: " DAEMON_VERSION "</p></body></html>",
            sizeof(html) - strlen(html) - 1);
    snprintf(header, sizeof(header), "HTTP/1.0 200 OK\r\nContent-Type: "
             "text/html\r\nContent-Length: %u\r\n\r\n",
             (unsigned)strlen(html));
    send_text(socket, header);
    send_text(socket, html);
}

static void send_error(int socket, const char *status, const char *text)
{
    char response[256];

    snprintf(response, sizeof(response), "HTTP/1.0 %s\r\nContent-Type: "
             "text/plain\r\nContent-Length: %u\r\n\r\n%s\n", status,
             (unsigned)strlen(text) + 1, text);
    send_text(socket, response);
}

/* The download is the disc image a network rip would produce; the length
 * lets the client tell a cut download from a complete one. */
static void send_disc(int socket)
{
    char name[96], header[256];
    unsigned long long bytes;
    struct timeval timeout = { SEND_TIMEOUT_SECONDS, 0 };
    const char *error = takeover_begin_download(name, sizeof(name), &bytes);
    size_t i;

    if (error) {
        send_error(socket, "409 Conflict", error);
        return;
    }
    for (i = 0; name[i]; i++)
        if (name[i] == '"' || name[i] == '\\')
            name[i] = '_';
    snprintf(header, sizeof(header), "HTTP/1.0 200 OK\r\nContent-Type: "
             "application/octet-stream\r\nContent-Length: %llu\r\n"
             "Content-Disposition: attachment; filename=\"%s\"\r\n\r\n",
             bytes, name);
    send_text(socket, header);
    setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    takeover_download(socket);
}

static void *serve(void *arg)
{
    int socket = (int)(intptr_t)arg;
    char request[1024], path[256];
    struct timeval timeout = { 5, 0 };
    ssize_t n;
    size_t used = 0;

    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    while (used + 1 < sizeof(request) &&
           (n = recv(socket, request + used, sizeof(request) - 1 - used, 0)) >
               0) {
        used += n;
        request[used] = 0;
        if (strstr(request, "\r\n\r\n"))
            break;
    }
    request[used] = 0;
    if (sscanf(request, "POST /key/%255s ", path) == 1) {
        takeover_press(path);
        send_text(socket, "HTTP/1.0 303 See Other\r\nLocation: /\r\n"
                  "Content-Length: 0\r\n\r\n");
    } else if (sscanf(request, "GET %255s ", path) != 1)
        send_error(socket, "405 Method Not Allowed", "GET or POST /key/...");
    else if (!strcmp(path, "/"))
        send_page(socket);
    else if (!strcmp(path, "/disc.iso"))
        send_disc(socket);
    else
        send_error(socket, "404 Not Found", "not found");
    close(socket);
    return NULL;
}

static int listen_on(int port)
{
    struct sockaddr_in address;
    int fd = socket(AF_INET, SOCK_STREAM, 0), on = 1;

    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(fd, 4) < 0) {
        close(fd);
        return -1;
    }
    player_note("takeover: web page on port %d\n", port);
    listening_port = port;
    return fd;
}

static void *accept_loop(void *unused)
{
    int server = listen_on(HTTP_PORT), client;
    pthread_t thread;

    (void)unused;
    if (server < 0)
        server = listen_on(HTTP_FALLBACK_PORT);
    if (server < 0) {
        player_note("takeover: no web page\n");
        return NULL;
    }
    for (;;) {
        client = accept(server, NULL, NULL);
        if (client < 0)
            continue;
        if (pthread_create(&thread, NULL, serve, (void *)(intptr_t)client))
            close(client);
        else
            pthread_detach(thread);
    }
    return NULL;
}

void http_start(void)
{
    pthread_t thread;

    if (pthread_create(&thread, NULL, accept_loop, NULL) == 0)
        pthread_detach(thread);
}
