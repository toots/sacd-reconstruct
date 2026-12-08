/**
 * Module installation for the Mediatek SACD read kernel module.
 *
 * Community port addition ("sacd_extract_160"): extracts the embedded
 * sacd_read.ko (linked in via `ld -b binary`), installs it with insmod
 * and creates the /dev/sacd_read character device node.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#include <logging.h>

#include "install.h"
#ifndef SACD_PARITY
#include "player.h"
#endif

/* embedded kernel module, produced from sacd_read.ko with `ld -b binary` */
extern char _binary_sacd_read_ko_start;
extern char _binary_sacd_read_ko_end;

/* The reference STT_OBJECT for mod_file occupies 26 bytes. */
static char mod_file[26];

#ifndef SACD_PARITY
static int install_module_file(const char *file)
{
    int fd, status;

    system("mknod -m0666 /dev/sacd_read c 10 201");
    status = player_insmod(file, "minor=201");
    player_note_module(file, status);
    fd = open64("/dev/sacd_read", 0);
    if (fd < 0)
    {
        LOG(lm_main, LOG_ERROR, ("%s: insmod %s failed", __func__, file));
        remove_modules();
        return -1;
    }
    close(fd);
    return 0;
}
#endif

int install_modules(void)
{
    int fd;
    int result = 0;
    size_t mod_size = (char *) &_binary_sacd_read_ko_end - (char *) &_binary_sacd_read_ko_start;

#ifndef SACD_PARITY
    if (player_module())
        return install_module_file(player_module());
#endif

#ifndef SACD_PARITY
    strcpy(mod_file, "/tmp/sacd_read.XXXXXX");
    fd = mkstemp(mod_file);
#else
    strcpy(mod_file, "/tmp/");
    tmpnam(mod_file);

    fd = open64(mod_file, O_WRONLY | O_CREAT | O_TRUNC);
#endif

    if (fd >= 0)
    {
        if (write(fd, &_binary_sacd_read_ko_start, mod_size) == (ssize_t)mod_size)
        {
            close(fd);
            system("mknod -m0666 /dev/sacd_read c 10 201");
            {
                char cmd[512];
                sprintf(cmd, "insmod %s minor=201", mod_file);
                system(cmd);
            }
            unlink(mod_file);
            fd = open64("/dev/sacd_read", 0);
            if (fd >= 0)
            {
                close(fd);
            }
            else
            {
                LOG(lm_main, LOG_ERROR, ("%s: mknod/insmod filed", __func__));
                remove_modules();
                result = -1;
            }
        }
        else
        {
            result = -errno;
            LOG(lm_main, LOG_ERROR, ("%s: write filed %x", __func__, result));
#ifndef SACD_PARITY
            close(fd);
            unlink(mod_file);
#endif
        }
    }
    else
    {
        result = -errno;
        LOG(lm_main, LOG_ERROR, ("%s: open filed %x", __func__, result));
    }
    return result;
}

void remove_modules(void)
{
    int fd;

    system("rmmod sacd_read");

    fd = open64("/dev/sacd_read", 0);
    if (fd >= 0)
    {
        close(fd);
        LOG(lm_main, LOG_ERROR, ("%s: rmmod filed", __func__));
    }

    system("rm -rf /dev/sacd_read");
}
