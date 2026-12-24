#pragma once
#include <libpad.h>

// The PS2SDK pad sample accepts both states. A digital pad can report
// FINDCTP1. Reject short or invalid reports before interpreting button bits.
static unsigned poll_pad(int state, struct padButtonStatus *pad, int *valid) {
    *valid = (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) &&
             padRead(0, 0, pad) >= 4 && !pad->ok;
    return *valid ? pad->btns ^ 0xffffu : 0;
}
