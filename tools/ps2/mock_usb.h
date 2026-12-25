#pragma once

// Host doubles for the subset of PS2SDK fileXio used by usb.c.
enum { FIO_O_RDONLY = 1, FIO_O_WRONLY = 2, FIO_O_CREAT = 0x200,
       FIO_SEEK_SET = 0, FIO_SEEK_END = 2 };
typedef struct { struct { unsigned mode; } stat; char name[256]; } iox_dirent_t;
#define FIO_S_ISDIR(mode) (((mode) & 0xf000) == 0x1000)
int fileXioInit(void);
int fileXioDopen(const char *name);
int fileXioDread(int fd, iox_dirent_t *item);
int fileXioDclose(int fd);
int fileXioOpen(const char *path, int flags, ...);
int fileXioLseek(int fd, int offset, int whence);
int fileXioRead(int fd, void *buf, int size);
int fileXioWrite(int fd, const void *buf, int size);
int fileXioClose(int fd);
int fileXioMkdir(const char *name, int mode);
int usleep(unsigned usec);
