/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2027 Charles Vestal */
/* the built-in speaker plays the left channel alone: a sound panned right was not heard (fm1-loom #198). With fm1.toml
 * speaker_mono = true both channels are the mean of the two while no headphones are in (main_fm1.c render_block, after
 * the USB recording and Bluetooth have taken theirs in stereo). A sound in the middle keeps its level. Plugging in or
 * out slides from one to the other across a block. tests/spk_mono_test.c */
#ifndef FM1B_SPK_MONO_H
#define FM1B_SPK_MONO_H
#include <stdint.h>

/* o: n stereo frames, 24-bit; mono: 1 the speaker, 0 stereo */
static inline void spk_mono(int32_t *o, uint32_t n, int mono)
{
    static int32_t last;                            /* 0 stereo .. 256 mono, as the last block ended */
    const int32_t to = mono ? 256 : 0, from = last;
    uint32_t i;
    last = to;
    if (!from && !to)
        return;
    if (from == to) {
        for (i = 0; i < n; i++)
            o[2u * i] = o[2u * i + 1u] = (o[2u * i] + o[2u * i + 1u]) >> 1;
        return;
    }
    for (i = 0; i < n; i++) {
        const float k = (float)(from + (to - from) * (int32_t)(i + 1u) / (int32_t)n) * (1.0f / 512.0f);
        const float d = (float)(o[2u * i + 1u] - o[2u * i]) * k;
        o[2u * i] += (int32_t)d;
        o[2u * i + 1u] -= (int32_t)d;
    }
}
#endif
