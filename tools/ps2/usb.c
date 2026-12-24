#define NEWLIB_PORT_AWARE
#ifdef _EE
#include <io_common.h>
#include <fileXio_rpc.h>
#include <unistd.h>
#else
#include "mock_usb.h"
#endif
#include <stdio.h>
#include <string.h>
#include "job.h"
#include "usb.h"

char backup[48];
char usb_error[72];

// Registering the drivers does not mean the USB volume has mounted.
int wait_usb(void) {
    usb_error[0] = 0;
    int fd = -1;
    for (int i = 0; i < 40; ++i) {
        fd = fileXioDopen(USB);
        if (fd >= 0) {
            fileXioDclose(fd);
            return 0;
        }
        usleep(250000);
    }
    snprintf(usb_error, sizeof usb_error, "Cannot open USB root mass:/ (code %d).", fd);
    return -1;
}

static int usb_file(const char *path, byte *dst, const byte *src) {
    usb_error[0] = 0;
    int fd = fileXioOpen(path, src ? FIO_O_WRONLY | FIO_O_CREAT : FIO_O_RDONLY, 0666);
    if (fd < 0) {
        snprintf(usb_error, sizeof usb_error, "Cannot open %s (code %d).", path, fd);
        return -1;
    }
    int size = fileXioLseek(fd, 0, FIO_SEEK_END);
    if (size < 0)
        snprintf(usb_error, sizeof usb_error, "USB size check failed (code %d).", size);
    else if (size != (src ? 0 : CARD_BYTES))
        snprintf(usb_error, sizeof usb_error, "USB file has %d bytes. Expected %d.", size, src ? 0 : CARD_BYTES);
    else if (fileXioLseek(fd, 0, FIO_SEEK_SET) != 0)
        snprintf(usb_error, sizeof usb_error, "USB seek to start failed.");
    else {
        for (int pos = 0; pos < CARD_BYTES; pos += 4096) {
            int n = src ? fileXioWrite(fd, src + pos, 4096) : fileXioRead(fd, dst + pos, 4096);
            if (n != 4096) {
                snprintf(usb_error, sizeof usb_error, "USB %s at %d returned %d of 4096.",
                         src ? "write" : "read", pos, n);
                break;
            }
        }
    }
    int closed = fileXioClose(fd);
    // iomanX_close returns the descriptor on success, including fd 2.
    if (closed < 0 && !usb_error[0])
        snprintf(usb_error, sizeof usb_error, "USB close failed (code %d).", closed);
    return usb_error[0] ? -1 : 0;
}

int save_new(const byte *src) {
    usb_error[0] = 0;
    // FatFs ignores O_EXCL. Only write inside a directory we just created.
    for (int i = 0; i < 1000; ++i) {
        snprintf(backup, sizeof backup, USB "DT%03d", i);
        int fd = fileXioDopen(backup);
        if (fd >= 0) {
            fileXioDclose(fd);
            continue;
        }
        int rc = fileXioMkdir(backup, 0777);
        if (rc != 0) {
            snprintf(usb_error, sizeof usb_error, "Cannot create backup directory (code %d).", rc);
            return -1;
        }
        strcat(backup, "/BACKUP.MCD");
        return usb_file(backup, NULL, src);
    }
    return -1;
}

int load_backup(byte *dst) { return usb_file(backup, dst, NULL); }
int load_image(byte *dst) { return usb_file(IMAGE, dst, NULL); }
