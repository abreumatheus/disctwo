#include "job.h"
#include "usb.h"
#include "mock_usb.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int delay, polls, closed;
static enum { OK, MISSING, SIZE_FAILED, SMALL, LARGE, REWIND_FAILED,
              SHORT_READ, CLOSE_FAILED } fault;
static const char image_path[] = USB "CARD.MCR";
static byte data[CARD_BYTES], got[CARD_BYTES];
enum { FILE_FD = 2 };
static int pos, return_fd, writing, backup_size, directory_created;
static byte saved[CARD_BYTES];

int fileXioDopen(const char *name) {
    if (!strcmp(name, USB "DT000")) return -4;
    assert(!strcmp(name, USB));
    return ++polls > delay ? 7 : -6;
}
int fileXioDread(int fd, iox_dirent_t *item) { (void)fd; (void)item; return 0; }  // see test_main.c
int fileXioDclose(int fd) { assert(fd == 7); return 0; }
int usleep(unsigned us) { assert(us == 250000); return 0; }
int fileXioOpen(const char *path, int flags, ...) {
    writing = flags == (FIO_O_WRONLY | FIO_O_CREAT);
    if (writing || directory_created) {
        assert(directory_created && !strcmp(path, USB "DT000/BACKUP.MCD"));
    } else {
        assert(!strcmp(path, image_path) && flags == FIO_O_RDONLY);
    }
    return fault == MISSING ? -4 : FILE_FD;
}
int fileXioLseek(int fd, int offset, int whence) {
    assert(fd == FILE_FD && !offset);
    if (whence == FIO_SEEK_SET) return pos = fault == REWIND_FAILED ? -1 : 0;
    assert(whence == FIO_SEEK_END);
    if (directory_created) return backup_size;
    if (fault == SIZE_FAILED) return -5;
    if (fault == SMALL) return 4096;
    return CARD_BYTES + (fault == LARGE);
}
int fileXioRead(int fd, void *dst, int size) {
    assert(fd == FILE_FD && size == 4096 && pos + size <= CARD_BYTES);
    if (fault == SHORT_READ && pos == 8192) return 30;
    memcpy(dst, (directory_created ? saved : data) + pos, size);
    pos += size;
    return size;
}
int fileXioClose(int fd) {
    assert(fd == FILE_FD);
    ++closed;
    if (fault == CLOSE_FAILED) return -3;
    return return_fd ? fd : 0;
}
int fileXioWrite(int fd, const void *src, int size) {
    assert(writing && fd == FILE_FD && pos + size <= CARD_BYTES);
    memcpy(saved + pos, src, size);
    pos += size;
    backup_size = pos;
    return size;
}
int fileXioMkdir(const char *name, int mode) {
    assert(!strcmp(name, USB "DT000") && mode == 0777 && !directory_created);
    directory_created = 1;
    return 0;
}

int main(void) {
    strcpy(image, image_path);
    delay = 100;
    assert(wait_usb() && polls == 40 && strstr(usb_error, "mass:/"));
    polls = 0;
    delay = 4;
    assert(!wait_usb() && polls == 5 && !usb_error[0]);
    const char *messages[] = {"", "open mass:/CARD.MCR", "size check", "4096 bytes",
                              "131073 bytes", "seek", "8192 returned 30", "close"};
    for (fault = MISSING; fault <= CLOSE_FAILED; ++fault) {
        closed = 0;
        assert(load_image(got) && strstr(usb_error, messages[fault]));
        assert(closed == (fault != MISSING));
    }
    fault = OK;
    for (int i = 0; i < CARD_BYTES; ++i) data[i] = (byte)(i ^ (i >> 12));
    assert(!load_image(got) && !usb_error[0] && !memcmp(data, got, CARD_BYTES));
    // iomanX returns the descriptor on success. Reproduce the PS2's fd 2.
    return_fd = 1;
    int rc = load_image(got);
    if (rc) fprintf(stderr, "%s\n", usb_error);
    assert(!rc && !usb_error[0] && !memcmp(data, got, CARD_BYTES));
    assert(!save_new(data) && !usb_error[0]);
    memset(got, 0, sizeof got);
    assert(!load_backup(got) && !memcmp(data, got, CARD_BYTES));
    fault = CLOSE_FAILED;
    assert(load_backup(got) && strstr(usb_error, "close failed (code -3)"));
    puts("USB tests passed for mount, size, seek, read, close (0, 2, -3), retry and backup readback.");
}
