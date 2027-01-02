/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2027 Charles Vestal */
/* device/spk_mono.h: the speaker's mono mix, off, on and the slide between them */
#include <stdio.h>
#include <stdlib.h>
#include "spk_mono.h"
#define N 256
#define FULL 8388607
static int32_t o[2 * N];
static int bad;
static void fill(int32_t l, int32_t r)
{
    for (int i = 0; i < N; i++)
        o[2 * i] = l, o[2 * i + 1] = r;
}
static void ok(int c, const char *what)
{
    printf("  %s %s\n", c ? "ok  " : "FAIL", what);
    bad += !c;
}
static int all(int32_t l, int32_t r)
{
    for (int i = 0; i < N; i++)
        if (o[2 * i] != l || o[2 * i + 1] != r)
            return 0;
    return 1;
}
static int smooth(void)                         /* no step over twice the slide's own, ends included */
{
    for (int i = 1; i < N; i++)
        if (abs(o[2 * i] - o[2 * i - 2]) > FULL / N || abs(o[2 * i + 1] - o[2 * i - 1]) > FULL / N)
            return 0;
    return 1;
}
int main(void)
{
    fill(1000, -3000);
    spk_mono(o, N, 0);
    ok(all(1000, -3000), "headphones: the stereo untouched");
    fill(0, FULL);
    spk_mono(o, N, 1);
    ok(smooth() && abs(o[0]) < FULL / N && abs(o[2 * N - 2] - FULL / 2) < 2 && abs(o[2 * N - 1] - FULL / 2) < 2,
       "headphones out: a slide to the mean");
    fill(0, FULL);
    spk_mono(o, N, 1);
    ok(all(FULL / 2, FULL / 2), "a sound panned right is on both");
    fill(FULL, FULL);
    spk_mono(o, N, 1);
    ok(all(FULL, FULL), "one in the middle keeps its level, at full scale");
    fill(-FULL - 1, -FULL - 1);
    spk_mono(o, N, 1);
    ok(all(-FULL - 1, -FULL - 1), "and at the lowest");
    fill(0, FULL);
    spk_mono(o, N, 0);
    ok(smooth() && !o[2 * N - 2] && o[2 * N - 1] == FULL, "headphones in: a slide back to stereo");
    fill(5, 7);
    spk_mono(o, N, 0);
    ok(all(5, 7), "and the stereo untouched again");
    return bad != 0;
}
