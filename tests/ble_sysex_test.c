/* SPDX-License-Identifier: MPL-2.0 */
/* device/ble_sysex.h on the host: the link's packets put together into the app's frame (notes and one-byte messages left
 * for the MIDI input, a second one while the first waits, a status inside, one too long, one without its F0: dropped), and
 * the app's answer read back out of its own buffer packet by packet, the same bytes at every length; given up after a
 * second, and when the link goes. On the stack, with real writes and notifications: tests/bt/ble_stack_test.c
 * -DBLE_SYSEX_TEST */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define BS_MAX 32u
#include "../device/ble_sysex.h"

static uint32_t pk(uint32_t cin, int a, int b, int c) { return cin | (uint32_t)a << 8 | (uint32_t)b << 16 | (uint32_t)c << 24; }
static void send(const uint8_t *f, uint32_t n)           /* a frame F0 .. F7 as the link's packets */
{
    for (uint32_t i = 0; i < n; i += 3u) {
        const uint32_t k = n - i > 3u ? 3u : n - i;
        assert(bs_pkt(pk(n - i > 3u ? 4u : 4u + k, f[i], k > 1 ? f[i + 1] : 0, k > 2 ? f[i + 2] : 0)));
    }
}
static uint32_t drain(uint8_t *o)                        /* the answer as the radio reads it */
{
    uint32_t m = 0, p;
    while (bs_peek(&p)) {
        const uint32_t cin = p & 15u, k = cin == 4u ? 3u : cin - 4u;
        assert(cin >= 4u && cin <= 7u);
        for (uint32_t i = 0; i < k; i++)
            o[m++] = (uint8_t)(p >> (8u + 8u * i));
        bs_pop();
        assert((cin == 4u) == (bs_mid() != 0));
    }
    return m;
}

int main(void)
{
    const uint8_t *p;
    uint32_t n, q;
    uint8_t f[80], o[80];
    static const uint8_t ask[] = {0xF0, 0x7D, 1, 2, 3, 0xF7};
    /* bytes with no F0 before them, from the start on: no frame */
    assert(bs_pkt(pk(4, 1, 2, 3)) && bs_pkt(pk(6, 4, 0xF7, 0)) && !bs_frame(&p, &n));
    /* notes, a clock and a tune request (CIN 5, one byte) are the MIDI input's */
    assert(!bs_pkt(pk(9, 0x90, 60, 100)) && !bs_pkt(pk(15, 0xF8, 0, 0)) && !bs_pkt(pk(5, 0xF6, 0, 0)) && !bs_frame(&p, &n));
    for (uint32_t len = 1; len <= BS_MAX + 1u; len++) {  /* every length, the last one too long */
        f[0] = 0xF0;
        for (uint32_t i = 0; i < len; i++)
            f[1 + i] = (uint8_t)(0x10 + i);
        f[1 + len] = 0xF7;
        send(f, len + 2u);
        assert(bs_frame(&p, &n) == (len <= BS_MAX));
        if (len <= BS_MAX) {
            assert(n == len && !memcmp(p, f + 1, len));
            send(f, 3);                                  /* (one begun while it waits: dropped, its end too) */
            assert(bs_pkt(pk(5, 0xF7, 0, 0)) && bs_frame(&p, &n) && n == len && !memcmp(p, f + 1, len));
            bs_done();
            assert(!bs_frame(&p, &n));
        }
    }
    /* F0 F7, a status inside, a frame cut short by the next F0 */
    assert(bs_pkt(pk(6, 0xF0, 0xF7, 0)) && !bs_frame(&p, &n));
    assert(bs_pkt(pk(4, 0xF0, 1, 0x90)) && bs_pkt(pk(6, 2, 0xF7, 0)) && !bs_frame(&p, &n));
    assert(bs_pkt(pk(4, 0xF0, 1, 2)) && bs_pkt(pk(4, 0xF0, 3, 4)) && bs_pkt(pk(5, 0xF7, 0, 0)));
    assert(bs_frame(&p, &n) && n == 2 && p[0] == 3 && p[1] == 4);
    bs_done();
    assert(bs_pkt(pk(5, 0xF7, 0, 0)) && !bs_frame(&p, &n));   /* (a second F7: not the same frame again) */
    /* out */
    for (n = 3; n <= 60; n++) {
        f[0] = 0xF0, f[n - 1] = 0xF7;
        for (uint32_t i = 1; i + 1 < n; i++)
            f[i] = (uint8_t)(i * 3u & 127u);
        assert(!bs_busy(100) && !bs_out(f, n, 100) && bs_busy(100) && !bs_mid() && bs_out(f, n, 100) < 0);
        assert(drain(o) == n && !memcmp(o, f, n) && !bs_busy(100));
    }
    /* a second without an end: given up; the link gone: at once, and an answer for it refused */
    assert(!bs_out(f, 60, 0xFFFFFF00u) && bs_peek(&q));
    bs_pop();
    assert(bs_mid() && bs_busy(0xFFFFFF00u + BS_OUT_MS) && !bs_busy(0xFFFFFF00u + BS_OUT_MS + 1u) && !bs_mid() && !bs_peek(&q));
    send(ask, sizeof ask);
    assert(bs_frame(&p, &n) && !bs_out(f, 60, 5));
    bs_gone();
    assert(!bs_busy(5) && !bs_frame(&p, &n) && !bs.ready && bs_out(f, 60, 5) < 0 && !bs_busy(5));
    assert(bs_pkt(pk(4, 0xF0, 1, 2)));                   /* (half a frame, the link gone: the rest of it is no frame) */
    bs_gone();
    assert(bs_pkt(pk(4, 3, 4, 5)) && bs_pkt(pk(6, 6, 0xF7, 0)) && !bs_frame(&p, &n));
    send(ask, sizeof ask);
    assert(bs_frame(&p, &n) && n == 4 && !bs_out(f, 60, 5) && drain(o) == 60);
    puts("ble sysex: ok");
    return 0;
}
