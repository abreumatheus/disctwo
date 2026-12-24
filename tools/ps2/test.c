// Run the same backup and restore logic against simulated cards and USB errors.
#include "job.h"
#include "input.h"
#include "scan.h"
#include "crc.h"
#include "iop/packet.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static byte card[CARD_BYTES], old[CARD_BYTES], image[CARD_BYTES], backup[CARD_BYTES];
static int writes, reads, prompted, saved, mirror, last, loads;
static enum { OK, NO_CARD, UNSTABLE, CANCEL, USB_FULL, USB_BAD, SWAP_CARD, SWAP_FILE,
              NO_FILE, BAD_WRITE, LOST_ACK, VERIFY_FAIL, UNDO_FAIL } fault;

int read_frame(int frame, byte *dst) {
    if (fault == NO_CARD) return -1;
    if (mirror) frame %= FRAMES / 2;
    memcpy(dst, card + frame * FRAME_BYTES, FRAME_BYTES);
    if ((fault == UNSTABLE && reads == FRAMES + 8) ||
        (fault == VERIFY_FAIL && reads >= 3 * FRAMES && frame == 9 && writes > 1 && last == 0))
        dst[44] ^= 1;
    if (fault == UNDO_FAIL && writes == 2 && frame == 7) dst[0] ^= 1;
    ++reads;
    return 0;
}

int write_frame(int frame, const byte *src) {
    assert(prompted && saved && reads >= FRAMES * 3 && !memcmp(backup, old, CARD_BYTES));
    if (!mirror) assert(frame < last);
    last = frame;
    ++writes;
    if (fault == BAD_WRITE) return -1;
    if (mirror) frame %= FRAMES / 2;
    memcpy(card + frame * FRAME_BYTES, src, FRAME_BYTES);
    return fault == LOST_ACK ? -1 : 0;
}

int save_new(const byte *src) {
    assert(reads == 2 * FRAMES && !writes);
    if (fault == USB_FULL) return -1;
    memcpy(backup, src, CARD_BYTES);
    saved++;
    return 0;
}

int load_backup(byte *dst) {
    memcpy(dst, backup, CARD_BYTES);
    if (fault == USB_BAD) dst[67] ^= 1;
    return 0;
}

int load_image(byte *dst) {
    ++loads;
    if (fault == NO_FILE) return -1;
    memcpy(dst, image, CARD_BYTES);
    if (fault == SWAP_FILE && loads > 1) dst[2048] ^= 1;
    return 0;
}

int confirm(unsigned int original, unsigned int target) {
    assert(original != target && saved == 1 && !writes);
    prompted++;
    if (fault == SWAP_CARD) card[401] ^= 1;
    return fault != CANCEL;
}

void progress(const char *stage, int n) {
    (void)stage;
    assert(n >= 0 && n <= FRAMES);
}

static void reset(int issue) {
    fault = issue;
    writes = reads = prompted = saved = mirror = loads = 0;
    last = FRAMES;
    memcpy(card, old, CARD_BYTES);
}

static void packets(void) {
    byte rx[140] = {0};
    assert(!valid_reply(rx, 0, 0));
    rx[1] = 8; rx[2] = 0x5a; rx[3] = 0x5d; rx[6] = 0x5c; rx[7] = 0x5d;
    rx[8] = 3; rx[9] = 255; rx[138] = 252; rx[139] = 0x47;
    assert(valid_reply(rx, 1023, 0) && !valid_reply(rx, 511, 0));
    rx[1] = 0x28;
    assert(valid_reply(rx, 1023, 0));
    rx[1] = 0x04;
    assert(!valid_reply(rx, 1023, 0));
    rx[1] = 0;
    rx[40] ^= 1;
    assert(!valid_reply(rx, 1023, 0));
    rx[135] = 0x5c; rx[136] = 0x5d; rx[137] = 0x47;
    assert(valid_reply(rx, 0, 1));
    rx[137] = 0x4e;
    assert(!valid_reply(rx, 0, 1));
}

static int pad_length;
static struct padButtonStatus sample;

unsigned char padRead(int port, int slot, struct padButtonStatus *pad) {
    assert(port == 0 && slot == 0);
    *pad = sample;
    return pad_length;
}

static void controllers(void) {
    int valid;
    struct padButtonStatus pad;
    sample.mode = 0x41;
    sample.btns = 0xffff ^ PAD_CROSS;
    pad_length = 4;
    assert(poll_pad(PAD_STATE_FINDCTP1, &pad, &valid) == PAD_CROSS && valid);
    assert(!poll_pad(PAD_STATE_DISCONN, &pad, &valid) && !valid);
    pad_length = 3;
    assert(!poll_pad(PAD_STATE_FINDCTP1, &pad, &valid) && !valid);
    sample.mode = 0x73;
    sample.btns = 0xffff ^ PAD_TRIANGLE;
    pad_length = 32;
    assert(poll_pad(PAD_STATE_STABLE, &pad, &valid) == PAD_TRIANGLE && valid);
    sample.ok = 0xff;
    assert(!poll_pad(PAD_STATE_STABLE, &pad, &valid) && !valid);
    puts("Controller tests passed for digital, analog and invalid reports.");
}

int main(int argc, char **argv) {
    controllers();
    packets();
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(image, 1, CARD_BYTES, f) == CARD_BYTES && fgetc(f) == EOF);
    fclose(f);
    const unsigned disctwo = crc32(image);
    image[CARD_BYTES / 2] ^= 1;  // the lite image has identical halves, but these tests need different ones
    for (int i = 0; i < CARD_BYTES; ++i) old[i] = (byte)(i + (i >> 8) + 1);
    old[0] = 'M'; old[1] = 'C';
    old[127] = checksum(old, 127);
    reset(OK);
    memcpy(card, image, CARD_BYTES);
    Scan report = scan_card();
    assert(report.status == SCAN_OK && report.crc == crc32(image) && report.mc_header);
    assert(!report.same_halves && reads == 2 * FRAMES && !writes && !saved && !loads);
    reset(OK);
    memcpy(card, image + CARD_BYTES/2, CARD_BYTES/2);
    mirror = 1;
    report = scan_card();
    assert(report.status == SCAN_OK && report.same_halves && !writes);
    reset(UNSTABLE);
    report = scan_card();
    assert(report.status == UNSTABLE_DATA && report.frame == 8 && !writes);
    reset(NO_CARD);
    report = scan_card();
    assert(report.status == READ_ERROR && report.frame == 0 && !writes);
    puts("Read-only scan passed: original, mirrored, unstable and absent cards.");
    reset(OK);
    Result r = run_job(BACKUP);
    assert(r.verified && !writes && !prompted && !memcmp(backup, old, CARD_BYTES));
    for (int issue = NO_CARD; issue <= NO_FILE; ++issue) {
        reset(issue);
        r = run_job(RESTORE);
        assert(!writes && !r.wrote && (issue == SWAP_CARD || !memcmp(card, old, CARD_BYTES)));
    }
    reset(OK);
    unsigned crc;
    assert(!inspect_image(&crc) && crc == crc32(image) && !reads && !writes);
    image[0] ^= 1;
    assert(strstr(inspect_image(NULL), "signature") && !reads && !writes);
    image[0] ^= 1;
    image[127] ^= 1;
    assert(strstr(run_job(COMPARE).message, "checksum") && !reads && !writes);
    assert(!run_job(RESTORE).verified && !reads && !writes);
    image[127] ^= 1;
    reset(OK);
    memcpy(card, image, CARD_BYTES);
    card[512 * FRAME_BYTES] ^= 1;
    r = run_job(COMPARE);
    assert(r.different && r.frame == 512 && !writes);
    reset(NO_CARD);
    r = run_job(COMPARE);
    assert(!r.different && !r.verified && !writes);
    reset(BAD_WRITE);
    r = run_job(RESTORE);
    assert(writes == 1 && r.frame >= 0 && !memcmp(card, old, CARD_BYTES));
    reset(VERIFY_FAIL);
    r = run_job(RESTORE);
    assert(r.frame == 9 && r.wrote);
    reset(OK);
    mirror = 1;
    memcpy(old + CARD_BYTES / 2, old, CARD_BYTES / 2);
    memcpy(card, old, CARD_BYTES);
    r = run_job(RESTORE);
    assert(writes == 2 && !memcmp(card, old, CARD_BYTES));
    assert(r.frame == -1 && reads >= 4 * FRAMES && strstr(r.message, "Undo verified"));
    byte full[CARD_BYTES];  // the same card can hold an image with identical halves
    memcpy(full, image, CARD_BYTES);
    memcpy(image + CARD_BYTES / 2, image, CARD_BYTES / 2);
    reset(OK);
    mirror = 1;
    r = run_job(RESTORE);
    assert(r.wrote && r.frame == -1 && strstr(r.message, "Done") && !memcmp(card, image, CARD_BYTES / 2));
    assert(run_job(COMPARE).verified);
    memcpy(image, full, CARD_BYTES);
    reset(UNDO_FAIL);
    mirror = 1;
    r = run_job(RESTORE);
    assert(writes == 2 && r.frame == 7 && strstr(r.message, "Could not verify undo"));
    reset(LOST_ACK);  // full card with identical halves
    r = run_job(RESTORE);
    assert(r.wrote && r.frame == -1 && !memcmp(card, image, CARD_BYTES));
    assert(run_job(COMPARE).verified);
    writes = prompted = reads = saved = 0;
    assert(!run_job(RESTORE).wrote && !prompted && !writes);
    byte temp[CARD_BYTES];
    memcpy(temp, image, CARD_BYTES);
    memcpy(image, old, CARD_BYTES);
    memcpy(old, temp, CARD_BYTES);
    reset(OK);
    r = run_job(RESTORE);
    assert(r.wrote && r.frame == -1 && !memcmp(card, image, CARD_BYTES));
    printf("Verified backup, restore and recovery. Disctwo CRC32 %08X\n", disctwo);
}
