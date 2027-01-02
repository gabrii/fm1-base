/* SPDX-License-Identifier: MPL-2.0 */
/* The SysEx test app over Bluetooth: see app.h */
#define app_sysex sx_sysex
#define app_frame sx_frame
#define app_expect sx_expect
#include "../sysex_app/app.c"
#undef app_sysex
#undef app_frame
#undef app_expect

static uint8_t bx_ble, bx_wait;
static uint8_t bx_f[256];
static uint32_t bx_n;
int app_sysex(const uint8_t *p, uint32_t n)
{
    bx_ble = (uint8_t)plat_sysex_ble();
    bx_wait = 0;
    if (n >= 4u && n + 2u <= sizeof bx_f && p[0] == 0x7Du && p[1] == 0x53u && p[2] == 0x58u && p[3] == 7u) {
        bx_f[0] = 0xF0;
        for (uint32_t i = 0; i < n; i++)
            bx_f[1u + i] = p[i];
        bx_f[1u + n] = 0xF7;
        bx_n = n + 2u;
        bx_wait = 1;
        return 1;
    }
    return sx_sysex(p, n);
}
void app_frame(void)
{
    if (!bx_wait)
        return;
    bx_wait = 0;
    plat_sysex_to_ble(bx_ble);
    plat_sysex_send(bx_f, bx_n);
    plat_sysex_to_ble(0);
}
#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (strcmp(what, "ble"))
        return sx_expect(what, got);
    *got = bx_ble;
    return 1;
}
#endif
