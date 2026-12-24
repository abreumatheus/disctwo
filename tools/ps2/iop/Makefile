IOP_BIN = slot2.irx
IOP_OBJS = card.o imports.o
IOP_CFLAGS = -Werror
ifeq ($(CHECK),1)
IOP_CFLAGS += -DREAD_ONLY
endif
all: $(IOP_BIN)
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.iopglobal
