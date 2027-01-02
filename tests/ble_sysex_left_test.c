/* SPDX-License-Identifier: MPL-2.0 */
/* device/ble_sysex.h with an app that leaves some frames to its MIDI input (app.h APP_BLE_SYSEX_LEFT: SPOOL-8's LCP,
 * F0 7D 4C 50): those go there packet by packet, also while another frame waits, which stays as it is */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define APP_BLE_SYSEX_LEFT(pkt) ((pkt) >> 24 == 0x4Cu)
#include "../device/ble_sysex.h"

static uint32_t feed(const uint8_t *f, uint32_t n)       /* a frame as the link's packets: how many were taken */
{
    uint32_t took = 0;
    for (uint32_t i = 0; i < n; i += 3u) {
        const uint32_t k = n - i > 3u ? 3u : n - i;
        uint32_t p = n - i > 3u ? 4u : 4u + k;
        for (uint32_t j = 0; j < k; j++)
            p |= (uint32_t)f[i + j] << (8u + 8u * j);
        took += (uint32_t)bs_pkt(p);
    }
    return took;
}
int main(void)
{
    static const uint8_t lcp[] = {0xF0, 0x7D, 0x4C, 0x50, 1, 2, 3, 0xF7};
    const uint8_t *p;
    uint32_t n, q;
    uint8_t f[236];
    memset(f, 1, sizeof f);
    f[0] = 0xF0, f[1] = 0x7D, f[2] = 0x46, f[3] = 0x4C, f[235] = 0xF7;
    for (n = 5; n <= sizeof lcp; n++)                    /* each length of its last packet */
        assert(!feed(lcp, n - 1u) && !feed(&lcp[sizeof lcp - 1u], 1) && !bs_frame(&p, &q) && !bs.on);
    for (int i = 0; i < 2; i++) {
        assert(feed(f, sizeof f) == 79 && bs_frame(&p, &n) && n == 234 && !memcmp(p, &f[1], n));
        assert(!feed(lcp, sizeof lcp) && !feed(lcp, sizeof lcp));
        assert(bs_frame(&p, &n) && n == 234 && !memcmp(p, &f[1], n));
        bs_done();
    }
    assert(!bs_out(f, sizeof f, 0) && !feed(lcp, sizeof lcp));   /* and while an answer goes out */
    for (n = 0; bs_peek(&q); n++)
        bs_pop();
    assert(n == 79 && !bs_busy(0) && !bs_mid());
    bs_gone();
    puts("ble sysex, frames left to the MIDI input: ok");
    return 0;
}
