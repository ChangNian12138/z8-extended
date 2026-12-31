/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_link.h"

void bird_put(void *to, const void *from, unsigned bytes)
{
    uint32_t *t = to;
    const uint32_t *f = from, seq = t[0] | 1u;

    __atomic_store_n(t, seq, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    t[1] = f[1];
    memcpy(t + 2, f + 2, bytes - 8u);
    __atomic_store_n(t, seq + 1u, __ATOMIC_RELEASE);
}

int bird_get(void *to, const void *from, unsigned bytes)
{
    uint32_t *t = to;
    const uint32_t *f = from;

    for (int i = 0; i < 4; i++) {
        const uint32_t seq = __atomic_load_n(f, __ATOMIC_ACQUIRE);

        if (!seq || seq & 1u)
            continue;
        t[1] = f[1];
        memcpy(t + 2, f + 2, bytes - 8u);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(f, __ATOMIC_RELAXED) == seq) {
            t[0] = seq;
            return 1;
        }
    }
    return 0;
}
