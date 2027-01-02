/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal */
/* RAM code that only a start runs, with the flash or its cache off (the flash's ID, the part's ID, the cache's ways:
 * 1.2 KB), and what only an update and a restore run (a sector's erase in one go: 1 KB), kept out of the RAM:
 * device/app_packed.ld leaves it in the flash, in three groups, _rs_start.._rs_end (the flash's ID), _rp_start.._rp_end
 * (the part's ID, the cache's ways) and _re_start.._re_end (the erase). To run a function of one, ram_once copies that
 * group into the SRAM past the pool, where nothing is linked (the link fails if it does not fit), and gives the function's
 * address in the copy: the SRAM past the pool has to hold the largest group, not all of them. The functions call nothing
 * and name no address in the flash, their own included (tools/ramcode.py checks it on every build), so they run where
 * they are put. With the other linker scripts they stay in .ram_text: no group (the symbols are weak), and the function is
 * called where it is.
 *
 * The guard lets code run in the flash and .ram_text only: ram_once_open lets it run up to the SRAM's end, and
 * ram_once_close puts the limit back. Interrupts off from before the copy until the function is back. */
#pragma once
extern uint32_t _rs_start[] __attribute__((weak)), _rs_end[] __attribute__((weak));
extern uint32_t _rp_start[] __attribute__((weak)), _rp_end[] __attribute__((weak));
extern uint32_t _re_start[] __attribute__((weak)), _re_end[] __attribute__((weak));
extern uint32_t _sram_end[] __attribute__((weak));
extern uint32_t _pool_end[];

static __attribute__((noinline)) void *ram_once(void *fn, const uint32_t *from, const uint32_t *end)
{
    volatile uint32_t *to = _pool_end;                    /* (volatile: words written here, no memcpy called) */
    const uint32_t at = (uint32_t)(uintptr_t)fn - (uint32_t)(uintptr_t)from;
    if (from == end)
        return fl_far(fn);
    while (from < end)
        *to++ = *from++;
    fl_csync();
    return fl_far((uint8_t *)_pool_end + at);
}
static uint32_t code_window_end;                          /* plat_code_window's, an app's own RAM code (0: .ram_text's) */
static void ram_once_open(void)
{
    if (_sram_end)
        fm1_guard_pc_extend((uint32_t)(uintptr_t)_sram_end);
}
static void ram_once_close(void)
{
    if (_sram_end)
        fm1_guard_pc_extend(code_window_end ? code_window_end : (uint32_t)(uintptr_t)_rt_end);
}
#define RAM_START(fn) ((__typeof__(&fn))ram_once((void *)&fn, _rs_start, _rs_end))
#define RAM_PART(fn) ((__typeof__(&fn))ram_once((void *)&fn, _rp_start, _rp_end))
#define RAM_ERASE(fn) ((__typeof__(&fn))ram_once((void *)&fn, _re_start, _re_end))

/* The functions are felucca-bsp's, each taken whole into one of a group's section: its own is then not called, and, with
 * unity.c's RAMFN (no `used`), not built. JieLi's compiler can not do that: there they stay in .ram_text */
#if __clang_major__ >= 16
#define RAM_ONCE_FN(section_) static __attribute__((section(section_), noinline, used))
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wignored-attributes"   /* (that they are noinline: not here) */
RAM_ONCE_FN(".ram_text_start") uint32_t once_jedec_ram(void) { [[clang::always_inline]] return fl_jedec_ram(); }
#ifdef FL_UID
RAM_ONCE_FN(".ram_text_part") int once_uid_ram(uint8_t *dst) { [[clang::always_inline]] return fl_uid_ram(dst); }
#endif
RAM_ONCE_FN(".ram_text_erase") int once_erase4k_ram(uint32_t off, uint32_t *took_us)
{
    [[clang::always_inline]] return fl_erase4k_ram(off, took_us);
}
#pragma clang diagnostic pop
#else
#define once_jedec_ram fl_jedec_ram
#define once_uid_ram fl_uid_ram
#define once_erase4k_ram fl_erase4k_ram
#endif

static uint32_t jedec_once(void)
{
    uint32_t id;
    ram_once_open();
    id = RAM_START(once_jedec_ram)();
    ram_once_close();
    return id;
}
#ifdef FL_UID
static int uid_once(uint8_t *dst)
{
    int rc;
    ram_once_open();
    rc = RAM_PART(once_uid_ram)(dst);
    ram_once_close();
    return rc;
}
#endif
/* felucca-bsp's fl_erase4k (fm1_flash_api.h), its RAM code run from a copy */
static int fl_erase4k(uint32_t off, uint32_t *took_us)
{
    uint32_t f = irq_save();
    int rc;
    FM1_FLASH_ENTER();
    ram_once_open();
    rc = RAM_ERASE(once_erase4k_ram)(off, took_us);
    ram_once_close();
    FM1_FLASH_LEAVE();
    irq_restore(f);
    return rc;
}
