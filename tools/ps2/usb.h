#pragma once
#include "wire.h"

#define USB "mass:/"
enum { PATH_BYTES = 256, MAX_ENTRIES = 512 };
typedef struct { char name[PATH_BYTES]; int folder; } Entry;

extern char backup[48];
extern char image[PATH_BYTES];   // the file to write, empty until one is chosen
extern char folder[PATH_BYTES];  // the folder on screen, always ends in /
extern Entry entries[MAX_ENTRIES];
extern char usb_error[72];
int wait_usb(void);
int list_folder(void);     // fills entries, returns how many or -1
int open_entry(int i);     // 1 = image chosen, 0 = entered a folder, -1 = usb_error
int parent_folder(void);   // 0 = already at the root
const char *tail(const char *path, int max);
