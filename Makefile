# Run through ./build.sh, which supplies the compiler container.
CROSS = mipsel-linux-gnu-
CC = $(CROSS)gcc
B ?= build/bench
MP3 ?= build/clip.mp3
FLAC ?= build/clip.flac
CFLAGS = -march=mips1 -mtune=r3000 -mabi=32 -msoft-float -mno-abicalls -fno-pic -G0 -mno-check-zero-division \
  -ffreestanding -fno-builtin -nostdinc -isystem src/ps1/libc -isystem $(shell $(CC) -print-file-name=include) -fno-stack-protector -fno-asynchronous-unwind-tables -fno-strict-aliasing -fwrapv -w -O2 -ffunction-sections -fdata-sections $(DEFS) \
  $(if $(filter-out build/clip.%,$(MP3) $(FLAC)),-DOWN_CLIPS)
OBJ = $(addprefix $(B)/,crt0.o rt.o main.o dr_flac.o clips.o gmp3.o gmp3_asm.o gmp3_tab.o gflac.o gflac_asm.o out_asm.o)
VPATH = src/ps1 src/mp3 src/flac src/spu src/art bench
HDR = $(wildcard src/*/*.h src/*/*.inc bench/*.h)
INC = -Isrc/ps1 -Isrc/mp3 -Isrc/flac -Isrc/spu -Isrc/art -Ivendor
all: build/sim $(B)/bench.exe
build/sim: tools/sim.c ; gcc -O2 -w -o $@ $<
$(B)/%.o: %.c Makefile $(HDR) | $(B) ; $(CC) $(CFLAGS) $(INC) -c -o $@ $<
$(B)/%.o: %.S $(HDR) | $(B) ; $(CC) $(CFLAGS) $(INC) $(CLIPDEF) -c -o $@ $<
$(B)/clips.o: CLIPDEF = -DMP3FILE=\"$(MP3)\" -DFLACFILE=\"$(FLAC)\"
$(B)/clips.o: $(MP3) $(FLAC)
$(B)/bench.exe: $(OBJ) src/ps1/ps1.ld ; $(CROSS)ld --gc-sections -T src/ps1/ps1.ld -o $(B)/bench.elf $(OBJ) && $(CROSS)nm -n $(B)/bench.elf | sed 's/^ffffffff//' > $(B)/syms && $(CROSS)objcopy -O binary $(B)/bench.elf $(B)/bench.bin && python3 tools/mkexe.py $(B)/bench.bin $@ 0x$$(grep ' _start$$' $(B)/syms | cut -d' ' -f1)
$(B): ; mkdir -p $@

# The player: C++ on PSYQo, which the container has in /opt/nugget, plus the decoders from above.
# -Os for the C++, so that all of it fits a 64 KiB memory card; the decoders keep -O2.
PSYQO = /opt/nugget
PFLAGS = -march=mips1 -mtune=r3000 -mabi=32 -EL -fno-pic -mno-shared -mno-abicalls -mfp32 -mno-llsc -mno-gpopt -fno-stack-protector -ffreestanding -fno-builtin -fomit-frame-pointer \
  -fno-strict-aliasing -ffunction-sections -fdata-sections -fno-exceptions -fno-rtti -std=c++20 -Os -mno-check-zero-division -Wall -Wno-attributes -Wno-volatile -Wno-narrowing \
  -isystem $(PSYQO) -isystem $(PSYQO)/third_party/EASTL/include -isystem $(PSYQO)/third_party/EABase/include/Common
# LITE=1 leaves out cover art, to fit a memory card of 64 KiB: build/disctwo-lite.exe
V = $(if $(LITE),-lite)
P = build/player$(V)
POBJ = $(addprefix $(P)/,main.o player.o stream.o sound.o drive.o catalog.o print.o $(if $(LITE),,cover.o art.o visual.o) gmp3.o gmp3_asm.o gmp3_tab.o gflac.o gflac_asm.o out_asm.o)
player: build/disctwo$(V).cue build/disctwo$(V)-pal.cue
LICENCES = LICENSE vendor/LICENSE.nugget $(addprefix $(PSYQO)/third_party/EASTL/,LICENSE 3RDPARTYLICENSES.TXT)
build/LICENSE.TXT: $(LICENCES) Makefile | $(P) ; cat $(LICENCES) > $@
# One disc for PAL consoles, one for all others
build/disctwo$(V).cue: LIC = vendor/licensej.dat
build/disctwo$(V)-pal.cue: LIC = vendor/licensee.dat
build/disctwo$(V).cue build/disctwo$(V)-pal.cue: build/disctwo$(V).exe tools/mkboot.py build/LICENSE.TXT vendor/licensee.dat vendor/licensej.dat ; python3 tools/mkboot.py $< build/LICENSE.TXT $(basename $@) $(LIC)
$(P)/%.o: src/player/%.cpp Makefile $(HDR) $(wildcard src/player/*.hh) | $(P) ; $(CROSS)g++ $(PFLAGS) $(if $(LITE),-DLITE) $(INC) -c -o $@ $<
$(P)/%.o: %.c Makefile $(HDR) | $(P) ; $(CC) $(patsubst -msoft-float,-mfp32,$(CFLAGS)) $(INC) -c -o $@ $<
$(P)/%.o: %.S Makefile $(HDR) | $(P) ; $(CC) $(patsubst -msoft-float,-mfp32,$(CFLAGS)) $(INC) -c -o $@ $<
$(P)/visual.o: PFLAGS += -O2
build/disctwo$(V).exe: $(POBJ) ; $(CROSS)g++ $(PFLAGS) -nostdlib -static -T $(PSYQO)/nooverlay.ld -T $(PSYQO)/ps-exe.ld -Wl,--gc-sections -Wl,--oformat=elf32-tradlittlemips -Wl,-Map=$(P)/map -o $(P)/disctwo.elf $^ $(PSYQO)/psyqo/libpsyqo.a && $(CROSS)objcopy -O binary $(P)/disctwo.elf $@
$(P): ; mkdir -p $@
test-unlock: | $(P)
	g++ -std=c++20 -Wall -Wextra -Werror tests/drive-unlock.cpp -o build/test-unlock
	build/test-unlock
# The cover decoder for the PC, with checks for bad memory accesses
build/art-test: tests/art.c src/art/art.c src/art/art.h | $(P)
	gcc -O1 -g -fwrapv -Isrc/art -Isrc/ps1 -static-libasan -static-libubsan -fsanitize=address,undefined -fno-sanitize=shift -fno-sanitize-recover=undefined -o $@ tests/art.c src/art/art.c
.PHONY: all player test-unlock
