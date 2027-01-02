/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal */
/* Host test of the hardware calibration (device/panel.c) on device/storage.c over a simulated NOR flash: what it asks for is
 * what it keeps, and what an app keeps behind the table (plat.h PLAT_PANEL_MAX) is there still, byte for byte; the power cut
 * after every erase and every program leaves the old table or the new one, with the app's bytes either way. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t nor[0x100000];
static int fail_after = -1, steps;     /* the power cut: every erase and program after that many is lost */
static int cut(void)
{
    steps++;
    if (!fail_after)
        return 1;
    fail_after -= fail_after > 0;
    return 0;
}
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, nor + off, n); return 0; }
static int st_erase(uint32_t off)
{
    if (cut())
        return -9;
    memset(nor + off, 0xFF, 4096);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    if (cut())
        return -9;
    for (uint32_t i = 0; i < n; i++)
        nor[off + i] &= ((const uint8_t *)src)[i];
    return 0;
}
#include "../include/plat.h"
enum { OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u}
#include "../device/storage.c"
int plat_store_load(uint32_t obj, void *dst, uint32_t max) { return st_load(obj, dst, max); }
int plat_store_save(uint32_t obj, const void *src, uint32_t len) { return st_save(obj, src, len); }

/* the person: presses the matrix's buttons and turns its encoders in the order of press_at and turn_at, for so long as
 * hands says; each once it is asked for (an encoder: after what it turned before was taken from all seven) */
static const uint8_t *press_at, *turn_at;
static const int8_t *turn_by;
static int hands, pressed, turned, asked, before;
static volatile uint32_t fm1_ms;
static struct { uint32_t buttons; } fm1_in;
static uint32_t fm1_input_edges(uint32_t *released)
{
    (void)released;
    fm1_ms += 50;
    if (!asked || hands <= pressed || pressed == NB)
        return 0;
    asked = 0;
    return 1u << press_at[pressed++];
}
static int32_t fm1_enc_take(uint32_t e)
{
    fm1_ms += 50;
    if (before) {
        before--;
        return 0;
    }
    return hands > pressed + turned && pressed == NB && turned < NE && turn_at[turned] == e ? turn_by[turned++] : 0;
}
static void fm1_delay_ms(uint32_t ms) { fm1_ms += ms; }
static void fm1_wdt_feed(void) {}
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) { (void)x, (void)y, (void)w, (void)h, (void)c; }
static void sys_box(uint32_t x, uint32_t y, uint32_t w, int face, const char *s, uint16_t c, int align)
{
    (void)x, (void)y, (void)w, (void)s, (void)c, (void)align;
    if (face)                                        /* (the label: SYS_BIG) */
        asked = 1, before = 7;
}
enum { SYS_S, SYS_BIG, C_BLACK = 0, C_WHITE, C_GRAY };
#define section(name)                                /* (.noinit: the device's) */
#include "../device/panel.c"
#undef section

static int bad;
static void check(const char *what, int ok)
{
    printf("%-88s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}
/* two calibrations, neither the default */
static const uint8_t PRESS[2][NB] = {{13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0}, {1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12}};
static const uint8_t TURN[2][NE] = {{6, 5, 4, 3, 2, 1, 0}, {1, 2, 3, 4, 5, 6, 0}};
static const int8_t BY[2][NE] = {{-1, 1, 2, -3, 1, -1, 1}, {1, -1, 1, 1, -1, 1, -1}};
static void calibrate(int which, int how_far)        /* how_far: the buttons pressed and the encoders turned before it is left */
{
    press_at = PRESS[which], turn_at = TURN[which], turn_by = BY[which];
    hands = how_far, pressed = turned = asked = before = 0;
    panel_setup();
}
static int is(int which)                             /* the table in RAM: which one's, -1 the default */
{
    panel_t w = PANEL_DEFAULT;
    for (int i = 0; which >= 0 && i < NB; i++)
        w.btn[i] = PRESS[which][i];
    for (int i = 0; which >= 0 && i < NE; i++)
        w.enc[i] = TURN[which][i], w.dir[i] = BY[which][i] > 0 ? 1 : -1;
    return !memcmp(&w, &panel, sizeof w);
}
static void power_on(void) { fail_after = -1, memset(&panel, 0xA5, sizeof panel), panel_init(); }

static uint8_t app[PLAT_STORE_MAX];                  /* an app's record: the table's bytes, its own */
static int stored(uint32_t len, const uint8_t *rest) /* the object is len bytes, those behind the table are rest's */
{
    static uint8_t got[PLAT_STORE_MAX];
    return plat_store_load(OBJ_PANEL, got, sizeof got) == (int)len && !memcmp(got, &panel, sizeof panel) &&
           (len == sizeof panel || !memcmp(got + sizeof panel, rest + sizeof panel, len - sizeof panel));
}

int main(void)
{
    enum { ALL = NB + NE };
    static const uint32_t LEN[] = {33, 176, PLAT_PANEL_MAX};
    memset(nor, 0xFF, sizeof nor);
    for (uint32_t i = 0; i < sizeof app; i++)
        app[i] = (uint8_t)(i * 37u + 11u);
    power_on();
    check("nothing kept: the board's own order", is(-1));
    calibrate(0, ALL);
    check("taught: as it was pressed and turned, and alone in its object", is(0) && stored(sizeof panel, 0));
    power_on();
    check("there after a restart", is(0));
    steps = 0;
    calibrate(1, NB + 3);
    check("left half way: as it was, and nothing written", is(0) && !steps && stored(sizeof panel, 0));
    for (uint32_t k = 0; k < sizeof LEN / sizeof LEN[0]; k++) {
        const uint32_t n = LEN[k];
        char t[96];
        memcpy(app, &panel, sizeof panel);
        plat_store_save(OBJ_PANEL, app, n);
        power_on();
        int ok = is((int)(k & 1u));
        calibrate((int)(~k & 1u), ALL);
        snprintf(t, sizeof t, "an app's %u bytes behind it: taught again, those are the same", (unsigned)(n - sizeof panel));
        check(t, ok && is((int)(~k & 1u)) && stored(n, app));
    }
    /* an app that kept its own before there was any calibration: zeros for the table */
    memset(app, 0, sizeof panel);
    plat_store_save(OBJ_PANEL, app, 176);
    power_on();
    check("an app's bytes and no table: the board's own order", is(-1));
    calibrate(0, ALL);
    check("... taught: both are there", is(0) && stored(176, app));
    /* the power cut after each step of the save: from the same flash each time */
    static uint8_t was[sizeof nor];
    memcpy(was, nor, sizeof nor);
    steps = 0;
    calibrate(1, ALL);
    const int all = steps;
    int lost = 0, old = 0, new = 0;
    for (int c = 0; c <= all; c++) {
        memcpy(nor, was, sizeof nor);
        power_on();
        fail_after = c;
        calibrate(1, ALL);
        power_on();
        old += is(0), new += is(1);
        lost += (!is(0) && !is(1)) || !stored(176, app);
    }
    printf("  (%d steps in a save: %d cuts left the old table, %d the new one)\n", all, old, new);
    check("the power cut after any step: one of the two, and the app's bytes", !lost && old == all && new == 1);
    return bad ? 1 : 0;
}
