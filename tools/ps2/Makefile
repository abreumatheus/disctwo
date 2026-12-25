ifeq ($(CHECK),1)
EE_BIN = CHECK2.ELF
EE_OBJS = check.o scan.o device.o sio2man_irx.o slot2_irx.o
EE_LIBS = -ldebug -lpatches
EE_CFLAGS = -DREAD_ONLY
else
EE_BIN = CARD2.ELF
MODULES = iomanX fileXio sio2man padman bdm bdmfs_fatfs usbd usbmass_bd slot2
EE_OBJS = main.o job.o usb.o device.o $(addsuffix _irx.o,$(MODULES))
EE_LIBS = -lpad -ldebug -lfileXio -lpatches
endif
EE_CFLAGS += -Werror -ffunction-sections -fdata-sections
EE_LDFLAGS = -Wl,--gc-sections

all: $(EE_BIN)
	$(EE_STRIP) $(EE_BIN)

.PHONY: all test
test:
	cc -std=c11 -Wall -Wextra -Werror -O2 usb.c test_usb.c -o test_usb
	./test_usb
	cc -std=c11 -Wall -Wextra -Werror -O2 -idirafter $(PS2SDK)/ee/include job.c scan.c test.c -o test
	./test /card.mcd
	cc -std=c11 -Wall -Wextra -Werror -O2 -idirafter $(PS2SDK)/ee/include usb.c job.c test_main.c -o test_main
	./test_main $(SHOW)

iop/slot2.irx: iop/card.c iop/packet.h wire.h iop/imports.lst iop/irx_imports.h
	$(MAKE) -C iop

slot2_irx.c: iop/slot2.irx
	bin2c $< $@ slot2_irx

%_irx.c: $(PS2SDK)/iop/irx/%.irx
	bin2c $< $@ $*_irx

main.o: input.h
main.o usb.o: usb.h job.h wire.h
main.o job.o: job.h
job.o scan.o: crc.h
main.o device.o check.o scan.o: device.h wire.h
check.o scan.o: scan.h

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
