/* SPDX-License-Identifier: MPL-2.0 */
/* The stage test app: see app.h */
#define ST_N 3u
static uint8_t st_w[PLAT_STORE_MAX], st_r[PLAT_STORE_MAX];
static uint8_t st_copy[ST_N];
static uint16_t st_len[ST_N];
static int st_rc;

static uint32_t st_make(uint32_t k, uint32_t seed)   /* object k's contents for a seed: every third seed has no C */
{
    const uint32_t n = k == 2u && seed % 3u == 0 ? 0u : 1u + (seed * 977u + k * 1201u) % PLAT_STORE_MAX;
    for (uint32_t i = 0; i < n; i++)
        st_w[i] = (uint8_t)(i ? (i * 31u + seed * 7u + k) ^ (i >> 5) : seed);
    return n;
}
static int st_receive(uint32_t seed)
{
    for (uint32_t k = 0; k < ST_N; k++) {
        const uint32_t n = st_make(k, seed);
        int c;
        st_len[k] = (uint16_t)n;
        if (!n)
            continue;
        if ((c = plat_stage_open(OBJ_A + k)) < 0)
            return c;
        st_copy[k] = (uint8_t)c;
        for (uint32_t at = 0; at < n; at += 192u)
            if (plat_stage_put((uint32_t)c, at, st_w + at, n - at < 192u ? n - at : 192u))
                return -1;
    }
    return 0;
}
static int st_set(void)
{
    int seed = 0;
    for (uint32_t k = 0; k < ST_N; k++) {
        const int n = plat_store_load(OBJ_A + k, st_r, sizeof st_r);
        if (!k)
            seed = n > 0 ? st_r[0] : 0;
        if (!seed ? n > 0 : (uint32_t)(n > 0 ? n : 0) != st_make(k, (uint32_t)seed) || (n > 0 && memcmp(st_r, st_w, (size_t)n)))
            return -1;
    }
    return seed;
}

void app_init(void) {}
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    (void)master_q12;
    for (uint32_t i = 0; i < 2u * n; i++)
        lr[i] = 0;
}
void app_panic(void) {}
void app_ui_init(void) { lcd_fill(0, 0, 240, 240, C_BLACK); }
void app_frame(void) {}
void app_input_only(void) {}
void app_say(const char *a, const char *b) { (void)a, (void)b; }
int app_backup_playing(void) { return 0; }
void app_backup_flush(void) {}
void app_backup_hold(int on) { (void)on; }
void app_backup_restored(void) {}

int app_sysex(const uint8_t *p, uint32_t n)
{
    if (n != 5u || p[0] != 0x7Du || p[1] != 0x53u || p[2] != 0x54u)
        return 0;
    st_rc = 0;
    if (p[3] == 1u) {
        for (uint32_t k = 0; k < ST_N; k++)
            st_rc |= plat_store_save(OBJ_A + k, st_w, st_make(k, p[4]));
    } else if (p[3] == 2u || p[3] == 3u) {
        st_rc = st_receive(p[4]);
    }
    if (!st_rc && (p[3] == 2u || p[3] == 4u))
        st_rc = plat_stage_commit(OBJ_A, st_copy, st_len, ST_N);
    if (p[3] == 5u)
        plat_stage_drop(-1);
    if (p[3] == 6u) {
        st_w[0] = p[4];
        st_rc = plat_store_save(OBJ_OTHER, st_w, 1);
    }
    return 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "set"))
        *got = st_set();
    else if (!strcmp(what, "other"))
        *got = plat_store_load(OBJ_OTHER, st_r, 1) == 1 ? st_r[0] : 0;
    else if (!strcmp(what, "rc"))
        *got = 100 + st_rc;
    else if (!strcmp(what, "room"))
        *got = plat_store_room();
    else
        return 0;
    return 1;
}
#endif
