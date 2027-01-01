// SPDX-License-Identifier: GPL-3.0-only
/* Z8 C3.11. Fixed extents outside both Q8 plans, their alternates,
 * tickets, marker blocks, the stock FTL and the reserved tail. */
#include "io.h"
#ifndef FWEXT_TEST
#define FRAME ((uintptr_t)0xa04af0000ull)
#define CHIP ((const volatile U *)0xa02d44e3cull)
#endif
#define DMA ((volatile B *)(FRAME - 0x800))
#define LOCK ((void *)(FRAME - 0x1800))
#define AT(t, off) (*(volatile t *)(FRAME + (off)))
#define CONFIG ROM(0x40c5d8d8, int (*)(const U *))
#define READ ROM(0x40c5d614, int (*)(U, U, U, U, uint16_t *))
#define PROGRAM ROM(0x40c5d780, int (*)(U, U, U, U))
#define ERASE ROM(0x40c5d9dc, int (*)(U))
#define INVALIDATE ROM(0x40d2b940, int (*)(uintptr_t, U))
#define CLEAN ROM(0x40d2b8b8, int (*)(uintptr_t, U))
#define BYTES (PAGE + 24)
#define BUS 0x44aef800u
static U block_number(U idx) {
    /* 1385..1535 except 1488, 1898..2036 except 2004. */
    if (idx >= BLOCKS)
        return 0;
    if (idx < 150)
        return 1385 + idx + (idx >= 103);
    return 1898 + (idx - 150) + (idx >= 256);
}
static int stable(void) {
    const volatile U *g = CHIP;
    return g[0] == 1 && g[2] == 0x0800aac8u && g[9] == 0xc8 && g[10] == 0xaa && g[12] == 1 &&
           g[13] == 2048 && g[14] == 64 && g[15] == 1 && g[16] == 2048 && g[17] == 2048 && g[18] == 128 &&
           AT(B, -0xfd4) == 1 && AT(uintptr_t, 0x68) == FRAME + 0xb94c &&
           AT(uintptr_t, 0x40) == FRAME + 0xb94c && AT(B, 0xb94c) == '.' && AT(B, 0xb94d) == '_' &&
           AT(B, 0xb94e) == '_' && AT(B, 0xb94f) == 'A' && !AT(B, 0x48) && AT(U, 0xb978) == 1024 &&
           AT(uint16_t, 0xb988) == 2048 && AT(uint16_t, 0xb98a) == 64 && AT(U, 0x74) == 55104 &&
           !AT(U, 0x9730) && !AT(U, 0x9734) && !AT(U, 0x9740) && !AT(U, 0xb01c) && AT(U, 0x9738) == 1 &&
           AT(U, 0x973c) == 51 && AT(U, 0x78) == 1 && AT(U, 0xba24) == 1 && !AT(U, 0xba28) &&
           AT(U, 0xba2c) == 55104 && AT(uint16_t, 0xb996) == 10 && !AT(uint16_t, 0xb990) &&
           !AT(uint16_t, 0xb998);
}
static int config(U raw) {
    U args[] = {0xffff0002u - 2 * raw, PAGE, raw ? 0 : 1, raw ? 0 : 3, 24, 0};
    return CONFIG(args);
}
static int raw_blank(U b, U p) {
    uint16_t ecc = 0xffff;
    int bad = config(1) || INVALIDATE((uintptr_t)DMA, BYTES) || READ(b, p, 1, BUS, &ecc);
    if (config(0) || bad)
        return 0;
    for (U k = 0; k < BYTES; k++)
        if (DMA[k] != 255)
            return 0;
    return 1;
}
static int load(U b, U p) {
    uint16_t ecc = 0xffff;
    if (config(0) || INVALIDATE((uintptr_t)DMA, BYTES))
        return ERROR;
    int rc = READ(b, p, 1, BUS, &ecc);
    if (rc == 7)
        return raw_blank(b, p) ? EMPTY : ERROR;
    if (rc || ecc > 1)
        return ERROR;
    for (U i = PAGE; i < BYTES; i++)
        if (DMA[i] != 255)
            return ERROR;
    for (U i = 0; i < PAGE; i++)
        if (DMA[i] != 255)
            return 0;
    return raw_blank(b, p) ? EMPTY : ERROR;
}
int medium(U row, B *buf, int write) {
#ifdef FWEXT_INSPECT_ONLY
    if (write)
        return ERROR;
#endif
    U b = block_number(row / BLOCK), p = row % BLOCK;
    if (!b || !stable() || !ROM(0x40d2c674, int (*)(void *))(LOCK))
        return ERROR;
    int rc = ERROR;
    if (!stable())
        goto out;
    rc = load(b, p);
    if (write) {
        if (rc != EMPTY || !fx_permitted() || !stable()) {
            rc = ERROR;
            goto out;
        }
        rc = ERROR;
        /* Never start a new block with a programmed suffix. A pre-existing
         * alternate resource image or a foreign page must be left alone. */
        if (!p)
            for (U k = 1; k < BLOCK; k++)
                if (!stable() || load(b, k) != EMPTY)
                    goto out;
        if (config(0))
            goto out;
        for (U i = 0; i < PAGE; i++)
            DMA[i] = buf[i];
        for (U i = PAGE; i < BYTES; i++)
            DMA[i] = 255;
        if (CLEAN((uintptr_t)DMA, BYTES) || !fx_permitted() || !stable() || PROGRAM(b, p, 1, BUS) ||
            load(b, p))
            goto out;
        for (U i = 0; i < PAGE; i++)
            if (DMA[i] != buf[i])
                goto out;
        rc = 0;
    } else if (!rc)
        for (U i = 0; i < PAGE; i++)
            buf[i] = DMA[i];
    if (!stable())
        rc = ERROR;
out:
    ROM(0x40d2c660, void (*)(void *))(LOCK);
    return rc;
}

/* Only the maintenance worker may submit a relative block. Examine the
 * complete block under the stock lock before erasing. Never retry a failed
 * command. Verify all 2048+24 accessible bytes per page with ECC disabled. */
int recycle_block(U block) {
#ifdef FWEXT_INSPECT_ONLY
    (void)block;
    return ERROR;
#else
    U b = block_number(block);
    if (!b || !fx_erase_allowed(block) || !stable() || !ROM(0x40d2c674, int (*)(void *))(LOCK))
        return ERROR;
    int rc = ERROR;
    U dirty = 0;
    for (U p = 0; p < BLOCK; p++) {
        if (!stable() || !fx_erase_allowed(block))
            goto out;
        int r = load(b, p);
        if (r == EMPTY)
            continue;
        if (r || !fx_page_owned(block * BLOCK + p, (const B *)DMA))
            goto out;
        dirty = 1;
    }
    if (dirty) {
        if (config(0) || !stable() || !fx_erase_allowed(block) || ERASE(b))
            goto out;
        for (U p = 0; p < BLOCK; p++)
            if (!stable() || !fx_erase_allowed(block) || !raw_blank(b, p))
                goto out;
    }
    if (stable() && fx_erase_allowed(block))
        rc = 0;
out:
    ROM(0x40d2c660, void (*)(void *))(LOCK);
    return rc;
#endif
}
