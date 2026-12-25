#include "job.h"
#include "crc.h"
#include <string.h>

static byte original[CARD_BYTES] __attribute__((aligned(64)));
static byte target[CARD_BYTES] __attribute__((aligned(64)));
static byte check[CARD_BYTES] __attribute__((aligned(64)));
static Result result;

static Result stop(const char *message) {
    result.message = message;
    return result;
}

static int scan(const char *stage, byte *dst, const byte *expected) {
    for (int i = 0; i < FRAMES; ++i) {
        progress(stage, i);
        result.frame = i;
        if (read_frame(i, dst + i * FRAME_BYTES)) return -1;
        if (expected && memcmp(dst + i * FRAME_BYTES, expected + i * FRAME_BYTES, FRAME_BYTES))
            return 1;
    }
    progress(stage, FRAMES);
    result.frame = -1;
    return 0;
}

const char *inspect_image(unsigned *crc) {
    if (load_image(target)) return "Cannot load the file.";
    if (target[0] != 'M' || target[1] != 'C') return "Not a raw memory card image (no MC signature).";
    byte sum = 0;
    for (int i = 0; i < FRAME_BYTES; ++i) sum ^= target[i];
    if (sum) return "Card header checksum failed in this file.";
    if (crc) *crc = crc32(target);
    return NULL;
}

// Some 64 KiB clones alias both halves. Even a real card may have identical
// halves, so check the opposite frame after the first actual change. Restore
// that frame and stop if the write affected both addresses. An image with
// identical halves (the lite player, or a backup of a clone) needs no check:
// it reads back complete either way.
static const char *check_capacity(int i) {
    int other = i ^ (FRAMES / 2);
    byte buf[FRAME_BYTES];
    const byte *before = original + i * FRAME_BYTES;
    if (read_frame(other, buf)) return "Cannot check card capacity.";
    if (!memcmp(buf, before, FRAME_BYTES)) return NULL;
    if (memcmp(buf, target + i * FRAME_BYTES, FRAME_BYTES))
        return "Unexpected change in opposite half. Stopped.";
    // A missed write acknowledgement is possible. Verify against the entire
    // original card before clearing the failed-frame warning on the result screen.
    write_frame(i, before);
    if (scan("Checking undo against backup", check, original))
        return "Mirrored card. Could not verify undo.";
    return "64 KiB mirror. Undo verified. Image not installed.";
}

Result run_job(enum Mode mode) {
    result = (Result){.frame = -1};
    if (mode != BACKUP) {
        const char *problem = inspect_image(NULL);
        if (problem) return stop(problem);
    }
    if (mode == COMPARE) {
        int r = scan("Comparing", check, target);
        result.different = r > 0;
        if (r) return stop(r < 0 ? "Card read failed." : "Card differs from the file.");
        result.verified = 1;
        return stop("Match. All 1024 frames verified.");
    }

    if (scan("Reading slot 2", original, NULL))
        return stop("No readable PS1 card in slot 2.");
    if (scan("Checking second read", check, original))
        return stop("Unstable card or read error. Try again.");
    result.crc = crc32(original);
    result.same_halves = !memcmp(original, original + CARD_BYTES / 2, CARD_BYTES / 2);
    progress("Saving USB backup", 0);
    if (save_new(original) || load_backup(check) || memcmp(original, check, CARD_BYTES))
        return stop("USB backup failed. Check space and USB drive.");
    result.verified = 1;
    if (mode == BACKUP) return stop("Backup verified. No card writes.");
    if (!memcmp(original, target, CARD_BYTES)) return stop("Already matches. No card writes.");
    if (!confirm(result.crc, crc32(target))) return stop("Cancelled. Backup kept.");

    // Refuse a card or USB swap while the confirmation screen was up.
    if (load_backup(check) || memcmp(check, original, CARD_BYTES) ||
        load_image(check) || memcmp(check, target, CARD_BYTES))
        return stop("USB files changed or unreadable.");
    if (scan("Rechecking slot 2", check, original))
        return stop("Card changed or unreadable. Start again.");

    int unsure = result.same_halves && memcmp(target, target + CARD_BYTES / 2, CARD_BYTES / 2);
    // Change data first, then directory, and the card header last.
    for (int i = FRAMES - 1; i >= 0; --i) {
        progress("Writing slot 2", FRAMES - 1 - i);
        const byte *data = target + i * FRAME_BYTES;
        if (!memcmp(data, original + i * FRAME_BYTES, FRAME_BYTES)) continue;
        result.frame = i;
        result.wrote = 1;
        int failed = write_frame(i, data);
        byte buf[FRAME_BYTES];
        if (read_frame(i, buf) || memcmp(buf, data, FRAME_BYTES))
            return stop(failed ? "Write failed. Keep your USB backup." : "Write readback failed.");
        if (unsure) {
            const char *error = check_capacity(i);
            if (error) return stop(error);
            unsure = 0;
        }
    }
    if (scan("Verifying slot 2", check, target))
        return stop("Final verification failed. Keep the backup.");
    return stop("Done. All 1024 frames verified.");
}
