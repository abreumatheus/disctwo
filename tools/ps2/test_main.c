// Press the buttons of the real CARD2 menu, with a simulated card and USB drive.
// Usage: test_main [show]   show prints every screen a button was pressed on.
#include "job.h"
#include "device.h"
#undef LOAD
#define LOAD(name)
#define main card2
#include "main.c"
#undef main
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The drive: a full path, a byte that fills the image, and its size.
typedef struct { char path[300]; int fill, size, folder; } File;
static File files[700];
static byte saved[CARD_BYTES], card[CARD_BYTES], expected[CARD_BYTES];
static int file_count, writes, show;
static struct { int file, pos; char dir[300]; } handles[8];
int timed_out;

static void add(const char *path, int fill, int size) {
    File *f = &files[file_count++];
    snprintf(f->path, sizeof f->path, USB "%s", path);
    f->fill = fill; f->size = size; f->folder = size < 0;
}
static void contents(int fill, byte *dst) {
    for (int i = 0; i < CARD_BYTES; ++i) dst[i] = (byte)(fill + (i >> 7));
    memset(dst, 0, FRAME_BYTES);
    dst[0] = 'M'; dst[1] = 'C'; dst[127] = 'M' ^ 'C';
}
static void old_card(byte *dst) {  // both halves the same, like a 64 KB card
    contents(200, dst);
    memcpy(dst + CARD_BYTES / 2, dst, CARD_BYTES / 2);
}
static int find(const char *path) {
    for (int i = 0; i < file_count; ++i) if (!strcmp(files[i].path, path)) return i;
    return -1;
}
static int handle(void) {
    static int next;
    return next = (next + 1) % 8;
}

int fileXioDopen(const char *path) {
    int at = find(path), root = !strcmp(path, USB);
    if (!root && (at < 0 || !files[at].folder)) return -2;
    int fd = handle();
    handles[fd].file = 0;
    snprintf(handles[fd].dir, sizeof handles[fd].dir, "%s%s", path, root ? "" : "/");
    return fd;
}
int fileXioDread(int fd, iox_dirent_t *item) {
    size_t n = strlen(handles[fd].dir);
    while (handles[fd].file < file_count) {
        File *f = &files[handles[fd].file++];
        if (strncmp(f->path, handles[fd].dir, n) || strchr(f->path + n, '/')) continue;
        snprintf(item->name, sizeof item->name, "%s", f->path + n);
        item->stat.mode = f->folder ? 0x1000 : 0x2000;
        return 1;
    }
    return 0;
}
int fileXioDclose(int fd) { (void)fd; return 0; }
int fileXioMkdir(const char *path, int mode) { (void)mode; add(path + strlen(USB), 0, -1); return 0; }
int fileXioOpen(const char *path, int flags, ...) {
    int at = find(path);
    if (at < 0 && flags & FIO_O_CREAT) { add(path + strlen(USB), -1, 0); at = file_count - 1; }
    if (at < 0) return -2;
    int fd = handle();
    handles[fd].file = at;
    return fd;
}
int fileXioLseek(int fd, int offset, int whence) {
    return handles[fd].pos = whence == FIO_SEEK_END ? files[handles[fd].file].size : offset;
}
int fileXioRead(int fd, void *dst, int size) {
    static byte data[CARD_BYTES];
    File *f = &files[handles[fd].file];
    if (f->fill >= 0) contents(f->fill, data);
    memcpy(dst, (f->fill < 0 ? saved : data) + handles[fd].pos, size);
    handles[fd].pos += size;
    return size;
}
int fileXioWrite(int fd, const void *src, int size) {
    memcpy(saved + handles[fd].pos, src, size);
    files[handles[fd].file].size = handles[fd].pos += size;
    return size;
}
int fileXioClose(int fd) { return fd; }
int usleep(unsigned us) { (void)us; return 0; }

int read_frame(int frame, byte *dst) { memcpy(dst, card + frame * FRAME_BYTES, FRAME_BYTES); return 0; }
int write_frame(int frame, const byte *src) {
    ++writes;
    memcpy(card + frame * FRAME_BYTES, src, FRAME_BYTES);
    return 0;
}

static char tv[28][81];
void line(int y, unsigned color, const char *fmt, ...) {
    (void)color;
    va_list args;
    assert(y >= 0 && y < 28);
    va_start(args, fmt);
    int n = vsnprintf(tv[y], 74, fmt, args);
    va_end(args);
    assert(n < 74);  // or the end of the text is lost on the TV
}
void screen(const char *title) { memset(tv, 0, sizeof tv); line(6, 0, "%s", title); }
void halt(const char *reason) { fprintf(stderr, "%s\n", reason); abort(); }
void init_card(void) {}
void show_error(int frame) { (void)frame; }
void progress(const char *stage, int done) { (void)stage; (void)done; }
int fileXioInit(void) { return 0; }
int padInit(int mode) { (void)mode; return 0; }
int padPortOpen(int port, int slot, void *area) { (void)port; (void)slot; (void)area; return 1; }
int padGetState(int port, int slot) { (void)port; (void)slot; return PAD_STATE_STABLE; }

static int see(const char *text) {
    for (int y = 0; y < 28; ++y) if (strstr(tv[y], text)) return 1;
    return 0;
}

// Each step: the text that must be on screen, then the buttons and for how many reads.
enum { CHORD = PAD_L1 | PAD_R1 | PAD_START };
static const struct { const char *text; unsigned keys; int reads, writes; } steps[] = {
    {"No file chosen yet", PAD_SQUARE, 3, 0},      // does nothing without a file
    {"No file chosen yet", PAD_START, 3, 0},
    {"> DT900/", PAD_DOWN, 3, 0},                  // folders first, then names in any case
    {"> many/", PAD_DOWN, 3, 0},
    {"> tonyhax/", PAD_DOWN, 3, 0},
    {"> a.mcr", PAD_DOWN, 3, 0},
    {"> B.MCD", PAD_DOWN, 3, 0},
    {"> small.mcd", PAD_DOWN, 3, 0},               // back to the top
    {"> DT900/", PAD_UP, 3, 0},
    {"> small.mcd", PAD_CROSS, 3, 0},
    {"has 4096 bytes", PAD_SQUARE, 3, 0},          // wrong size: cannot be written
    {"has 4096 bytes", PAD_START, 3, 0},
    {"> DT900/", PAD_DOWN, 3, 0},
    {"> many/", PAD_CROSS, 40, 0},                 // held on purpose: must not open a file too
    {"1 of 512", PAD_RIGHT, 3, 0},
    {"13 of 512", PAD_DOWN, 45, 0},                // held: the first press and 6 repeats
    {"20 of 512", PAD_LEFT, 3, 0},
    {"8 of 512", PAD_LEFT, 3, 0},
    {"1 of 512", PAD_UP, 3, 0},
    {"512 of 512", PAD_RIGHT, 3, 0},
    {"512 of 512", PAD_CIRCLE, 3, 0},
    {"> DT900/", PAD_UP, 3, 0},
    {"> small.mcd", PAD_UP, 3, 0},
    {"> B.MCD", PAD_UP, 3, 0},
    {"> a.mcr", PAD_UP, 3, 0},
    {"> tonyhax/", PAD_CROSS, 3, 0},
    {"> empty/", PAD_CROSS, 3, 0},
    {"No .mcr or .mcd files", PAD_CROSS, 3, 0},
    {"No .mcr or .mcd files", PAD_CIRCLE, 3, 0},
    {"> empty/", PAD_DOWN, 3, 0},
    {"> tonyhax_scph-1001_v2.2_slot2.mcr", PAD_CROSS, 3, 0},
    {"Ready to write", PAD_CROSS, 3, 0},
    {"Both halves are the same", PAD_CIRCLE, 3, 0},
    {"Ready to write", PAD_TRIANGLE, 3, 0},
    {"Card differs from the file", PAD_CIRCLE, 3, 0},
    {"slot2.mcr", PAD_SQUARE, 3, 0},
    {"tonyhax/tonyhax_scph-1001_v2.2_slot2.mcr", PAD_CIRCLE, 3, 0},
    {"Cancelled", PAD_CIRCLE, 3, 0},
    {"Ready to write", PAD_SQUARE, 3, 0},
    {"Hold L1", CHORD, 60, 0},                     // let go too early
    {"Hold L1", CHORD, 110, 0},
    {"Done. All 1024 frames verified.", PAD_CIRCLE, 3, FRAMES - 1},
    {"Ready to write", PAD_TRIANGLE, 3, FRAMES - 1},
    {"Match. All 1024", PAD_CIRCLE, 3, FRAMES - 1},
    {"Ready to write", PAD_START, 3, FRAMES - 1},      // the picker opens where it was
    {"tonyhax/", PAD_CIRCLE, 3, FRAMES - 1},
    {"> DT000/", PAD_CIRCLE, 3, FRAMES - 1},           // leaving keeps the chosen file
    {"tonyhax_scph-1001_v2.2_slot2.mcr", PAD_SELECT, 3, FRAMES - 1},
};

unsigned char padRead(int port, int slot, struct padButtonStatus *pad) {
    static int step, reads;
    (void)port; (void)slot;
    memset(pad, 0, sizeof *pad);
    pad->mode = 0x41;
    pad->btns = 0xffff;
    if (++reads <= 4) return 4;                    // nothing pressed between steps
    if (step == sizeof steps / sizeof *steps) {
        assert(!memcmp(card, expected, CARD_BYTES));
        old_card(expected);
        assert(!memcmp(saved, expected, CARD_BYTES));  // the backup of the old card
        printf("Menu test passed: %d steps, from an empty menu to a written card.\n", step);
        exit(0);
    }
    if (reads == 5) {
        if (show) {
            printf("\n--- step %d\n", step);
            for (int y = 4; y < 28; ++y) printf("%s\n", tv[y]);
        }
        if (!see(steps[step].text) || writes < steps[step].writes) {
            for (int y = 4; y < 28; ++y) fprintf(stderr, "%s\n", tv[y]);
            fprintf(stderr, "Step %d: expected \"%s\", %d writes\n", step, steps[step].text, writes);
            abort();
        }
        if (!steps[step].writes) assert(!writes);
    }
    pad->btns = 0xffff ^ steps[step].keys;
    if (reads == 4 + steps[step].reads) reads = 0, ++step;
    return 4;
}

int main(int argc, char **argv) {
    (void)argv;
    show = argc > 1;
    add("small.mcd", 1, 4096);
    add("B.MCD", 2, CARD_BYTES);
    add("a.mcr", 3, CARD_BYTES);
    add("._a.mcr", 4, 4096);
    add("CARD2.ELF", 5, 900000);
    add("mcr", 5, 9);
    add("tonyhax", 0, -1);
    add("tonyhax/tonyhax_scph-1001_v2.2_slot2.mcr", 7, CARD_BYTES);
    add("tonyhax/README.md", 7, 100);
    add("tonyhax/empty", 0, -1);
    add("many", 0, -1);
    add("DT900", 0, -1);
    for (int i = 0; i < 600; ++i) {
        char name[32];
        snprintf(name, sizeof name, "many/%03d.mcr", i);
        add(name, 9, CARD_BYTES);
    }
    old_card(card);
    contents(7, expected);

    // A path that does not fit is refused and leaves the folder as it was.
    memset(entries[0].name, 'x', PATH_BYTES - 7);
    assert(open_entry(0) < 0 && !strcmp(folder, USB) && !image[0]);
    card2();
}
