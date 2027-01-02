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
#ifndef RING_PUBLISH
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#endif
static struct {
    const uint8_t *volatile tx;           /* the answer going out, in the app's buffer: F0 .. F7 */
    volatile uint16_t tn, ta;             /* its length (0: none), the bytes of it sent */
    volatile uint8_t ready;               /* b holds a whole frame for the main loop */
    volatile uint8_t link;                /* the computer's links so far, a count: a frame or an answer of one that
                                           * went is dropped */
    uint8_t from;                         /* the link the frame in b came over */
    uint8_t on;                           /* inside a frame (the interrupt's) */
#ifdef APP_BLE_SYSEX_LEFT
    uint8_t left;                         /* ... one left to the MIDI input */
#endif
    uint8_t route;                        /* what the app sends now is the link's (the main loop's) */
    uint16_t n;
    uint32_t t0;
    uint8_t b[BS_MAX];
} bs;
/* ---- the radio's interrupt */
static int bs_pkt(uint32_t pkt)           /* a USB-MIDI packet from the computer: 1 taken (SysEx), 0 the MIDI input's */
{
    const uint32_t cin = pkt & 15u, k = cin == 4u ? 3u : cin - 4u;
    if (cin < 4u || cin > 7u || (cin == 5u && (pkt >> 8 & 0xFFu) != 0xF7u))   /* (CIN 5: also a one-byte message) */
        return 0;
#ifdef APP_BLE_SYSEX_LEFT                 /* (app.h) the frames the app takes from its MIDI input instead, told by their
                                           * first packet: short ones that may come several at once */
    if ((pkt >> 8 & 0xFFu) == 0xF0u)
        bs.left = APP_BLE_SYSEX_LEFT(pkt);
    if (bs.left)
        return 0;
#endif
    for (uint32_t i = 0; i < k; i++) {
        const uint8_t b = (uint8_t)(pkt >> (8u + 8u * i));
        if (b == 0xF0u) {
            bs.on = !bs.ready;
            if (bs.on)
                bs.n = 0;
        } else if (b == 0xF7u) {
            if (bs.on && bs.n) {
                bs.from = bs.link;
                RING_PUBLISH();
                bs.ready = 1;
            }
            bs.on = 0;
        } else if (bs.on) {
            if (b & 0x80u || bs.n >= BS_MAX)
                bs.on = 0;
            else
                bs.b[bs.n++] = b;
        }
    }
    return 1;
}
static int bs_mid(void) { return bs.tn && bs.ta; }   /* an answer begun: nothing else goes before its F7 */
static int bs_peek(uint32_t *pkt)         /* the answer's next packet: 0 none */
{
    const uint32_t n = (uint32_t)bs.tn - bs.ta;
    const uint8_t *p = bs.tx + bs.ta;
    uint32_t v = n > 3u ? 4u : 4u + n;
    if (!bs.tn)
        return 0;
    for (uint32_t i = 0; i < n && i < 3u; i++)
        v |= (uint32_t)p[i] << (8u + 8u * i);
    *pkt = v;
    return 1;
}
static void bs_pop(void)
{
    const uint32_t at = bs.ta + 3u;
    if (at >= bs.tn)
        bs.tn = 0;
    else
        bs.ta = (uint16_t)at;
}
static void bs_gone(void)                 /* no computer linked */
{
    bs.link++;
    bs.on = 0;
    bs.tn = 0;
}
/* ---- the main loop */
static int bs_busy(uint32_t now)          /* an answer is going out (the app's buffer is being read) */
{
    if (bs.tn && now - bs.t0 > BS_OUT_MS)
        bs.tn = 0;
    return bs.tn != 0;
}
static int bs_frame(const uint8_t **p, uint32_t *n)   /* the frame waiting (its bytes between F0 and F7) */
{
    if (!bs.ready)
        return 0;
    if (bs.from != bs.link) {
        bs.ready = 0;
        return 0;
    }
    *p = bs.b;
    *n = bs.n;
    return 1;
}
static void bs_done(void) { RING_PUBLISH(); bs.ready = 0; }
static int bs_out(const uint8_t *p, uint32_t n, uint32_t now)   /* the app's answer, F0 .. F7: 0 going, -1 not */
{
    if (bs.tn || !n || n > 0xFFFFu)
        return -1;
    bs.tx = p;
    bs.ta = 0;
    bs.t0 = now;
    RING_PUBLISH();
    bs.tn = (uint16_t)n;
    if (bs.from == bs.link)
        return 0;
    bs.tn = 0;                            /* (the link that asked went, perhaps just now) */
    return -1;
}
