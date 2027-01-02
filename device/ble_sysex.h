/* SPDX-License-Identifier: MPL-2.0 */
/* The app's SysEx over the computer's Bluetooth MIDI link (fm1.toml ble_sysex = true: FM1B_BLE_SYSEX, with ble_stack =
 * "own" and the app's APP_SYSEX): a phone's or a computer's app talks to the app's app_sysex without a cable. Only the
 * app's: the updater, the logs and the key remote stay on USB (the whole remote over Bluetooth, for test builds:
 * ble_remote.h). RAM: one frame (BS_MAX bytes).
 *
 * In: bs_pkt gets the link's packets in the radio's interrupt (bt_own.c ble_app_midi_in), before the MIDI queue, which
 * holds 64: a write of 244 bytes is 80 packets at once. One frame at a time: one that begins while another waits for
 * the main loop, one longer than BS_MAX, and one with a status byte inside are dropped (the sender asks again).
 * main_fm1.c hands a whole frame to app_sysex, bs.route set meanwhile.
 * Out: plat_sysex_send then leaves the frame where the app built it, and the radio reads it from there at the link's
 * rate (bt_own_stream.h), so a long answer needs no ring and makes no wait. A frame once begun is not mixed with notes
 * or the app's stream; what is queued goes first between frames. Until it is out the main loop takes no SysEx from
 * any link, since the app would build its next answer in the same buffer: BS_OUT_MS at most, then it is given up (the
 * link cannot, or the computer stopped listening), as it is when the link goes.
 * Tests: tests/ble_sysex_test.c; on the stack, tests/bt/ble_stack_test.c -DBLE_SYSEX_TEST */
#ifndef BS_MAX
#define BS_MAX 240u                       /* a frame's bytes between F0 and F7 */
#endif
#define BS_OUT_MS 1000u
#ifndef APP_BLE_SYSEX_AT
#define APP_BLE_SYSEX_AT                  /* app.h: where the frame's buffer goes, an attribute (plat.h) */
#endif
#ifndef RING_PUBLISH
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#endif
static struct {
    const uint8_t *volatile tx;           /* the answer going out, what is left of it in the app's buffer (F0 .. F7) */
    volatile int32_t tn;                  /* ... its bytes; 0 or less: none */
    uint32_t t0;                          /* when it began */
    volatile uint32_t ready;              /* bs_b holds a whole frame for the main loop: its bytes */
    uint32_t n;                           /* 0: not inside a frame, or one dropped; else 1 + its bytes so far (the interrupt's) */
    volatile uint8_t here;                /* the link the last whole frame came over hasn't gone */
#ifdef APP_BLE_SYSEX_LEFT
    uint8_t left;                         /* inside a frame left to the MIDI input (the interrupt's) */
#endif
    uint8_t route;                        /* what the app sends now is the link's (the main loop's) */
} bs;
static uint8_t bs_b[BS_MAX] APP_BLE_SYSEX_AT;   /* the frame (the first core's alone: the radio's interrupt, the main loop) */
/* ---- the radio's interrupt */
static int bs_pkt(uint32_t pkt)           /* a USB-MIDI packet from the computer: 1 taken (SysEx), 0 the MIDI input's */
{
    if ((pkt & 12u) != 4u || (pkt >> 8 & 0xFFu) == 0xF6u)   /* (CIN 4..7; 5 also a tune request) */
        return 0;
#ifdef APP_BLE_SYSEX_LEFT                 /* (app.h) the frames the app takes from its MIDI input instead, told by their
                                           * first packet: short ones that may come several at once */
    if ((pkt >> 8 & 0xFFu) == 0xF0u)
        bs.left = APP_BLE_SYSEX_LEFT(pkt);
    if (bs.left)
        return 0;
#endif
    for (uint32_t i = 0; i < 3u; i++) {
        const uint32_t b = (pkt >>= 8) & 0xFFu;
        if (b == 0xF0u) {
            bs.n = !bs.ready;
        } else if (b == 0xF7u) {
            if (bs.n > 1u) {
                bs.here = 1;
                RING_PUBLISH();
                bs.ready = bs.n - 1u;
            }
            bs.n = 0;
            break;
        } else if (bs.n && bs.n <= BS_MAX && b < 0x80u) {
            bs_b[bs.n++ - 1u] = (uint8_t)b;
        } else {
            bs.n = 0;
        }
    }
    return 1;
}
static int bs_mid(void)                   /* an answer begun: nothing else goes before its F7 (an F0 is only a frame's first byte,
                                           * so what is left begins with one until the first packet went) */
{
    return bs.tn > 0 && *bs.tx != 0xF0u;
}
static int bs_peek(uint32_t *pkt)         /* the answer's next packet: 0 none */
{
    const uint8_t *p = bs.tx;
    const int32_t n = bs.tn;
    uint32_t v = 0;
    if (n <= 0)
        return 0;
    for (int32_t i = n > 3 ? 3 : n; i--;)
        v = v << 8 | p[i];
    *pkt = v << 8 | (n > 3 ? 4u : 4u + (uint32_t)n);
    return 1;
}
static void bs_pop(void)
{
    bs.tx += 3;
    bs.tn -= 3;
}
static void bs_gone(void)                 /* no computer linked */
{
    bs.here = 0;
    bs.n = 0;
    bs.tn = 0;
}
/* ---- the main loop */
static int bs_busy(uint32_t now)          /* an answer is going out (the app's buffer is being read) */
{
    if (now - bs.t0 > BS_OUT_MS)
        bs.tn = 0;
    return bs.tn > 0;
}
static int bs_frame(const uint8_t **p, uint32_t *n)   /* the frame waiting (its bytes between F0 and F7) */
{
    if (!bs.ready)
        return 0;
    *p = bs_b;
    *n = bs.ready;
    if (!bs.here)
        bs.ready = 0;
    return bs.ready != 0;
}
static void bs_done(void) { RING_PUBLISH(); bs.ready = 0; }
static int bs_out(const uint8_t *p, uint32_t n, uint32_t now)   /* the app's answer, F0 .. F7: 0 going, -1 not */
{
    if (bs.tn > 0 || !n)
        return -1;
    bs.tx = p;
    bs.t0 = now;
    RING_PUBLISH();
    bs.tn = (int32_t)n;
    if (bs.here)
        return 0;
    bs.tn = 0;                            /* (the link that asked went, perhaps just now) */
    return -1;
}
