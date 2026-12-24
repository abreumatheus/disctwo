#pragma once
#include "wire.h"

#define USB "mass:/"
#define IMAGE USB "WRITE.MCD"
extern char backup[48];
extern char usb_error[72];
int wait_usb(void);
