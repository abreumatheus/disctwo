// Direct PS1 frames. SIO2 transfer timings follow PS2SDK mcman/src/mcsio2.c.
// No memory card filesystem driver, directory lookup or bad-frame remapping.
#include "irx_imports.h"
#include "packet.h"

IRX_ID("dtcard", 1, 0);
static Message rpc __attribute__((aligned(16)));
static SifRpcDataQueue_t queue;
static SifRpcServerData_t server;

static int transfer(Message *m, int writing) {
#ifdef READ_ONLY
    writing = 0;
#endif
    byte tx[140] = {0}, rx[140] = {0};
    sio2_transfer_data_t td;
    memset(&td, 0, sizeof(td));
    for (int i = 0; i < 4; ++i) {
        td.port_ctrl1[i] = 0xffc00505;
        td.port_ctrl2[i] = 0x000201f4;
    }
    // SIO2 device 3 is the second physical card connector.
    td.regdata[0] = (writing ? 0x02288a40 : 0x02308c40) | 3;
    td.in_size = td.out_size = writing ? 138 : 140;
    td.in = tx;
    td.out = rx;
    tx[0] = 0x81;
    tx[1] = writing ? 0x57 : 0x52;
    tx[4] = m->frame >> 8;
    tx[5] = m->frame;
    if (writing) {
        memcpy(tx + 6, m->data, FRAME_BYTES);
        tx[134] = checksum(tx + 4, 130);
    }
    sio2_mc_transfer_init2();
    sio2_transfer(&td);
    sio2_transfer_reset();
    DelayThread(writing ? 20000 : 10000);
    m->status = td.stat6c;
    m->response = ((unsigned)rx[1] << 24) | (rx[2] << 16) | (rx[3] << 8) | rx[td.out_size - 1];
    if ((td.stat6c & 0xf000) != 0x1000 || !valid_reply(rx, m->frame, writing)) return -1;
    if (!writing) memcpy(m->data, rx + 10, FRAME_BYTES);
    return 0;
}

static void *dispatch(int cmd, void *data, int size) {
    Message *m = data;
    m->result = -2;
    if (size != sizeof(*m) || (unsigned)m->frame >= FRAMES) return m;
#ifdef READ_ONLY
    if (cmd != READ_FRAME) return m;
#endif
    if (cmd == READ_FRAME || cmd == WRITE_FRAME) {
        // Retry reads only. A missed write acknowledgment needs a readback.
        int tries = cmd == READ_FRAME ? 4 : 1;
        do {
            m->result = transfer(m, cmd == WRITE_FRAME);
        } while (m->result && --tries);
    }
    return m;
}

static void serve(void *arg) {
    (void)arg;
    sceSifInitRpc(0);
    sceSifSetRpcQueue(&queue, GetThreadId());
    sceSifRegisterRpc(&server, CARD_RPC, dispatch, &rpc, NULL, NULL, &queue);
    sceSifRpcLoop(&queue);
}

int _start(int argc, char **argv) {
    (void)argc;
    (void)argv;
    iop_thread_t t = {.attr = TH_C, .thread = serve, .priority = 40, .stacksize = 4096};
    int id = CreateThread(&t);
    if (id < 0 || StartThread(id, NULL) < 0) return MODULE_NO_RESIDENT_END;
    return MODULE_RESIDENT_END;
}
