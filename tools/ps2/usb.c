#define NEWLIB_PORT_AWARE
#ifdef _EE
#include <io_common.h>
#include <fileXio_rpc.h>
#include <unistd.h>
#else
#include "mock_usb.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "job.h"
#include "usb.h"

char backup[48];
char image[PATH_BYTES];
char folder[PATH_BYTES] = USB;
Entry entries[MAX_ENTRIES];
char usb_error[72];

// The end of a path says the most: console, version and slot.
const char *tail(const char *path, int max) {
    int extra = (int)strlen(path) - max;
    return extra > 0 ? path + extra : path;
}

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

static int by_name(const void *a, const void *b) {
    const Entry *x = a, *y = b;
    return x->folder != y->folder ? y->folder - x->folder : strcasecmp(x->name, y->name);
}

int list_folder(void) {
    static iox_dirent_t item;
    char path[PATH_BYTES];
    int count = 0;
    usb_error[0] = 0;
    strcpy(path, folder);
    if (strcmp(path, USB)) path[strlen(path) - 1] = 0;
    int fd = fileXioDopen(path);
    if (fd < 0) {
        snprintf(usb_error, sizeof usb_error, "Cannot open this folder (code %d).", fd);
        return -1;
    }
    while (count < MAX_ENTRIES && fileXioDread(fd, &item) > 0) {
        item.name[sizeof item.name - 1] = 0;
        const char *dot = strrchr(item.name, '.');
        int is_folder = FIO_S_ISDIR(item.stat.mode);
        // The first test also hides the "._" files macOS leaves on USB drives.
        if (item.name[0] == '.') continue;
        if (!is_folder && (!dot || (strcasecmp(dot, ".mcr") && strcasecmp(dot, ".mcd")))) continue;
        strcpy(entries[count].name, item.name);
        entries[count++].folder = is_folder;
    }
    fileXioDclose(fd);
    qsort(entries, count, sizeof *entries, by_name);
    return count;
}

int open_entry(int i) {
    usb_error[0] = 0;
    if (strlen(folder) + strlen(entries[i].name) + 2 > PATH_BYTES) {
        snprintf(usb_error, sizeof usb_error, "Path too long. Move the file closer to the root.");
        return -1;
    }
    if (entries[i].folder) {
        strcat(folder, entries[i].name);
        strcat(folder, "/");
        return 0;
    }
    strcpy(image, folder);
    strcat(image, entries[i].name);
    return 1;
}

int parent_folder(void) {
    if (!strcmp(folder, USB)) return 0;
    folder[strlen(folder) - 1] = 0;
    strrchr(folder, '/')[1] = 0;
    return 1;
}

static int usb_file(const char *path, byte *dst, const byte *src) {
    usb_error[0] = 0;
    int fd = fileXioOpen(path, src ? FIO_O_WRONLY | FIO_O_CREAT : FIO_O_RDONLY, 0666);
    if (fd < 0) {
        snprintf(usb_error, sizeof usb_error, "Cannot open %s (code %d).", tail(path, 40), fd);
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
int load_image(byte *dst) { return usb_file(image, dst, NULL); }
