/* SPDX-License-Identifier: MPL-2.0 */
/* The simulator's store as the FM-1's own (FM1B_HOST_NOR=1 in the environment of tools/build.py APP --host: a second
 * binary, NAME_host_nor): device/storage.c, device/backup.c's journal and device/stage.c on a simulated NOR flash (an
 * erase sets a sector to 0xFF, a program only clears bits), so an app's own code is run against the store it has on
 * the device: its pool and its room, a restore's commit, and a power cut in the middle of any write.
 *
 * FM1B_NOR=FILE in the environment: the flash is that file (1 MiB, made when missing), written through at every
 * operation, and the run begins with what the device's boot does first (rs_boot, st_pool_boot).
 * The power goes at the flash's Nth operation from now (script: nor_cut N; from the start of the run: FM1B_NOR_CUT=N;
 * 0 the next one): that operation is done in part, and the program ends at once with exit code 75. The next run with the
 * same file is the next power-on. Half an erase leaves the sector's first half as it was, its second erased; with
 * FM1B_NOR_TORN=1 the other way round (its header gone, its payload there). sd_cut N and FM1B_SD_CUT=N: the same at the
 * card's Nth block written, the card's image then holding the blocks before it (and that one not at all).
 * nor_fail N: the Nth operation from now and all after it fail, the power staying on. sd_fail N: the card is pulled out at
 * its Nth block written from now ("sd FILE" puts one in). expect nor_ops: counted. */
#include <unistd.h>
static uint8_t nor[0x100000];
static FILE *nor_f;
static uint32_t nor_ops;
static int nor_cut = -1, nor_fail = -1;
static int host_sd_cut = -1, host_sd_fail = -1;   /* (the card's: plat_host.c host_sd_io) */
static void nor_keep(uint32_t off, uint32_t n)
{
    if (nor_f && (fseek(nor_f, (long)off, SEEK_SET) || fwrite(nor + off, 1, n, nor_f) != n || fflush(nor_f)))
        perror("FM1B_NOR"), exit(2);
}
static void host_power_cut(const char *what, uint32_t at)
{
    printf("  the power cut at %s %#x\n", what, (unsigned)at);
    fflush(0);
    _exit(75);
}
static int nor_op(uint32_t off, uint32_t n, const char *what)   /* 1: this one is where the power goes; -1: it fails */
{
    if (off > sizeof nor || n > sizeof nor - off || !n) {
        printf("FAIL flash %s outside it: %#x + %u\n", what, (unsigned)off, (unsigned)n);
        exit(1);
    }
    nor_ops++;
    if (nor_fail > 0)
        nor_fail--;
    else if (!nor_fail)
        return -1;
    return nor_cut >= 0 && nor_cut-- == 0;
}
static int st_read(uint32_t off, void *dst, uint32_t n)
{
    if (off > sizeof nor || n > sizeof nor - off)
        return -1;
    memcpy(dst, nor + off, n);
    return 0;
}
static int st_erase(uint32_t off)
{
    const int cut = nor_op(off, 4096, "erase");
    const char *torn = getenv("FM1B_NOR_TORN");
    if (cut < 0)
        return -3;
    memset(nor + off + (cut && !(torn && *torn == '1') ? 2048 : 0), 0xFF, cut ? 2048 : 4096);
    nor_keep(off, 4096);
    if (cut)
        host_power_cut("an erase of", off);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    const int cut = nor_op(off, n, "program");
    if (cut < 0)
        return -3;
    if ((off & 0xFFu) + n > 256u) {
        printf("FAIL flash program over a page's end: %#x + %u\n", (unsigned)off, (unsigned)n);
        exit(1);
    }
    for (uint32_t i = 0; i < (cut ? n / 2u : n); i++)
        nor[off + i] &= s[i];
    nor_keep(off, n);
    if (cut)
        host_power_cut("a program of", off);
    return 0;
}
#include "../device/storage.c"

/* backup.c for its restore and its journal. Its backup stream is not used: the "backup" command's image is made from
 * the objects as they load (sim_backup_image) */
static uint32_t ota_pack7(const uint8_t *in, uint32_t n, uint8_t *out) { (void)in, (void)n, (void)out; return 0; }
static uint32_t ota_now_ms(void) { return now_ms; }
#include "../device/backup.c"
#ifdef APP_STORE_STAGE
#include "../device/stage.c"
#endif
static const uint8_t *nor_img;                  /* the image a restore reads (sim_restore_image) */
static uint32_t nor_img_n;
static int rs_fetch(uint32_t addr, uint8_t *dst, uint32_t n)
{
    memset(dst, 0, n);
    if (addr < nor_img_n)
        memcpy(dst, nor_img + addr, n < nor_img_n - addr ? n : nor_img_n - addr);
    return 0;
}
static int rs_note(uint32_t addr) { (void)addr; return 0; }
static int rs_playing(void) { return app_backup_playing() != 0; }
static void rs_begin(void) { app_panic(); }
static void rs_show(uint32_t pct) { (void)pct; }
static int rs_ask(void) { return 1; }           /* (SEL) */
static void rs_reload(void) { app_panic(); app_backup_restored(); }
static int rs_rec_erase(void) { return st_erase(RS_REC); }
static int rs_rec_prog(uint32_t off, const void *src, uint32_t n) { return st_prog(RS_REC + off, src, n); }
static int rs_rec_read(uint32_t off, void *dst, uint32_t n) { return st_read(RS_REC + off, dst, n); }
static int bu_room(void) { return 0; }
static int bu_send(const uint8_t *p, uint32_t n) { (void)p, (void)n; return -1; }
static void bu_flush(void) { app_backup_flush(); }
static void bu_hold(int on) { app_backup_hold(on); }

static int store_len[OBJ_NOBJ];                 /* the objects as they load, for the simulator's own parts that read them */
static uint8_t store[OBJ_NOBJ][PLAT_STORE_MAX];   /* whole (store_sync: the image of a backup, a dump) */
static uint32_t store_writes, store_tries;
static int store_fail;
static void store_ready(void)                   /* once: the flash's file, and what main_fm1.c does with it at power-on */
{
    static int done;
    const char *p = getenv("FM1B_NOR"), *c = getenv("FM1B_NOR_CUT");
    if (done)
        return;
    done = 1;
    memset(nor, 0xFF, sizeof nor);
    if (p && *p) {
        if ((nor_f = fopen(p, "r+b")) != 0) {
            if (fread(nor, 1, sizeof nor, nor_f) != sizeof nor)
                fprintf(stderr, "FM1B_NOR %s: no 1 MiB image\n", p), exit(2);
        } else if ((nor_f = fopen(p, "w+b")) != 0) {
            nor_keep(0, sizeof nor);
        } else
            perror(p), exit(2);
    }
    if (c && *c)
        nor_cut = atoi(c);
    rs_boot();
#ifdef APP_STORE_POOL
    st_pool_boot();
#endif
}
static void store_sync(void)
{
    store_ready();
    for (uint32_t o = 0; o < OBJ_NOBJ; o++)
        store_len[o] = st_load(o, store[o], PLAT_STORE_MAX);
}
int plat_store_load(uint32_t obj, void *dst, uint32_t max) { store_ready(); return obj < OBJ_NOBJ ? st_load(obj, dst, max) : -1; }
int plat_store_head(uint32_t obj, void *dst, uint32_t n) { store_ready(); return obj < OBJ_NOBJ ? st_load_head(obj, dst, n) : -1; }
int plat_store_size(uint32_t obj) { store_ready(); return obj < OBJ_NOBJ ? st_size(obj) : -1; }
int plat_store_save(uint32_t obj, const void *src, uint32_t len)
{
    int rc;
    store_ready();
    store_tries++;
    if (obj >= OBJ_NOBJ || store_fail)
        return -1;
    rc = st_save(obj, src, len);
    store_writes += !rc;
    return rc;
}
#ifdef APP_STORE_POOL
int plat_store_room(void) { store_ready(); return st_pool_room(); }
#else
int plat_store_room(void) { return -1; }
#endif
#ifdef APP_STORE_STAGE
int plat_stage_open(uint32_t obj) { store_ready(); return stage_open(obj); }
int plat_stage_put(uint32_t copy, uint32_t off, const void *src, uint32_t n) { return stage_put(copy, off, src, n); }
int plat_stage_commit(uint32_t obj0, const uint8_t *copy, const uint16_t *len, uint32_t n) { return stage_commit(obj0, copy, len, n); }
void plat_stage_drop(int copy) { stage_drop(copy); }
#endif
