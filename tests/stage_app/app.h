/* SPDX-License-Identifier: MPL-2.0 */
/* The stage test app (tests/nor_store_test.py): three objects that belong together, in a pool of eight sectors, saved
 * one by one or replaced together (APP_STORE_STAGE, plat_stage_*). Over SysEx, F0 7D 53 54 cmd seed F7: 1 the three
 * saved with seed's contents, 2 replaced together by them, 3 received only (no commit), 4 what was received committed,
 * 5 given up, 6 the other object saved. No sound, a black screen. */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "STTEST"
#define APP_SPLASH_RGB RGB(160, 200, 90)
#define APP_BLOCK 256u

enum { OBJ_A, OBJ_B, OBJ_C, OBJ_OTHER, OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0, 0, 0, 0xFC000u, 0xDC000u}
#define APP_STORE_POOL
#define APP_STORE_POOL_BASE 0x97000u
#define APP_STORE_POOL_N 8u
#define APP_STORE_POOL_OLD 8u
#define APP_STORE_POOL_OBJ0 OBJ_A
#define APP_STORE_POOL_OBJN 3u
#define APP_STORE_STAGE

#define APP_BACKUP_OBJS {OBJ_A, OBJ_B, OBJ_C, OBJ_OTHER}
#define APP_BACKUP_MAGIC 0x54545342u            /* "BSTT" */
#define APP_BACKUP_VERSION 1u
#define APP_BACKUP_WHAT "replaces the objects"
int app_backup_playing(void);
void app_backup_flush(void);
void app_backup_hold(int on);
void app_backup_restored(void);

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_SYSEX
int app_sysex(const uint8_t *p, uint32_t n);

/* the host simulator's checks: set (the seed the three objects hold, 0 none of them there, -1 mixed or damaged),
 * other (the other object's), rc (the last command's result, as 100 + it), room (plat_store_room) */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
