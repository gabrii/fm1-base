/* SPDX-License-Identifier: MPL-2.0 */
/* Several pooled objects replaced together, all or none (app.h APP_STORE_STAGE; plat.h plat_stage_*): what a restore
 * (backup.c) does for a whole backup, for a few objects an app receives in pieces over many main-loop passes, without a
 * buffer for them.
 *
 * plat_stage_open takes a pool sector no current copy holds, plat_stage_put programs the payload into it as it comes.
 * The sector has no header meanwhile (storage.c's commit record), so it is free space to a load, a save and the next
 * start: a power cut before the commit leaves the old objects, and nothing to clean up. plat_stage_commit is a restore's
 * commit (rs_commit): one journal record names every new copy, then come their headers, then the old copies go, then
 * the record; a power cut from the record on is finished by rs_boot at the next start. Every other object of the
 * backup's list is in the record as RS_KEEP.
 *
 * The person at the FM-1 goes first: a save that finds no other sector takes one of these (storage.c st_pool_rank),
 * and a restore takes them all. Either way every plat_stage_put and plat_stage_commit after it fails, and nothing of
 * the old objects was touched. Part of unity.c, after backup.c; its test: tests/backup_test.c -DBACKUP_TEST_STAGE. */
#if !defined APP_STORE_POOL
#error "APP_STORE_STAGE needs a pooled store (app.h APP_STORE_POOL)"
#endif

static int stage_open(uint32_t obj)
{
    uint32_t best = 0, br = 0xFFu;
    if (!st_pooled(obj) || st_stuck)
        return -2;
    st_pool_read();
    for (uint32_t i = 0; i < APP_STORE_POOL_N; i++) {
        const uint32_t r = st_staged >> i & 1u ? 0xFFu : st_pool_rank(obj, i);
        if (r < br)
            br = r, best = i;
    }
    if (br == 0xFFu)
        return -8;
    if (st_erase(APP_STORE_POOL_BASE + best * ST_SECTOR))
        return -2;
    st_staged |= 1u << best;
    return (int)best;
}

static int stage_put(uint32_t copy, uint32_t off, const uint8_t *p, uint32_t n)
{
    if (copy >= APP_STORE_POOL_N || !(st_staged >> copy & 1u) || off > ST_PAYLOAD_MAX || n > ST_PAYLOAD_MAX - off)
        return -1;
    while (n) {                                       /* (a program stays in its page; through st_buf: the driver wants
                                                       * main RAM) */
        const uint32_t at = APP_STORE_POOL_BASE + copy * ST_SECTOR + ST_PAYLOAD_OFF + off;
        uint32_t k = 256u - (off & 255u);
        if (k > n)
            k = n;
        memcpy(st_buf, p, k);
        if (st_prog(at, st_buf, k) || st_read(at, st_buf + 256, k) || memcmp(st_buf, st_buf + 256, k))
            return -2;
        off += k, p += k, n -= k;
    }
    return 0;
}

static void stage_drop(int copy) { st_staged &= copy < 0 ? 0u : ~(1u << copy); }

static int stage_commit(uint32_t obj0, const uint8_t *copy, const uint16_t *len, uint32_t n)
{
    uint32_t found = 0;
    int rc;
    if (st_stuck)
        return -1;
    for (uint32_t i = 0; i < BU_NOBJ; i++) {
        rs_ent_t *e = &rs_rec.e[i];
        const uint32_t k = bu_obj(i) - obj0;
        st_hdr_t h;
        e->obj = (uint16_t)bu_obj(i);
        e->copy = RS_KEEP, e->seq = e->len = e->crc = 0;
        if (k >= n)
            continue;
        if (!st_pooled(e->obj))
            return -1;
        found++;
        e->copy = RS_DROP;
        if (!len[k])
            continue;
        if (len[k] > ST_PAYLOAD_MAX || copy[k] >= APP_STORE_POOL_N || !(st_staged >> copy[k] & 1u))
            return -1;                                /* (a save took its sector) */
        e->copy = copy[k], e->len = len[k];
        e->seq = st_pool_maxseq(e->obj) + 1u;         /* (now: a save may have come since plat_stage_open) */
        if (st_read(st_sector(e->obj, e->copy), &h, sizeof h) ||
            st_read(st_sector(e->obj, e->copy) + ST_PAYLOAD_OFF, st_buf, e->len))
            return -1;
        for (uint32_t j = 0; j < sizeof h; j++)
            if (((const uint8_t *)&h)[j] != 0xFFu)
                return -1;
        e->crc = bu_crc(0, st_buf, e->len);
    }
    if (found != n)                                   /* (every object in the backup's list: the record holds no other) */
        return -1;
    rc = rs_commit();
    st_staged = 0;
    if (rc == RS_E_COMMIT)
        rc = rs_boot() == 1 ? 0 : 1;                  /* (once more now) */
    else if (rc)
        rc = rs_rec_erase() ? -2 : -3;                /* (not whole, as far as it read back: gone all the same) */
    if (rc != -3 && (rc == 1 || rs_rec_read(0, &rs_rec, sizeof rs_rec) || rs_rec_valid()))
        rc = st_stuck = 1;                            /* (the record is there still: the next start does what it says) */
    return rc;
}
